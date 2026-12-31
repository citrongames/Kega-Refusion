#ifdef NDEBUG
#undef NDEBUG
#endif
#include <core32x/sh2/drc.h>
#include <core32x/sh2/soc.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BASE 0x06000000u
#define MEM_SIZE 0x40000u
typedef struct Fixture {
    unsigned char mem[MEM_SIZE];
    KegaSh2 *cpu, *peer;
    KegaSh2Soc *soc;
    unsigned writes, wait, stop, irq, nested, nested_budget, fetches;
    bool deny_code, fetch_sideeffect, readonly_rom;
    uint32_t deny_address;
    uint64_t last_write;
} Fixture;
static unsigned off(uint32_t a) { return a & (MEM_SIZE-1); }
static uint8_t r8(void *u,KegaSh2 *c,uint32_t a) { (void)c; Fixture *f=u; if(f->soc && a>=0xfffffe00u)return kega_sh2_soc_read8(f->soc,a); return f->mem[off(a)]; }
static uint16_t r16(void *u,KegaSh2 *c,uint32_t a) { return (uint16_t)((r8(u,c,a)<<8)|r8(u,c,a+1)); }
static uint32_t r32(void *u,KegaSh2 *c,uint32_t a) { return ((uint32_t)r16(u,c,a)<<16)|r16(u,c,a+2); }
static void w8(void *u,KegaSh2 *c,uint32_t a,uint8_t v) { (void)c; Fixture *f=u; if(f->soc && a>=0xfffffe00u){kega_sh2_soc_write8(f->soc,a,v);return;} if(!f->readonly_rom || (a&0x1e000000u)!=0x02000000u)f->mem[off(a)]=v; }
static void w16(void *u,KegaSh2 *c,uint32_t a,uint16_t v) { w8(u,c,a,(uint8_t)(v>>8)); w8(u,c,a+1,(uint8_t)v); }
static void w32(void *u,KegaSh2 *c,uint32_t a,uint32_t v) {
    Fixture *f=u; w16(u,c,a,(uint16_t)(v>>16));w16(u,c,a+2,(uint16_t)v);
    if(a==BASE+0x800) {
        ++f->writes; f->last_write=kega_sh2_cycles(c);
        if(f->wait) { assert(kega_sh2_add_wait_cycles(c,f->wait)); f->wait=0; }
        if(f->stop) { kega_sh2_end_run(c); f->stop=0; }
        if(f->irq) { assert(kega_sh2_set_irq(c,6)); f->irq=0; }
        if(f->nested) { unsigned budget=f->nested_budget?f->nested_budget:5; f->nested=0; assert(kega_sh2_run(f->peer,budget)>=budget); }
    }
}
static unsigned ack(void *u,KegaSh2 *c,unsigned level) { (void)u; assert(level==6); assert(kega_sh2_set_irq(c,0)); return 67; }
static void put(Fixture *f,unsigned a,unsigned op) { w16(f,NULL,BASE+a,(uint16_t)op); }
static uint16_t code_fetch(void *u,KegaSh2 *c,uint32_t address) {
    Fixture *f=u;++f->fetches;
    if(f->fetch_sideeffect)++f->mem[0x900];
    return r16(u,c,address);
}
static bool code_is_pure(void *u,KegaSh2 *c,uint32_t a,size_t bytes) {
    Fixture *f=u;(void)c;
    return !f->deny_code && (f->deny_address<a || f->deny_address-a>=bytes);
}
static void setup(Fixture *f,bool slave) {
    memset(f,0,sizeof(*f));
    KegaSh2Host host={f,r8,r16,r32,w8,w16,w32,ack,NULL,code_fetch,code_is_pure};
    f->cpu=kega_sh2_create(&host,slave); assert(f->cpu);
    w32(f,NULL,0,BASE+0x100); w32(f,NULL,4,BASE+0x1000);
    w32(f,NULL,BASE+0x2000+67*4,BASE+0x400);
    put(f,0x100,0xe005); /* MOV #5,R0 */
    put(f,0x102,0xe100); /* MOV #0,R1 */
    put(f,0x104,0x310c); /* ADD R0,R1 */
    put(f,0x106,0x4010); /* DT R0 */
    put(f,0x108,0x8bfc); /* BF 104 */
    put(f,0x10a,0x2212); /* MOV.L R1,@R2 */
    put(f,0x10c,0x6322); /* MOV.L @R2,R3 */
    put(f,0x10e,0xa001); /* BRA 114 */
    put(f,0x110,0x7302); /* ADD #2,R3 (delay) */
    put(f,0x112,0xe37f); /* skipped */
    put(f,0x114,0xafff); /* BRA 116 */
    put(f,0x116,0x0009); /* NOP */
    put(f,0x118,0xaffd); /* BRA 116 */
    put(f,0x11a,0x0009);
    put(f,0x400,0x7401); /* ADD #1,R4 */
    put(f,0x402,0x002b); /* RTE */
    put(f,0x404,0x0009);
    assert(kega_sh2_reset(f->cpu));
    KegaSh2State s; assert(kega_sh2_get_state(f->cpu,&s));
    s.r[2]=BASE+0x800; s.vbr=BASE+0x2000; s.sr=0; assert(kega_sh2_set_state(f->cpu,&s));
}
static void compare(Fixture *a,Fixture *b) {
    KegaSh2State x,y; assert(kega_sh2_get_state(a->cpu,&x)); assert(kega_sh2_get_state(b->cpu,&y));
    if(x.pc!=y.pc || x.sr!=y.sr || x.cycles!=y.cycles || memcmp(x.r,y.r,sizeof(x.r))) {
        fprintf(stderr,"parity: PC %08x/%08x SR %x/%x cycles %llu/%llu R0 %x/%x R1 %x/%x R3 %x/%x\n",x.pc,y.pc,x.sr,y.sr,(unsigned long long)x.cycles,(unsigned long long)y.cycles,x.r[0],y.r[0],x.r[1],y.r[1],x.r[3],y.r[3]);
        abort();
    }
    assert(x.pr==y.pr && x.gbr==y.gbr && x.vbr==y.vbr && x.mach==y.mach && x.macl==y.macl);
    assert(!memcmp(a->mem,b->mem,sizeof(a->mem)));
}
static void parity(unsigned mode) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    b->peer=peer->cpu;
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    assert(kega_sh2_drc_active(b->cpu));
    a->wait=b->wait=(mode&1)?7:0; a->stop=b->stop=(mode&2)!=0; a->irq=b->irq=(mode&4)!=0;
    for(unsigned i=0;i<60;++i) {
        unsigned budget=1+i%7;
        unsigned x=kega_sh2_run(a->cpu,budget),y=kega_sh2_run(b->cpu,budget);
        if(x!=y) {fprintf(stderr,"budget %u used %u/%u mode %u step %u\n",budget,x,y,mode,i);abort();}
        compare(a,b); assert(kega_sh2_drc_active(b->cpu));
    }
    assert(a->writes && a->last_write==b->last_write);
    KegaSh2State s; assert(kega_sh2_get_state(b->cpu,&s));
    assert(s.r[1]==15 && s.r[3]==17 && s.r[4]==((mode&4)?1:0));
    KegaSh2DrcStats stats;KegaSh2DrcBudgetStats budgets;
    kega_sh2_drc_get_stats(&stats);kega_sh2_drc_get_budget_stats(&budgets);
    assert(stats.jit_calls[0]==60 && !stats.nested_interpreter_calls[0] && !stats.fallback_interpreter_calls[0]);
    assert(stats.jit_cycles[0]==kega_sh2_cycles(b->cpu));
    assert(budgets.calls[0]==60 && budgets.min_budget[0]==1 && budgets.max_budget[0]==7);
    uint64_t samples=0;for(unsigned j=0;j<10;++j)samples+=budgets.histogram[0][j];assert(samples==60);
    kega_sh2_drc_disable(); kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
