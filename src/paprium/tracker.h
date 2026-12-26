/* DATENMEISTER module playback. The cartridge produces PCM and a mailbox
 * for the game's own Z80 driver. FM/PSG writes still go through the console. */
#include "bank.h"

static struct {
    uint8_t wave[4096], psg[2048], *samples;
    uint32_t length, address, wave_src, psg_src;
    uint32_t module_address[64];
    uint16_t module_size[64];
} pap_bank;

static uint32_t pap_long(const uint8_t *base, unsigned pos)
{
    return (uint32_t)base[pos+1]<<24 | (uint32_t)base[pos]<<16 |
           (uint32_t)base[pos+3]<<8 | base[pos+2];
}

static void pap_bank_clear(void)
{
    free(pap_bank.samples);
    memset(&pap_bank, 0, sizeof pap_bank);
}

static void pap_bank_load(void)
{
    unsigned addr = punchium_wave_ptr;
    if (pap_bank.samples && addr == pap_bank.address &&
        PAP.programs == pap_bank.wave_src && PAP.psg == pap_bank.psg_src) return;
    pap_bank_clear();
    if (addr >= cart.romsize || (addr & 1)) return;
    int saved = punchium_s.decoder_size;
    punchium_decoder_type(PAP.programs, pap_bank.wave, sizeof pap_bank.wave);
    punchium_decoder_type(PAP.psg, pap_bank.psg, sizeof pap_bank.psg);
    punchium_s.decoder_size = saved;
    pap_bank.samples = paprium_read_bank(cart.rom + addr, cart.romsize - addr, &pap_bank.length);
    pap_bank.address = addr;
    pap_bank.wave_src = PAP.programs;
    pap_bank.psg_src = PAP.psg;
}

static int pap_limit(int v, int maxval)
{
    return v < 0 ? 0 : v > maxval ? maxval : v;
}

#include "effects.h"

static int pap_mod(unsigned offset)
{
    return offset < (unsigned)PAP.length && offset < sizeof punchium_s.music_ram ?
        punchium_s.music_ram[offset ^ 1] : 0;
}

static uint32_t pap_dir(const uint8_t *d)
{
    return (uint32_t)d[0]<<24 | (uint32_t)d[1]<<16 | (unsigned)d[2]<<8 | d[3];
}

static void pap_emit(int n, int a, int b, int c, int d, int e)
{
    static const uint8_t cost[14]={0,0,0,0,22,0,11,4,9,5,45,4,5,5};
    int last=PAP.mix.last_msg;
    if (PAP.packet_len && last+n==PAP.packet_len && PAP.packet[last+1]==b) {
        int prev=PAP.packet[last];
        if ((a==7 && (prev==7 || prev==8)) || (a==8 && prev==8)) return;
        if ((prev==a && (a==4 || a==6 || a==9 || a==11)) || (prev==9 && a==6)) {
            PAP.packet_len=last;
            PAP.mix.cost-=cost[prev];
        }
    }
    if ((unsigned)PAP.packet_len+n>125) return;
    PAP.mix.last_msg=PAP.packet_len;
    PAP.mix.cost+=cost[a];
    const uint8_t msg[5] = {a,b,c,d,e};
    memcpy(PAP.packet + PAP.packet_len, msg, n);
    PAP.packet_len += n;
}

static void pap_program(int ch, int program)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
    program &= 255;
    v->program = program;
    if (ch < 6) {
        pap_emit(3,10,ch,program,0,0);
        fx->sent_level = -1;
        return;
    }
    const uint8_t *p = ch < 10 ? pap_bank.psg + program*8 : pap_bank.wave + program*16;
    for (int i=0; i<7; ++i) fx->env[i] = p[i^1];
    if (ch < 10) return;
    v->size = v->keyon = 0;
    if (!pap_bank.samples) return;
    const uint8_t *dir = pap_bank.samples + 16*p[8^1];
    unsigned start = pap_dir(dir), length = pap_dir(dir+4), loop = pap_dir(dir+8);
    if (start < 4096 || start >= pap_bank.length || length > pap_bank.length-start) return;
    v->start = start;
    v->size = length;
    v->loop = loop < length ? (int)loop : -1;
    v->type = dir[13] & 3;
    if (v->type==3) v->type=0;
    v->pitch=v->tick=v->ptr=0;
}

