#include "runtime/scalar_actor.hpp"
#include <cstdlib>
#include <stdexcept>

namespace oresforge::runtime {
struct ScalarActorIdentity final {};

ScalarActor::ScalarActor(std::uint64_t id, std::size_t fields, std::size_t capacity,
                         Initializer initialize, Handler handler)
    : ScalarActor(id, fields, capacity, initialize, handler, nullptr, nullptr, CooperationBudget::kMaxFuel) {}

ScalarActor::ScalarActor(std::uint64_t id, std::size_t fields, std::size_t capacity,
                         FramedInitializer initialize, FramedHandler handler, std::uint64_t fuel)
    : ScalarActor(id, fields, capacity, nullptr, nullptr, initialize, handler, fuel) {}

ScalarActor::ScalarActor(std::uint64_t id, std::size_t fields, std::size_t capacity,
                         Initializer initialize, Handler handler,
                         FramedInitializer framed_initialize, FramedHandler framed_handler, std::uint64_t fuel,
                         StartupInitializer startup, const std::vector<std::int64_t>* inputs)
    : id_(id), initializer_(initialize), handler_(handler),
      framed_initializer_(framed_initialize), framed_handler_(framed_handler) {
    // Validate before allocating either mailbox storage or an authority.
    const bool legacy = initialize != nullptr && handler != nullptr;
    const bool framed = (framed_initialize || startup) && framed_handler;
    if ((startup != nullptr) != (inputs != nullptr) || (startup && framed_initialize) ||
        (inputs && (inputs->empty() || inputs->size() > 256)))
        throw std::invalid_argument("invalid scalar actor startup");
    if (!id || !fields || fields > 4096 || !capacity || capacity > 4096 ||
        legacy == framed ||
        (initialize == nullptr) != (handler == nullptr) ||
        (!framed_initialize && !startup) != (framed_handler == nullptr))
        throw std::invalid_argument("invalid bounded scalar actor configuration");
    // Reserve actor-private frame bytes during construction, never in a
    // guest turn. Failure does not publish an actor with half a stack.
    auto frames = std::make_unique<ActorFrameStack>(id, 1, ActorFrameStack::max_frames, ActorFrameStack::max_bytes, fuel);
    identity_ = std::make_shared<ScalarActorIdentity>();
    ring_.resize(capacity);
    startup_ = startup;
    if (inputs) inputs_ = *inputs;
    heap_ = ores_actor_i64_heap_open(id, 1, fields);
    frames_ = std::move(frames);
    // Initialization is CONTROL work for the first admitted worker turn.
    // Constructing metadata must not execute a child's code on its parent.
}
ScalarActor::ScalarActor(std::uint64_t id, std::size_t fields, std::size_t capacity,
                         StartupInitializer init, FramedHandler handler,
                         const std::vector<std::int64_t>& inputs)
    : ScalarActor(id, fields, capacity, nullptr, nullptr, nullptr, handler,
                  CooperationBudget::kMaxFuel, init, &inputs) {}

void ScalarActor::release_inputs() noexcept {
    volatile std::int64_t* data = inputs_.data();
    for (std::size_t i = 0; i < inputs_.size(); ++i) data[i] = 0;
    std::vector<std::int64_t>().swap(inputs_);
}

void ScalarActor::wipe_queue() noexcept {
    volatile std::int64_t* bytes = ring_.data();
    for (std::size_t i = 0; i < ring_.size(); ++i) bytes[i] = 0;
    head_ = count_ = 0;
}
ScalarActor::~ScalarActor() noexcept {
    if (active_) std::abort(); // external scheduler must fence its callbacks
    release_inputs();
    wipe_queue();
    if (frames_) frames_->retire();
    if (heap_) {
        ores_actor_i64_heap_retire(heap_);
        if (!ores_actor_i64_heap_try_destroy(heap_)) std::abort();
    }
}
ScalarActorRef ScalarActor::ref() const { return ScalarActorRef(identity_); }
ScalarActor::Send ScalarActor::try_send(const ScalarActorRef& ref, std::int64_t value) {
    std::scoped_lock lock(mutex_);
    // Authority precedes mailbox/lifecycle status, including same numeric id.
    if (ref.identity_ != identity_) return Send::Foreign;
    if (stopped_) return Send::Closed;
    if (count_ == ring_.size()) return Send::Full;
    ring_[(head_ + count_) % ring_.size()] = value;
    ++count_;
    return Send::Accepted;
}
ScalarActor::Result ScalarActor::run_one() {
    std::int64_t message = 0;
    bool has_message = false;
    {
        std::scoped_lock lock(mutex_);
        if (active_) return {Turn::Busy};
        if (!count_ && (stopped_ || initialized_))
            return {stopped_ ? Turn::Stopped : Turn::Empty};
        active_ = true;
        if (count_) {
            has_message = true;
            message = ring_[head_];
            ring_[head_] = 0;
            head_ = (head_ + 1) % ring_.size();
            --count_;
        }
    }
    // No lifecycle/mailbox lock is held while guest ABI code executes.
    // Sends and stop remain responsive; another carrier gets Busy.
    OresActorTurn turn{};
    try {
        turn = ores_actor_i64_heap_enter(heap_, id_, 1);
    } catch (...) {
        release_inputs();
        frames_->retire();
        std::scoped_lock lock(mutex_);
        active_ = false;
        stopped_ = true;
        wipe_queue();
        throw;
    }
    std::int64_t value = 0;
    try {
        // Frame authority is active only while the matching heap turn runs.
        // This is separate *logical* frame storage, not a switched OS stack.
        ActorFrameStack::Turn frame_turn(*frames_);
        if (!initialized_) {
            if (startup_) {
                startup_(heap_, turn.domain, turn.epoch, *frames_, inputs_);
                release_inputs();
            } else if (framed_initializer_) framed_initializer_(heap_, turn.domain, turn.epoch, *frames_);
            else initializer_(heap_, turn.domain, turn.epoch);
        }
        // Only the admitted physical carrier invokes the callbacks; they
        // use the same actor's private heap and private frame arena.
        if (has_message) {
            if (framed_handler_) value = framed_handler_(heap_, turn.domain, turn.epoch, message, *frames_);
            else value = handler_(heap_, turn.domain, turn.epoch, message);
        }
        // Even callbacks that catch their own frame-limit errors cannot
        // commit the turn after the actor's frame arena has been poisoned.
        if (frames_->poisoned() || frames_->retired())
            throw std::logic_error("actor frame poisoned or retired");
    } catch (...) {
        release_inputs();
        frames_->retire();
        ores_actor_i64_heap_leave(heap_, turn);
        std::scoped_lock lock(mutex_);
        active_ = false;
        stopped_ = true;
        wipe_queue();
        throw;
    }
    ores_actor_i64_heap_leave(heap_, turn);
    {
        std::scoped_lock lock(mutex_);
        initialized_ = true;
        active_ = false;
        if (stopped_ && !count_) frames_->retire();
    }
    return {has_message ? Turn::Executed : Turn::Initialized, value};
}
void ScalarActor::stop() {
    std::scoped_lock lock(mutex_);
    stopped_ = true;
    if (!active_ && !count_) { release_inputs(); frames_->retire(); }
}
bool ScalarActor::done() const {
    std::scoped_lock lock(mutex_);
    return stopped_ && !active_ && !count_;
}
std::size_t ScalarActor::queued() const {
    std::scoped_lock lock(mutex_);
    return count_;
}
} // namespace oresforge::runtime

