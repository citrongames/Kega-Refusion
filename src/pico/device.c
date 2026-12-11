/* Sega Pico devices on the shared GPX bus. See ORIGIN.md. */
#include "shared.h"
#include <libretro.h>
#include "device.h"
#include "accessory_port.h"
#include "mouse_port.h"
#include "voice_port.h"
#include "copera/chips.h"
#include <string.h>
#include <stdint.h>
#include "adpcm_tables.inc"

extern uint64_t kega_debug_audio_mask;
extern uint8_t kega_debug_audio_gain[40];
unsigned kr_pico_profile;
enum { PKEY_RELEASED, PKEY_DOWN, PKEY_UP };
enum { PSHIFT_RELEASED, PSHIFT_DOWN, PSHIFT_UP_HELD_DOWN, PSHIFT_RELEASED_HELD_DOWN, PSHIFT_UP };
typedef struct {
    uint8_t i,mode,neg,has_read,caps_lock,has_caps_lock;
    uint32_t mem;
    uint64_t start_time_keydown,time_keydown;
    uint8_t key_state,shift_state,active;
} PicoKeyboard;
typedef struct {
    uint64_t master_ticks,phase;
    uint32_t cycle,control,delay,rate,nibbles,silence,decoder;
    int32_t sample,step,last_output;
    int64_t filter_x[3],filter_y[3];
    uint8_t fifo[64],head,count,highlow,cache,irq_pending,vdp_irq;
    uint8_t ext_data,ext_direction,keyboard;
    uint16_t key;
    uint8_t input[KR_PICO_INPUT_BYTES];
    PicoKeyboard kb;
    SPEAccessoryPort accessory;
    SPEMousePort mouse;
    SPEVoicePort voice;
} PicoState;
static PicoState s;
static CoperaChips *copera;
static uint8_t opl_part;
static int32_t copera_last[2];
void kr_pico_configure(unsigned profile) {
    kr_pico_profile=profile;
    if(!(profile&KR_PICO_COPERA)){copera_chips_free(copera);copera=NULL;}
}
static void copera_output(uint64_t tick,int16_t pl,int16_t pr,int16_t fl,int16_t fr) {
    unsigned pcm=(kega_debug_audio_mask&(UINT64_C(1)<<38))?0:kega_debug_audio_gain[38];
    unsigned fm=(kega_debug_audio_mask&(UINT64_C(1)<<39))?0:kega_debug_audio_gain[39];
    int l=((int)pl*4*(int)pcm+(int)fl/2*(int)fm)/100;
    int r=((int)pr*4*(int)pcm+(int)fr/2*(int)fm)/100;
    if(l>32767)l=32767;else if(l< -32768)l=-32768;
    if(r>32767)r=32767;else if(r< -32768)r=-32768;
    if(snd.blips[0] && (l!=copera_last[0] || r!=copera_last[1]))
        blip_add_delta(snd.blips[0],(unsigned)(tick-s.master_ticks),l-copera_last[0],r-copera_last[1]);
    copera_last[0]=l;copera_last[1]=r;
}
static unsigned clock_rate(void) { return vdp_pal ? 53203424u : 53693175u; }
static uint64_t pico_milliseconds(void) { return 1+(s.master_ticks+s.cycle)*1000/clock_rate(); }
#include "keyboard.inc"
static unsigned get16(const uint8_t *p) { return p[0]|((unsigned)p[1]<<8); }
static unsigned get32(const uint8_t *p) { return get16(p)|(get16(p+2)<<16); }
static unsigned pop(void) {
    unsigned v=s.fifo[s.head]; s.head=(s.head+1)&63; --s.count;
    if(s.count<16 && (s.control&0x4000))s.irq_pending=1;
    return v;
}
static void push(unsigned v) {
    if(s.count<64){s.fifo[(s.head+s.count)&63]=(uint8_t)v;++s.count;}
}
unsigned kr_pico_irq(unsigned vdp_level) {
    s.vdp_irq=(uint8_t)vdp_level;
    /* Pico routes the VDP horizontal interrupt to level 5 (PicoDrive ba2b97dc).
       Retain the logical VDP level so acknowledge/recompute do not feed it back. */
    unsigned routed = vdp_level == 4 ? 5 : vdp_level;
    if(copera)return copera_chips_irq_pending(copera) && routed<2 ? 2 : routed;
    return s.irq_pending && (s.control&0x4000) && routed<3 ? 3 : routed;
}
unsigned kr_pico_update_irq(unsigned mask) { return kr_pico_irq(s.vdp_irq | mask); }
int kr_pico_ack(unsigned level) {
    if(copera){if(level!=2)return 0;m68k_set_irq(s.vdp_irq);return 1;}
    if(level!=3)return 0;
    s.irq_pending=0; m68k_set_irq(s.vdp_irq); return 1;
}
/* One chip clock. The hardware continues even when audio delivery is disabled. */
static void decode_clock(void) {
    /* RESET is a held line, not a one-shot command. FIFO prefill is allowed
       while held, but no bytes may reach the ADPCM parser until release. */
    if(s.control&0x8000)return;
    if(s.delay){--s.delay;return;}
    for(unsigned transitions=0; transitions<8; ++transitions) {
        if(s.silence){--s.silence;s.sample=0;s.delay=255;return;}
        if(s.nibbles) {
            if(s.highlow) {if(!s.count)return;s.cache=(uint8_t)pop();}
            else s.cache<<=4;
            s.highlow=!s.highlow;
            unsigned nibble=s.cache>>4;
            s.sample=(int32_t)((uint32_t)s.sample+(uint32_t)step_deltas[s.step][nibble]);
            s.step+=state_deltas[nibble];
            if(s.step<0)s.step=0;else if(s.step>15)s.step=15;
            --s.nibbles;s.delay=s.rate-1;return;
        }
        if(!s.count)return;
        if(!s.decoder) {
            if(!s.fifo[s.head]){pop();continue;}
            s.decoder=1;
        }
        unsigned v=pop();
        if(s.decoder==2){s.nibbles=v+1;s.decoder=1;continue;}
        s.highlow=1;
        if(!v){s.decoder=0;continue;}
        switch(v>>6) {
        case 0:s.silence=(v&63)+1;break;
        case 1:s.rate=(v&63)+1;s.nibbles=256;break;
        case 2:s.rate=(v&63)+1;s.decoder=2;break;
        default:break; /* unused repeat command, as in the donor slave decoder */
        }
    }
}
/* 2nd order Butterworth at the fixed 320 kHz chip clock, Q24.
 * Coefficients generated once offline; neither host rate nor floating point
 * rounding can change the emulated FIFO/IRQ stream or savestate. */
