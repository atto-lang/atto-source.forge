/* Native host ABI contract. Abort checks run in isolated children; they do
 * not establish recoverable-error atomicity or full guest AOT behavior. */
#include "runtime/arena/ActorOwnedI64Heap.h"
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned denials;
static void rejects(OresActorI64Heap *h, OresActorTurn t, OresActorSlot s,
                    OresActorLoan l, unsigned action) {
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        switch (action) {
        case 0: ores_actor_i64_heap_loan_write(h,t,l,99); break;
        case 1: ores_actor_i64_heap_write(h,t,s,99); break;
        case 2: (void)ores_actor_i64_heap_borrow_mut(h,t,s); break;
        case 3: ores_actor_i64_heap_drop(h,t,s); break;
        case 4: (void)ores_actor_i64_heap_read(h,t,s); break;
        case 5: (void)ores_actor_i64_heap_borrow(h,t,s); break;
        case 6: ores_actor_i64_heap_release(h,l); break;
        case 7: (void)ores_actor_i64_heap_loan_read(h,t,l); break;
        case 8: (void)ores_actor_i64_heap_enter(h,7,1); break;
        default: _exit(3);
        }
        _exit(2); /* unexpectedly admitted */
    }
    int status;
    assert(waitpid(pid,&status,0)==pid);
    assert(WIFSIGNALED(status) && WTERMSIG(status)==SIGABRT);
    ++denials;
}
int main(void) {
    OresActorI64Heap *h=ores_actor_i64_heap_open(7,1,4);
    OresActorTurn t=ores_actor_i64_heap_enter(h,7,1);
    OresActorSlot s=ores_actor_i64_heap_new(h,t,42);
    OresActorLoan a=ores_actor_i64_heap_borrow(h,t,s);
    OresActorLoan b=ores_actor_i64_heap_borrow(h,t,s);
    assert(a.nonce!=b.nonce);
    assert(ores_actor_i64_heap_read(h,t,s)==42);
    assert(ores_actor_i64_heap_loan_read(h,t,a)==42);
    assert(ores_actor_i64_heap_loan_read(h,t,b)==42);
    for(unsigned i=0;i<4;++i) rejects(h,t,s,a,i);
    ores_actor_i64_heap_release(h,a);
    OresActorLoan c=ores_actor_i64_heap_borrow(h,t,s);
    assert(c.nonce!=a.nonce);
    rejects(h,t,s,a,6); /* release after reuse of the receipt slot */
    rejects(h,t,s,a,7);
    assert(ores_actor_i64_heap_loan_read(h,t,c)==42);
    assert(ores_actor_i64_heap_loan_read(h,t,b)==42);
    ores_actor_i64_heap_release(h,b);
    ores_actor_i64_heap_release(h,c);
    OresActorLoan w=ores_actor_i64_heap_borrow_mut(h,t,s);
    for(unsigned i=1;i<=5;++i) rejects(h,t,s,w,i);
    ores_actor_i64_heap_loan_write(h,t,w,43);
    assert(ores_actor_i64_heap_loan_read(h,t,w)==43);
    ores_actor_i64_heap_leave(h,t);
    rejects(h,t,s,w,7); /* no active turn */
    t=ores_actor_i64_heap_enter(h,7,1);
    assert(ores_actor_i64_heap_loan_read(h,t,w)==43);
    ores_actor_i64_heap_release(h,w);
    assert(ores_actor_i64_heap_read(h,t,s)==43);
    ores_actor_i64_heap_write(h,t,s,44);
    assert(ores_actor_i64_heap_read(h,t,s)==44);
    OresActorLoan last=ores_actor_i64_heap_borrow(h,t,s);
    ores_actor_i64_heap_leave(h,t);
    ores_actor_i64_heap_retire(h);
    rejects(h,t,s,last,8);
    assert(!ores_actor_i64_heap_try_destroy(h));
    ores_actor_i64_heap_release(h,last);
    assert(ores_actor_i64_heap_try_destroy(h));
    assert(denials==13);
    printf("ACTOR_HEAP_LOAN_MODES denials=%u retirement=1\n",denials);
    return 0;
}