namespace oresforge::runtime {
SupervisedScalar::SupervisedScalar(std::uint64_t id, std::size_t fields,
        ScalarActor::StartupInitializer init, ScalarActor::FramedHandler handler,
        const std::vector<std::int64_t>& values, unsigned limit)
    : id_(id), fields_(fields), init_(init), handler_(handler), remaining_(limit) {
    if (!fields || fields > 4096 || !limit || limit > 128 || values.empty() || values.size() > 256)
        throw std::invalid_argument("invalid startup supervision policy");
    committed_.resize(fields);
    snapshot_ = values;
    replace(false);
}

void SupervisedScalar::release() noexcept {
    for (auto* values : {&snapshot_, &committed_}) {
        volatile std::int64_t* ptr = values->data();
        for (std::size_t i = 0; i < values->size(); ++i) ptr[i] = 0;
        std::vector<std::int64_t>().swap(*values);
    }
}

SupervisedScalar::~SupervisedScalar() noexcept { release(); }

// The host is the sole scheduler. Transfer only between guest turns using
// normal scoped field loans, including when the fields are sealed.
void SupervisedScalar::transfer(ScalarActor& actor, bool restore) {
    auto* heap = actor.heap_;
    auto turn = ores_actor_i64_heap_enter(heap, id_, 1);
    for (std::size_t i = 0; i < committed_.size(); ++i) {
        auto loan = restore ? ores_actor_i64_heap_field_borrow_mut(heap, turn, i)
                            : ores_actor_i64_heap_field_borrow(heap, turn, i);
        if (restore) ores_actor_i64_heap_loan_write(heap, turn, loan, committed_[i]);
        else committed_[i] = ores_actor_i64_heap_loan_read(heap, turn, loan);
        ores_actor_i64_heap_release(heap, loan);
    }
    ores_actor_i64_heap_leave(heap, turn);
}

void SupervisedScalar::replace(bool restore) {
    child_.reset();
    try {
        auto next = std::make_unique<ScalarActor>(id_, fields_, 1, init_, handler_, snapshot_);
        if (next->run_one().status != ScalarActor::Turn::Initialized)
            throw std::logic_error("startup turn missing");
        transfer(*next, restore);
        child_ = std::move(next);
        if (!remaining_) release();
    } catch (...) {
        release();
        throw;
    }
}

std::int64_t SupervisedScalar::deliver(std::int64_t value) {
    if (!child_ || child_->try_send(child_->ref(), value) != ScalarActor::Send::Accepted)
        throw std::logic_error("actor unavailable");
    try {
        auto result = child_->run_one();
        if (result.status != ScalarActor::Turn::Executed) throw std::logic_error("missing DATA");
        if (remaining_) transfer(*child_, false);
        return result.value;
    } catch (const std::overflow_error&) {
        if (remaining_) {
            --remaining_;
            replace(true);
        } else child_.reset();
        throw;
    } catch (...) {
        child_.reset();
        release();
        throw;
    }
}
} // namespace oresforge::runtime