static void smc_and_nested(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer)),*peer_ref=malloc(sizeof(*peer_ref));
    assert(a&&b&&peer&&peer_ref);setup(a,false);setup(b,false);setup(peer,true);setup(peer_ref,true);
    a->peer=peer_ref->cpu; b->peer=peer->cpu; a->nested=b->nested=1;
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    for(unsigned i=0;i<50;++i) { assert(kega_sh2_run(a->cpu,5)==kega_sh2_run(b->cpu,5)); compare(a,b); }
    compare(peer_ref,peer);
    /* External write-through alias modifies already translated code. */
    kega_sh2_drc_invalidate(b->cpu,0x26000116u,2);
    put(a,0x116,0x7503); put(b,0x116,0x7503); /* ADD #3,R5 */
    for(unsigned i=0;i<20;++i) { assert(kega_sh2_run(a->cpu,3)==kega_sh2_run(b->cpu,3)); compare(a,b); }
    KegaSh2State state; assert(kega_sh2_get_state(b->cpu,&state)); assert(state.r[5]>0);
    assert(kega_sh2_drc_active(b->cpu));
    /* A CPU store overwrites a following instruction in its own live block. */
    assert(kega_sh2_get_state(a->cpu,&state));state.pc=BASE+0x300;state.r[1]=0xe0070009u;state.r[2]=BASE+0x304;
    assert(kega_sh2_set_state(a->cpu,&state)); assert(kega_sh2_set_state(b->cpu,&state));
    for(unsigned j=0;j<2;++j) {Fixture *f=j?b:a;put(f,0x300,0x2212);put(f,0x302,0x0009);put(f,0x304,0xe001);put(f,0x306,0x0009);put(f,0x308,0xaffe);put(f,0x30a,0x0009);}
    for(unsigned i=0;i<10;++i) {
        unsigned x=kega_sh2_run(a->cpu,1),y=kega_sh2_run(b->cpu,1);
        assert(x==y); compare(a,b);
    }
    /* BRA-self/NOP must finish exactly the same iteration as the
       interpreter even when the budget ends inside its delay slot. */
    const unsigned idle_budgets[]={1,2,3,4,190,191,192,193,4096};
    for(unsigned i=0;i<sizeof(idle_budgets)/sizeof(idle_budgets[0]);i++) {
        unsigned budget=idle_budgets[i];
        assert(kega_sh2_run(a->cpu,budget)==kega_sh2_run(b->cpu,budget));
        compare(a,b);
    }
    assert(kega_sh2_get_state(b->cpu,&state)); assert(state.r[0]==7);
    /* Unsupported executable region has ordinary host data here. Translation
     * failure must flush registers and spend its budget on reference execution. */
    state.pc=0x04000304u;assert(kega_sh2_set_state(a->cpu,&state));assert(kega_sh2_set_state(b->cpu,&state));
    assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);
    assert(kega_sh2_drc_active(b->cpu));
    kega_sh2_drc_disable();
    kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);kega_sh2_destroy(peer_ref->cpu);
    free(a);free(b);free(peer);free(peer_ref);
}
static void denied_code_fetch(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    a->deny_code=b->deny_code=true;a->fetch_sideeffect=b->fetch_sideeffect=true;
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);
    assert(a->fetches==1 && b->fetches==1 && b->mem[0x900]==1);
    assert(kega_sh2_drc_active(b->cpu));
    a->deny_code=b->deny_code=false;
    a->fetch_sideeffect=b->fetch_sideeffect=false;
    for(unsigned i=0;i<5;++i) {
        assert(kega_sh2_run(a->cpu,3)==kega_sh2_run(b->cpu,3));
        compare(a,b);
    }
    KegaSh2DrcStats stats;
    kega_sh2_drc_get_stats(&stats);
    assert(stats.fallback_interpreter_calls[0]==1 && stats.jit_cycles[0]>0);

    /* A pure branch can still have a handler-backed delay slot. Keep the
       branch and slot atomic without asking the emitter to fetch the slot. */
    KegaSh2State state;
    assert(kega_sh2_get_state(a->cpu,&state));
    state.pc=BASE+0x500;
    for(unsigned i=0;i<2;++i) {
        Fixture *f=i?b:a;
        put(f,0x500,0xa002); /* BRA 508 */
        put(f,0x502,0x7401); /* ADD #1,R4 (delay) */
        put(f,0x508,0xaffe); /* BRA 508 */
        put(f,0x50a,0x0009);
        f->deny_address=BASE+0x502;
        assert(kega_sh2_set_state(f->cpu,&state));
    }
    assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);
    assert(kega_sh2_drc_active(b->cpu));
    assert(kega_sh2_run(a->cpu,3)==kega_sh2_run(b->cpu,3));compare(a,b);
    kega_sh2_drc_get_stats(&stats);
    assert(stats.fallback_interpreter_calls[0]==2);
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
static void emit_short_block(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    /* The final SDRAM word forms a one-instruction block. Its MAC, writeback,
       and dispatcher stubs need more than 128 bytes of x86-64 code. */
    for(unsigned i=0;i<2;++i) {
        Fixture *f=i?b:a;
        put(f,0x3fffe,0x021f); /* MAC.L @R1+,@R2+ */
        w32(f,NULL,BASE+0x810,0x1234);
        w32(f,NULL,BASE+0x814,0xfffffffb);
        KegaSh2State state;
        assert(kega_sh2_get_state(f->cpu,&state));
        state.pc=BASE+0x3fffe;state.r[1]=BASE+0x810;state.r[2]=BASE+0x814;
        assert(kega_sh2_set_state(f->cpu,&state));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);
    KegaSh2DrcStats stats;
    kega_sh2_drc_get_stats(&stats);
    assert(!stats.fallback_interpreter_calls[0] && stats.jit_calls[0]==1);
    assert(kega_sh2_drc_active(b->cpu));
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
static void cache_pressure(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    for(unsigned j=0;j<2;++j) {
        Fixture *f=j?b:a;
        for(unsigned i=0x100;i<0x3fff8;i+=2) put(f,i,0x7001); /* ADD #1,R0 */
        put(f,0x3fff8,0x4d2b); /* JMP @R13 */ put(f,0x3fffa,0x0009);
        KegaSh2State state;assert(kega_sh2_get_state(f->cpu,&state));
        state.r[13]=BASE+0x100;assert(kega_sh2_set_state(f->cpu,&state));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    for(unsigned i=0;i<1100;++i) {
        assert(kega_sh2_run(a->cpu,512)==kega_sh2_run(b->cpu,512));
        assert(kega_sh2_drc_active(b->cpu));
    }
    compare(a,b);
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
/* Exercise the shared interpreter/DRC data entry points without translating
 * code. ROM words are native numeric uint16 values; callbacks are the oracle. */
extern uint32_t kega_sh2_host_read(struct SH2_ *, uint32_t, unsigned);
typedef struct RomReadFixture {
    const uint16_t *const *pages;
    unsigned reads[3];
    uint32_t address[3];
} RomReadFixture;
static uint16_t rom_word(RomReadFixture *f, uint32_t a) {
    const uint16_t *page=f->pages[(a>>16)&63];
    return page ? page[(a&0xffff)>>1] : 0x6bad;
}
static uint8_t rom_r8(void *u,KegaSh2 *c,uint32_t a) {
    RomReadFixture *f=u;(void)c;++f->reads[0];f->address[0]=a;
    return (uint8_t)(rom_word(f,a)>>((a&1)?0:8));
}
static uint16_t rom_r16(void *u,KegaSh2 *c,uint32_t a) {
    RomReadFixture *f=u;(void)c;++f->reads[1];f->address[1]=a;return rom_word(f,a);
}
static uint32_t rom_r32(void *u,KegaSh2 *c,uint32_t a) {
    RomReadFixture *f=u;(void)c;++f->reads[2];f->address[2]=a;
    return ((uint32_t)rom_word(f,a)<<16)|rom_word(f,a+2);
}
static void rom_w8(void *u,KegaSh2 *c,uint32_t a,uint8_t v) { (void)u;(void)c;(void)a;(void)v;assert(0); }
static void rom_w16(void *u,KegaSh2 *c,uint32_t a,uint16_t v) { (void)u;(void)c;(void)a;(void)v;assert(0); }
static void rom_w32(void *u,KegaSh2 *c,uint32_t a,uint32_t v) { (void)u;(void)c;(void)a;(void)v;assert(0); }
static void rom_read_case(KegaSh2 *reference,KegaSh2 *fast,RomReadFixture *r,RomReadFixture *f,
                          uint32_t address,unsigned width,uint32_t expected,bool direct) {
    unsigned selected=width==8?0:width==16?1:2;
    memset(r->reads,0,sizeof(r->reads));memset(f->reads,0,sizeof(f->reads));
    assert(kega_sh2_host_read(kega_sh2_native(reference),address,width)==expected);
    assert(kega_sh2_host_read(kega_sh2_native(fast),address,width)==expected);
    for(unsigned i=0;i<3;++i) {
        assert(r->reads[i]==(i==selected));
        assert(f->reads[i]==(i==selected && !direct));
    }
    assert(r->address[selected]==address);
    if(!direct)assert(f->address[selected]==address);
}
static void rom_page_reads(void) {
    uint16_t (*words)[0x8000]=calloc(3,sizeof(*words));assert(words);
    words[0][0]=0x81f2;words[0][1]=0x3456;words[0][2]=0x789a;
    words[0][0x7ffe]=0xb1c2;words[0][0x7fff]=0xd3e4;
    words[1][0]=0xf567;words[1][1]=0x89ab;words[1][0x7fff]=0xab12;
    words[2][0]=0xdead;words[2][1]=0xbeef;
    const uint16_t *source[64]={0},*pages[64]={0};
    source[0]=pages[0]=words[0];source[1]=pages[1]=words[1];
    source[2]=words[1]; /* Deliberately handled by the host despite ROM data. */
    source[63]=pages[63]=words[1];
    RomReadFixture r={0},f={0};r.pages=f.pages=source;
    KegaSh2Host host={0};host.user=&r;
    host.read8=rom_r8;host.read16=rom_r16;host.read32=rom_r32;
    host.write8=rom_w8;host.write16=rom_w16;host.write32=rom_w32;
    KegaSh2 *reference=kega_sh2_create(&host,false);assert(reference);
    host.user=&f;host.rom_pages=pages;
    KegaSh2 *fast=kega_sh2_create(&host,true);assert(fast);
    static const struct { uint32_t address,expected;unsigned width;bool direct; } cases[]={
        {0x02000000,0x81,8,true},{0x02000001,0xf2,8,true},
        {0x02000000,0x81f2,16,true},{0x02000001,0x81f2,16,true},
        {0x02000000,0x81f23456,32,true},{0x02000001,0x81f23456,32,true},
        /* Longwords align to two bytes, rather than four, on the ROM bus. */
        {0x02000002,0x3456789a,32,true},{0x02000003,0x3456789a,32,true},
        {0x0200ffff,0xe4,8,true},{0x0200ffff,0xd3e4,16,true},
        {0x0200fffd,0xb1c2d3e4,32,true},
        {0x0200fffe,0xd3e4f567,32,false},{0x0200ffff,0xd3e4f567,32,false},
        {0x02010000,0xf56789ab,32,true},
        {0x02020001,0x67,8,false},{0x02020001,0xf567,16,false},
        {0x02020001,0xf56789ab,32,false},{0x02030000,0x6bad6bad,32,false},
        {0x02400001,0xf2,8,true},{0x22000001,0x81f2,16,true},
        {0x22400003,0x3456789a,32,true},
        {0x023ffffe,0xab1281f2,32,false},{0x223fffff,0xab1281f2,32,false},
        {0x06000001,0xf2,8,false},{0x42000001,0x81f2,16,false}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);++i)
        rom_read_case(reference,fast,&r,&f,cases[i].address,cases[i].width,cases[i].expected,cases[i].direct);
    /* The live table is reread after bank replacement, including aliases. */
    source[0]=pages[0]=words[2];
    rom_read_case(reference,fast,&r,&f,0x02000001,32,0xdeadbeef,true);
    rom_read_case(reference,fast,&r,&f,0x22400000,16,0xdead,true);
    words[2][0]=0x7654;
    rom_read_case(reference,fast,&r,&f,0x22000000,16,0x7654,true);
    pages[0]=NULL;
    rom_read_case(reference,fast,&r,&f,0x02400001,8,0x54,false);
    rom_read_case(reference,fast,&r,&f,0x02000000,32,0x7654beef,false);
    pages[0]=source[0]=words[0];
    rom_read_case(reference,fast,&r,&f,0x02000000,32,0x81f23456,true);
    kega_sh2_destroy(reference);kega_sh2_destroy(fast);free(words);
}
/* Original ROM-like cache program: writes hit a resident ROM line while the
 * external bus ignores them. Both execution backends must observe that copy. */
static void hardware_cache(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    const uint16_t code[]={0x6312,0x2102,0x6412,0x6522,0x2602,0x6862,
        0x2702,0x6912,0xaffe,0x0009};
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        for(unsigned n=0;n<sizeof(code)/2;n++)put(f,0x100+n*2,code[n]);
        w32(f,NULL,0x02000800,0x12345678);w32(f,NULL,0x02001800,0x10203040);
        f->readonly_rom=true;
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=BASE+0x100;st.r[0]=0xa1b2c3d4;st.r[1]=0x02000800;
        st.r[2]=0x22000800;st.r[6]=0x02001800;st.r[7]=0x42000800;
        st.peri_regs[0x90/4]=0x100;assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    KegaSh2State saved[2];
    for(unsigned n=0;n<8;n++) {
        assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);
        if(n==3) {
            assert(kega_sh2_get_state(a->cpu,&saved[0]) && kega_sh2_get_state(b->cpu,&saved[1]));
            assert(saved[1].r[3]==0x12345678 && saved[1].r[4]==0xa1b2c3d4 && saved[1].r[5]==0x12345678);
        }
    }
    KegaSh2State result;assert(kega_sh2_get_state(b->cpu,&result));
    assert(result.r[8]==0x10203040 && result.r[9]==0x12345678);
    assert(kega_sh2_set_state(a->cpu,&saved[0]) && kega_sh2_set_state(b->cpu,&saved[1]));
    for(unsigned n=0;n<4;n++){assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);}
    assert(kega_sh2_get_state(b->cpu,&saved[1]));
    assert(!memcmp(result.r,saved[1].r,sizeof(result.r)));
    /* Cached literal loads must remain real reads, including MOV.W sign
       extension after a write to a literal in the executing ROM line. */
    const uint16_t literal[]={0xd002,0x2212,0xd301,0x9401,0xaffe,0x0009};
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        for(unsigned n=0;n<6;n++)put(f,0x140+n*2,literal[n]);
        w32(f,NULL,BASE+0x14c,0x12345678);
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=0x02000140;st.r[1]=0xdeadbeef;st.r[2]=0x0200014c;
        assert(kega_sh2_set_state(f->cpu,&st));
    }
    for(unsigned n=0;n<4;n++){assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);}
    assert(kega_sh2_get_state(b->cpu,&result));
    assert(result.r[0]==0x12345678 && result.r[3]==0xdeadbeef && result.r[4]==0xffffdead);
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}

