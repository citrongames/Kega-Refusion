/* Cartridge sound effects. Source positions refer to uncompressed sample
 * codes, independent of the playback rate. All time here is emulated. */
static int pap_step(int now, int target, int speed)
{
    if (!speed || abs(target-now)<=speed) return target;
    return now+(target>now ? speed : -speed);
}

static int pap_pan(int level, unsigned pan, int right, int sfx)
{
    /* The music and effects buses have different centre attenuation. */
    unsigned x = (pan&255) ^ (right ? 255 : 0);
    int weight;
    if (x<=1) weight=255;
    else if (x<128) weight=(sfx ? 225 : 193) + ((127-x) >> (sfx ? 2 : 3));
    else weight=(sfx ? 224 : 192)*(256-x)/128;
    if (x==255) weight=0;
    return ((level&511)*weight)>>8;
}

static int pap_sfx_level(unsigned raw)
{
    raw &= 511;
    return raw < 256 ? (punchium_volume_table[raw]+raw)/2 : raw-1;
}

static void pap_sfx_gains(PapSound *s)
{
    s->gain[0]=pap_pan(s->level,s->pan,0,1);
    s->gain[1]=pap_pan(s->level,s->pan,1,1);
}

static void pap_sfx_fade(void)
{
    PAP.mix.parity ^= 1;
    for (int i=0;i<8;i++) {
        PapSound *s=&punchium_s.effects[i];
        if (!s->id) continue;
        if (s->repeats && ++s->retrigger>=2) {
            --s->repeats;
            s->retrigger=s->pos=0;
        }
        if ((i&1)!=PAP.mix.parity) continue;
        if (s->level==s->target && s->pan==s->target_pan) continue;
        s->level=pap_step(s->level,s->target,s->step);
        s->pan=pap_step(s->pan,s->target_pan,s->step);
        if (!s->level && s->stop) s->id=0;
        pap_sfx_gains(s);
    }
}

static PapSound *pap_channel(unsigned mask, int allocate)
{
    PapSound *best=NULL;
    int score=-1;
    for (int i=0;i<8;i++) {
        if (!(mask&(1u<<i))) continue;
        PapSound *s=&punchium_s.effects[i];
        if (!allocate || !s->id) return s;
        /* Prefer the quieter channel, then the one closest to its end. */
        int rank=16*(512-s->level)+(int)((uint64_t)s->pos*128/(s->samples+1ull));
        if (rank>score) { best=s; score=rank; }
    }
    return best;
}

static void pap_sfx_control(unsigned mask, int stop, int args)
{
    PapSound *s=pap_channel(mask,0);
    if (!s || !s->id) return;
    if (stop) {
        s->step=args ? pap_arg(0)&255 : 0;
        s->stop=1;
        s->target=0;
        if (!s->step || !s->level) s->id=0;
    } else {
        /* D3 changes a playing channel. Only D1 may turn on looping. */
        s->target=pap_sfx_level(pap_arg(0));
        s->target_pan=pap_arg(1)&255;
        s->step=pap_arg(2)&255;
        if (!s->step) {
            s->level=s->target;
            s->pan=s->target_pan;
            pap_sfx_gains(s);
        }
    }
}

