#include "runtime/supervised_scalar.hpp"
#include "runtime/actor_spawn_quota_gate.hpp"
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace oresforge::runtime {
namespace {
using Gate = ActorSpawnQuotaGate<2, 1>;
using Actor = ScalarActor;

// Logical guest field bytes, frame bytes, mailbox payload bytes and slots.
// Host allocator metadata and the carrier's own stack are not charged here.
constexpr Gate::Charge charge{sizeof(std::int64_t), ActorFrameStack::max_bytes,
                              sizeof(std::int64_t), 1};

// Check before issuing a permit. Host policy cannot raise compiled capacity.
bool admit(unsigned count) {
    const char* raw = std::getenv("ATTO_WORKERS_MAX_CHILDREN");
    if (!raw) return true;
    if (raw[0] < '1' || raw[0] > '8' || raw[1] != '\0') {
        std::cerr << "E_SPAWN_POLICY\n";
        return false;
    }
    if (count > static_cast<unsigned>(raw[0] - '0')) {
        std::cerr << "E_SPAWN_QUOTA\n";
        return false;
    }
    return true;
}

struct Child {
    Gate& gate;
    Gate::Permit permit;
    std::unique_ptr<Actor> actor;

    explicit Child(Gate& owner) : gate(owner), permit(owner.reserve(charge)) {}
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child() {
        gate.retire(permit);
        actor.reset();  // destroys frame, mailbox and heap before refund
        gate.release_after_quiescence(permit);
    }

    void start(Actor::FramedInitializer init, Actor::FramedHandler handle, unsigned turns = 1) {
        const auto lease = gate.begin_init(permit);
        try {
            actor = std::make_unique<Actor>(permit.generation(), 1, 1, init, handle, turns + 1);
            if (actor->run_one().status != Actor::Turn::Initialized)
                throw std::logic_error("E_ACTOR_INIT");
        } catch (...) {
            gate.complete_init(lease, false);
            throw;
        }
        if (!gate.complete_init(lease, true)) throw std::logic_error("E_ACTOR_INIT");
    }

    std::int64_t request(std::int64_t input, std::ostream& events) {
        const auto lease = gate.try_enter_receive(permit);
        if (!lease) throw std::logic_error("E_ACTOR_RETIRED");
        struct Release {
            Gate& gate;
            const Gate::ReceiveLease& lease;
            ~Release() { gate.finish_receive(lease); }
        } release{gate, *lease};
        if (actor->try_send(actor->ref(), input) != Actor::Send::Accepted)
            throw std::logic_error("E_ACTOR_SEND");
        events << "sent\n";
        const auto result = actor->run_one();
        if (result.status != Actor::Turn::Executed) throw std::logic_error("E_ACTOR_TURN");
        return result.value;
    }
};

void balanced(const Gate& gate) {
    if (gate.usage() != Gate::Charge{}) throw std::logic_error("E_ACTOR_BALANCE");
}
}

int run_supervised_counter(Actor::FramedInitializer init, Actor::FramedHandler handle,
                           std::initializer_list<std::int64_t> inputs) {
    if (!inputs.size() || inputs.size() > 64) return 2;
    if (!admit(1)) return 1;
    Gate workers(charge);
    try {
        Child child(workers);
        child.start(init, handle, static_cast<unsigned>(inputs.size()));
        std::cerr << "ready Serial\n";
        for (const auto input : inputs) {
            const auto value = child.request(input, std::cerr);
            std::cout << value << std::flush;
            if (!std::cout) throw std::runtime_error("E_ACTOR_OUTPUT");
            std::cerr << "output\n";
        }
        child.actor->stop();
        if (!child.actor->done() || child.actor->queued()) throw std::logic_error("E_ACTOR_PENDING");
    } catch (const std::exception& ex) {
        balanced(workers);
        std::cerr << ex.what() << '\n';
        return 1;
    }
    balanced(workers);
    std::cerr << "done\n";
    return std::cerr ? 0 : 2;
}

int run_supervised_scalar(Actor::FramedInitializer init, Actor::FramedHandler handle,
                          std::int64_t input, bool serial, unsigned count, unsigned capacity) {
    if (!count || count > 2 || !capacity || capacity > 2) return 2;
    if (!admit(count)) return 1;
    auto limit = charge;
    for (auto& n : limit) n *= capacity;
    Gate workers(limit);
    std::ostringstream events;
    try {
        std::array<std::optional<Child>, 2> children;
        for (unsigned i = 0; i < count; ++i) {
            children[i].emplace(workers);
            children[i]->start(init, handle);
            events << (serial ? "ready Serial\n" : "ready Concurrent\n");
        }
        for (unsigned i = 0; i < count; ++i) {
            input = children[i]->request(input, events);
            children[i]->actor->stop();
        }
        events << "output\n";
        for (unsigned i = 0; i < count; ++i) {
            const auto& actor = *children[i]->actor;
            if (!actor.done() || actor.queued()) throw std::logic_error("E_ACTOR_PENDING");
            children[i].reset();
            events << "done\n";
        }
    } catch (const std::overflow_error&) {
        balanced(workers);
        std::cerr << "E_OVERFLOW\n";
        return 1;
    } catch (const std::exception& ex) {
        balanced(workers);
        std::cerr << ex.what() << '\n';
        return 1;
    }
    balanced(workers);
    // This bounded profile publishes a completed trace only on success.
    std::cout << input << std::flush;
    if (!std::cout) {
        std::cerr << "E_ACTOR_OUTPUT\n";
        return 1;
    }
    std::cerr << events.str();
    return std::cout && std::cerr ? 0 : 2;
}
}