/* Original cache fixtures: no game data. TAS must observe external memory,
 * and each SH-2 may execute a different cached copy of the same ROM address. */
static void cache_alias_tas(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    const uint16_t code[]={0x6310,0x2100,0x411b,0x0029,0x6410,0x2250,0x6610,0x6720,0xaffe,9};
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        for(unsigned n=0;n<sizeof(code)/2;n++)put(f,0x180+n*2,code[n]);
        w32(f,NULL,0x02000800,0);f->readonly_rom=true;
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=BASE+0x180;st.r[0]=0x55;st.r[1]=0x02000800;st.r[2]=0x22000800;st.r[5]=0x42;
        st.peri_regs[0x90/4]=0x100;assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    for(unsigned n=0;n<8;n++){assert(kega_sh2_run(a->cpu,1)==kega_sh2_run(b->cpu,1));compare(a,b);}
    KegaSh2State result;assert(kega_sh2_get_state(b->cpu,&result));
    assert(result.r[0]==1 && result.r[4]==0xffffff80 && result.r[6]==0x42 && result.r[7]==0);
    assert(result.r[1]==0x02000800);
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
static void private_cached_code(void) {
    Fixture *f[2]={malloc(sizeof(Fixture)),malloc(sizeof(Fixture))};assert(f[0]&&f[1]);
    for(unsigned j=0;j<2;j++) {
        setup(f[j],j!=0);
        put(f[j],0x100,0x7001);put(f[j],0x102,0xaffd);put(f[j],0x104,9);
        KegaSh2State st;assert(kega_sh2_get_state(f[j]->cpu,&st));
        st.pc=0x02000100;st.r[0]=0;st.peri_regs[0x90/4]=0x100;
        unsigned line=192+0x10;st.cache_tags[line]=st.pc>>10;
        uint16_t words[8]={j?0x7002:0x7001,0xaffd,9,9,9,9,9,9};
        memcpy(st.data_array+line*16,words,sizeof(words));
        assert(kega_sh2_set_state(f[j]->cpu,&st));
    }
    assert(kega_sh2_drc_enable(f[0]->cpu,f[1]->cpu));
    for(unsigned n=0;n<5;n++)for(unsigned j=0;j<2;j++) {
        assert(kega_sh2_run(f[j]->cpu,4)==4);
        KegaSh2State st;assert(kega_sh2_get_state(f[j]->cpu,&st));assert(st.r[0]==(n+1)*(j+1));
    }
    kega_sh2_drc_disable();
    for(unsigned j=0;j<2;j++){kega_sh2_destroy(f[j]->cpu);free(f[j]);}
}
static void hot_nested_peer(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*pr=malloc(sizeof(*pr)),*pf=malloc(sizeof(*pf));
    assert(a&&b&&pr&&pf);setup(a,false);setup(b,false);setup(pr,true);setup(pf,true);
    a->peer=pr->cpu;b->peer=pf->cpu;a->nested_budget=b->nested_budget=20;
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?pf:pr;
        put(f,0x100,0x7001);put(f,0x102,0xaffd);put(f,0x104,9);
        f=j?b:a;put(f,0x100,0x2212);put(f,0x102,0xaffd);put(f,0x104,9);
    }
    assert(kega_sh2_drc_enable(b->cpu,pf->cpu));
    /* Cold nested translation is forbidden, so the first call falls back. */
    a->nested=b->nested=1;
    assert(kega_sh2_run(a->cpu,4)==kega_sh2_run(b->cpu,4));compare(a,b);compare(pr,pf);
    /* Warm the peer without restoring state (which intentionally flushes JIT). */
    assert(kega_sh2_run(pr->cpu,4)==kega_sh2_run(pf->cpu,4));compare(pr,pf);
    kega_sh2_drc_reset_stats();
    /* Short slices are common in shared-register polling. Keep the same
       register/cycle result even when a budget ends at a branch delay slot. */
    for(unsigned n=0;n<64;n++) {
        a->nested_budget=b->nested_budget=1+n%32;
        a->nested=b->nested=1;
        assert(kega_sh2_run(a->cpu,4)==kega_sh2_run(b->cpu,4));compare(a,b);compare(pr,pf);
    }
    KegaSh2DrcStats stats;kega_sh2_drc_get_stats(&stats);
    assert(stats.jit_calls[1]==64 && stats.nested_interpreter_calls[1]==0);
    kega_sh2_drc_disable();
    Fixture *all[]={a,b,pr,pf};for(unsigned n=0;n<4;n++){kega_sh2_destroy(all[n]->cpu);free(all[n]);}
}
/* Resume at every word of several cache lines, first cold, then hot.
 * Each exit stub must preserve the exact instruction boundary, including
 * both sides of the delay slot at the end of the last line. */