static const int32_t coeff[4][3] = {
    {0,0,0}, /* bypass */
    /* PicoDrive approximation: 3 / 4.5 / 7.5 kHz (-3 dB). The published
       Sega-driver labels 6 / 12 / 16 kHz do not establish an analog response;
       see docs/pico-copera-accuracy.md before changing these coefficients. */
    {13968,32157582,-15436236},
    {30802,31460503,-14806494},
    {82259,30071241,-13623062},
};
static int filtered_output(void) {
    int64_t raw=(int64_t)s.sample*(8-(s.control&7))*4;
    int v=raw>16383?16383:raw< -16384?-16384:(int)raw;
    if(v>16383)v=16383;else if(v< -16384)v=-16384;
    const int32_t *c=coeff[(s.control>>6)&3];
    if(!c[0])return v;
    s.filter_x[0]=s.filter_x[1];s.filter_x[1]=s.filter_x[2];s.filter_x[2]=v;
    s.filter_y[0]=s.filter_y[1];s.filter_y[1]=s.filter_y[2];
    s.filter_y[2]=((s.filter_x[0]+2*s.filter_x[1]+s.filter_x[2])*c[0]+
        s.filter_y[0]*c[2]+s.filter_y[1]*c[1])/(1<<24);
    return (int)s.filter_y[2];
}
void kr_pico_sync(unsigned cycles) {
    if(cycles<=s.cycle)return;
    if(copera){copera_chips_run(copera,cycles-s.cycle);s.cycle=cycles;m68k_set_irq(s.vdp_irq);return;}
    const unsigned clock=clock_rate();
    while(s.cycle<cycles) {
        unsigned step=(unsigned)((clock-s.phase+319999)/320000);
        if(step>cycles-s.cycle)step=cycles-s.cycle;
        s.phase+=(uint64_t)step*320000;s.cycle+=step;
        if(s.phase>=clock) {
            s.phase-=clock; decode_clock();
            int output=filtered_output();
            unsigned gain=(kega_debug_audio_mask & (UINT64_C(1)<<38))?0:kega_debug_audio_gain[38];
            output=output*(int)gain/100;
            if(output!=s.last_output && snd.blips[0])
                blip_add_delta(snd.blips[0],s.cycle,output-s.last_output,output-s.last_output);
            s.last_output=output;
        }
    }
    m68k_set_irq(s.vdp_irq);
}
void kr_pico_audio_end(unsigned cycles) {
    kr_pico_sync(cycles);
    /* CPU accesses can overshoot the VDP boundary; preserve that carry. */
    s.cycle-=cycles;s.master_ticks+=cycles;
}
void kr_pico_end_frame(unsigned cycles) { kr_pico_sync(cycles); }
static void pico_pcm_reset(void) {
    s.head=s.count=s.highlow=s.cache=s.irq_pending=0;
    s.sample=s.step=0;s.delay=s.rate=s.nibbles=s.silence=s.decoder=0;
    memset(s.fifo,0,sizeof(s.fifo));
    memset(s.filter_x,0,sizeof(s.filter_x));memset(s.filter_y,0,sizeof(s.filter_y));
}
void kr_pico_reset(void) {
    memset(&s,0,sizeof(s));s.input[0]=1;
    s.input[4]=s.input[6]=0;s.input[5]=s.input[7]=0x80;
    s.keyboard=(kr_pico_profile>>8)&1;s.kb.active=s.keyboard;s.kb.has_caps_lock=1;
    spe_accessory_port_init(&s.accessory,(SPEAccessoryTransport)(kr_pico_profile&255));
    spe_mouse_port_init(&s.mouse,(kr_pico_profile>>9)&3);spe_voice_port_init(&s.voice);
    pico_current=0;opl_part=0;copera_last[0]=copera_last[1]=0;
    if(kr_pico_profile&KR_PICO_COPERA) {
        if(!copera)copera=copera_chips_init(clock_rate());
        else copera_chips_set_clocks(copera,clock_rate(),16934400,14318180);
        copera_chips_set_output(copera,copera_output);
    }
}
void kr_pico_input(const uint8_t *in) {
    if(!in || in[0]!=1 || !kr_pico_input_valid(in))return;
    unsigned page=in[1]<8?in[1]:pico_current;
    memcpy(s.input,in,KR_PICO_INPUT_BYTES);s.input[1]=page;pico_current=page;
    s.key=in[17]|((unsigned)in[18]<<8);s.keyboard=!!in[20] || !!((kr_pico_profile>>8)&1);
    s.kb.active=s.keyboard;if(in[17]!=0x58)s.kb.has_caps_lock=1;
    spe_accessory_port_set_input(&s.accessory,get32(in+8));
    spe_accessory_port_set_microphone(&s.accessory,in[2]&16);
    spe_mouse_port_input(&s.mouse,(int16_t)get16(in+12),(int16_t)get16(in+14),in[16],in[17],in[18],pico_milliseconds());
    copera_chips_input_noise(copera,in[2]&16);
    spe_voice_port_set_volume_active(&s.voice,in[2]&16);
    if(in[19]>0 && in[19]<=10)spe_voice_port_submit_word(&s.voice,in[19]-1);
}
static unsigned register_read(unsigned address) {
    unsigned x=get16(s.input+4),y=get16(s.input+6);
    if(!(s.input[2]&2)){x|=0x8000;y|=0x8000;}
    switch(address&0x1e) {
    case 0:return region_code==REGION_USA?0x60:region_code==REGION_EUROPE?0x20:region_code==REGION_JAPAN_PAL?0:0x40;
    case 2:return (~((s.input[3]&15)|((s.input[2]&8)?16:0)|((s.input[2]&1)?128:0)))&255;
    case 4:return x>>8;case 6:return x&255;case 8:return y>>8;case 10:return y&255;
    case 12:return pico_current==7?0x2a:(1u<<pico_current)-1;
    case 14:return copera?0:1;
    case 16:if(copera)return 0;return s.count>=63?0:63-s.count;
    case 18:if(copera)return 0;return (s.control&0x7fff)|((!s.count && !s.decoder && !s.nibbles && !s.silence)?0x8000:0);
    case 20:return (s.ext_data&s.ext_direction)|(0x7f&~s.ext_direction);
    case 22:return s.ext_direction;
    default:return 0;
    }
}
unsigned kr_pico_read16(unsigned a) {
    kr_pico_sync(m68k.cycles);return register_read(a);
}
unsigned kr_pico_read8(unsigned a) {
    if((a&0xffffe0)!=0x800000)return 0;
    unsigned v=kr_pico_read16(a);return (a&1)?v&255:v>>8;
}
void kr_pico_write16(unsigned a,unsigned v) {
    kr_pico_sync(m68k.cycles);
    if(copera && (a==0x800010 || a==0x800012))return;
    switch(a&0xffff) {
    case 0x10:push(v>>8);push(v);break;
    case 0x12:
        if((s.control^v)&0xc0){memset(s.filter_x,0,sizeof(s.filter_x));memset(s.filter_y,0,sizeof(s.filter_y));}
        s.control=v;
        if(v&0x8000)pico_pcm_reset();
        /* Unmasking an already-low FIFO must request the initial refill too.
           Waiting for pop() deadlocks drivers that start with an empty FIFO. */
        if(!(v&0x4000))s.irq_pending=0;
        else if(s.count<16)s.irq_pending=1;
        break;
    case 0x14:s.ext_data=v&127;break;case 0x16:s.ext_direction=v&127;break;
    }
    m68k_set_irq(s.vdp_irq);
}
void kr_pico_write8(unsigned a,unsigned v) {
    if(a==0x800015)s.ext_data=v&127;
    else if(a==0x800017)s.ext_direction=v&127;
}
static unsigned accessory_read8(unsigned a) {
    if(s.mouse.kind)return (a&1)?spe_mouse_port_read(&s.mouse):255;
    if(s.accessory.transport)return (a&1)?spe_accessory_port_read(&s.accessory):255;
    return PicoRead8_pico_kb(a);
}
static unsigned accessory_read16(unsigned a) {
    if(s.mouse.kind || s.accessory.transport)return 0xff00|accessory_read8(a|1);
    return PicoRead16_pico_kb(a);
}
static void accessory_write8(unsigned a,unsigned v) {
    if(s.mouse.kind){if(a&1)spe_mouse_port_write(&s.mouse,v);}
    else if(s.accessory.transport){if(a&1)spe_accessory_port_write(&s.accessory,v);}
    else PicoWrite8_pico_kb(a,v);
}
static void accessory_write16(unsigned a,unsigned v) {
    if(s.mouse.kind || s.accessory.transport)accessory_write8(a|1,v);
    else PicoWrite16_pico_kb(a,v);
}
static unsigned voice_read16(unsigned a){return spe_voice_port_read(&s.voice,a);}
static unsigned voice_read8(unsigned a){unsigned v=voice_read16(a&~1u);return (a&1)?v&255:v>>8;}
static void voice_write16(unsigned a,unsigned v){spe_voice_port_write(&s.voice,a,v);}
static void voice_write8(unsigned a,unsigned v){voice_write16(a&~1u,(a&1)?v:v<<8);}
static unsigned copera_read8(unsigned a) {
    if(!copera || (a&0xffff00)!=0xbff800)return 255;
    kr_pico_sync(m68k.cycles);unsigned v=255;
    switch(a&255){
    case 1:case 5:v=copera_chips_ymz_status_read(copera);break;
    case 3:case 7:v=copera_chips_ymz_data_read(copera,(a>>2)&1);break;
    case 0x24:case 0x28:v=copera_chips_opl_read(copera,0);break;
    }
    m68k_set_irq(s.vdp_irq);return v;
}
static void copera_write8(unsigned a,unsigned v) {
    if(!copera || (a&0xffff00)!=0xbff800)return;
    kr_pico_sync(m68k.cycles);
    switch(a&255){
    case 1:case 5:copera_chips_ymz_address_write(copera,v);break;
    case 3:case 7:copera_chips_ymz_data_write(copera,(a>>2)&1,v);break;
    case 0x24:opl_part=0;copera_chips_opl_write(copera,0,v);break;
    case 0x34:opl_part=2;copera_chips_opl_write(copera,2,v);break;
    case 0x28:copera_chips_opl_write(copera,opl_part|1,v);break;
    }
    m68k_set_irq(s.vdp_irq);
}
static unsigned copera_read16(unsigned a){return (copera_read8(a)<<8)|copera_read8(a+1);}
static void copera_write16(unsigned a,unsigned v){copera_write8(a,v>>8);copera_write8(a+1,v);}
void kr_pico_map(void) {
    if(copera) {
        m68k.memory_map[0xbf].read8=copera_read8;m68k.memory_map[0xbf].read16=copera_read16;
        m68k.memory_map[0xbf].write8=copera_write8;m68k.memory_map[0xbf].write16=copera_write16;
    }
    m68k.memory_map[0x80].read8=kr_pico_read8;m68k.memory_map[0x80].read16=kr_pico_read16;
    m68k.memory_map[0x80].write8=kr_pico_write8;m68k.memory_map[0x80].write16=kr_pico_write16;
    m68k.memory_map[0x20].read8=accessory_read8;m68k.memory_map[0x20].read16=accessory_read16;
    m68k.memory_map[0x20].write8=accessory_write8;m68k.memory_map[0x20].write16=accessory_write16;
    if(kr_pico_profile&(1u<<11)) {
        m68k.memory_map[0x30].read8=voice_read8;m68k.memory_map[0x30].read16=voice_read16;
        m68k.memory_map[0x30].write8=voice_write8;m68k.memory_map[0x30].write16=voice_write16;
    }
}

