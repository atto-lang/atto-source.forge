#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
extern int64_t oresforge_entry(int64_t,int64_t,int64_t);
int main(int argc,char **argv){
    if(argc!=3)return 65;
    char *end;
    errno=0;
    intmax_t a=strtoimax(argv[1],&end,10);
    if(errno||end==argv[1]||*end||a<INT64_MIN||a>INT64_MAX)return 65;
    errno=0;
    intmax_t b=strtoimax(argv[2],&end,10);
    if(errno||end==argv[2]||*end||b<INT64_MIN||b>INT64_MAX)return 65;
    printf("%" PRId64 "\n",oresforge_entry((int64_t)a,(int64_t)b,0));
    return 0;
}
