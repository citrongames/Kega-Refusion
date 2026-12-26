/* DATENMEISTER module playback. The cartridge produces PCM and a mailbox
 * for the game's own Z80 driver. FM/PSG writes still go through the console. */
#include "bank.h"

static struct {
    uint8_t wave[4096], psg[2048], *samples;
    uint32_t length, address, wave_src, psg_src;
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
    if ((unsigned)PAP.packet_len > sizeof PAP.packet - n) return;
    const uint8_t msg[5] = {a,b,c,d,e};
    memcpy(PAP.packet + PAP.packet_len, msg, n);
    PAP.packet_len += n;
}

static void pap_program(int ch, int program)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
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
}

static int pap_hz(int note)
{
    /* Millihertz at octave zero. Round before fractional-note interpolation. */
    static const unsigned fundamental[] = {
        16352,17324,18354,19445,20602,21827,23125,24500,25957,27500,29135,30868
    };
    return ((fundamental[note%12] << (note/12))+500)/1000;
}

static void pap_fm_level(int ch)
{
    PapEffects *fx = &PAP.fx[ch];
    punchium_voice_t *v = &punchium_s.music[ch];
    int attenuation=255-punchium_volume_table[255-punchium_s.music_volume];
    int gain = (v->volume * ((attenuation*((punchium_s.audio_flags&1) ? 195 : 225))>>8))>>8;
    if (fx->mute) gain = 0;
    if (gain != fx->sent_level || v->panning != fx->sent_pan) {
        pap_emit(4,4,ch,gain,v->panning,0);
        fx->sent_level = gain;
        fx->sent_pan = v->panning;
    }
}

static void pap_pitch(int ch, int value, int strike)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
    if (fx->mute) return;
    int pitch = pap_limit(value, 0x5ff);
    v->pitch = pitch;
    int note = pitch/16, frac = pitch%16;
    if (ch < 6) {
        static const int fnum[] = {644,681,722,765,810,858,910,964,1021,1081,1146,1214,1288};
        int i = note%12;
        int code = (note/12)*2048 + fnum[i] + (fnum[i+1]-fnum[i])/16*frac;
        pap_fm_level(ch);
        pap_emit(4,strike ? 6 : 9,ch,code>>8,code,0);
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
        pap_emit(4,11,ch-6,period>>8,period,0);
    } else {
        v->tick = (hz*256/262) >> v->type;
        if (!v->tick) v->tick = 1;
    }
    if (strike) {
        v->ptr = v->count = v->velocity = 0;
        fx->ramp = 8;
        v->keyon = 1;
    }
}

static void pap_off(int ch, int hard)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    if (ch < 6) pap_emit(2,hard ? 8 : 7,ch,0,0,0);
    v->keyon = ch < 6 ? 0 : hard ? 7 : 6;
}

static void pap_envelope(int ch)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    uint8_t *env = PAP.fx[ch].env;
    int scale = ch < 10 ? 1 : 6, peak = 256*scale - 1;
    switch (v->keyon) {
    case 1:
        v->velocity += env[0];
        if (!env[0] || env[0]==255 || v->velocity >= peak) {
            v->velocity = peak;
            if (env[0]) v->keyon = 2;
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
    case 7: v->velocity = v->velocity/2 - 32*scale; break;
    }
    if (v->velocity <= 0) v->keyon = v->velocity = 0;
}

static void pap_effects(int ch)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
    if (!v->keyon) return;
    for (int j=0;j<3;j++) {
        PapSlide *s = &fx->slide[j];
        if (!s->delta || ++s->count < s->rate) continue;
        s->count = 0;
        if (!j) v->volume = pap_limit(v->volume+s->delta,255);
        if (j==1) pap_pitch(ch,v->pitch+s->delta,0);
        if (j==2) v->panning = pap_limit(v->panning+s->delta,255);
    }
    if (fx->arp && ++fx->arp_time >= fx->arp_period) {
        int a = (fx->arp&15)*16, b = fx->arp&240;
        int delta = fx->arp_phase==0 ? a : fx->arp_phase==1 ? b-a : -b;
        fx->arp_phase = (fx->arp_phase+1)%3;
        fx->arp_time = 0;
        pap_pitch(ch,v->pitch+delta,fx->restrike);
    }
    if (!fx->mode || ++fx->age < fx->period) return;
    fx->age = 0;
    int change = fx->oscillate ? -fx->amount : fx->amount;
    fx->oscillate ^= 1;
    if (fx->mode <= 12) {
        int pitch = v->pitch + fx->amount*16;
        if (pitch < 0 || pitch >= 0x5ff) fx->mode = 0;
        else pap_pitch(ch,pitch,1);
    } else if (fx->mode==13) pap_pitch(ch,v->pitch+change,0);
    else v->volume = pap_limit(v->volume+change,255);
}

