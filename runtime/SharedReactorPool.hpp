#pragma once
#include "oreslang/runtime/NativeTimerWheel.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace oreslang::runtime {
// Opt-in host substrate. Does not grant actor/guest execution authority.
// Reactor owns registrations and retains completions until try_submit accepts.
// wake must be sticky across poll entry, nonblocking, thread-safe and noexcept.
// Polling may enqueue host records, never invoke guest code.
class SharedReactorPool final {
public:
    struct Reactor {
        virtual ~Reactor() = default;
        // The pool contains poll exceptions, seals admission and drains accepted work.
        // Legacy adapters using poll(bool) must return within 10ms.
        virtual void poll(bool may_wait) = 0;
        // deadline_ns is a monotonic checkpoint or ORES_TIMER_NO_DEADLINE.
        // A deadline-aware adapter may block until the checkpoint or a wake.
        virtual void poll_until(bool may_wait, std::uint64_t deadline_ns) {
            (void)deadline_ns;
            poll(may_wait);
        }
        virtual void wake() noexcept = 0;
    };
    using Work = void (*)(void*);
    struct CallerDriven {};
    static constexpr std::size_t max_workers = 256, queue_capacity = 1024;
    static constexpr std::uint32_t timer_capacity = 256;
    static std::uint64_t monotonic_now_ns() noexcept {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    class TimerTicket {
        friend class SharedReactorPool;
        std::uint64_t domain_ = 0, handle_ = 0;
        TimerTicket(std::uint64_t domain, std::uint64_t handle) noexcept
            : domain_(domain), handle_(handle) {}
    public:
        TimerTicket() = default;
        explicit operator bool() const noexcept { return handle_ != 0; }
    };
    enum class State : std::uint8_t { cold, idle, executing, polling, stopped };
private:
    // SoA: cold OS handles never participate in hot telemetry scans.
    // Columns use cache-line strides to avoid neighboring worker write sharing.
    static constexpr std::size_t state_stride = 64, counter_stride = 8;
    std::array<std::thread, max_workers> threads_{};
    alignas(64) std::array<std::atomic<std::uint8_t>, max_workers * state_stride> states_{};
    alignas(64) std::array<std::atomic<std::uint64_t>, max_workers * counter_stride> completed_{};
    // Fixed SoA ready ring; no per-submit heap node or closure allocation.
    std::array<Work, queue_capacity> functions_{};
    std::array<void*, queue_capacity> arguments_{};
    std::mutex gate_, join_gate_;
    std::condition_variable ready_;
    std::size_t head_ = 0, size_ = 0, started_ = 0;
    bool closing_ = false, polling_ = false;
    struct TimerWork { std::uint64_t handle; Work work; void* argument; };
    OresTimerWheel wheel_{};
    std::array<std::uint64_t, timer_capacity> deadlines_{}, payloads_{};
    std::array<std::int32_t, timer_capacity> next_{}, previous_{}, location_{};
    std::array<std::uint32_t, timer_capacity> generations_{};
    std::array<TimerWork, timer_capacity> timers_{};
    std::uint64_t next_timer_ns_ = ORES_TIMER_NO_DEADLINE;
    const std::uint64_t timer_domain_ = allocate_timer_domain();
    Reactor& reactor_;
    const std::size_t limit_;
    const std::thread::id caller_{};
    std::atomic<std::uint64_t> failures_{0};
    inline static thread_local SharedReactorPool* current_ = nullptr;
    inline static std::atomic<std::uint64_t> next_timer_domain_{1};

    static std::uint64_t allocate_timer_domain() {
        auto domain = next_timer_domain_.load(std::memory_order_relaxed);
        do {
            if (domain == UINT64_MAX) throw std::overflow_error("timer domains exhausted");
        } while (!next_timer_domain_.compare_exchange_weak(domain, domain + 1,
                      std::memory_order_relaxed));
        return domain;
    }
    static std::size_t timer_index(std::uint64_t handle) noexcept {
        return static_cast<std::uint32_t>(handle) - 1;
    }
    void init_timers() {
        OresTimerWheelStorage storage{timer_capacity, deadlines_.data(), payloads_.data(),
            next_.data(), previous_.data(), location_.data(), generations_.data()};
        if (!ores_timer_wheel_init_with_storage(&wheel_, storage, 1000000, monotonic_now_ns()))
            throw std::logic_error("invalid reactor timer storage");
    }
    void enqueue_locked(Work work, void* argument) noexcept {
        const auto tail = (head_ + size_) % queue_capacity;
        functions_[tail] = work;
        arguments_[tail] = argument;
        ++size_;
    }
    void promote_timers_locked() noexcept {
        if (next_timer_ns_ == ORES_TIMER_NO_DEADLINE) return;
        const auto now = monotonic_now_ns();
        if (now < next_timer_ns_) return;
        OresTimerExpired expired;
        while (size_ < queue_capacity && ores_timer_wheel_poll(&wheel_, now, &expired, 1)) {
            auto& timer = timers_[timer_index(expired.handle)];
            enqueue_locked(timer.work, timer.argument);
            timer = {};
        }
        next_timer_ns_ = ores_timer_wheel_next_deadline_ns(&wheel_);
    }
    void seal_locked() noexcept {
        if (closing_) return;
        closing_ = true;
        for (auto& timer : timers_) {
            if (timer.handle) {
                ores_timer_wheel_cancel(&wheel_, timer.handle);
                timer = {};
            }
        }
        next_timer_ns_ = ORES_TIMER_NO_DEADLINE;
    }

    void state(std::size_t slot, State value) noexcept {
        states_[slot * state_stride].store(static_cast<std::uint8_t>(value), std::memory_order_relaxed);
    }
    void run(std::size_t slot) noexcept {
        current_ = this;
        unsigned slices = 0;
        for (;;) {
            Work work = nullptr;
            void* argument = nullptr;
            {
                std::lock_guard<std::mutex> lock(gate_);
                if (!closing_ && size_ == 0) promote_timers_locked();
                if (size_) {
                    work = functions_[head_]; argument = arguments_[head_];
                    functions_[head_] = nullptr; arguments_[head_] = nullptr;
                    head_ = (head_ + 1) % queue_capacity; --size_;
                    // Claim any slot made available by this dequeue before
                    // concurrent producers can fill it with younger work.
                    if (!closing_) promote_timers_locked();
                    if (size_) ready_.notify_one();
                } else if (closing_) break;
            }
            if (work) {
                state(slot, State::executing);
                try { work(argument); } catch (...) { failures_.fetch_add(1, std::memory_order_relaxed); }
                completed_[slot * counter_stride].fetch_add(1, std::memory_order_relaxed);
                if (++slices < 64) continue;
            }
            // Even a permanently full work queue receives an I/O check after
            // every 64 bounded host slices. Handlers themselves must cooperate.
            slices = 0;
            // Shutdown and poll-failure paths drain accepted work without
            // re-entering a closed or failing reactor.
            bool may_wait;
            std::uint64_t deadline;
            {
                std::unique_lock<std::mutex> lock(gate_);
                if (closing_) continue;
                if (polling_) {
                    if (!work) {
                        state(slot, State::idle);
                        ready_.wait(lock, [&] { return closing_ || size_ != 0 || !polling_; });
                    }
                    continue;
                }
                polling_ = true;
                may_wait = size_ == 0;
                deadline = next_timer_ns_;
            }
            state(slot, State::polling);
            bool failed = false;
            try {
                reactor_.poll_until(may_wait, deadline);
            } catch (...) {
                failures_.fetch_add(1, std::memory_order_relaxed);
                failed = true;
            }
            {
                std::lock_guard<std::mutex> lock(gate_);
                polling_ = false;
                if (failed) seal_locked();
            }
            if (failed) ready_.notify_all();
            else ready_.notify_one();
        }
        state(slot, State::stopped);
        current_ = nullptr;
    }
public:
    explicit SharedReactorPool(Reactor& reactor, std::size_t initial = 2,
                               std::size_t maximum = 2)
        : reactor_(reactor), limit_(maximum) {
        if (!initial || initial > maximum || maximum > max_workers)
            throw std::invalid_argument("worker limits must satisfy 1 <= initial <= maximum <= 256");
        init_timers();
        try { ensure_workers(initial); }
        catch (...) { close(); throw; }
    }
    // This mode creates no threads. The constructing thread owns the loop
    // and closes the pool. Producers can submit work or request shutdown.
    SharedReactorPool(Reactor& reactor, CallerDriven)
        : reactor_(reactor), limit_(0), caller_(std::this_thread::get_id()) { init_timers(); }
    ~SharedReactorPool() { close(); ores_timer_wheel_destroy(&wheel_); }
    SharedReactorPool(const SharedReactorPool&) = delete;
    SharedReactorPool& operator=(const SharedReactorPool&) = delete;
    // Supervisor-only bounded growth. Actor count / pending I/O do not call it.
    void ensure_workers(std::size_t count) {
        std::lock_guard<std::mutex> lock(gate_);
        if (closing_ || !count || count > limit_) throw std::invalid_argument("worker growth denied");
        while (started_ < count) {
            const auto slot = started_;
            threads_[slot] = std::thread([this, slot] { run(slot); });
            ++started_;
        }
    }
    bool try_submit(Work work, void* argument) {
        if (!work) return false;
        bool wake;
        {
            std::lock_guard<std::mutex> lock(gate_);
            if (closing_ || size_ == queue_capacity) return false;
            enqueue_locked(work, argument);
            wake = polling_;
        }
        // Publication precedes both wake paths. The reactor wake is sticky,
        // including a producer racing between the empty check and poll entry.
        // Lease acquisition precedes the poller's ready-queue check. If the
        // lease is absent, a future poller observes this published work.
        // Avoid a reactor syscall for every hot-queue submission.
        if (wake) reactor_.wake();
        ready_.notify_one();
        return true;
    }
    // Keep argument storage alive until cancellation succeeds, the callback
    // completes, or close() finishes. Queue admission commits the timer.
    TimerTicket schedule_at(std::uint64_t deadline_ns, Work work, void* argument) {
        if (!work) return {};
        bool wake;
        std::uint64_t handle;
        {
            std::lock_guard<std::mutex> lock(gate_);
            if (closing_) return {};
            handle = ores_timer_wheel_arm(&wheel_, deadline_ns, 0);
            if (!handle) return {};
            timers_[timer_index(handle)] = {handle, work, argument};
            const auto next = ores_timer_wheel_next_deadline_ns(&wheel_);
            wake = polling_ && next < next_timer_ns_;
            next_timer_ns_ = next;
        }
        if (wake) reactor_.wake();
        return TimerTicket(timer_domain_, handle);
    }
    bool cancel_timer(TimerTicket timer) {
        if (timer.domain_ != timer_domain_) return false;
        bool wake;
        {
            std::lock_guard<std::mutex> lock(gate_);
            if (closing_ || !ores_timer_wheel_cancel(&wheel_, timer.handle_)) return false;
            timers_[timer_index(timer.handle_)] = {};
            const auto next = ores_timer_wheel_next_deadline_ns(&wheel_);
            wake = polling_ && next_timer_ns_ != next;
            next_timer_ns_ = next;
        }
        if (wake) reactor_.wake();
        return true;
    }
    std::size_t started_workers() {
        std::lock_guard<std::mutex> lock(gate_); return started_;
    }
    std::uint64_t completed() const noexcept {
        std::uint64_t result = 0;
        for (std::size_t i = 0; i < max_workers; ++i)
            result += completed_[i * counter_stride].load(std::memory_order_relaxed);
        return result;
    }
    std::uint64_t failures() const noexcept { return failures_.load(std::memory_order_relaxed); }
    void request_close() {
        {
            std::lock_guard<std::mutex> lock(gate_); seal_locked();
        }
        reactor_.wake(); ready_.notify_all();
    }
    // The application may request closure from a callback. The loop drains
    // the work already admitted before the close request, then returns.
    void run_on_caller() {
        if (caller_ != std::this_thread::get_id() || current_)
            throw std::logic_error("caller loop requires its idle owner thread");
        run(0);
    }
    void close() {
        if (caller_ != std::thread::id{}) {
            if (caller_ != std::this_thread::get_id() || current_)
                throw std::logic_error("caller loop must be closed by its idle owner thread");
            request_close();
            run_on_caller();
            return;
        }
        if (current_ == this) throw std::logic_error("cannot join current worker");
        std::lock_guard<std::mutex> join(join_gate_);
        request_close();
        for (std::size_t i = 0; i < started_; ++i)
            if (threads_[i].joinable()) threads_[i].join();
    }
};
} // namespace oreslang::runtime
