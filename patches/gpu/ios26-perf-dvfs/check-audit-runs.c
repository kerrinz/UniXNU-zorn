// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compile as C11 with the pinned K80 sparse component on the include path,
// -ffunction-sections -fdata-sections and -Wl,-dead_strip on macOS.
// Run with assertions enabled. Uses the original walk as the reference.
#ifdef NDEBUG
#error This test requires assertions
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "ArmSmmu4KLive.c"
#include "ZornAuditRuns26.h"
static uint64_t state=20261212;
static unsigned next(void) {
    state=state*UINT64_C(6364136223846793005)+1;
    return state>>32;
}
static volatile uint64_t table[512];
static ZornSmmuSparse4KRange ranges[512];
static ZornSmmuSparse4KLiveArena arena;
static ZornSmmuSparse4KResult shape;
static unsigned count;
static uint64_t prefix,first;
static void setup(unsigned test) {
    arena.upper_region=test&1;
    arena.config.input_bits=32+next()%17;
    arena.config.output_bits=48;
    const uint64_t limit=UINT64_C(1)<<arena.config.input_bits;
    prefix=(test&2)?limit-2097152:0;
    first=arena.upper_region?prefix|~(limit-1):prefix;
    unsigned low=next()%512, high=low+1+next()%(512-low);
    if ((test&4)||test<16) {low=0;high=512;}
    arena.iova=first+low*4096;
    arena.bytes=(high-low)*4096;
    for(unsigned i=0;i<512;++i)table[i]=0;
    count=0;
    for(unsigned pos=low;pos<high;) {
        if(test>=16 && (next()%3)==0){++pos;continue;}
        unsigned n=test<16?(1u<<(test/2)):1+next()%39;
        if(n>high-pos)n=high-pos;
        ZornSmmuSparse4KRange *v=&ranges[count++];
        *v=(ZornSmmuSparse4KRange){first+4096*pos,((uint64_t)(next()&0xffffff)<<12),n*4096,1u|(next()%16),next()%2,2+next()%2};
        if(!pos && prefix && test>=16 && (next()&1)) {v->iova-=4096;v->bytes+=4096;}
        if(pos+n==512 && !prefix && test>=16 && (next()&1))v->bytes+=4096;
        for(unsigned j=0;j<n;++j)table[pos+j]=descriptor(v,first+4096*(pos+j));
        pos+=n;
    }
}
static int run(unsigned fast, unsigned *reads) {
    ZornSmmuSparse4KLiveResult r={0};
    size_t seen=0;
    int s=fast?zornAuditLeaf26(table,first,ranges,count,first_not_behind(ranges,count,first),&r)
              :walk(&arena,&shape,3,table,prefix,&seen,ranges,count,0,0,0,&r);
    *reads=r.descriptor_reads;
    return s;
}
int main(void) {
    unsigned a,b;
    for(unsigned t=0;t<40000;++t){
        setup(t);
        assert(!run(0,&a)&&!run(1,&b)&&a==512&&b==512);
        unsigned i=t%512;table[i]^=UINT64_C(1)<<(next()%64);
        assert(run(0,&a)==ZornSmmuSparse4KStateMismatch && run(1,&b)==ZornSmmuSparse4KStateMismatch && a==i+1 && a==b);
    }
    puts("PASS 40000 exact leaf audits plus 40000 changed descriptors, matching first mismatch and read count");
    for(unsigned t=0;t<=14;t+=2) {
        setup(t);
        for(unsigned k=0;k<2;++k) {
            clock_t start=clock();
            for(unsigned j=0;j<12000;++j)assert(!run(k,&a)&&a==512);
            printf("%u ranges, %s %.3f ms\n",count,k?"runs":"original",1e3*(clock()-start)/CLOCKS_PER_SEC);
        }
    }
}
