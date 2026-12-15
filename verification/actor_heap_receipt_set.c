/* Actual native host ABI, bounded 64-receipt profile, not compiled guest AOT. */
#include "runtime/arena/ActorOwnedI64Heap.h"
#include <assert.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static uint64_t ma,ca,ra,fr,issued,reads,denials,fences;
void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
void *__real_realloc(void *,size_t);
void __real_free(void *);
void *__wrap_malloc(size_t n){++ma;return __real_malloc(n);}
void *__wrap_calloc(size_t n,size_t s){++ca;return __real_calloc(n,s);}
void *__wrap_realloc(void *p,size_t n){++ra;return __real_realloc(p,n);}
void __wrap_free(void *p){++fr;__real_free(p);}

static uint64_t last;
static OresActorLoan grant(OresActorI64Heap *h,OresActorTurn t,OresActorSlot s,int mut){
    OresActorLoan l=mut?ores_actor_i64_heap_borrow_mut(h,t,s):ores_actor_i64_heap_borrow(h,t,s);
    assert(l.nonce>last && l.domain==s.domain && l.index==s.index && l.generation==s.generation);
    last=l.nonce; ++issued; return l;
}
static void read_eq(OresActorI64Heap *h,OresActorTurn t,OresActorLoan l,int64_t value){
    assert(ores_actor_i64_heap_loan_read(h,t,l)==value); ++reads;
}
static void reject(OresActorI64Heap *h,OresActorTurn t,OresActorSlot s,OresActorLoan l,int op){
    pid_t p=fork(); assert(p>=0);
    if(p==0){
        if(op==0) (void)ores_actor_i64_heap_borrow(h,t,s);
        else if(op==1) ores_actor_i64_heap_release(h,l);
        else (void)ores_actor_i64_heap_loan_read(h,t,l);
        _exit(2);
    }
    int status; assert(waitpid(p,&status,0)==p);
    assert(WIFSIGNALED(status)&&WTERMSIG(status)==SIGABRT); ++denials;
}
int main(void){
    /* Verify instrumentation before the baseline, including optimized builds. */
    void *(*volatile m)(size_t)=malloc;
    void *(*volatile c)(size_t,size_t)=calloc;
    void *(*volatile r)(void*,size_t)=realloc;
    void (*volatile f)(void*)=free;
    void *p=m(8); assert(p);p=r(p,16);assert(p);f(p);p=c(1,8);assert(p);f(p);
    assert(ma==1&&ca==1&&ra==1&&fr==2);
    const uint64_t m0=ma,c0=ca,r0=ra,f0=fr;
    OresActorI64Heap *h=ores_actor_i64_heap_open(7,1,2); assert(h);
    OresActorTurn t=ores_actor_i64_heap_enter(h,7,1);
    OresActorSlot a=ores_actor_i64_heap_new(h,t,42), b=ores_actor_i64_heap_new(h,t,0);
    OresActorLoan l[64];
    for(unsigned round=0;round<128;++round){
        for(unsigned j=0;j<63;++j) l[j]=grant(h,t,a,0);
        l[63]=grant(h,t,b,1); /* exclusivity is per payload, not per arena */
        ores_actor_i64_heap_loan_write(h,t,l[63],round);
        read_eq(h,t,l[63],round);
        assert(ores_actor_i64_heap_read(h,t,a)==42);
        if(round==0) reject(h,t,a,l[0],0); /* full receipt table */
        ores_actor_i64_heap_release(h,l[63]);
        l[63]=grant(h,t,a,0);
        ores_actor_i64_heap_leave(h,t); t=ores_actor_i64_heap_enter(h,7,1);
        for(unsigned j=0;j<64;++j){
            unsigned k=(j*17u+round)%64u;
            OresActorLoan old=l[k];read_eq(h,t,old,42);
            ores_actor_i64_heap_release(h,old);l[k]=grant(h,t,a,0);
            if(round==0&&j==0){reject(h,t,a,old,1);reject(h,t,a,old,2);}
        }
        for(unsigned j=0;j<64;++j){unsigned k=(j*31u+round)%64u;read_eq(h,t,l[k],42);ores_actor_i64_heap_release(h,l[k]);}
        assert(ores_actor_i64_heap_read(h,t,b)==(int64_t)round);
        assert(ma==m0&&ca==c0+1&&ra==r0&&fr==f0);
    }
    for(unsigned j=0;j<64;++j)l[j]=grant(h,t,a,0);
    ores_actor_i64_heap_leave(h,t);ores_actor_i64_heap_retire(h);
    for(unsigned j=0;j<64;++j){assert(!ores_actor_i64_heap_try_destroy(h));++fences;ores_actor_i64_heap_release(h,l[(j*17u)%64u]);}
    assert(ma==m0&&ca==c0+1&&ra==r0&&fr==f0);
    assert(ores_actor_i64_heap_try_destroy(h));
    assert(ma==m0&&ca==c0+1&&ra==r0&&fr==f0+1);
    assert(issued==16576&&reads==16512&&denials==3&&fences==64);
    printf("ACTOR_HEAP_RECEIPT_SET issued=%" PRIu64 " reads=%" PRIu64 " denials=%" PRIu64 " fences=%" PRIu64 " hot_alloc=0 hot_free=0\n",issued,reads,denials,fences);
}