/* Exercise every store callback and both ends of a signed immediate.
   Slice the loop across cache lines, comparing all registers and RAM. */
static void stores_and_immediates(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        put(f,0x100,0x7080); /* ADD #-128,R0 */
        put(f,0x102,0x8880); /* CMP/EQ #-128,R0 */
        put(f,0x104,0x0529); /* MOVT R5 */
        put(f,0x106,0x2200); /* MOV.B R0,@R2 */
        put(f,0x108,0x2301); /* MOV.W R0,@R3 */
        put(f,0x10a,0x2402); /* MOV.L R0,@R4 */
        put(f,0x10c,0x707f); /* ADD #127,R0 */
        put(f,0x10e,0x8800); /* CMP/EQ #0,R0 */
        put(f,0x110,0xaff6); /* BRA 0x100 */
        put(f,0x112,0x0629); /* MOVT R6 */
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=BASE+0x100;st.r[0]=0;
        st.r[2]=BASE+0x900;st.r[3]=BASE+0x910;st.r[4]=BASE+0x800;
        assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    for(unsigned n=0;n<96;n++) {
        unsigned budget=1+n%13;
        assert(kega_sh2_run(a->cpu,budget)==kega_sh2_run(b->cpu,budget));
        compare(a,b);
    }
    KegaSh2DrcStats stats;kega_sh2_drc_get_stats(&stats);
    assert(stats.jit_calls[0]==96 && !stats.fallback_interpreter_calls[0]);
    assert(a->writes>3 && a->writes==b->writes);
    kega_sh2_drc_disable();
    kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
static void cached_resume_points(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        for(unsigned n=0;n<30;n++)put(f,0x100+n*2,0x7001); /* ADD #1,R0 */
        put(f,0x13c,0xafe0); /* BRA 0x100 */
        put(f,0x13e,0x7102); /* ADD #2,R1 */
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=BASE+0x100;st.peri_regs[0x90/4]=0x100;
        assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    for(unsigned n=0;n<96;n++) {
        unsigned budget=n<62?1:1+n%17;
        assert(kega_sh2_run(a->cpu,budget)==kega_sh2_run(b->cpu,budget));
        compare(a,b);
        KegaSh2State x,y;assert(kega_sh2_get_state(a->cpu,&x) && kega_sh2_get_state(b->cpu,&y));
        assert(!memcmp(x.cache_tags,y.cache_tags,sizeof(x.cache_tags)));
        assert(!memcmp(x.cache_lru,y.cache_lru,sizeof(x.cache_lru)));
        assert(!memcmp(x.data_array,y.data_array,sizeof(x.data_array)));
    }
    KegaSh2DrcStats stats;kega_sh2_drc_get_stats(&stats);
    assert(stats.jit_calls[0]==96 && !stats.fallback_interpreter_calls[0]);
    kega_sh2_drc_disable();
    kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
static void cache_replacement(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    const uint16_t code[]={0x6012,0x6022,0x6032,0x6042,0x6012,0x6052};
    for(unsigned mode=0;mode<3;mode++) {
        for(unsigned j=0;j<2;j++) {
            Fixture *f=j?b:a;assert(kega_sh2_reset(f->cpu));
            for(unsigned n=0;n<6;n++)put(f,0x200+n*2,code[n]);
            KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
            st.pc=0x26000200;st.peri_regs[0x90/4]=(1|(mode==1?4:mode==2?8:0))<<8;
            for(unsigned n=1;n<6;n++)st.r[n]=0x02001000+(n-1)*0x400;
            assert(kega_sh2_set_state(f->cpu,&st));
        }
        if(!mode)assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
        assert(kega_sh2_run(a->cpu,6)==kega_sh2_run(b->cpu,6));compare(a,b);
        KegaSh2State st;assert(kega_sh2_get_state(b->cpu,&st));
        if(mode==0) {
            assert(st.cache_tags[192]==0x02001000>>10);
            assert(st.cache_tags[128]==0x02002000>>10);
            assert(st.cache_tags[64]==0x02001800>>10);
            assert(st.cache_tags[0]==0x02001c00>>10);
        } else if(mode==1) {
            for(unsigned n=0;n<256;n++)assert(st.cache_tags[n]&0x80000);
        } else {
            for(unsigned n=0;n<128;n++)assert(st.cache_tags[n]&0x80000);
            assert(st.cache_tags[192]==0x02001000>>10 && st.cache_tags[128]==0x02002000>>10);
        }
    }
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);free(a);free(b);free(peer);
}
static void cached_self_modification(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        const uint16_t code[]={0x2211,9,0xe001,0xaffe,9};
        for(unsigned n=0;n<5;n++)put(f,0x300+n*2,code[n]);
        f->readonly_rom=true;
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=0x02000300;st.r[1]=0xe007;st.r[2]=0x02000304;st.peri_regs[0x90/4]=0x100;
        assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    /* A large budget exposes stale following instructions in a live block. */
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;unsigned used=0;
        while(used<90)used+=kega_sh2_run(f->cpu,90-used);
    }
    compare(a,b);
    KegaSh2State st;assert(kega_sh2_get_state(b->cpu,&st));assert(st.r[0]==7);
    assert(r16(b,NULL,0x02000304)==0xe001);
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);free(a);free(b);free(peer);
}
/* A literal is data even when the compiler peeks at it for CRC/analysis.
 * Updating a resident ROM-backed variable must not recycle unrelated code. */
