#include "SharedReactorPool.hpp"
#include <sys/eventfd.h>
#include <poll.h>
#include <unistd.h>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <set>
#include <vector>

using Pool = oreslang::runtime::SharedReactorPool;
#ifdef FORGE_TIMER_NATIVE_DISPATCH
extern "C" std::int64_t oresforge_entry();
#endif
static void check(bool value) { if (!value) std::abort(); }
template<class Predicate> static void until(Predicate predicate) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate()) {
        check(std::chrono::steady_clock::now() < deadline); std::this_thread::yield();
    }
}
static thread_local bool in_poll = false;
struct Reactor final : Pool::Reactor {
    int signal = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    int input = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    std::atomic<Pool*> pool{nullptr};
    std::atomic<int> active{0}, calls{0}, deliveries{0}, wakes{0};
    std::atomic<std::uint64_t> waiting_until{ORES_TIMER_NO_DEADLINE};
    std::mutex ids_gate;
    std::set<std::thread::id> poll_ids, work_ids;
    std::uint64_t pending = 0; // only polling-lease owner accesses this
    Reactor() { check(signal >= 0 && input >= 0); }
    ~Reactor() { ::close(signal); ::close(input); }
    static void notify(int fd) noexcept {
        std::uint64_t one = 1; ssize_t n;
        do { n = write(fd, &one, sizeof(one)); } while (n < 0 && errno == EINTR);
        check(n == sizeof(one) || (n < 0 && errno == EAGAIN));
    }
    void wake() noexcept override { ++wakes; notify(signal); }
    void emit() { notify(input); }
    static void delivery(void* argument) {
        auto& self = *static_cast<Reactor*>(argument);
        check(!in_poll);
        { std::lock_guard<std::mutex> lock(self.ids_gate); self.work_ids.insert(std::this_thread::get_id()); }
        ++self.deliveries;
    }
    void poll(bool wait) noexcept override {
        poll_until(wait, Pool::monotonic_now_ns() + 10000000);
    }
    void poll_until(bool wait, std::uint64_t deadline) noexcept override {
        check(active.fetch_add(1) == 0); in_poll = true; ++calls;
        { std::lock_guard<std::mutex> lock(ids_gate); poll_ids.insert(std::this_thread::get_id()); }
        pollfd fds[2]{{signal, POLLIN, 0}, {input, POLLIN, 0}};
        int result;
        do {
            timespec duration{};
            const timespec* timeout = &duration;
            if (wait && pending == 0) {
                if (deadline == ORES_TIMER_NO_DEADLINE) timeout = nullptr;
                else {
                    const auto now = Pool::monotonic_now_ns();
                    const auto remaining = deadline > now ? deadline - now : 0;
                    duration.tv_sec = static_cast<time_t>(remaining / 1000000000);
                    duration.tv_nsec = static_cast<long>(remaining % 1000000000);
                }
                waiting_until = deadline;
            }
            result = ::ppoll(fds, 2, timeout, nullptr);
            waiting_until = ORES_TIMER_NO_DEADLINE;
        } while (result < 0 && errno == EINTR);
        check(result >= 0);
        std::uint64_t n = 0;
        if (fds[0].revents & POLLIN) check(read(signal, &n, sizeof(n)) == sizeof(n));
        if (fds[1].revents & POLLIN) {
            check(read(input, &n, sizeof(n)) == sizeof(n)); pending += n;
        }
        auto* target = pool.load();
        for (unsigned quantum = 0; target && pending && quantum < 128; ++quantum) {
            if (!target->try_submit(delivery, this)) break;
            --pending;
        }
        in_poll = false; check(active.fetch_sub(1) == 1);
    }
};
static void increment(void* n) { check(!in_poll); ++*static_cast<std::atomic<int>*>(n); }
static void throws(void*) { throw std::runtime_error("expected"); }
struct Block { std::atomic<bool> entered{false}, release{false}; };
static void block(void* p) {
    auto& b = *static_cast<Block*>(p); b.entered = true;
    until([&] { return b.release.load(); });
}
struct SelfClose { Pool* pool; std::atomic<bool> denied{false}; };
static void self_close(void* p) {
    auto& x = *static_cast<SelfClose*>(p);
    try { x.pool->close(); } catch (const std::logic_error&) { x.denied = true; }
}
struct HotChain { Pool* pool; Reactor* reactor; std::atomic<int> slices{0}; };
static void hot_chain(void* p) {
    auto& chain = *static_cast<HotChain*>(p);
    if (++chain.slices == 1) chain.reactor->emit();
    if (chain.reactor->deliveries == 0) check(chain.pool->try_submit(hot_chain, p));
}
struct CallerRun {
    Pool& pool;
    Reactor& reactor;
    const std::thread::id thread = std::this_thread::get_id();
    std::atomic<int> drained{0};
    int slices = 0;
};
static void drive_caller(void* p) {
    auto& run = *static_cast<CallerRun*>(p);
    check(!in_poll && std::this_thread::get_id() == run.thread);
    if (++run.slices == 1) {
        bool nested_denied = false;
        try { run.pool.run_on_caller(); } catch (const std::logic_error&) { nested_denied = true; }
        check(nested_denied);
        run.reactor.emit();
    }
    if (run.reactor.deliveries == 0) {
        check(run.pool.try_submit(drive_caller, p));
    } else {
        check(run.pool.try_submit(increment, &run.drained));
        run.pool.request_close();
        check(!run.pool.try_submit(increment, &run.drained));
    }
}
// Deliberately broken polling adapter must not escape across a worker thread.
struct FailingReactor final : Pool::Reactor {
    std::atomic<bool> fail{false};
    void poll(bool may_wait) override {
        if (fail.load(std::memory_order_acquire)) throw std::runtime_error("poll failure");
        if (may_wait) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    void wake() noexcept override {}
};

struct TimerRun {
    Pool& pool;
    const std::uint64_t deadline;
    const std::thread::id host = std::this_thread::get_id();
    const bool caller_driven = false;
    std::atomic<int> finished{0};
    const std::atomic<int>* must_follow = nullptr;
};
static void finish_timer(void* argument) {
    auto& run = *static_cast<TimerRun*>(argument);
    check(!in_poll && Pool::monotonic_now_ns() >= run.deadline);
    check((std::this_thread::get_id() == run.host) == run.caller_driven);
    if (run.must_follow) check(*run.must_follow == static_cast<int>(Pool::queue_capacity));
#ifdef FORGE_TIMER_NATIVE_DISPATCH
    check(oresforge_entry() == 42);
#endif
    check(run.finished.fetch_add(1) == 0);
    run.pool.request_close();
}

static void test_idle_timer_on_caller() {
    Reactor reactor;
    Pool pool(reactor, Pool::CallerDriven{});
    TimerRun timer{pool, Pool::monotonic_now_ns() + 75000000, std::this_thread::get_id(), true};
    check(static_cast<bool>(pool.schedule_at(timer.deadline, finish_timer, &timer)));
    pool.run_on_caller();
    // The wheel may supply a coarse tick followed by the exact deadline.
    check(reactor.calls <= 3);
    check(pool.started_workers() == 0 && pool.completed() == 1 && timer.finished == 1);
}

static void test_timer_interrupts_older_deadline() {
    Reactor reactor;
    Pool pool(reactor);
    std::atomic<int> revoked_callbacks{0};
    const auto late = pool.schedule_at(Pool::monotonic_now_ns() + 3600000000000,
        increment, &revoked_callbacks);
    check(static_cast<bool>(late));
    until([&] { return reactor.waiting_until != ORES_TIMER_NO_DEADLINE; });
    TimerRun timer{pool, Pool::monotonic_now_ns() + 25000000};
    check(static_cast<bool>(pool.schedule_at(timer.deadline, finish_timer, &timer)));
    until([&] { return timer.finished == 1; });
    pool.close();
    check(pool.completed() == 1 && revoked_callbacks == 0 && !pool.cancel_timer(late));
    check(!pool.schedule_at(0, increment, &revoked_callbacks));
}

static void test_timer_ticket_and_ready_backpressure() {
    Reactor reactor, other_reactor;
    Pool pool(reactor, Pool::CallerDriven{});
    Pool other(other_reactor, Pool::CallerDriven{});
    std::atomic<int> revoked_callbacks{0}, executed{0};
    const auto cancelled = pool.schedule_at(0, increment, &revoked_callbacks);
    check(static_cast<bool>(cancelled) && pool.cancel_timer(cancelled));
    const auto foreign = other.schedule_at(0, increment, &revoked_callbacks);
    check(static_cast<bool>(foreign) && !pool.cancel_timer(foreign));
    check(!other.cancel_timer(cancelled) && other.cancel_timer(foreign));
    for (std::uint32_t i = 0; i < Pool::timer_capacity - 1; ++i)
        check(static_cast<bool>(pool.schedule_at(Pool::monotonic_now_ns() + 3600000000000,
            increment, &revoked_callbacks)));
    for (std::size_t i = 0; i < Pool::queue_capacity; ++i)
        check(pool.try_submit(increment, &executed));
    TimerRun timer{pool, 0, std::this_thread::get_id(), true};
    timer.must_follow = &executed;
    const auto committed = pool.schedule_at(timer.deadline, finish_timer, &timer);
    check(static_cast<bool>(committed) && !pool.cancel_timer(cancelled));
    check(!pool.schedule_at(0, increment, &revoked_callbacks));
    pool.run_on_caller();
    check(pool.completed() == Pool::queue_capacity + 1 && timer.finished == 1);
    check(!pool.cancel_timer(committed) && revoked_callbacks == 0);
}

struct ClosingTurn {
    Pool& pool;
    Pool::TimerTicket timer;
};
static void close_before_timer_dispatch(void* argument) {
    auto& turn = *static_cast<ClosingTurn*>(argument);
    // The preceding dequeue has already transferred this timer to ready work.
    check(!turn.pool.cancel_timer(turn.timer));
    turn.pool.request_close();
}

static void test_close_drains_committed_timer() {
    Reactor reactor;
    Pool pool(reactor, Pool::CallerDriven{});
    ClosingTurn turn{pool, {}};
    TimerRun timer{pool, 0, std::this_thread::get_id(), true};
    check(pool.try_submit(close_before_timer_dispatch, &turn));
    turn.timer = pool.schedule_at(timer.deadline, finish_timer, &timer);
    check(static_cast<bool>(turn.timer));
    pool.run_on_caller();
    check(timer.finished == 1 && pool.completed() == 2);
}

int main() {
    test_idle_timer_on_caller();
    test_timer_interrupts_older_deadline();
    test_timer_ticket_and_ready_backpressure();
    test_close_drains_committed_timer();
    // Caller-driven debugging uses the same poll/execute loop on main.
    {
        Reactor reactor; Pool pool(reactor, Pool::CallerDriven{}); reactor.pool = &pool;
        CallerRun run{pool, reactor};
        bool denied = false;
        try { pool.ensure_workers(1); } catch (const std::invalid_argument&) { denied = true; }
        check(denied);
        check(pool.try_submit(drive_caller, &run));
        check(pool.started_workers() == 0 && run.slices == 0);
        pool.run_on_caller();
        check(pool.started_workers() == 0 && run.slices >= 64 && run.drained == 1);
        check(reactor.deliveries == 1 && pool.completed() == static_cast<unsigned>(run.slices + 2));
        check(reactor.poll_ids == std::set<std::thread::id>{run.thread});
        check(reactor.work_ids == reactor.poll_ids);
        pool.close();
    }
    // Closing before starting the loop also drains admitted work on its owner.
    {
        Reactor reactor; Pool pool(reactor, Pool::CallerDriven{});
        std::atomic<int> done{0};
        check(pool.try_submit(increment, &done));
        pool.close();
        check(done == 1 && pool.completed() == 1 && reactor.calls == 0);
    }
    // Default is exactly two pool workers, not two plus a selector/helper.
    {
        Reactor reactor; Pool pool(reactor, 2, 4); reactor.pool = &pool;
        check(pool.started_workers() == 2);
        for (int i = 0; i < 100; ++i) reactor.emit();
        until([&] { return reactor.deliveries == 100; });
        check(pool.started_workers() == 2); // pending I/O never expands workers
        check(pool.try_submit(throws, nullptr));
        SelfClose self{&pool}; check(pool.try_submit(self_close, &self));
        until([&] { return self.denied.load() && pool.failures() == 1; });
        pool.ensure_workers(4); check(pool.started_workers() == 4);
        bool denied = false;
        try { pool.ensure_workers(5); } catch (const std::invalid_argument&) { denied = true; }
        check(denied);
        std::atomic<int> done{0};
        std::vector<std::thread> producers;
        for (int i = 0; i < 4; ++i) producers.emplace_back([&] {
            for (int j = 0; j < 2000; ++j)
                while (!pool.try_submit(increment, &done)) std::this_thread::yield();
        });
        for (auto& p : producers) p.join();
        until([&] { return done == 8000; });
        pool.close(); check(!pool.try_submit(increment, &done));
        check(pool.completed() == 8102);
        for (auto id : reactor.work_ids) reactor.poll_ids.insert(id);
        check(reactor.poll_ids.size() <= 4); check(reactor.active == 0);
    }
    // A permanently runnable queue cannot prevent the sole worker polling I/O.
    {
        Reactor reactor; Pool pool(reactor, 1, 1); reactor.pool = &pool;
        HotChain chain{&pool, &reactor}; check(pool.try_submit(hot_chain, &chain));
        until([&] { return reactor.deliveries == 1; });
        pool.close(); check(chain.slices >= 64);
        check(reactor.poll_ids.size() == 1 && reactor.work_ids.size() == 1);
        check(*reactor.poll_ids.begin() == *reactor.work_ids.begin());
    }
    // One-worker mode, bounded saturation and graceful accepted-work draining.
    {
        Reactor reactor; Pool pool(reactor, 1, 1); reactor.pool = &pool;
        Block b; check(pool.try_submit(block, &b)); until([&] { return b.entered.load(); });
        std::atomic<int> done{0};
        const auto wakes_before_hot_queue = reactor.wakes.load();
        for (std::size_t i = 0; i < Pool::queue_capacity; ++i) check(pool.try_submit(increment, &done));
        check(reactor.wakes == wakes_before_hot_queue); // executor busy, no polling lease
        check(!pool.try_submit(increment, &done));
        b.release = true; pool.close(); check(done == 1024); check(pool.completed() == 1025);
    }
    // After the first poll exception, seal admission and drain every previously
    // accepted task without polling the broken reactor again.
    {
        FailingReactor reactor; Pool pool(reactor, 1, 1);
        Block blocked;
        check(pool.try_submit(block, &blocked));
        until([&] { return blocked.entered.load(); });
        std::atomic<int> done{0};
        for (int i = 0; i < 128; ++i) check(pool.try_submit(increment, &done));
        reactor.fail.store(true, std::memory_order_release);
        blocked.release = true;
        until([&] { return pool.failures() == 1; });
        pool.close();
        check(pool.failures() == 1 && done == 128 && pool.completed() == 129);
        check(!pool.try_submit(increment, &done));
    }
    {
        Reactor reactor; bool denied = false;
        try { Pool invalid(reactor, 0, 2); } catch (const std::invalid_argument&) { denied = true; }
        check(denied);
    }
    // Admission/close linearization: accepted callbacks must execute exactly
    // once even when submitters race with the closing supervisor. A rejected
    // enqueue never transfers callback ownership to the pool.
    {
        Reactor reactor; Pool pool(reactor, 2, 2); reactor.pool = &pool;
        std::atomic<int> accepted{0}, producers_entered{0};
        std::array<std::atomic<int>, 4001> executions{};
        std::array<bool, 4000> admitted{};
        std::vector<std::thread> producers;
        for (int p = 0; p < 4; ++p) producers.emplace_back([&, p] {
            producers_entered.fetch_add(1, std::memory_order_relaxed);
            for (int i = 0; i < 1000; ++i) {
                const int id = p * 1000 + i;
                admitted[id] = pool.try_submit(increment, &executions[id]);
                if (admitted[id]) accepted.fetch_add(1, std::memory_order_relaxed);
                else std::this_thread::yield();
            }
        });
        until([&] { return producers_entered.load() == 4 && accepted.load() > 0; });
        pool.close();
        for (auto& producer : producers) producer.join();
        check(pool.completed() == static_cast<std::uint64_t>(accepted.load()));
        for (std::size_t id = 0; id < admitted.size(); ++id)
            check(executions[id].load() == (admitted[id] ? 1 : 0));
        check(!pool.try_submit(increment, &executions.back()));
        pool.close(); // repeated retirement must not run rejected work
        check(executions.back().load() == 0);
        check(reactor.active.load() == 0);
    }
    std::cout << "shared-reactor host: caller-driven, default-two, single-poller, native timers, real-fd readiness, "
                 "bounded queue, 8000 concurrent submissions, growth cap, self-join denial, drain PASS\n";
}