static void put(uint8_t **p,uint64_t v,unsigned n){while(n--){*(*p)++=v;v>>=8;}}
static uint64_t get(const uint8_t **p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=(uint64_t)*(*p)++<<(8*i);return v;}
void kr_pico_save(unsigned char *dst) {
    memset(dst,0,KR_PICO_STATE_BYTES);memcpy(dst,"KRPICO01",8);uint8_t *p=dst+8;
    if(copera){
        copera_chips_save(copera,dst+2048);
        uint8_t *extra=dst+2048+COPERA_STATE_BYTES;
        put(&extra,(uint32_t)copera_last[0],4);put(&extra,(uint32_t)copera_last[1],4);put(&extra,opl_part,1);
    }
    put(&p,kr_pico_profile,4);
    put(&p,(uint64_t)s.master_ticks,8);
    put(&p,(uint64_t)s.phase,8);
    put(&p,(uint64_t)s.cycle,8);
    put(&p,(uint64_t)s.control,8);
    put(&p,(uint64_t)s.delay,8);
    put(&p,(uint64_t)s.rate,8);
    put(&p,(uint64_t)s.nibbles,8);
    put(&p,(uint64_t)s.silence,8);
    put(&p,(uint64_t)s.decoder,8);
    put(&p,(uint64_t)s.sample,8);
    put(&p,(uint64_t)s.step,8);
    put(&p,(uint64_t)s.last_output,8);
    put(&p,(uint64_t)s.head,8);
    put(&p,(uint64_t)s.count,8);
    put(&p,(uint64_t)s.highlow,8);
    put(&p,(uint64_t)s.cache,8);
    put(&p,(uint64_t)s.irq_pending,8);
    put(&p,(uint64_t)s.vdp_irq,8);
    put(&p,(uint64_t)s.ext_data,8);
    put(&p,(uint64_t)s.ext_direction,8);
    put(&p,(uint64_t)s.keyboard,8);
    put(&p,(uint64_t)s.key,8);
    put(&p,(uint64_t)s.kb.i,8);
    put(&p,(uint64_t)s.kb.mode,8);
    put(&p,(uint64_t)s.kb.neg,8);
    put(&p,(uint64_t)s.kb.has_read,8);
    put(&p,(uint64_t)s.kb.caps_lock,8);
    put(&p,(uint64_t)s.kb.has_caps_lock,8);
    put(&p,(uint64_t)s.kb.mem,8);
    put(&p,(uint64_t)s.kb.start_time_keydown,8);
    put(&p,(uint64_t)s.kb.time_keydown,8);
    put(&p,(uint64_t)s.kb.key_state,8);
    put(&p,(uint64_t)s.kb.shift_state,8);
    put(&p,(uint64_t)s.kb.active,8);
    put(&p,(uint64_t)s.accessory.transport,8);
    put(&p,(uint64_t)s.accessory.pressed,8);
    put(&p,(uint64_t)s.accessory.dance_frame,8);
    put(&p,(uint64_t)s.accessory.rhythm_frame,8);
    put(&p,(uint64_t)s.accessory.rhythm_position,8);
    put(&p,(uint64_t)s.accessory.rhythm_latch_phase,8);
    put(&p,(uint64_t)s.accessory.rhythm_clock,8);
    put(&p,(uint64_t)s.accessory.select,8);
    put(&p,(uint64_t)s.accessory.dance_index,8);
    put(&p,(uint64_t)s.accessory.dance_sample,8);
    put(&p,(uint64_t)s.accessory.dance_low,8);
    put(&p,(uint64_t)s.accessory.dance_active,8);
    put(&p,(uint64_t)s.accessory.serial_index,8);
    put(&p,(uint64_t)s.accessory.serial_sample,8);
    put(&p,(uint64_t)s.accessory.serial_low,8);
    put(&p,(uint64_t)s.accessory.serial_data,8);
    put(&p,(uint64_t)s.accessory.serial_tx,8);
    put(&p,(uint64_t)s.accessory.serial_expect_command,8);
    put(&p,(uint64_t)s.accessory.serial_reply_valid,8);
    put(&p,(uint64_t)s.accessory.serial_reply,8);
    put(&p,(uint64_t)s.accessory.microphone_active,8);
    put(&p,(uint64_t)s.mouse.kind,8);
    put(&p,(uint64_t)s.mouse.phase,8);
    put(&p,(uint64_t)s.mouse.reply,8);
    put(&p,(uint64_t)s.mouse.length,8);
    put(&p,(uint64_t)s.mouse.buttons,8);
    put(&p,(uint64_t)s.mouse.key,8);
    put(&p,(uint64_t)s.mouse.shift,8);
    put(&p,(uint64_t)s.mouse.read,8);
    put(&p,(uint64_t)s.mouse.count,8);
    put(&p,(uint64_t)s.mouse.dx,8);
    put(&p,(uint64_t)s.mouse.dy,8);
    put(&p,(uint64_t)s.mouse.repeat_at,8);
    put(&p,(uint64_t)s.voice.enabled_word_mask,8);
    put(&p,(uint64_t)s.voice.last_result_word,8);
    put(&p,(uint64_t)s.voice.head,8);
    put(&p,(uint64_t)s.voice.count,8);
    put(&p,(uint64_t)s.voice.listening,8);
    put(&p,(uint64_t)s.voice.recognition_mode,8);
    put(&p,(uint64_t)s.voice.sensitivity,8);
    put(&p,(uint64_t)s.voice.volume_active,8);
    put(&p,(uint64_t)s.voice.have_result,8);
    put(&p,(uint64_t)s.voice.detail_index,8);
    put(&p,(uint64_t)s.voice.unsupported_commands,8);
    put(&p,(uint64_t)s.voice.dropped_responses,8);
    put(&p,(uint64_t)s.filter_x[0],8);
    put(&p,(uint64_t)s.filter_x[1],8);
    put(&p,(uint64_t)s.filter_x[2],8);
    put(&p,(uint64_t)s.filter_y[0],8);
    put(&p,(uint64_t)s.filter_y[1],8);
    put(&p,(uint64_t)s.filter_y[2],8);
    for(unsigned i=0;i<64;++i)put(&p,s.fifo[i],1);
    for(unsigned i=0;i<32;++i)put(&p,s.input[i],1);
    for(unsigned i=0;i<28;++i)put(&p,s.mouse.packet[i],1);
    for(unsigned i=0;i<64;++i)put(&p,s.mouse.queue[i],1);
    for(unsigned i=0;i<8;++i)put(&p,s.voice.responses[i],2);
}
int kr_pico_restore(const unsigned char *src) {
    if(memcmp(src,"KRPICO01",8))return 0;
    const uint8_t *p=src+8;PicoState next;memset(&next,0,sizeof(next));
    if(get(&p,4)!=kr_pico_profile)return 0;
    next.master_ticks=get(&p,8);
    next.phase=get(&p,8);
    next.cycle=get(&p,8);
    next.control=get(&p,8);
    next.delay=get(&p,8);
    next.rate=get(&p,8);
    next.nibbles=get(&p,8);
    next.silence=get(&p,8);
    next.decoder=get(&p,8);
    next.sample=get(&p,8);
    next.step=get(&p,8);
    next.last_output=get(&p,8);
    next.head=get(&p,8);
    next.count=get(&p,8);
    next.highlow=get(&p,8);
    next.cache=get(&p,8);
    next.irq_pending=get(&p,8);
    next.vdp_irq=get(&p,8);
    next.ext_data=get(&p,8);
    next.ext_direction=get(&p,8);
    next.keyboard=get(&p,8);
    next.key=get(&p,8);
    next.kb.i=get(&p,8);
    next.kb.mode=get(&p,8);
    next.kb.neg=get(&p,8);
    next.kb.has_read=get(&p,8);
    next.kb.caps_lock=get(&p,8);
    next.kb.has_caps_lock=get(&p,8);
    next.kb.mem=get(&p,8);
    next.kb.start_time_keydown=get(&p,8);
    next.kb.time_keydown=get(&p,8);
    next.kb.key_state=get(&p,8);
    next.kb.shift_state=get(&p,8);
    next.kb.active=get(&p,8);
    next.accessory.transport=get(&p,8);
    next.accessory.pressed=get(&p,8);
    next.accessory.dance_frame=get(&p,8);
    next.accessory.rhythm_frame=get(&p,8);
    next.accessory.rhythm_position=get(&p,8);
    next.accessory.rhythm_latch_phase=get(&p,8);
    next.accessory.rhythm_clock=get(&p,8);
    next.accessory.select=get(&p,8);
    next.accessory.dance_index=get(&p,8);
    next.accessory.dance_sample=get(&p,8);
    next.accessory.dance_low=get(&p,8);
    next.accessory.dance_active=get(&p,8);
    next.accessory.serial_index=get(&p,8);
    next.accessory.serial_sample=get(&p,8);
    next.accessory.serial_low=get(&p,8);
    next.accessory.serial_data=get(&p,8);
    next.accessory.serial_tx=get(&p,8);
    next.accessory.serial_expect_command=get(&p,8);
    next.accessory.serial_reply_valid=get(&p,8);
    next.accessory.serial_reply=get(&p,8);
    next.accessory.microphone_active=get(&p,8);
    next.mouse.kind=get(&p,8);
    next.mouse.phase=get(&p,8);
    next.mouse.reply=get(&p,8);
    next.mouse.length=get(&p,8);
    next.mouse.buttons=get(&p,8);
    next.mouse.key=get(&p,8);
    next.mouse.shift=get(&p,8);
    next.mouse.read=get(&p,8);
    next.mouse.count=get(&p,8);
    next.mouse.dx=get(&p,8);
    next.mouse.dy=get(&p,8);
    next.mouse.repeat_at=get(&p,8);
    next.voice.enabled_word_mask=get(&p,8);
    next.voice.last_result_word=get(&p,8);
    next.voice.head=get(&p,8);
    next.voice.count=get(&p,8);
    next.voice.listening=get(&p,8);
    next.voice.recognition_mode=get(&p,8);
    next.voice.sensitivity=get(&p,8);
    next.voice.volume_active=get(&p,8);
    next.voice.have_result=get(&p,8);
    next.voice.detail_index=get(&p,8);
    next.voice.unsupported_commands=get(&p,8);
    next.voice.dropped_responses=get(&p,8);
    next.filter_x[0]=get(&p,8);
    next.filter_x[1]=get(&p,8);
    next.filter_x[2]=get(&p,8);
    next.filter_y[0]=get(&p,8);
    next.filter_y[1]=get(&p,8);
    next.filter_y[2]=get(&p,8);
    for(unsigned i=0;i<64;++i)next.fifo[i]=get(&p,1);
    for(unsigned i=0;i<32;++i)next.input[i]=get(&p,1);
    for(unsigned i=0;i<28;++i)next.mouse.packet[i]=get(&p,1);
    for(unsigned i=0;i<64;++i)next.mouse.queue[i]=get(&p,1);
    for(unsigned i=0;i<8;++i)next.voice.responses[i]=get(&p,2);
    if(next.head>=64 || next.count>64 || next.step<0 || next.step>15 || next.decoder>2 ||
       next.phase>=clock_rate() || next.cycle>10000000 || next.input[1]>7 ||
       next.mouse.count>64 || next.mouse.read>=64 || next.voice.count>8 || next.voice.head>=8 ||
       next.accessory.transport>SPE_ACCESSORY_RHYTHM24 || next.control>65535 || next.delay>255 ||
       next.rate>64 || next.nibbles>256 || next.silence>64 || next.highlow>1 || next.vdp_irq>6 ||
       next.irq_pending>1 || next.kb.key_state>PKEY_UP || next.kb.shift_state>PSHIFT_UP ||
       next.mouse.kind>2 || next.mouse.length>28 ||
       next.master_ticks>UINT64_MAX/1000)return 0;
    for(unsigned i=0;i<3;++i)if(next.filter_x[i]<-16384 || next.filter_x[i]>16383 ||
        next.filter_y[i]<-65536 || next.filter_y[i]>65536)return 0;
    if(copera){
        const uint8_t *extra=src+2048+COPERA_STATE_BYTES;
        int32_t l=get(&extra,4),r=get(&extra,4);unsigned part=get(&extra,1);
        if(l< -32768 || l>32767 || r< -32768 || r>32767 || (part!=0&&part!=2))return 0;
        if(!copera_chips_load(copera,src+2048))return 0;
        copera_last[0]=l;copera_last[1]=r;opl_part=part;
    }
    s=next;pico_current=s.input[1];kr_pico_map();m68k_set_irq(s.vdp_irq);return 1;
}

RETRO_API unsigned retro_kegarefusion_pico_page(void) { return pico_current; }

unsigned kr_pico_peek(unsigned a) { return (a&0xffff00)==0xbff800?copera_chips_peek(copera,a&255):register_read(a); }
