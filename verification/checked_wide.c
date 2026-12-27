#include "atto/checked_wide.h"
#include "wide_vectors.h"

unsigned run(void) {
    uint32_t tmp[8] = {0};
    if (atto_wide_checked(tmp,tmp,tmp,3,0,0) != ATTO_WIDE_INVALID ||
        atto_wide_checked(tmp,tmp,tmp,4,0,5) != ATTO_WIDE_INVALID ||
        atto_wide_checked(tmp,tmp,tmp,8,2,1) != ATTO_WIDE_INVALID) return 1;
    for (unsigned i=0; i<sizeof rows / sizeof *rows; ++i) {
        const uint32_t *v = rows[i];
        unsigned n = v[0];
        for (unsigned j=0; j<8; ++j) tmp[j] = v[4+j];
        if (atto_wide_checked(tmp,tmp,v+12,n,v[1],v[2]) != v[3]) return i+2;
        for (unsigned j=0; j<8; ++j)
            if (tmp[j] != v[20+j]) return i+2;
    }
    return 0;
}
#ifdef HOST
#include <stdio.h>
int main(void) {
    unsigned failure = run();
    if (failure) fprintf(stderr,"failure %u\n",failure);
    return failure != 0;
}
#endif
