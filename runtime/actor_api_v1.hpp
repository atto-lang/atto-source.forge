#pragma once
#include "runtime/actor_spawn_quota_gate.hpp"
#include "runtime/scalar_actor.hpp"
#include <chrono>
#include <optional>

namespace oresforge::runtime {
// One trusted carrier. No host callback, request or reference escapes execute.
// Each admission owns one slot until guest teardown, even after a reverse await.
class ActorApiV1 final {
    struct Identity {};
public:
    enum class Error { none, full, sealed, terminated, quota, timeout };
    struct Result {
        Error error;
        std::int64_t value = 0;
        bool is_ok() const { return error == Error::none; }
        bool is_err() const { return !is_ok(); }
        std::int64_t unwrap() const;
    };
    class Ticket {
        friend class ActorApiV1;
        std::weak_ptr<const Identity> owner_;
        Result admission_;
        Ticket(const std::shared_ptr<const Identity>& owner, Result admission)
            : owner_(owner), admission_(admission) {}
    };
    using Clock = std::chrono::steady_clock;
    using Now = Clock::time_point (*)() noexcept;
    using Main = std::int64_t (*)(ActorApiV1&);
    static constexpr std::size_t max_capacity = 1024, max_operations = 256;

    static std::int64_t execute(std::size_t capacity, ScalarActor::FramedHandler,
                                Main, Now = Clock::now);
    Ticket ask(std::int64_t value, std::optional<std::int64_t> timeout_ms = {});
    Result wait(Ticket);
    Result try_send_result(std::int64_t value) { return ask(value).admission_; }
    void stop();
    void get_done();
    static std::int64_t add(std::int64_t, std::int64_t);
    static std::int64_t subtract(std::int64_t, std::int64_t);

private:
    struct Completion {
        Clock::time_point start{};
        std::optional<std::int64_t> budget;
        Result result{Error::terminated};
    };
    using Gate = ActorSpawnQuotaGate<1, 1>;
    static Gate::Charge charge(std::size_t);
    ActorApiV1(Gate&, std::size_t, Now);
    ~ActorApiV1();
    void start(std::size_t, ScalarActor::FramedHandler);
    void pump();

    Gate& gate_;
    Gate::Permit permit_;
    Now now_;
    std::shared_ptr<const Identity> owner_;
    bool sealed_ = false;
    std::unique_ptr<ScalarActor> actor_;
    std::unique_ptr<Completion[]> slots_;
    std::size_t settled_ = 0, accepted_ = 0;
};
} // namespace oresforge::runtime