static void pap_event(int ch, unsigned off)
{
    punchium_voice_t *v = &punchium_s.music[ch];
    PapEffects *fx = &PAP.fx[ch];
    int key = pap_mod(off);
    for (int i=2;i<8;i+=2) {
        int op=pap_mod(off+i), x=pap_mod(off+i+1);
        int hi=x>>4, lo=x&15;
        switch (op) {
        case 1: v->volume = ch>=6 && ch<10 ? ((255-x)&240)+8 : punchium_volume_table[255-(ch<6 ? x/2 : x)]; fx->slide[0].delta=0; break;
        case 2: v->panning=x; break;
        case 5: case 6: case 7: case 8: case 9: case 10:
            fx->slide[(op-5)/2] = (PapSlide){hi,0,(op&1) ? -lo : lo};
            break;
        case 11: case 12: case 13: case 14:
            fx->mode=x ? op : 0;
            fx->period=hi;
            fx->amount=op==11 ? -lo : lo;
            fx->age=fx->oscillate=0;
            break;
        case 15: if (v->program != x) pap_program(ch,x); break;
        case 16: fx->scatter=lo; break;
        case 17: fx->fine=hi ? -lo : lo; break;
        case 18: fx->random_pan=x; break;
        case 20: case 21:
            fx->arp=x; fx->restrike=op==20;
            fx->arp_period=fx->arp_time=fx->arp_phase=0;
            break;
        case 22: fx->arp_period=x; break;
        case 26: case 27: case 28: case 29:
            if (ch<6) pap_emit(4,13,ch,op-26,x,0);
            break;
        case 0x55: fx->sax=1; fx->mute=!PAP.sax; break;
        case 0xbb: v->flags=x; break;
        case 0xfa: PAP.swing=lo; break;
        case 0xfe: PAP.speed=x; break;
        }
    }
    if (key==14 || key==15) pap_off(ch,key==14);
    else if (key && key<=12) {
        int pitch=(pap_mod(off+1)*12+key-1+PAP.transpose)*16 + fx->fine;
        fx->fine=0;
        if (fx->scatter) pitch+=(int)(paprium_random()%fx->scatter)-fx->scatter/2;
        if (PAP.crisis) pitch+=PAP.crisis*((int)(paprium_random()&15)-7)/4;
        if (fx->random_pan) v->panning=paprium_random()&255;
        pap_pitch(ch,ch==9 ? key : pitch,1);
    }
}

static void pap_stop(void)
{
    PAP.length = 0;
    PAP.reset_chips = 1;
    PAP.packet_len = 0;
    punchium_s.music_segment = -1;
    memset(punchium_s.music,0,sizeof punchium_s.music);
    punchium_s.music_track=0;
}

static void punchium_music(int data)
{
    unsigned track = data & 63, table = punchium_music_ptr;
    if (!track) { pap_stop(); return; }
    if (track > 62 || table >= cart.romsize || cart.romsize-table < 4*(track+1)) return;
    unsigned offset = pap_long(cart.rom,table+track*4);
    if (!offset || offset>=cart.romsize-table) return;
    pap_stop();
    pap_bank_load();
    int saved = punchium_s.decoder_size;
    punchium_decoder_type(table+offset,punchium_s.music_ram,sizeof punchium_s.music_ram);
    PAP.length = punchium_s.decoder_size;
    punchium_s.decoder_size = saved;
    if (pap_mod(0)!='W' || pap_mod(1)!='M' || pap_mod(2)!='M' || pap_mod(3)!='M' ||
        !pap_mod(8) || 216+52*pap_mod(8)>PAP.length) { PAP.length=0; return; }
    PAP.repeat = data&128;
    PAP.stop = PAP.next = PAP.swing = PAP.block = 0;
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
    unsigned rows = pap_mod(10) ? pap_mod(10) : 256;
    int order = punchium_s.music_segment, row = punchium_s.music_section;
    for (int i=0;i<26;i++) {
        int entry = 216+2*(i*pap_mod(8)+order);
        unsigned p = pap_mod(entry)*256+pap_mod(entry+1);
        unsigned event = pap_mod(p+row);
        unsigned offset = p+rows+event*8;
        if (event && offset+8 <= (unsigned)PAP.length) pap_event(i,offset);
    }
    if (++punchium_s.music_section < (int)rows) return;
    punchium_s.music_section=0;
    if (++punchium_s.music_segment < pap_mod(8)) return;
    if (PAP.next) punchium_music(PAP.next);
    else if (PAP.repeat) punchium_s.music_segment = pap_mod(9)<pap_mod(8) ? pap_mod(9) : 0;
    else pap_stop();
}

