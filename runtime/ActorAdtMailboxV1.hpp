#pragma once
#include "runtime/actor.hpp"
#include "atto/NativeActorAdtDataWireV1.hpp"
// Trusted native copy transport, not guest lowering or take! ownership.
// Encapsulation prevents mixing untyped bytes with this typed queue.
namespace oresforge::runtime {
class ActorAdtMailboxV1 final {
public:
    using Wire = oreslang::NativeActorAdtDataWireV1;
    using Value = Wire::Value;
    ActorAdtMailboxV1(std::uint64_t id, std::size_t slots, std::size_t bytes)
        : mailbox_(id,slots,bytes) {}
    ActorRef ref() const { return mailbox_.ref(); }
    [[nodiscard]] bool try_send(const ActorRef& dest, const Value& value) {
        // Early authority check precedes encoding; underlying atomic admission
        // rechecks authority after encoding and linearizes capacity/closure.
        if (!mailbox_.authorizes(dest)) throw std::runtime_error("closed or stale actor");
        auto frame=Wire::encode(value);
        return mailbox_.try_send(dest,frame);
    }
    using PollStatus = Mailbox::PollStatus;
    using PollOutcome = std::variant<Value, PollStatus>;
    [[nodiscard]] PollOutcome poll(const ActorRef& expected) {
        auto result=mailbox_.poll(expected);
        if(auto* status=std::get_if<PollStatus>(&result)) return *status;
        return Wire::decode(std::get<std::vector<std::uint8_t>>(result));
    }
    std::optional<Value> receive() {
        auto frame=mailbox_.receive();
        if (!frame) return std::nullopt;
        return Wire::decode(*frame);
    }
    std::size_t queued() const { return mailbox_.queued(); }
    void close_graceful() { mailbox_.close_graceful(); }
    std::size_t abort() { return mailbox_.abort(); }
    void close() { mailbox_.close(); }
    ActorRef restart_drained() { return mailbox_.restart_drained(); }
    ActorRef restart() { return mailbox_.restart(); }
private:
    Mailbox mailbox_;
};
}
