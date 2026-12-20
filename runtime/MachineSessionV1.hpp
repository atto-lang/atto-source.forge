#pragma once
#include "runtime/actor.hpp"
#include "shared/state_machine_v1/typed.hpp"
#include "compiler/source_utf8.hpp"
#include <array>
#include <string_view>

namespace oresforge::runtime {
// Trusted local controller for one prechecked straight-line program. Only the
// owner may hold this controller. Give senders a Grant, never the controller.
// The mailbox must outlive the session. No callbacks under the generation lock.
class MachineSessionV1 final {
  struct Identity {};
  struct Ticket { bool revoked = false; };
 public:
  class Grant {
    friend class MachineSessionV1;
    std::shared_ptr<const Identity> identity;
    std::shared_ptr<Ticket> ticket;
    std::size_t revision;
    Grant(std::shared_ptr<const Identity> id,std::size_t rev)
      : identity(std::move(id)),ticket(std::make_shared<Ticket>()),revision(rev) {}
   public:
    Grant(const Grant&) = default;
    Grant& operator=(const Grant&) = default;
  };
 private:
  using Plan = atto::state_machine_v1::TypedProgram;
  Mailbox& mailbox;
  const ActorRef owner;
  const Plan plan;
  const std::shared_ptr<const Identity> identity = std::make_shared<Identity>();
  std::array<std::int64_t,4> arguments{};
  std::size_t revision = 0;
  static Plan checked(std::string_view source_text) {
    source::validate_utf8(source_text);
    return atto::state_machine_v1::ProgramParser(source_text).parse();
  }
 public:
  MachineSessionV1(Mailbox& box,const ActorRef& authority,std::string_view source_text,
                   std::span<const std::int64_t> args)
    : mailbox(box),owner(authority),plan(checked(source_text)) {
    if (!box.authorizes(owner) || args.size()!=plan.parameters.size())
      throw std::invalid_argument("invalid session inputs");
    std::copy(args.begin(),args.end(),arguments.begin());
  }
  MachineSessionV1(const MachineSessionV1&) = delete;
  MachineSessionV1& operator=(const MachineSessionV1&) = delete;

  // A grant authorizes only this session's next edge at the current revision.
  Grant issue() const {
    auto lock=mailbox.lock_authorized(owner,owner);
    if (revision+1>=plan.owners.size()) throw std::logic_error("terminal state");
    return Grant(identity,revision);
  }
  void revoke(const Grant& grant) {
    auto lock=mailbox.lock_authorized(owner,owner);
    if (grant.identity==identity) grant.ticket->revoked=true;
  }
  bool advance(const ActorRef& caller,const Grant& grant,std::string_view destination) {
    auto lock=mailbox.lock_authorized(owner,caller);
    if (grant.identity!=identity || grant.revision!=revision || grant.ticket->revoked ||
        revision+1>=plan.owners.size()) return false;
    const auto& next=plan.owners[revision+1];
    if (next.predecessor!=revision || plan.graph.states[next.state].name.text!=destination)
      return false;
    // Slots and payloads are immutable. This index publishes the entire successor.
    ++revision;
    return true;
  }
  std::optional<std::int64_t> result() const {
    auto lock=mailbox.lock_authorized(owner,owner);
    if (revision+1!=plan.owners.size()) return std::nullopt;
    return arguments[plan.result_parameter];
  }
};
}