static int pap_hz(int note)
{
    /* Millihertz at octave zero. Round before fractional-note interpolation. */
    static const unsigned fundamental[] = {
        16352,17324,18354,19445,20602,21827,23125,24500,25957,27500,29135,30868
    };
    /* The cartridge lookup has two non-equal-temperament entries. */
    if (note==70) return 923;
    if (note==78) return 1570;
    return ((fundamental[note%12] << (note/12))+500)/1000;
}

static void pap_fm_level(int ch)
{
    PapEffects *fx = &PAP.fx[ch];
    punchium_voice_t *v = &punchium_s.music[ch];
    int attenuation=255-punchium_volume_table[255-(punchium_s.music_volume&255)];
    int gain = (v->volume * ((attenuation*((punchium_s.audio_flags&1) ? 195 : 225))>>8))>>8;
    if (fx->mute) gain = 0;
    int level=(v->volume*((punchium_s.music_volume*((punchium_s.audio_flags&1) ? 195 : 225))>>8))>>8;
    if (fx->mute) level=0;
    if (PAP.mix.cost+22<=152 && (level!=fx->sent_level || v->panning!=fx->sent_pan)) {
        pap_emit(4,4,ch,gain,v->panning,0);
        fx->sent_level = level;
        fx->sent_pan = v->panning;
    }
}

static void pap_pitch(int ch, int value, int strike)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
    if (strike && ch!=9 && PAP.crisis)
        value+=PAP.crisis*((int)(paprium_random()&15)-7)/4;
    if (fx->mute) return;
    int pitch = pap_limit(value, 0x5ff);
    int previous=v->pitch;
    v->pitch = pitch;
    if (strike || ch>=6) v->duration=65535;
    int note = pitch/16, frac = pitch%16;
    if (ch < 6) {
        static const int fnum[] = {644,681,722,765,810,858,910,964,1021,1081,1146,1214,1288};
        int i = note%12;
        int code = (note/12)*2048 + fnum[i] + (fnum[i+1]-fnum[i])/16*frac;
        if (punchium_s.audio_flags&4) code=pitch;
        pap_fm_level(ch);
        pap_emit(4,strike ? 6 : 9,ch,code>>8,code,0);
        if (strike) v->velocity=v->volume;
        v->keyon = 1;
        return;
    }
    int hz = pap_hz(note);
    hz += (pap_hz(note+1)-hz)*frac/16;
    if (ch < 10) {
        int period = ((punchium_s.audio_flags&2) ? 3579545 : 3546893)/(32*hz);
        if (ch == 9) {
            if (value < 5 || value > 7) return;
            period = 0xe4 + value - 5;
        }
        if ((punchium_s.audio_flags&4) && ch!=9) period=pitch;
        if (previous!=pitch) pap_emit(4,11,ch-6,period>>8,period,0);
    } else {
        v->tick = (hz*256/262) >> v->type;
        if (!v->tick) v->tick = 1;
    }
    if (strike) {
        v->ptr = v->count = 0;
        fx->ramp = 8;
        v->keyon = 1;
    }
}

static void pap_off(int ch, int hard)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    if (ch < 6) pap_emit(2,hard ? 8 : 7,ch,0,0,0);
    if (ch<6) {
        v->velocity=hard ? 0 : v->velocity/2;
        v->keyon=0;
    } else if (hard || (v->pitch && v->duration)) v->keyon=hard ? 7 : 6;
    v->duration=0;
}

static void pap_envelope(int ch)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    uint8_t *env = PAP.fx[ch].env;
    int scale = ch < 10 ? 1 : 6, peak = 256*scale - 1;
    switch (v->keyon) {
    case 0: v->velocity=0; return;
    case 1:
        v->velocity += env[0];
        if (!env[0] || env[0]==255 || v->velocity >= peak) {
            v->velocity = peak;
            if (env[0]) { v->keyon=2; v->count=0; }
        }
        break;
    case 2: case 4:
        if (++v->count >= scale * env[v->keyon-1]) {
            v->count = 0;
            ++v->keyon;
        }
        break;
    case 3:
        v->velocity -= env[2];
        if (v->velocity <= scale*env[6]) {
            v->velocity = scale*env[6];
            v->keyon = 4;
        }
        break;
    case 5: case 6: v->velocity -= env[v->keyon-1]; break;
    case 7: v->velocity = v->velocity/2 - 32; break;
    }
    if (v->velocity<=0 && v->keyon>=5) v->keyon=v->velocity=v->count=0;
}