static void pap_sfx_play(unsigned id, int args)
{
    unsigned bank=punchium_sfx_ptr;
    id &= 127;
    if (!id || bank>=cart.romsize || cart.romsize-bank<8*(id+1)) return;
    const uint8_t *p=cart.rom+bank+8*id;
    unsigned src=pap_long(p,0), info=pap_long(p,4);
    unsigned samples=info&0xffffff, depth=(info>>24)&3, rate=(info>>28)&7;
    if ((depth!=1 && depth!=2) || !rate || rate>5 || !samples ||
        src>=cart.romsize-bank || (samples+depth-1)/depth>cart.romsize-bank-src) return;
    int flags=args ? pap_arg(3) : 0;
    unsigned mask=args ? pap_arg(0) : 255;
    int pan=args ? pap_arg(2)&255 : 128;
    int level=args ? pap_sfx_level(pap_arg(1)) : 255;
    if ((flags&0x100) && rate<5) {
        rate++;
        unsigned trim=rate==5 ? 8 : 4;
        if (samples<=trim) return;
        samples-=trim;
    }

    /* Stereo spread starts one side at a whole-word boundary slightly
     * ahead of the other. The echo voice is delayed and low-pass filtered. */
    int stereo=!(punchium_s.audio_flags&1);
    int echo=stereo && (flags&0x4000);
    int spread=stereo && !echo && (flags&0x2000) && pan!=128;
    int lead=(rate==1 && depth==1) ? 14 : rate==3 ? 6 : 16/(int)rate;
    lead-=lead%(2*depth);
    if ((unsigned)lead>=samples || !lead) spread=0;
    for (int second=0;second<=!!(echo||spread);second++) {
        PapSound *s=pap_channel(mask,1);
        if (!s) return;
        memset(s,0,sizeof *s);
        s->id=id;
        s->start=src;
        s->depth=depth;
        s->rate=rate;
        s->loop=!!(flags&0x8000);
        s->repeats=(flags>>10&3)*2;
        s->delay=flags&255;
        s->filter=rate/2+(rate>=3);
        if ((flags&0x1000) || (echo && second)) s->filter+=2;
        if (echo && second) {
            unsigned r=paprium_random();
            pan=((pan<128 || (pan==128 && !(r&1))) ? 160 : 32)+(r&63);
            s->delay+=48+8*((r>>1)&3);
            level/=3;
        }
        s->level=s->target=level;
        s->pan=s->target_pan=pan;
        s->samples=rate==3 ? samples*5/2 : samples*rate;
        pap_sfx_gains(s);
        if (spread) {
            int side=pan>=128;
            if (second) {
                s->gain[!side]=s->gain[side]/2;
                s->gain[side]=0;
                s->filter++;
            } else {
                s->gain[!side]=0;
                s->pos=rate==3 ? lead*5/2 : lead*rate;
            }
        }
    }
}

/* The bank contains amplitude codes, not linear PCM. For magnitude m
 * (0..126), expand by ceil(32768 exp(-m/32)) - floor(4.72 m).
 * Two centre codes are silent. Use the same law at 16-code intervals
 * for the 4-bit format, with a different scale and symmetric zero. */
static int16_t pap_expand[256], pap_nibble[16], pap_curve[2464];

static void pap_tables_init(void)
{
    if (pap_expand[255]) return;
    int x[128];
    for (int i=0;i<128;i++) {
        int distance=127-i;
        x[i]=i ? pap_limit((int)ceil(32768.0*exp(-distance/32.0))-472*distance/100,32767) : 0;
        int amp=x[i]*10/426*11/10;
        pap_expand[128+i]=amp;
        pap_expand[127-i]=-amp;
    }
    for (int i=0;i<=7;i++) {
        int amp=x[i*16]*3/2*10/426*11/10;
        pap_nibble[8+i]=amp;
        pap_nibble[8-i]=-amp;
    }
    pap_nibble[0]=pap_nibble[1];
    /* Quantize once at cartridge start. The audio path is integer-only. */
    for (int i=0;i<2464;i++) {
        int v=2*i+1;
        if (v>1024) v=1024+(int)(1024*tanh((v-1024)/1024.0));
        pap_curve[i]=v*61/64;
    }
}

static void pap_effect_block(PapPair *bus, int ym)
{
    unsigned base=punchium_sfx_ptr;
    if (base>=cart.romsize) return;
    int master[2];
    for (int side=0;side<2;side++)
        master[side]=pap_pan(punchium_s.sfx_volume,PAP.pan[1],side,1)*(ym ? 455 : 256)/256;
    for (int i=0;i<8;i++) {
        PapSound *s=&punchium_s.effects[i];
        if (!s->id) continue;
        if (s->delay>0) { --s->delay; continue; }
        if ((unsigned)s->rate-1>=5 || (s->depth!=1 && s->depth!=2) ||
            s->start>=cart.romsize-base || s->pos>=s->samples) { s->id=0; continue; }
        int a=master[0]*s->gain[0]/256, b=master[1]*s->gain[1]/256;
        if (ym) a=b=(a+b)/2;
        int weight=s->filter==5 ? 7 : pap_limit(s->filter,4);
        for (int j=0;j<80 && s->pos<s->samples;j++,s->pos++) {
            /* 9.6 kHz alternates three and two samples on the 24 kHz bus. */
            unsigned code=s->rate==3 ? s->pos*2/5 : s->pos/s->rate;
            unsigned offset=code/s->depth;
            if (offset>=cart.romsize-base-s->start) { s->id=0; break; }
            unsigned packed=cart.rom[(base+s->start+offset)^1];
            int x=s->depth==1 ? pap_expand[packed] :
                pap_nibble[(code&1) ? packed&15 : packed>>4];
            s->history=(x+weight*s->history)/(weight+1);
            bus[j].l+=s->history*a/256;
            bus[j].r+=s->history*b/256;
        }
        if (s->pos>=s->samples) {
            if (s->loop) s->pos=0;
            else s->id=0;
        }
    }
}