static void cached_literal_write_loop(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    const uint16_t code[]={0xd13f,0x7101,0x2212,0xaffb,9};
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        for(unsigned n=0;n<5;n++)put(f,0x400+n*2,code[n]);
        w32(f,NULL,0x02000500,20);f->readonly_rom=true;
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=0x02000400;st.r[2]=0x02000500;st.peri_regs[0x90/4]=0x100;
        unsigned line=192+0x10;st.cache_tags[line]=st.r[2]>>10;
        uint16_t words[8]={0,20,0,0,0,0,0,0};
        memcpy(st.data_array+line*16,words,sizeof(words));
        assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));kega_sh2_drc_reset_stats();
    for(unsigned n=0;n<100;n++) {
        unsigned used[2]={0,0};
        while(used[0]<60)used[0]+=kega_sh2_run(a->cpu,60-used[0]);
        while(used[1]<60)used[1]+=kega_sh2_run(b->cpu,60-used[1]);
        assert(used[0]==used[1]);compare(a,b);
    }
    KegaSh2State st;assert(kega_sh2_get_state(b->cpu,&st));assert(st.r[1]==1020);
    assert(r32(b,NULL,0x02000500)==20);
    KegaSh2DrcStats stats;kega_sh2_drc_get_stats(&stats);assert(stats.cache_misses<8);
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
static void cached_future_instruction_write(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        put(f,0x300,0x2211);for(unsigned n=1;n<8;n++)put(f,0x300+n*2,9);
        put(f,0x310,0xe001);put(f,0x312,0xaffe);put(f,0x314,9);
        f->readonly_rom=true;
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=0x02000300;st.r[1]=0xe007;st.r[2]=0x02000310;st.peri_regs[0x90/4]=0x100;
        unsigned line=192+0x31;st.cache_tags[line]=st.r[2]>>10;
        uint16_t words[8]={0xe001,0xaffe,9,0,0,0,0,0};
        memcpy(st.data_array+line*16,words,sizeof(words));
        assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));
    for(unsigned j=0;j<2;j++) {Fixture *f=j?b:a;unsigned used=0;while(used<90)used+=kega_sh2_run(f->cpu,90-used);}
    compare(a,b);
    KegaSh2State st;assert(kega_sh2_get_state(b->cpu,&st));assert(st.r[0]==7);
    assert(r16(b,NULL,0x02000310)==0xe001);
    kega_sh2_drc_disable();kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}
