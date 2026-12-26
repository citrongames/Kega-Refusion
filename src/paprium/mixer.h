/* The cartridge works on 1/300 s blocks, independent of the host sample
 * rate. Reuse the old delay-line storage for the two stereo rings. */
static void pap_echo(PapPair *bus, int count, PapPair *memory, PapEcho *echo, int ym)
{
    int width=count/4;
    int from=(uint8_t)(echo->index-echo->delay)*width;
    int to=(uint8_t)(echo->index+1)*width;
    ++echo->index;
    for (int i=0;i<width;i++) {
        if (echo->enabled && !ym) {
            int l=memory[from+i].l*echo->gain/256;
            int r=memory[from+i].r*echo->gain/256;
            for (int j=0;j<4;j++) {
                bus[4*i+j].l+=l;
                bus[4*i+j].r+=r;
            }
        }
        memory[to+i]=bus[4*i];
    }
}

static int pap_dac_code(int x)
{
    unsigned m=x<0 ? -x : x;
    int sample=m<2464 ? pap_curve[m] : 1951;
    return x<0 ? -sample : sample;
}

static int pap_dt_out(int x, int side)
{
    /* The analogue coupling is an estimate, not model-specific. */
    int dc=(PAP.mix.dc[side]+32768)>>16;
    int sample=pap_dac_code(x);
    PAP.mix.dc[side]+=((int64_t)sample*65536-PAP.mix.dc[side])>>11;
    int out=((sample-dc)*1410)>>8;
    return pap_limit(out+32768,65535)-32768;
}

static void pap_mix_block(PapPair *out, int ym)
{
    PapPair music[160]={{0}}, effects[80]={{0}};
    pap_wave_block(music,ym);
    pap_effect_block(effects,ym);
    pap_echo(music,160,punchium_s.wave_ring,&PAP.mix.music,ym);
    pap_echo(effects,80,punchium_s.effect_ring,&PAP.mix.effects,ym);
    for (int i=0;i<160;i++) {
        PapPair fx=effects[i/2];
        if (ym) {
            int x=pap_limit(music[i].l+fx.l+8191,16382)-8191;
            int16_t *old=&PAP.mix.ym_filter[i&1];
            *old=(*old+x)/2;
            out[i].l=out[i].r=(2047+pap_dac_code(*old))>>4;
        } else {
            out[i].l=pap_dt_out(music[i].l/2+fx.l,0);
            out[i].r=pap_dt_out(music[i].r/2+fx.r,1);
        }
    }
}

/* YM mode has an integral number of blocks per video frame. Only complete
 * pairs of 16 kHz samples are sent to the Z80, 133 NTSC or 160 PAL. */
static void pap_ym_frame(void)
{
    int blocks=(punchium_s.audio_flags&2) ? 5 : 6;
    int size=blocks*160/6*2;
    int offset=0;
    for (int i=0;i<blocks;i++) {
        PapPair out[160];
        pap_mix_block(out,1);
        while (offset<160 && PAP.dac_count<size) {
            PAP.dac[PAP.dac_count++]=out[offset].l;
            offset+=3;
        }
        offset-=160;
    }
}

static void pap_end_frame(void);
void punchium_audio(int cycles)
{
    pap_end_frame();
    int samples=blip_clocks_needed(snd.blips[3], cycles);
    int gain=(kega_debug_audio_mask & (UINT64_C(1)<<37)) ? 0 : kega_debug_audio_gain[37];
    for (int i=0;i<samples;i++) {
        int l=0,r=0;
        if (!PAP.halted && !(punchium_s.audio_flags&1)) {
            if (PAP.mix.cursor>=160) {
                pap_mix_block(PAP.mix.buffer,0);
                PAP.mix.cursor=0;
            }
            PapPair pair=PAP.mix.buffer[PAP.mix.cursor++];
            l=pap_limit(pair.l*gain/100+32768,65535)-32768;
            r=pap_limit(pair.r*gain/100+32768,65535)-32768;
        }
        blip_add_delta_fast(snd.blips[3],i,l-punchium_s.out_l,r-punchium_s.out_r);
        punchium_s.out_l=l;
        punchium_s.out_r=r;
    }
    blip_end_frame(snd.blips[3],samples);
}
