#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
void reset(void);
int apply(unsigned,uint64_t,uint64_t);
int contains(uint64_t);
uint64_t read_value(uint64_t);
static void require(int b){if(!b)abort();}
int main(void){
    const uint64_t keys[3]={0,UINT64_C(1)<<63,UINT64_MAX};
    unsigned checks=0,histories=0;
    for(unsigned a=0;a<15;a++)for(unsigned b=0;b<15;b++)for(unsigned c=0;c<15;c++){
        unsigned seq[3]={a,b,c},present[3]={0,0,0};uint64_t vals[3]={0,0,0};
        reset();histories++;
        for(unsigned j=0;j<3;j++){
            unsigned n=seq[j],op=n<9?1:n<12?2:3,k=n<9?n/3:(n-9)%3;
            uint64_t v=n<9?keys[n%3]:0;
            unsigned count=present[0]+present[1]+present[2];
            int ok=op==2||(op==1&&(present[k]||count<2));
            if(ok){if(op==1){present[k]=1;vals[k]=v;}else{present[k]=0;vals[k]=0;}}
            require(apply(op,keys[k],v)==ok);checks++;
            for(unsigned q=0;q<3;q++){
                require(contains(keys[q])==(int)present[q]);require(read_value(keys[q])==vals[q]);checks+=2;
            }
        }
    }
    printf("FORGE_NATIVE_REPLAY_ORACLE_PASS histories=%u checks=%u\n",histories,checks);
}