/* CCR enable/disable need not recycle unchanged instructions. Cache-visible
 * opcode changes still invalidate the executing block, including future words. */
static void cache_mode_transitions(void) {
    for(unsigned mode=0;mode<4;mode++) {
        Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
        assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
        const uint16_t code[]={0x2100,9,0xe301,0xaffe,9};
        const uint16_t loop[]={0xe000,0x2100,0xe011,0x2100,0x7201,0xaff9,9};
        for(unsigned j=0;j<2;j++) {
            Fixture *f=j?b:a;
            KegaSh2SocHost host={f,r8,r16,r32,w8,w16,w32,NULL,NULL,NULL,NULL};
            f->soc=kega_sh2_soc_create(f->cpu,&host);assert(f->soc);
            const uint16_t *ops=mode==3?loop:code;
            unsigned length=mode==3?sizeof(loop)/2:sizeof(code)/2;
            for(unsigned n=0;n<length;n++)put(f,0x300+n*2,ops[n]);
            f->readonly_rom=true;
            KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
            st.pc=0x02000300;st.r[0]=mode==0?0:mode==1?1:17;
            st.r[1]=0xfffffe92;st.r[2]=0;
            st.peri_regs[0x90/4]=(mode==0||mode==3)?0x100:0;
            if(mode<3) {
                unsigned line=192+0x30;st.cache_tags[line]=st.pc>>10;
                uint16_t words[8]={0x2100,9,0xe307,0xaffe,9,0,0,0};
                memcpy(st.data_array+line*16,words,sizeof(words));
            }
            assert(kega_sh2_set_state(f->cpu,&st));
        }
        assert(kega_sh2_drc_enable(b->cpu,peer->cpu));kega_sh2_drc_reset_stats();
        for(unsigned n=0;n<100;n++) {
            unsigned used[2]={0,0};
            while(used[0]<60)used[0]+=kega_sh2_run(a->cpu,60-used[0]);
            while(used[1]<60)used[1]+=kega_sh2_run(b->cpu,60-used[1]);
            assert(used[0]==used[1]);compare(a,b);
        }
        KegaSh2State st;assert(kega_sh2_get_state(b->cpu,&st));
        if(mode<3)assert(st.r[3]==(mode==1?7u:1u));
        else {
            assert(st.r[2]>500);
            KegaSh2DrcStats stats;kega_sh2_drc_get_stats(&stats);assert(stats.cache_misses<8);
        }
        kega_sh2_drc_disable();kega_sh2_soc_destroy(a->soc);kega_sh2_soc_destroy(b->soc);kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
        free(a);free(b);free(peer);
    }
}

