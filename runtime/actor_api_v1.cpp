#include "runtime/actor_api_v1.hpp"
#include <stdexcept>

namespace oresforge::runtime {
using Api = ActorApiV1;

std::int64_t Api::Result::unwrap() const {
    if (is_err()) throw std::runtime_error("E_ACTOR_UNWRAP");
    return value;
}

std::int64_t Api::add(std::int64_t a, std::int64_t b) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
        throw std::overflow_error("E_ACTOR_OVERFLOW");
    return a + b;
}

std::int64_t Api::subtract(std::int64_t a, std::int64_t b) {
    if ((b > 0 && a < INT64_MIN + b) || (b < 0 && a > INT64_MAX + b))
        throw std::overflow_error("E_ACTOR_OVERFLOW");
    return a - b;
}

// Charge logical heap, private frame arena, mail plus completion bytes and
// FIFO slots before allocating any of them. Native host overhead is separate.
Api::Gate::Charge Api::charge(std::size_t capacity) {
    if (!capacity || capacity > max_capacity) throw std::invalid_argument("E_MAILBOX_CAPACITY");
    return {sizeof(std::int64_t), ActorFrameStack::max_bytes,
            capacity * sizeof(std::int64_t) + max_operations * sizeof(Completion), capacity};
}

Api::ActorApiV1(Gate& gate, std::size_t capacity, Now now)
    : gate_(gate), permit_(gate.reserve(charge(capacity))), now_(now) {}

Api::~ActorApiV1() {
    gate_.retire(permit_);
    owner_.reset();
    actor_.reset();
    slots_.reset();
    gate_.release_after_quiescence(permit_);
}

static void initialize(OresActorI64Heap* heap, std::uint64_t domain, std::uint64_t epoch,
                       ActorFrameStack& frames) {
    frames.admit_bounded_callback(frames.current_turn());
    ores_actor_i64_heap_field_init_protected(heap, domain, epoch, 0, 0);
}

void Api::start(std::size_t capacity, ScalarActor::FramedHandler handler) {
    const auto init = gate_.begin_init(permit_);
    try {
        owner_ = std::make_shared<const Identity>();
        slots_ = std::make_unique<Completion[]>(max_operations);
        actor_ = std::make_unique<ScalarActor>(permit_.generation(), 1, capacity,
                                               initialize, handler, max_operations + 1);
        if (actor_->run_one().status != ScalarActor::Turn::Initialized)
            throw std::logic_error("E_ACTOR_INIT");
    } catch (...) {
        gate_.complete_init(init, false);
        throw;
    }
    if (!gate_.complete_init(init, true)) throw std::logic_error("E_ACTOR_INIT");
}

std::int64_t Api::execute(std::size_t capacity, ScalarActor::FramedHandler handler, Main guest, Now now) {
    if (!guest || !now) throw std::invalid_argument("E_ACTOR_CALLBACK");
    Gate gate(charge(max_capacity));
    const auto check = [&] {
        if (gate.usage() != Gate::Charge{}) throw std::logic_error("E_ACTOR_BALANCE");
    };
    std::int64_t value;
    try {
        ActorApiV1 api(gate, capacity, now);
        api.start(capacity, handler);
        value = guest(api);
        api.stop(); // Early return still drains accepted work before refund.
        api.get_done();
    } catch (...) {
        check();
        throw;
    }
    check();
    return value;
}

Api::Ticket Api::ask(std::int64_t value, std::optional<std::int64_t> timeout_ms) {
    if (timeout_ms && (*timeout_ms <= 0 || *timeout_ms > INT32_MAX))
        return {owner_, {Error::timeout}};
    if (actor_->done()) return {owner_, {Error::terminated}};
    if (sealed_) return {owner_, {Error::sealed}};
    if (accepted_ == max_operations) return {owner_, {Error::quota}};
    const auto start = timeout_ms ? now_() : Clock::time_point{};
    switch (actor_->try_send(actor_->ref(), value)) {
    case ScalarActor::Send::Full: return {owner_, {Error::full}};
    case ScalarActor::Send::Closed: return {owner_, {Error::sealed}};
    case ScalarActor::Send::Foreign: throw std::logic_error("E_ACTOR_AUTHORITY");
    case ScalarActor::Send::Accepted: break;
    }
    // No allocation or callbacks between enqueue and publishing the record.
    auto& slot = slots_[accepted_];
    slot.start = start;
    slot.budget = timeout_ms;
    return {owner_, {Error::none, static_cast<std::int64_t>(accepted_++)}};
}

void Api::pump() {
    const auto lease = gate_.try_enter_receive(permit_);
    if (!lease) throw std::logic_error("E_ACTOR_RETIRED");
    struct Release {
        Gate& gate;
        const Gate::ReceiveLease& lease;
        ~Release() { gate.finish_receive(lease); }
    } release{gate_, *lease};
    auto& slot = slots_[settled_];
    ScalarActor::Result turn;
    try {
        turn = actor_->run_one();
    } catch (const std::overflow_error&) {
        // ScalarActor has already retired the frame arena and wiped its FIFO.
        // The failed turn and all queued requests retain their terminal error.
        if (!actor_->done()) throw;
        settled_ = accepted_;
        return;
    }
    if (turn.status != ScalarActor::Turn::Executed) throw std::logic_error("E_ACTOR_TURN");
    // Include queue time and handler execution. A late reply cannot commit,
    // but the completed handler's effects are not rolled back.
    if (slot.budget && now_() - slot.start >= std::chrono::milliseconds(*slot.budget))
        slot.result = {Error::timeout};
    else
        slot.result = {Error::none, turn.value};
    ++settled_;
}

Api::Result Api::wait(Ticket ticket) {
    if (ticket.owner_.lock() != owner_) throw std::logic_error("E_ACTOR_TICKET");
    if (ticket.admission_.is_err()) return ticket.admission_;
    const auto index = static_cast<std::size_t>(ticket.admission_.value);
    if (index >= accepted_) throw std::logic_error("E_ACTOR_TICKET");
    while (settled_ <= index) pump();
    return slots_[index].result;
}

void Api::stop() {
    actor_->stop();
    sealed_ = true;
}

void Api::get_done() {
    while (settled_ < accepted_) pump();
    if (!actor_->done() || actor_->queued()) throw std::logic_error("E_ACTOR_PENDING");
}
} // namespace oresforge::runtime
