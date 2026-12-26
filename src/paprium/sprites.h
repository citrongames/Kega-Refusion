/* DATENMEISTER object list and VRAM cache. The 68000 owns the initial
 * budget, descriptor count and the HUD entries already present at AE. */
#define PAP_WORD(a) (*(uint16_t *)(void *)(punchium_s.ram+(a)))
#define PAP_USED PAP_WORD(0x1f10)
#define PAP_BUDGET PAP_WORD(0x1f12)
#define PAP_WHOLE PAP_WORD(0x1f14)
#define PAP_DMA PAP_WORD(0x1f16)
#define PAP_SAT PAP_WORD(0x1f18)

static void pap_sprite_reset(void)
{
    memset(punchium_s.obj,0,sizeof punchium_s.obj);
    memset(PAP.extended,0,sizeof PAP.extended);
    memset(PAP.prev,0,sizeof PAP.prev);
    memset(PAP.queued,0,sizeof PAP.queued);
    memset(PAP.tile,0,sizeof PAP.tile);
    memset(PAP.age,0,sizeof PAP.age);
    PAP.loads=PAP.slots=0;
}

static void pap_slots(unsigned n)
{
    if (n>53) n=53;
    if (n<PAP.slots)
        for (unsigned i=n;i<=PAP.slots;i++) PAP.tile[i]=PAP.age[i]=0;
    PAP.slots=n;
}

static void pap_begin_sprites(void)
{
    PAP.phase^=1;
    PAP.loads=0;
    for (unsigned i=1;i<=PAP.slots;i++) if (PAP.age[i]) --PAP.age[i];
}

static void pap_transfer(unsigned from, unsigned to, unsigned words)
{
    if (PAP_DMA>=64) return;
    uint16_t *d=&PAP_WORD(0x1400+16*PAP_DMA);
    d[0]=0x8f02;
    d[1]=0x9300 | (words&255);
    d[2]=0x9500 | ((from>>1)&255);
    d[3]=0x9400 | (words>>8);
    d[4]=0x9700;
    d[5]=0x9600 | (from>>9);
    d[6]=0x4000 | (to&0x3fff);
    d[7]=0x0080 | (to>>14);
    PAP_DMA++;
    PAP_USED+=words+16;
}

/* The four top slots sit above the name tables. */
static unsigned pap_vram_id(unsigned slot)
{
    return slot<50 ? slot : 177-slot;
}

static unsigned pap_resident(unsigned block, unsigned hint, int preload)
{
    unsigned slot=0, best=4;
    for (unsigned i=1;i<=PAP.slots;i++) {
        if (PAP.tile[i]==block) {
            PAP.age[i]=32;
            return pap_vram_id(i);
        }
        if (PAP.age[i]>=32) continue;
        unsigned rank=!PAP.age[i] ? 0 : PAP.age[i]<31 ? 1 :
                      PAP.tile[i]==(uint16_t)(block+hint-9) ? 2 : 3;
        if (rank<best) { best=rank; slot=i; }
    }
    if (!slot || (preload && best>=2) || PAP_DMA>=64 ||
        PAP.loads>=15 || PAP_USED+0x110>PAP_BUDGET) return 0;
    uint32_t base=punchium_tile_ptr;
    if (base>=cart.romsize || cart.romsize-base<block*4+4) return 0;
    uint32_t offset=pap_long(cart.rom,base+block*4);
    if (offset>=cart.romsize-base) return 0;
    /* Each pending block is staged once. The descriptors can point straight
     * to the saved staging area rather than sharing a mutable host pointer. */
    unsigned from=0xa000+512*PAP.loads;
    int saved=punchium_s.decoder_size;
    tile_cache_decoder(base+offset,punchium_s.ram+from);
    int decoded=punchium_s.decoder_size;
    punchium_s.decoder_size=saved;
    if (!decoded) return 0;
    if (decoded<512) memset(punchium_s.ram+from+decoded,0,512-decoded);
    PAP.tile[slot]=block;
    PAP.age[slot]=32;
    PAP.loads++;
    pap_transfer(from,pap_vram_id(slot)*512,256);
    return pap_vram_id(slot);
}

/* The animation container uses little-endian offsets after decompression. */
static unsigned pap_object_word(unsigned offset)
{
    uint32_t result=0;
    if (offset<=sizeof punchium_obj_ram-4)
        memcpy(&result,punchium_obj_ram+offset,4);
    return result;
}

static unsigned pap_frame(unsigned id, unsigned animation)
{
    unsigned table=pap_object_word(4*(id+1));
    if (table>=sizeof punchium_obj_ram || animation>=512) return 0;
    unsigned p=pap_object_word(table+animation*4);
    return p<=sizeof punchium_obj_ram-4 ? p : 0;
}

