#include <stdint.h>
/* Bounded two-cell map oracle. No allocation; not an AttoLang compiler. */
static uint64_t keys[2], values[2];
static unsigned used[2];
void reset(void) { used[0]=used[1]=0; }
int apply(unsigned op,uint64_t key,uint64_t value) {
    if(op!=1 && op!=2) return 0;
    for(unsigned i=0;i<2;i++) if(used[i] && keys[i]==key) {
        if(op==1) values[i]=value; else used[i]=0;
        return 1;
    }
    if(op==2) return 1;
    for(unsigned i=0;i<2;i++) if(!used[i]) {keys[i]=key;values[i]=value;used[i]=1;return 1;}
    return 0;
}
int contains(uint64_t key) { for(unsigned i=0;i<2;i++) if(used[i]&&keys[i]==key)return 1;return 0; }
uint64_t read_value(uint64_t key) { for(unsigned i=0;i<2;i++) if(used[i]&&keys[i]==key)return values[i];return 0; }