static void pap_effects(int ch)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
    if (v->duration==1) pap_off(ch,0);
    else if (v->duration>1 && v->duration<65535) --v->duration;
    if (!v->pitch && fx->mode!=24) return;
    for (int j=0;j<3;j++) {
        PapSlide *s = &fx->slide[j];
        if (!s->delta || ++s->count < s->rate) continue;
        s->count = 0;
        if (!j) v->volume = pap_limit(v->volume+s->delta,255);
        if (j==1) pap_pitch(ch,v->pitch+s->delta,0);
        if (j==2) v->panning = pap_limit(v->panning+s->delta,255);
    }
    if (fx->arp && fx->restrike && fx->arp_time+2==fx->arp_period) pap_off(ch,1);
    if (fx->arp && ++fx->arp_time >= fx->arp_period) {
        int a = (fx->arp&15)*16, b = fx->arp&240;
        int delta = fx->arp_phase==0 ? a : fx->arp_phase==1 ? b-a : -b;
        fx->arp_phase = (fx->arp_phase+1)%3;
        fx->arp_time = 0;
        if (fx->restrike) pap_off(ch,1);
        pap_pitch(ch,v->pitch+delta,fx->restrike);
    }
    if (!fx->mode || ++fx->age < fx->period) return;
    fx->age = 0;
    if (fx->mode==24) {
        pap_pitch(ch,fx->amount,1);
        fx->mode=fx->arp_phase=0;
        return;
    }
    int change = fx->oscillate ? -fx->amount : fx->amount;
    fx->oscillate ^= 1;
    if (fx->mode <= 12) {
        int pitch = v->pitch + fx->amount*16;
        if (pitch < 0 || pitch >= 0x5ff) fx->mode = 0;
        else { pap_pitch(ch,pitch,1); fx->arp_phase=0; }
    } else if (fx->mode==13) pap_pitch(ch,v->pitch+change,0);
    else v->volume = pap_limit(v->volume-change,255);
}

static void pap_event(int ch, unsigned off)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
    int key = pap_mod(off);
    if (key==14 || key==15) {
        pap_off(ch,key==14);
        if (key==14) {
            /* The cartridge clears these effects on channel zero. */
            PAP.fx[0].arp=PAP.fx[0].slide[1].delta=0;
            if (PAP.fx[0].mode==13) PAP.fx[0].mode=0;
        }
    }
    for (int i=2;i<8;i+=2) {
        int op=pap_mod(off+i), x=pap_mod(off+i+1);
        int hi=x>>4, lo=x&15;
        switch (op) {
        case 1: v->volume = ch>=6 && ch<10 ? ((255-x)&240)+8 : punchium_volume_table[255-(ch<6 ? x/2 : x)]; fx->slide[0].delta=0; break;
        case 2: v->panning=x; break;
        case 3: case 4: case 19: fx->slide[0].delta=0; break;
        case 5: case 6: case 7: case 8: case 9: case 10:
            if (op>=9) fx->random_pan=0;
            fx->slide[(op-5)/2] = (PapSlide){hi,0,(op&1) ? -lo : lo};
            break;
        case 11: case 12: case 13: case 14:
            fx->mode=(op<=12 ? lo : x) ? op : 0;
            fx->period=hi;
            fx->amount=op==11 ? -lo : lo;
            fx->age=fx->oscillate=0;
            break;
        case 15: if (v->program != x) pap_program(ch,x); break;
        case 16: fx->scatter=lo; break;
        case 17: fx->fine=hi ? -lo : lo; break;
        case 18: fx->slide[2].delta=0; fx->random_pan=x; break;
        case 20: case 21:
            fx->arp=x; fx->restrike=op==20;
            fx->arp_period=fx->arp_time=fx->arp_phase=0;
            break;
        case 22: fx->arp_period=x; fx->arp_time=0; break;
        case 24: fx->mode=x ? 24 : 0; fx->period=x; fx->age=0; break;
        case 26: case 27: case 28: case 29:
            if (ch<6) pap_emit(4,13,ch,op-26,x,0);
            break;
        case 0x55: fx->sax=1; fx->mute=!PAP.sax; break;
        case 0xbb: v->flags=1; break;
        case 0xfa: PAP.swing=lo; break;
        case 0xfb:
            if (punchium_s.music_segment+1<pap_mod(8) && (!pap_mod(10) || x<pap_mod(10))) {
                PAP.mix.jump_order=punchium_s.music_segment+1;
                PAP.mix.jump_row=x;
            }
            break;
        case 0xfc:
            if (x+punchium_s.music_section<(pap_mod(10) ? pap_mod(10) : 256))
                PAP.mix.jump_row=x+punchium_s.music_section;
            break;
        case 0xfd: PAP.mix.jump_order=x<pap_mod(8) ? x : 0; PAP.mix.jump_row=0; break;
        case 0xfe: PAP.speed=x; break;
        }
    }
    if (ch<6) pap_fm_level(ch);
    if (key && key<=13) {
        PAP.fx[3].arp_phase=0;
        int pitch=(pap_mod(off+1)*12+key-1+PAP.transpose)*16 + fx->fine;
        fx->fine=0;
        if (fx->scatter) pitch+=(int)(paprium_random()%fx->scatter)-fx->scatter/2;
        if (fx->random_pan) v->panning=(paprium_random()&15)*16+8;
        if (fx->mode==24) fx->amount=pitch;
        else pap_pitch(ch,ch==9 ? key : pitch,1);
    } else if (fx->fine && v->pitch) {
        pap_pitch(ch,v->pitch+fx->fine,0);
        fx->fine=0;
    }
}