/* A block first compiled with CE off must not freeze cacheable pool values
 * when reused after CE is enabled without an opcode change. */
static void cache_mode_literal_reuse(void) {
    Fixture *a=malloc(sizeof(*a)),*b=malloc(sizeof(*b)),*peer=malloc(sizeof(*peer));
    assert(a&&b&&peer);setup(a,false);setup(b,false);setup(peer,true);
    const uint16_t code[]={0xd13f,0x7101,0x2212,0xe001,0x2300,0xaff9,9};
    for(unsigned j=0;j<2;j++) {
        Fixture *f=j?b:a;
        KegaSh2SocHost host={f,r8,r16,r32,w8,w16,w32,NULL,NULL,NULL,NULL};
        f->soc=kega_sh2_soc_create(f->cpu,&host);assert(f->soc);
        for(unsigned n=0;n<sizeof(code)/2;n++)put(f,0x400+n*2,code[n]);
        w32(f,NULL,0x02000500,20);f->readonly_rom=true;
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=0x02000400;st.r[2]=0x02000500;st.r[3]=0xfffffe92;st.peri_regs[0x90/4]=0;
        assert(kega_sh2_set_state(f->cpu,&st));
    }
    assert(kega_sh2_drc_enable(b->cpu,peer->cpu));kega_sh2_drc_reset_stats();
    for(unsigned n=0;n<100;n++) {
        unsigned used[2]={0,0};
        while(used[0]<60)used[0]+=kega_sh2_run(a->cpu,60-used[0]);
        while(used[1]<60)used[1]+=kega_sh2_run(b->cpu,60-used[1]);
        assert(used[0]==used[1]);compare(a,b);
    }
    KegaSh2State st;assert(kega_sh2_get_state(b->cpu,&st));assert(st.r[1]>100);
    KegaSh2DrcStats stats;kega_sh2_drc_get_stats(&stats);assert(stats.cache_misses<8);
    kega_sh2_drc_disable();kega_sh2_soc_destroy(a->soc);kega_sh2_soc_destroy(b->soc);
    kega_sh2_destroy(a->cpu);kega_sh2_destroy(b->cpu);kega_sh2_destroy(peer->cpu);
    free(a);free(b);free(peer);
}

