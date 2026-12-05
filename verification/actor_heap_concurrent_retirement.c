/* Host ABI parity with LLVM actor_i64_heap_concurrent_retirement.c.
 * Keep one sentinel loan until all external callers have joined; raw heap
 * pointers must never race physical free. No compiled guest claim. */
#define _POSIX_C_SOURCE 200809L
#ifdef ATTO_LLVM_REFERENCE
#include "oreslang/runtime/ActorOwnedI64Heap.h"
#else
#include "runtime/arena/ActorOwnedI64Heap.h"
#endif
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static void check(int ok) { if (!ok) abort(); }
struct release_job {
    OresActorI64Heap *heap;
    OresActorLoan loan;
    pthread_barrier_t *start;
};
static void rendezvous(pthread_barrier_t *barrier) {
    int r = pthread_barrier_wait(barrier);
    check(r == 0 || r == PTHREAD_BARRIER_SERIAL_THREAD);
}
static void *release_worker(void *arg) {
    struct release_job *job = arg;
    rendezvous(job->start);
    ores_actor_i64_heap_release(job->heap, job->loan);
    return NULL;
}
int main(void) {
    unsigned releases = 0, denied = 0, destroyed = 0;
    for (unsigned round = 0; round < 128; ++round) {
        OresActorI64Heap *heap = ores_actor_i64_heap_open(12, round + 1, 4);
        check(heap != NULL);
        OresActorTurn turn = ores_actor_i64_heap_enter(heap, 12, round + 1);
        OresActorSlot slot = ores_actor_i64_heap_new(heap, turn, 42);
        check(ores_actor_i64_heap_read(heap, turn, slot) == 42);
        OresActorLoan sentinel = ores_actor_i64_heap_borrow(heap, turn, slot);
        pthread_barrier_t start;
        check(pthread_barrier_init(&start, NULL, 4) == 0);
        struct release_job jobs[3];
        pthread_t workers[3];
        for (unsigned j = 0; j < 3; ++j) {
            jobs[j] = (struct release_job){heap, ores_actor_i64_heap_borrow(heap, turn, slot), &start};
            check(pthread_create(&workers[j], NULL, release_worker, &jobs[j]) == 0);
        }
        ores_actor_i64_heap_leave(heap, turn);
        if (round % 2 == 0) ores_actor_i64_heap_retire(heap);
        rendezvous(&start);
        if (round % 2 != 0) ores_actor_i64_heap_retire(heap);
        check(!ores_actor_i64_heap_try_destroy(heap));
        ++denied;
        for (unsigned j = 0; j < 3; ++j) {
            check(pthread_join(workers[j], NULL) == 0);
            ++releases;
        }
        check(pthread_barrier_destroy(&start) == 0);
        check(!ores_actor_i64_heap_try_destroy(heap));
        ++denied;
        ores_actor_i64_heap_release(heap, sentinel);
        ++releases;
        check(ores_actor_i64_heap_try_destroy(heap));
        ++destroyed;
    }
    check(releases == 512 && denied == 256 && destroyed == 128);
    printf("ACTOR_HEAP_CONCURRENT_RETIREMENT releases=%u denied=%u destroyed=%u\n", releases, denied, destroyed);
    return 0;
}