static void pap_stop(void)
{
    PAP.length = 0;
    PAP.reset_chips = 1;
    PAP.packet_len=PAP.mix.resume=PAP.mix.last_msg=0;
    PAP.mix.cost=5;
    PAP.mix.jump_order=PAP.mix.jump_row=-1;
    punchium_s.music_segment = -1;
    punchium_s.music_section = 0;
    memset(punchium_s.music,0,sizeof punchium_s.music);
    punchium_s.music_track=0;
}

/* Entries are signed, word-aligned displacements. Empty entries are
 * successful no-ops, distinct from an invalid index or address. */
static int pap_module_address(unsigned track, unsigned *out)
{
    unsigned base=punchium_music_ptr&~1u;
    if (!track || track>63 || base>=cart.romsize || cart.romsize-base<4*(track+1) ||
        track>cart.rom[base+2]+1u) return 0;
    int32_t delta=(int32_t)pap_long(cart.rom,base+track*4);
    int64_t src=(int64_t)base+delta/2*2;
    if (src<0 || src+2>=cart.romsize) return 0;
    *out=delta ? (unsigned)src : 0;
    return 1;
}

/* Measure the unpacked module length on first use. Derived, not saved. */
static unsigned pap_module_size(unsigned track)
{
    unsigned src;
    if (!pap_module_address(track,&src) || !src) return 0;
    if (pap_bank.module_address[track]!=src) {
        uint8_t buffer[sizeof punchium_s.music_ram];
        int saved=punchium_s.decoder_size;
        punchium_decoder_type(src,buffer,sizeof buffer);
        pap_bank.module_size[track]=punchium_s.decoder_size;
        pap_bank.module_address[track]=src;
        punchium_s.decoder_size=saved;
    }
    return pap_bank.module_size[track];
}

static void punchium_music(int data)
{
    unsigned track=data&63, src;
    if (!track) { pap_stop(); return; }
    if (!pap_module_address(track,&src) || !src) return;
    pap_stop();
    pap_bank_load();
    int saved = punchium_s.decoder_size;
    punchium_decoder_type(src,punchium_s.music_ram,sizeof punchium_s.music_ram);
    PAP.length = punchium_s.decoder_size;
    punchium_s.decoder_size = saved;
    if (pap_mod(0)!='W' || pap_mod(1)!='M' || pap_mod(2)!='M' || pap_mod(3)!='M' ||
        !pap_mod(8) || 216+52*pap_mod(8)>PAP.length) { PAP.length=0; return; }
    PAP.repeat = data&128;
    PAP.transpose=PAP.tempo=PAP.crisis=PAP.sax=PAP.mix.music.enabled=0;
    PAP.stop = PAP.next = PAP.swing = 0;
    PAP.speed = pap_mod(7);
    punchium_s.music_volume = PAP.target[0];
    PAP.pan[0] = PAP.pan_target[0];
    punchium_s.music_segment = punchium_s.music_section = punchium_s.audio_tick = 0;
    memset(PAP.fx,0,sizeof PAP.fx);
    for (int i=0;i<26;i++) {
        punchium_voice_t *v = punchium_s.music+i;
        v->volume = punchium_volume_table[255-pap_mod(16+i)];
        v->panning = pap_mod(94+i);
        v->program = -1;
        PAP.fx[i].sent_level = -1;
        if (i>=6) pap_program(i,pap_mod(42+i));
    }
    punchium_s.music_track=track;
}