/* Run a loop straddling two cartridge pages. Remapping a data page
 * must keep the block, changing its second page must retranslate it. */
static void rom_bank_invalidation(void) {
    for(unsigned slave=0;slave<2;slave++) {
        Fixture *m=malloc(sizeof(*m)),*s=malloc(sizeof(*s));
        assert(m&&s);setup(m,false);setup(s,true);
        Fixture *f=slave?s:m;
        const uint32_t pc=slave?0x223efffeu:0x023efffeu;
        put(f,pc,0x0009);   /* NOP */
        put(f,pc+2,0xe107); /* MOV #7,R1 */
        put(f,pc+4,0xaffc); /* BRA pc */
        put(f,pc+6,0x0009);
        KegaSh2State st;assert(kega_sh2_get_state(f->cpu,&st));
        st.pc=pc;assert(kega_sh2_set_state(f->cpu,&st));
        assert(kega_sh2_drc_enable(m->cpu,s->cpu));
        kega_sh2_run(f->cpu,128);
        assert(kega_sh2_get_state(f->cpu,&st) && st.r[1]==7);
        KegaSh2DrcStats a,b;
        kega_sh2_drc_get_stats(&a);assert(a.cache_misses>0);
        kega_sh2_drc_rom_remapped(UINT64_C(0xff)<<8);
        kega_sh2_run(f->cpu,128);
        kega_sh2_drc_get_stats(&b);assert(b.cache_misses==a.cache_misses);
        put(f,pc+2,0xe12a); /* MOV #42,R1 */
        kega_sh2_drc_rom_remapped(UINT64_C(1)<<63);
        kega_sh2_run(f->cpu,128);
        assert(kega_sh2_get_state(f->cpu,&st) && st.r[1]==42);
        kega_sh2_drc_get_stats(&b);assert(b.cache_misses>a.cache_misses);
        kega_sh2_drc_disable();
        kega_sh2_destroy(m->cpu);kega_sh2_destroy(s->cpu);free(m);free(s);
    }
}
static void budget_bins(void) {
    Fixture *m=malloc(sizeof(*m)),*s=malloc(sizeof(*s));
    assert(m&&s);setup(m,false);setup(s,true);
    put(m,0x100,0xaffe);put(m,0x102,0x0009);
    assert(kega_sh2_drc_enable(m->cpu,s->cpu));
    for(unsigned n=1;n<=512;++n) kega_sh2_run(m->cpu,n);
    KegaSh2DrcBudgetStats b;kega_sh2_drc_get_budget_stats(&b);
    assert(b.calls[0]==512 && b.min_budget[0]==1 && b.max_budget[0]==512);
    assert(b.histogram[0][0]==1 && b.calls[1]==0);
    for(unsigned i=1;i<=9;i++) assert(b.histogram[0][i]==(1u<<(i-1)));
    kega_sh2_drc_disable();
    kega_sh2_destroy(m->cpu);kega_sh2_destroy(s->cpu);free(m);free(s);
}

int main(void) {
    budget_bins();
    rom_bank_invalidation();
    cache_mode_literal_reuse();cache_mode_transitions();cached_literal_write_loop();cached_future_instruction_write();
    stores_and_immediates();cached_resume_points();cache_alias_tas();private_cached_code();cache_replacement();hot_nested_peer();
    hardware_cache();cached_self_modification();
    rom_page_reads();
    assert(kega_sh2_drc_cache_capacity()==8u*1024*1024);
    for(unsigned mode=0;mode<8;++mode) parity(mode);
    smc_and_nested();
    cache_pressure();
    emit_short_block();
    denied_code_fetch();
    puts("SH2 DRC: registers/cycles, waits, stop, IRQ/RTE, nested peer, SMC, fallback and cache pressure passed");
    return 0;
}
