#include "runtime/scalar_actor.hpp"
#include <cassert>
#include <limits>
#include <stdexcept>
using namespace oresforge::runtime;
using I = std::int64_t;
extern "C" void oresforge_actor_init(OresActorI64Heap*, std::uint64_t, std::uint64_t,
                                     ActorFrameStack&, const std::vector<I>&);
extern "C" I oresforge_actor_handle(OresActorI64Heap*, std::uint64_t, std::uint64_t, I, ActorFrameStack&);

int main() {
    std::vector<I> values{44, 2};
    ScalarActor a(1, 1, 4, oresforge_actor_init, oresforge_actor_handle, values);
    values[0] = 51;
    ScalarActor b(2, 1, 4, oresforge_actor_init, oresforge_actor_handle, values);
    values.clear();
    for (auto child : {&a, &b}) {
        assert(child->try_send(child->ref(), 0) == ScalarActor::Send::Accepted);
        const auto reply = child->run_one();
        assert(reply.status == ScalarActor::Turn::Executed);
        assert(reply.value == (child == &a ? 42 : 49));
        assert(child->try_send(child->ref(), 1) == ScalarActor::Send::Accepted);
        assert(child->run_one().value == (child == &a ? 43 : 50));
    }
    for (auto bad : {std::vector<I>{1}, std::vector<I>{std::numeric_limits<I>::min(),1}}) {
        ScalarActor child(3, 1, 4, oresforge_actor_init, oresforge_actor_handle, bad);
        assert(child.try_send(child.ref(), 99) == ScalarActor::Send::Accepted);
        try { child.run_one(); assert(false); }
        catch (const std::invalid_argument&) { assert(bad.size() == 1); }
        catch (const std::overflow_error&) { assert(bad.size() == 2); }
        assert(child.done() && child.queued() == 0);
    }
}
