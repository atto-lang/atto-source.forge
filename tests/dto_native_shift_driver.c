#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <limits.h>
struct outcome { int64_t value; uint64_t tag,effect; };
extern void oresforge_entry_effect(struct outcome *, int64_t, int64_t);
#ifndef MODE
#define MODE 0
#endif
int main(void) {
    const int64_t values[]={INT64_MIN,INT64_MAX,-1,-214,-256,0,1,42};
    const int64_t invalid[]={-1,64,65,INT64_MIN,INT64_MAX};
    unsigned count=0;
    for(unsigned i=0;i<sizeof(values)/sizeof(values[0]);++i) {
        uint64_t bits; memcpy(&bits,&values[i],8);
        for(unsigned k=0;k<64;++k) {
            uint64_t expected=MODE==2?bits<<k:bits>>k;
            if(MODE==1 && values[i]<0 && k) expected|=UINT64_MAX<<(64-k);
            struct outcome o={-1,1,1}; uint64_t actual;
            oresforge_entry_effect(&o,values[i],k);
            memcpy(&actual,&o.value,8);
            if(o.effect||o.tag||actual!=expected) return 1;
            ++count;
        }
        for(unsigned j=0;j<sizeof(invalid)/sizeof(invalid[0]);++j) {
            struct outcome o={-1,1,0};
            oresforge_entry_effect(&o,values[i],invalid[j]);
            if(o.effect==0||o.tag!=0||o.value!=0) return 2;
            ++count;
        }
    }
    printf("FORGE_SHIFT mode=%d cases=%u\n",MODE,count);
    return count==552?0:3;
}