static void pap_row(void)
{
    int rows=pap_mod(10) ? pap_mod(10) : 256;
    int order=punchium_s.music_segment, row=punchium_s.music_section;
    /* PCM first, then PSG, then FM. A program change can use almost a
     * third of the Z80 time available for one packet. Resume next tick
     * without replaying notes already dispatched. */
    for (int n=PAP.mix.resume;n<26;n++) {
        int i=n<16 ? n+10 : n<20 ? n-10 : n-20;
        unsigned entry=216+2*(i*pap_mod(8)+order);
        unsigned p=pap_mod(entry)*256+pap_mod(entry+1);
        unsigned event=pap_mod(p+row);
        unsigned offset=p+rows+event*8;
        if (event && offset+8<=(unsigned)PAP.length) {
            if (i<10) {
                int cost=i<6 ? 42 : 8;
                if (i<6) for (int j=2;j<8;j+=2) {
                    int op=pap_mod(offset+j);
                    if (op==15 && punchium_s.music[i].program!=pap_mod(offset+j+1)) cost+=45;
                    if (op>=26 && op<=29) cost+=5;
                }
                if (PAP.mix.cost+cost>152) {
                    PAP.mix.resume=n;
                    return;
                }
            }
            pap_event(i,offset);
        } else if (i<6) pap_fm_level(i);
    }
    PAP.mix.resume=0;
    if (PAP.mix.jump_row>=0) {
        punchium_s.music_section=PAP.mix.jump_row;
        if (PAP.mix.jump_order>=0) punchium_s.music_segment=PAP.mix.jump_order;
        PAP.mix.jump_order=PAP.mix.jump_row=-1;
        return;
    }
    if (++punchium_s.music_section<rows) return;
    punchium_s.music_section=0;
    if (++punchium_s.music_segment<pap_mod(8)) return;
    if (PAP.next) punchium_music(PAP.next);
    else if (PAP.repeat) punchium_s.music_segment=pap_mod(9)<pap_mod(8) ? pap_mod(9) : 0;
    else pap_stop();
}

static void pap_boombox(void)
{
    /* 4 header words followed by left/right readings for 26 voices.
     * The last 8 words are unused. The second meter feeds the sum. */
    uint16_t *out=(uint16_t *)(void *)(punchium_s.ram+0x1b90);
    out[0]=(uint8_t)punchium_s.music_track;
    out[1]=0;
    out[2]=PAP.length ? punchium_s.music_segment : 0;
    out[3]=punchium_s.music_section;
    for (int i=0;i<26;i++) {
        const punchium_voice_t *v=&punchium_s.music[i];
        for (int side=0;side<2;side++) {
            int value=v->velocity;
            if (i>=10) value=(value*pap_pan(v->volume,v->panning,side,0)/1536)*5/4;
            else if (i>=6) value=value*v->volume/256;
            out[4+2*i+side]=value;
            if (side) out[1]+=value;
        }
    }
    memset(out+56,0,16);
}

static void pap_fades(void)
{
    punchium_s.music_volume=pap_step(punchium_s.music_volume,PAP.target[0],PAP.fade[0]);
    punchium_s.sfx_volume=pap_step(punchium_s.sfx_volume,PAP.target[1],PAP.fade[1]);
    for (int j=0;j<2;j++) PAP.pan[j]=pap_step(PAP.pan[j],PAP.pan_target[j],PAP.fade[j]);
    if (PAP.stop && !punchium_s.music_volume) pap_stop();
    if (PAP.mix.boost_wait && !--PAP.mix.boost_wait) {
        if (PAP.boost<PAP.mix.boost_target) {
            PAP.boost+=4;
            PAP.mix.boost_wait=1;
        } else {
            if (PAP.mix.boost_target) PAP.mix.boost_target=0;
            else if (PAP.boost) PAP.boost--;
            if (PAP.boost) PAP.mix.boost_wait=4;
        }
    }
    pap_sfx_fade();
}

static void pap_ym_frame(void);