static void pap_pose(unsigned pose, unsigned attr, int x, int y, int preload)
{
    unsigned pos=pose&0x7fffe;
    int n=(int8_t)punchium_obj_ram[pos+1];
    if (n<=0 || pos+2+n*8>sizeof punchium_obj_ram) return;
    int flip=attr&0x800;
    if (pose&0x20000000) attr&=~0x6000;
    attr&=~0x800;
    for (int i=0;i<n;i++) {
        const uint8_t *part=punchium_obj_ram+pos+2+i*8;
        x=(int16_t)(x+(int8_t)part[flip ? 2 : 1]);
        y=(int16_t)(y+(int8_t)part[0]);
        unsigned block=part[4]+256*part[5];
        if (!block) continue;
        unsigned slot=pap_resident(block,part[3]>>4,preload);
        if (!slot || preload || x<97 || x>447 || PAP_SAT>=128) continue;
        unsigned flags=(part[6]+256*part[7])^flip;
        unsigned off=0xb00+PAP_SAT*8;
        PAP_WORD(off)=y;
        PAP_WORD(off+2)=((part[3]&15)<<8) | (PAP_SAT+1);
        PAP_WORD(off+4)=flags+attr+slot*16;
        PAP_WORD(off+6)=x;
        PAP_SAT++;
    }
}

static void punchium_sprite(int index)
{
    if ((unsigned)index>=64) return;
    uint16_t *rec=&PAP_WORD(0xf80+index*16);
    unsigned id=rec[2]&0x3fff;
    if (!id || id>=256) return;
    unsigned cur=index<49 ? (unsigned)punchium_s.obj[index] : PAP.extended[index-49];
    if (rec[5]) {
        if (rec[2]&0x8000) PAP.prev[index]=0;
        rec[2]=id;
        cur=pap_frame(id,rec[0]);
        PAP.queued[index]=0;
        rec[5]=0;
    }
    if (rec[1]) {
        PAP.queued[index]=pap_frame(id,rec[1]);
        if (PAP.queued[index]) rec[0]=rec[1];
        rec[1]=0;
    }
    if (!cur) return;
    unsigned pose=pap_object_word(cur);
    unsigned cost=((pose>>24)&31)*0x110;
    int hold=PAP_USED+cost>PAP_BUDGET;
    if (hold && cost>PAP_WHOLE) {
        unsigned before=PAP.loads;
        pap_pose(pose,rec[4],rec[6],rec[7],1);
        hold=PAP.loads!=before;
    }
    if (hold) {
        if (PAP.prev[index]) pap_pose(pap_object_word(PAP.prev[index]),rec[4],rec[6],rec[7],0);
        else PAP_WORD(0x1f1a)=0;
    } else {
        PAP.prev[index]=cur;
        pap_pose(pose,rec[4],rec[6],rec[7],0);
        if (pose&0x80000000) cur+=(vdp_pal && (pose&0x40000000)) ? 8 : 4;
        else if (PAP.queued[index]) {
            cur=PAP.queued[index];
            PAP.queued[index]=0;
        } else {
            cur=pap_object_word(cur+4)&0x7ffff;
            if (!cur) rec[0]=0;
        }
    }
    if (index<49) punchium_s.obj[index]=cur;
    else PAP.extended[index-49]=cur;
}

static void punchium_sprite_stop(int mode)
{
    unsigned n=PAP_SAT>128 ? 128 : PAP_SAT;
    unsigned split=n>80 && mode==2 ? 14 : 0;
    unsigned end=80+split;
    if (n<=80) {
        PAP_WORD(0xb00+n*8)=0;
        PAP_WORD(0xb02+n*8)&=0xf00;
    } else if (mode && !PAP.phase && n>end) {
        unsigned extra=n-end;
        memmove(punchium_s.ram+0xb00+(end-extra)*8,punchium_s.ram+0xb00+end*8,extra*8);
        for (unsigned i=end-extra;i<end;i++)
            PAP_WORD(0xb02+i*8)=(PAP_WORD(0xb02+i*8)&0xf00)|(i+1);
    }
    PAP_WORD(0x1f1c)=split!=0;
    unsigned limit=n<end ? n : end;
    PAP_WORD(0xb02+(split ? limit-1 : 79)*8)&=0xf00;
    unsigned count=n<80 ? n+1 : 80;
    pap_transfer(0xb00+split*8,0xf000+split*8,(count-split)*4);
    if (split) {
        pap_transfer(0xb00,0xf000,56);
        memcpy(punchium_s.ram+0x1f20,punchium_s.ram+0xb70,112);
    }
    PAP.loads=0;
}
