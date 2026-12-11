/* Test-only translation unit: inject near-exhaustion states without exposing
 * a mutation hook in the public heap ABI. */
#include "../runtime/arena/ActorOwnedI64Heap.c"
#include <stdio.h>
static void check(int ok) { if (!ok) abort(); }
int main(void) {
    OresActorI64Heap* h = ores_actor_i64_heap_open(1,1,3);
    OresActorTurn t = ores_actor_i64_heap_enter(h,1,1);
    h->slots[0].generation = UINT64_MAX-1;
    OresActorSlot last = ores_actor_i64_heap_new(h,t,7);
    check(last.index==0 && last.generation==UINT64_MAX-1);
    ores_actor_i64_heap_drop(h,t,last);
    check(!h->slots[0].live && h->slots[0].generation==UINT64_MAX);
    check(h->free_head==1);
    for (unsigned i=0;i<10000;++i) {
        OresActorSlot slot=ores_actor_i64_heap_new(h,t,42);
        check(slot.index==1 && ores_actor_i64_heap_read(h,t,slot)==42);
        ores_actor_i64_heap_drop(h,t,slot);
    }
    ores_actor_i64_heap_leave(h,t);
    ores_actor_i64_heap_retire(h);
    check(ores_actor_i64_heap_try_destroy(h)==1);
    atomic_store_explicit(&next_domain,UINT64_MAX-2,memory_order_relaxed);
    check(try_issue_domain()==UINT64_MAX-2);
    check(try_issue_domain()==UINT64_MAX-1);
    for (unsigned i=0;i<10000;++i) check(try_issue_domain()==0);
    check(atomic_load_explicit(&next_domain,memory_order_relaxed)==UINT64_MAX);
    puts("PASS C actor heap: 10000 slot reuses and 10000 sticky issuer denials");
    return 0;
}