static void pap_tick(void)
{
    int ym=punchium_s.audio_flags&1, ntsc=punchium_s.audio_flags&2;
    /* Until the audio engine is ready a frame request only flushes
     * PSG levels and the Z80 packet. It must not change the rate phase. */
    int ready=PAP.initialized;
    if (ready && ++PAP.tick60>=(ntsc ? 6 : 5)) PAP.tick60=0;
    int start=PAP.reset_chips;
    if (start) {
        for (int i=0;i<6;i++) pap_emit(2,8,i,0,0,0);
        PAP.reset_chips=0;
    }
    /* The driver receives the previous tick's PSG envelope even on
     * the sixth NTSC frame, when the 50 Hz sequencer does not advance. */
    int vol[4];
    for (int i=0;i<4;i++) {
        punchium_voice_t *v=&punchium_s.music[6+i];
        int master=(ym ? 256 : 268)*punchium_s.music_volume/256;
        vol[i]=v->keyon ? pap_limit((v->velocity*v->volume/256)*master/256,255) : 0;
    }
    pap_emit(5,12,vol[0],vol[1],vol[2],vol[3]);
    if (ready && (!ntsc || PAP.tick60)) {
        if (PAP.length && !start) {
            for (int i=0;i<26;i++) pap_effects(i);
            int ticks=PAP.speed+PAP.tempo+((punchium_s.music_section&1) ? PAP.swing : 0);
            ++punchium_s.audio_tick;
            if (PAP.mix.resume || punchium_s.audio_tick>=ticks) {
                if (!PAP.mix.resume) punchium_s.audio_tick=0;
                pap_row();
            }
        }
        for (int i=6;i<10;i++) pap_envelope(i);
        pap_fades();
    }
    pap_boombox();
    uint8_t *ram=punchium_s.ram+0x1800;
    ram[1]=1;
    ram[0]=(ym ? 128 : 0) | (ntsc ? 64 : 0) | (PAP.length ? 32 : 0);
    for (int i=0;i<PAP.packet_len;i++) ram[2+(i^1)]=PAP.packet[i];
    ram[2+(PAP.packet_len^1)]=0;
    if (PAP.packet_len<125) ram[2+((PAP.packet_len+1)^1)]=0;
    PAP.mix.packet_ready=1;
    PAP.packet_len=PAP.mix.last_msg=0;
    PAP.mix.cost=5;
    if (ym) {
        int n=ntsc ? 266 : 320;
        for (int i=0;i<n;i++) ram[128+(i^1)]=i<PAP.dac_count ? PAP.dac[i] : 128;
        PAP.dac_count=0;
        pap_ym_frame();
    }
}

static void pap_wave_block(PapPair *bus, int ym)
{
    if (!pap_bank.samples) return;
    for (int i=10;i<26;i++) {
        punchium_voice_t *v=&punchium_s.music[i];
        PapEffects *fx=&PAP.fx[i];
        pap_envelope(i);
        if (!v->keyon || !v->size || !v->velocity || fx->mute) {
            fx->last_l=fx->last_r=0;
            continue;
        }
        if (v->start<4096 || (unsigned)v->start>=pap_bank.length ||
            (unsigned)v->size>pap_bank.length-v->start || v->loop>=v->size ||
            (unsigned)v->ptr>(unsigned)v->size*256 || (unsigned)v->tick>65535) {
            v->keyon=0;
            continue;
        }
        int gain[2];
        int boost=v->flags ? PAP.boost : PAP.boost/2;
        int env=punchium_volume_table[pap_limit(v->velocity/6,255)];
        for (int side=0;side<2;side++) {
            int master=pap_pan(punchium_s.music_volume,PAP.pan[0],side,0);
            master=(master*(256+boost)/256)*(ym ? 256 : 269)/256;
            int voice=pap_pan(v->volume,v->panning,side,0)*env/256;
            gain[side]=master*voice/256*6;
        }
        if (ym) gain[0]=gain[1]=(gain[0]+gain[1])/2;
        const int8_t *wave=(const int8_t *)pap_bank.samples+v->start;
        int last_l=0,last_r=0;
        for (int j=0;j<160;j++) {
            v->ptr+=v->tick;
            if (v->ptr/256>=v->size) {
                if (v->loop<0) {
                    v->keyon=v->velocity=0;
                    if (ym) last_l=last_r=0;
                    break;
                }
                v->ptr=v->loop*256;
            }
            int x=wave[v->ptr/256];
            last_l=x*gain[0]/256;
            last_r=x*gain[1]/256;
            bus[j].l+=last_l;
            bus[j].r+=last_r;
        }
        for (int j=0;j<8 && fx->ramp>0;j++,fx->ramp--) {
            bus[j].l+=fx->last_l*fx->ramp/8;
            bus[j].r+=fx->last_r*fx->ramp/8;
        }
        fx->last_l=last_l;
        fx->last_r=last_r;
    }
}
