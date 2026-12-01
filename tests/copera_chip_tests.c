/* Original register-level tests; no game data. */
#include "pico/copera/vendor/ymz263b.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
static void reg(ymz263b *y,unsigned ch,unsigned r,unsigned v) {
    ymz263b_address_write(y,r); ymz263b_data_write(y,ch,v);
}
static void ticks(ymz263b *y,unsigned n) { ymz263b_run(y,y->cycle+n*32); }
static void init(ymz263b *y) {
    ymz263b_init(y,16934400,1);
    reg(y,0,8,0x70); reg(y,0,13,0x3f);
    for(unsigned ch=0;ch<2;++ch) {reg(y,ch,9,0x80);reg(y,ch,9,0);reg(y,ch,12,2);}
}
static void reset_test(void) {
    ymz263b y;init(&y);
    for(unsigned ch=0;ch<2;++ch) {
        reg(&y,ch,11,0xab);reg(&y,ch,11,0xcd);
        y.pcm[ch].output=123;y.pcm[ch].adpcm_step=500;
        y.status|=1u<<ch;
    }
    for(unsigned ch=0;ch<2;++ch) {
        reg(&y,ch,9,0x80);
        CHECK(!y.pcm[ch].fifo_count && !y.pcm[ch].output);
        CHECK(y.pcm[ch].adpcm_step==127 && !(y.status&(1u<<ch)));
        if(!ch)CHECK(y.pcm[1].fifo_count==4 && y.pcm[1].output==123);
        reg(&y,ch,9,0); CHECK(!y.pcm[ch].fifo_count);
    }
}
static void formats_and_rates(void) {
    static const unsigned divisor[2][4]={{1,2,4,6},{2,4,6,8}};
    for(unsigned adpcm=0;adpcm<2;++adpcm)for(unsigned fs=0;fs<4;++fs) {
        ymz263b y;init(&y);
        for(unsigned n=0;n<128;++n)reg(&y,0,11,0x11);
        reg(&y,0,9,0x63|(adpcm?0:4)|(fs<<3));
        ticks(&y,12*(1+divisor[adpcm][fs]*9));
        CHECK(y.pcm[0].fifo_count==256-10*(adpcm?1:2));
        CHECK(y.pcm[1].fifo_count==0);
    }
    for(unsigned ch=0;ch<2;++ch)for(unsigned fmt=0;fmt<3;++fmt) {
        ymz263b y;init(&y);reg(&y,ch,12,2|(fmt<<5));reg(&y,ch,10,255);
        if(fmt==0)reg(&y,ch,11,0x8a);
        if(fmt==1){reg(&y,ch,11,0xbc);reg(&y,ch,11,0xfa);}
        if(fmt==2){reg(&y,ch,11,0xc0);reg(&y,ch,11,0xab);}
        reg(&y,ch,9,0x67);ticks(&y,12);
        CHECK((int16_t)y.pcm[ch].output==(fmt? -1348:-1888));
        CHECK(!y.pcm[ch].fifo_count);
    }
}
static void irq_test(void) {
    ymz263b y;init(&y);
    reg(&y,0,2,3);reg(&y,0,3,0);reg(&y,0,8,0x71);
    ticks(&y,2);CHECK(!(y.status&0x10));ticks(&y,1);
    CHECK((y.status&0x10) && !ymz263b_irq_pending(&y));
    reg(&y,0,8,0x61);CHECK(ymz263b_irq_pending(&y));
    CHECK(ymz263b_status_read(&y)&0x10);CHECK(!ymz263b_irq_pending(&y));
    reg(&y,0,8,0x70);
    // FIFO masks suppress IRQ only, not the event flag.
    reg(&y,1,12,2|(5<<2));reg(&y,1,11,0x11);reg(&y,1,9,0x67);ticks(&y,12);
    CHECK((y.status&2) && !ymz263b_irq_pending(&y));
    reg(&y,1,12,5<<2);CHECK(ymz263b_irq_pending(&y));
    ymz263b_status_read(&y);CHECK(!ymz263b_irq_pending(&y));
    // Timer2 low read latches its high byte across subsequent native ticks.
    reg(&y,0,4,1);reg(&y,0,5,0);reg(&y,0,6,1);reg(&y,0,7,2);reg(&y,0,8,0x7c);
    ymz263b_address_write(&y,6);CHECK(ymz263b_data_read(&y,0)==1);
    ticks(&y,2);ymz263b_address_write(&y,7);CHECK(ymz263b_data_read(&y,0)==2);
    CHECK(y.timers[2]==0x1ff);
}
int main(void) {reset_test();formats_and_rates();irq_test();puts("PASS YMZ reset isolation, PCM formats, eight sample rates, masked IRQ/status and timer latch");return 0;}
