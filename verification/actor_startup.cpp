#include "runtime/scalar_actor.hpp"
#include <cassert>
#include <limits>
#include <stdexcept>
using namespace oresforge::runtime;
using I = std::int64_t;
extern "C" void oresforge_actor_init(OresActorI64Heap*, std::uint64_t, std::uint64_t,
                                     ActorFrameStack&, const std::vector<I>&);
extern "C" I oresforge_actor_handle(OresActorI64Heap*, std::uint64_t, std::uint64_t, I, ActorFrameStack&);

// A failure after a write must not publish the partial state.
static I late_fault(OresActorI64Heap* heap, std::uint64_t domain, std::uint64_t epoch,
                    I mail, ActorFrameStack& frames) {
    const auto value = oresforge_actor_handle(heap, domain, epoch, mail, frames);
    if (mail == 100) throw std::overflow_error("late overflow");
    return value;
}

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
    values = {44, 2};
    SupervisedScalar worker(4, 1, oresforge_actor_init, oresforge_actor_handle, values, 16);
    values[0] = 99;
    assert(worker.deliver(4) == 46);
    for (int i = 0; i < 17; ++i) {
        assert(worker.retained_bytes() == (i < 16 ? 24 : 0));
        try { worker.deliver(std::numeric_limits<I>::max()); assert(false); }
        catch (const std::overflow_error&) {}
        if (i < 16) assert(worker.deliver(2) == 48 + 2 * i);
    }
    assert(!worker.ready());
    SupervisedScalar rollback(5, 1, oresforge_actor_init, late_fault, {42, 2}, 1);
    assert(rollback.deliver(4) == 44);
    try { rollback.deliver(100); assert(false); }
    catch (const std::overflow_error&) {}
    assert(rollback.deliver(2) == 46);
    assert(rollback.deliver(3) == 49);
    assert(rollback.deliver(1) == 50);
    assert(rollback.retained_bytes() == 0);
    assert(a.try_send(b.ref(), 2) == ScalarActor::Send::Foreign);
    for (auto bad : {std::vector<I>{1}, std::vector<I>{std::numeric_limits<I>::min(),1}}) {
        ScalarActor child(3, 1, 4, oresforge_actor_init, oresforge_actor_handle, bad);
        assert(child.try_send(child.ref(), 99) == ScalarActor::Send::Accepted);
        try { child.run_one(); assert(false); }
        catch (const std::invalid_argument&) { assert(bad.size() == 1); }
        catch (const std::overflow_error&) { assert(bad.size() == 2); }
        assert(child.done() && child.queued() == 0);
    }
}