static int pap_fade(int current, int target, int speed)
{
    if (!speed || abs(target-current)<=speed) return target;
    return current + (target>current ? speed : -speed);
}

static void pap_tick(void)
{
    if (PAP.reset_chips) {
        for (int i=0;i<6;i++) pap_emit(2,8,i,0,0,0);
        pap_emit(5,12,0,0,0,0);
        PAP.reset_chips=0;
    } else if (!(punchium_s.audio_flags&2) || ++PAP.tick60 < 6) {
        punchium_s.music_volume = pap_fade(punchium_s.music_volume,PAP.target[0],PAP.fade[0]);
        punchium_s.sfx_volume = pap_fade(punchium_s.sfx_volume,PAP.target[1],PAP.fade[1]);
        for (int j=0;j<2;j++) PAP.pan[j]=pap_fade(PAP.pan[j],PAP.pan_target[j],PAP.fade[j]);
        if (PAP.stop && !punchium_s.music_volume) pap_stop();
        if (PAP.length) {
            for (int i=0;i<26;i++) pap_effects(i);
            int ticks = PAP.speed+PAP.tempo+((punchium_s.music_section&1) ? PAP.swing : 0);
            if (++punchium_s.audio_tick>=ticks) {
                punchium_s.audio_tick=0;
                pap_row();
            }
            for (int i=0;i<6;i++) pap_fm_level(i);
            int vol[4];
            for (int i=0;i<4;i++) {
                punchium_voice_t *v = &punchium_s.music[6+i];
                pap_envelope(6+i);
                vol[i]=v->velocity*v->volume*punchium_s.music_volume/65536;
            }
            pap_emit(5,12,vol[0],vol[1],vol[2],vol[3]);
        }
    } else PAP.tick60=0;

    uint8_t *ram = punchium_s.ram+0x1800;
    ram[1] = 1;
    ram[0] = ((punchium_s.audio_flags&1) ? 128 : 0)
           | ((punchium_s.audio_flags&2) ? 64 : 0) | (PAP.length ? 32 : 0);
    /* Never split a driver message at the end of the mailbox. */
    int bytes=0;
    while (bytes < PAP.packet_len) {
        int op=PAP.packet[bytes];
        int n=(op==7 || op==8) ? 2 : op==10 ? 3 : op==12 ? 5 : 4;
        if (bytes+n>126 || bytes+n>PAP.packet_len) break;
        bytes+=n;
    }
    for (int i=0;i<bytes;i++) ram[2+(i^1)]=PAP.packet[i];
    ram[2+(bytes^1)]=ram[2+((bytes+1)^1)]=0;
    PAP.packet_len-=bytes;
    memmove(PAP.packet,PAP.packet+bytes,PAP.packet_len);
    if (punchium_s.audio_flags&1) {
        for (int i=0;i<320;i++) ram[128+(i^1)] = i<PAP.dac_count ? PAP.dac[i] : 128;
        PAP.dac_count=0;
    }
}

static void pap_pcm(int *left, int *right)
{
    int l=0,r=0;
    if (!PAP.length || !pap_bank.samples) return;
    for (int i=10;i<26;i++) {
        punchium_voice_t *v=&punchium_s.music[i];
        if (!v->keyon || !v->size) continue;
        if (!PAP.block) pap_envelope(i);
        if (!v->keyon) continue;
        if (v->start<4096 || (unsigned)v->start>=pap_bank.length ||
            (unsigned)v->size>pap_bank.length-v->start || v->loop>=v->size ||
            (unsigned)v->ptr>(unsigned)v->size*256 || (unsigned)v->tick>65535) {
            v->keyon=0;
            continue;
        }
        v->ptr += v->tick;
        if (v->ptr/256 >= v->size) {
            if (v->loop<0) { v->keyon=0; continue; }
            v->ptr=v->loop*256;
        }
        PapEffects *fx=&PAP.fx[i];
        int sample=(int8_t)pap_bank.samples[v->start+v->ptr/256];
        int level=sample*v->velocity*v->volume/(6*256*4);
        if (fx->mute) level=0;
        if (v->flags && PAP.boost) level+=level/2;
        int a=level*pap_limit(256-v->panning,128)/128;
        int b=level*pap_limit(v->panning,128)/128;
        if (fx->ramp) {
            a+=fx->last_l*fx->ramp/8;
            b+=fx->last_r*fx->ramp/8;
            --fx->ramp;
        } else {
            fx->last_l=a;
            fx->last_r=b;
        }
        l+=a; r+=b;
    }
    PAP.block=(PAP.block+1)%160;
    if (kega_debug_audio_mask & (UINT64_C(1)<<37)) return;
    int gain = punchium_s.music_volume*kega_debug_audio_gain[37];
    *left += (int)((int64_t)l*gain/25600);
    *right += (int)((int64_t)r*gain/25600);
}
