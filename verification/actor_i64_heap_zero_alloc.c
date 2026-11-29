/* Linux GNU/Clang linker-wrap witness for the actual scalar actor heap.
 * Count direct libc allocator references from the linked objects, not every
 * allocation inside shared libraries, OS, or arbitrary guest code. */
#include "runtime/arena/ActorOwnedI64Heap.h"
#include <assert.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t mallocs, callocs, reallocs, frees;
void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
void *__real_realloc(void *,size_t);
void __real_free(void *);
void *__wrap_malloc(size_t n){++mallocs;return __real_malloc(n);}
void *__wrap_calloc(size_t n,size_t s){++callocs;return __real_calloc(n,s);}
void *__wrap_realloc(void *p,size_t n){++reallocs;return __real_realloc(p,n);}
void __wrap_free(void *p){++frees;__real_free(p);}

int main(void){
  const uint64_t turns=16384;
  /* Validate instrumentation before taking the allocation baseline. */
  void *(*volatile m)(size_t)=malloc;
  void *(*volatile c)(size_t,size_t)=calloc;
  void *(*volatile r)(void*,size_t)=realloc;
  void (*volatile f)(void*)=free;
  void *p=m(8); assert(p); p=r(p,16);assert(p);f(p);
  p=c(1,8);assert(p);f(p);
  assert(mallocs==1&&callocs==1&&reallocs==1&&frees==2);
  const uint64_t m0=mallocs,c0=callocs,r0=reallocs,f0=frees;
  OresActorI64Heap *heap=ores_actor_i64_heap_open(7,1,128);
  assert(callocs==c0+1&&mallocs==m0&&reallocs==r0&&frees==f0);
  OresActorTurn t=ores_actor_i64_heap_enter(heap,7,1);
  ores_actor_i64_heap_field_init_mutable(heap,t.domain,t.epoch,0,42);
  OresActorSlot keep=ores_actor_i64_heap_new(heap,t,17);
  ores_actor_i64_heap_leave(heap,t);
  for(uint64_t i=0;i<turns;i++){
    t=ores_actor_i64_heap_enter(heap,7,1);
    OresActorSlot slot=ores_actor_i64_heap_new(heap,t,(int64_t)i);
    assert(ores_actor_i64_heap_read(heap,t,slot)==(int64_t)i);
    ores_actor_i64_heap_write(heap,t,slot,42);
    OresActorLoan loans[64];
    for(unsigned j=0;j<64;j++)loans[j]=ores_actor_i64_heap_borrow(heap,t,slot);
    assert(ores_actor_i64_heap_loan_read(heap,t,loans[0])==42);
    ores_actor_i64_heap_leave(heap,t);
    t=ores_actor_i64_heap_enter(heap,7,1);
    for(unsigned j=0;j<64;j++){
      assert(ores_actor_i64_heap_loan_read(heap,t,loans[j])==42);
      ores_actor_i64_heap_release(heap,loans[j]);
    }
    OresActorLoan writer=ores_actor_i64_heap_borrow_mut(heap,t,slot);
    ores_actor_i64_heap_loan_write(heap,t,writer,43);
    assert(ores_actor_i64_heap_loan_read(heap,t,writer)==43);
    ores_actor_i64_heap_release(heap,writer);
    assert(ores_actor_i64_heap_read(heap,t,slot)==43);
    ores_actor_i64_heap_drop(heap,t,slot);
    assert(ores_actor_i64_heap_read(heap,t,keep)==17);
    ores_actor_i64_heap_field_write(heap,t.domain,t.epoch,0,(int64_t)i);
    assert(ores_actor_i64_heap_field_read(heap,t.domain,t.epoch,0)==(int64_t)i);
    ores_actor_i64_heap_leave(heap,t);
  }
  /* Retiring an actor with a suspended loan must not release its heap. */
  t=ores_actor_i64_heap_enter(heap,7,1);
  OresActorLoan outstanding=ores_actor_i64_heap_borrow(heap,t,keep);
  ores_actor_i64_heap_leave(heap,t);
  ores_actor_i64_heap_retire(heap);
  assert(!ores_actor_i64_heap_try_destroy(heap));
  assert(frees==f0);
  ores_actor_i64_heap_release(heap,outstanding);
  assert(mallocs==m0&&callocs==c0+1&&reallocs==r0&&frees==f0);
  assert(ores_actor_i64_heap_try_destroy(heap));
  assert(mallocs==m0&&callocs==c0+1&&reallocs==r0&&frees==f0+1);
  printf("ACTOR_I64_HEAP_ZERO_ALLOC turns=%" PRIu64 " shared_loans=%" PRIu64 " exclusive_loans=%" PRIu64 " open_calloc=1 hot_alloc=0 hot_free=0 destroy_free=1\n",turns*2+2,turns*64+1,turns);
}
