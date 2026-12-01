/* Portable little-endian chip state. No host pointers, padding or output queues. */
typedef struct { uint8_t *out; const uint8_t *in; unsigned pos; int load,ok; } StateIO;
static uint64_t field(StateIO *io,uint64_t v,unsigned n) {
    if(io->pos+n>COPERA_STATE_BYTES){io->ok=0;return 0;}
    if(io->load){v=0;for(unsigned i=0;i<n;++i)v|=(uint64_t)io->in[io->pos++]<<(8*i);}
    else for(unsigned i=0;i<n;++i)io->out[io->pos++]=(uint8_t)(v>>(8*i));
    return v;
}
static unsigned reference(const opl3_chip *o,const int16_t *p) {
    if(p==&o->zeromod)return 0;
    for(unsigned i=0;i<36;++i){if(p==&o->slot[i].out)return 1+i*2;if(p==&o->slot[i].fbmod)return 2+i*2;}
    return 255;
}
static int16_t *resolve(opl3_chip *o,unsigned n) {
    if(!n)return &o->zeromod;
    if(n>72)return NULL;
    return (n&1)?&o->slot[(n-1)/2].out:&o->slot[(n-2)/2].fbmod;
}
#define F(x) do { uint64_t v=field(io,(uint64_t)(x),sizeof(x)); if(io->load)(x)=v; } while(0)
static void fields(CoperaChips *c,StateIO *io) {
    F(c->master_hz);
    F(c->ymz_hz);
    F(c->opl_hz);
    F(c->elapsed);
    F(c->ymz_phase);
    F(c->opl_phase);
    F(c->output_phase);
    F(c->ymz_cycles);
    F(c->opl_cycles);
    F(c->opl_control);
    F(c->opl_status);
    F(c->pcm_left);
    F(c->pcm_right);
    F(c->fm_left);
    F(c->fm_right);
    F(c->noise_enabled);
    F(c->noise_state);
    F(c->noise_sample);
    F(c->adc_tick);
    F(c->noise_tick);
    for(unsigned j=0;j<2;++j)F(c->opl_address[j]);
    for(unsigned j=0;j<2;++j)F(c->opl_timer_load[j]);
    for(unsigned j=0;j<2;++j)F(c->opl_timer_left[j]);
    F(c->ymz.pcm_overflow);
    F(c->ymz.midi_overflow);
    F(c->ymz.clock_inc);
    F(c->ymz.cycle);
    F(c->ymz.timer2_latch);
    F(c->ymz.status);
    F(c->ymz.address);
    F(c->ymz.midi_transmit);
    F(c->ymz.pcm_counter);
    for(unsigned j=0;j<4;++j)F(c->ymz.timers[j]);
    for(unsigned j=0;j<9;++j)F(c->ymz.base_regs[j]);
    for(unsigned j=0;j<2;++j)F(c->ymz.midi_regs[j]);
    for(unsigned j=0;j<16;++j)F(c->ymz.midi_rcv.fifo[j]);
    F(c->ymz.midi_rcv.read);
    F(c->ymz.midi_rcv.write);
    for(unsigned j=0;j<16;++j)F(c->ymz.midi_trs.fifo[j]);
    F(c->ymz.midi_trs.read);
    F(c->ymz.midi_trs.write);
    for(unsigned i=0;i<2;++i){
    F(c->ymz.pcm[i].output);
    F(c->ymz.pcm[i].adpcm_step);
    F(c->ymz.pcm[i].fifo_count);
    F(c->ymz.pcm[i].read_nibble);
    F(c->ymz.pcm[i].write_nibble);
    F(c->ymz.pcm[i].fifo_read);
    F(c->ymz.pcm[i].fifo_write);
    F(c->ymz.pcm[i].counter);
    F(c->ymz.pcm[i].nibble);
    F(c->ymz.pcm[i].nibble_write);
    for(unsigned j=0;j<128;++j)F(c->ymz.pcm[i].fifo[j]);
    for(unsigned j=0;j<4;++j)F(c->ymz.pcm[i].regs[j]);
    }
    F(c->opl.timer);
    F(c->opl.eg_timer);
    F(c->opl.eg_timerrem);
    F(c->opl.eg_state);
    F(c->opl.eg_add);
    F(c->opl.eg_timer_lo);
    F(c->opl.newm);
    F(c->opl.nts);
    F(c->opl.rhy);
    F(c->opl.vibpos);
    F(c->opl.vibshift);
    F(c->opl.tremolo);
    F(c->opl.tremolopos);
    F(c->opl.tremoloshift);
    F(c->opl.noise);
    F(c->opl.zeromod);
    F(c->opl.rm_hh_bit2);
    F(c->opl.rm_hh_bit3);
    F(c->opl.rm_hh_bit7);
    F(c->opl.rm_hh_bit8);
    F(c->opl.rm_tc_bit3);
    F(c->opl.rm_tc_bit5);
    F(c->opl.rateratio);
    F(c->opl.samplecnt);
    for(unsigned j=0;j<4;++j)F(c->opl.mixbuff[j]);
    for(unsigned j=0;j<4;++j)F(c->opl.oldsamples[j]);
    for(unsigned j=0;j<4;++j)F(c->opl.samples[j]);
    for(unsigned i=0;i<36;++i){
    F(c->opl.slot[i].out);
    F(c->opl.slot[i].fbmod);
    F(c->opl.slot[i].prout);
    F(c->opl.slot[i].eg_rout);
    F(c->opl.slot[i].eg_out);
    F(c->opl.slot[i].eg_inc);
    F(c->opl.slot[i].eg_gen);
    F(c->opl.slot[i].eg_rate);
    F(c->opl.slot[i].eg_ksl);
    F(c->opl.slot[i].reg_vib);
    F(c->opl.slot[i].reg_type);
    F(c->opl.slot[i].reg_ksr);
    F(c->opl.slot[i].reg_mult);
    F(c->opl.slot[i].reg_ksl);
    F(c->opl.slot[i].reg_tl);
    F(c->opl.slot[i].reg_ar);
    F(c->opl.slot[i].reg_dr);
    F(c->opl.slot[i].reg_sl);
    F(c->opl.slot[i].reg_rr);
    F(c->opl.slot[i].reg_wf);
    F(c->opl.slot[i].key);
    F(c->opl.slot[i].pg_reset);
    F(c->opl.slot[i].pg_phase);
    F(c->opl.slot[i].pg_phase_out);
    F(c->opl.slot[i].slot_num);
        opl3_slot *s=&c->opl.slot[i];
        unsigned n=field(io,reference(&c->opl,s->mod),1);
        if(n>72)io->ok=0;else if(io->load)s->mod=resolve(&c->opl,n);
        n=field(io,s->trem==&c->opl.tremolo,1);
        if(n>1)io->ok=0;else if(io->load)s->trem=n?&c->opl.tremolo:(uint8_t*)&c->opl.zeromod;
    }
    for(unsigned i=0;i<18;++i){
    F(c->opl.channel[i].chtype);
    F(c->opl.channel[i].f_num);
    F(c->opl.channel[i].f_num_reg);
    F(c->opl.channel[i].block);
    F(c->opl.channel[i].block_reg);
    F(c->opl.channel[i].fb);
    F(c->opl.channel[i].con);
    F(c->opl.channel[i].alg);
    F(c->opl.channel[i].ksv);
    F(c->opl.channel[i].cha);
    F(c->opl.channel[i].chb);
    F(c->opl.channel[i].chc);
    F(c->opl.channel[i].chd);
    F(c->opl.channel[i].ch_num);
        for(unsigned j=0;j<4;++j){
            unsigned n=field(io,reference(&c->opl,c->opl.channel[i].out[j]),1);
            if(n>72)io->ok=0;else if(io->load)c->opl.channel[i].out[j]=resolve(&c->opl,n);
        }
    }
}
#undef F
int copera_chips_save(CoperaChips *c,uint8_t *out) {
    if(!c||!out)return 0;
    memset(out,0,COPERA_STATE_BYTES);memcpy(out,"KRCOP001",8);
    StateIO io={out,NULL,8,0,1};fields(c,&io);return io.ok;
}
static int valid(const CoperaChips *c) {
    if(c->master_hz!=53693175u && c->master_hz!=53203424u)return 0;
    if(c->ymz_hz!=YMZ_CLOCK || c->opl_hz!=OPL_CLOCK || c->ymz_cycles>=32 || c->opl_cycles>=288 ||
       c->ymz_phase>=c->master_hz || c->opl_phase>=c->master_hz || c->output_phase>=c->master_hz ||
       c->ymz.clock_inc!=32 || c->noise_enabled>1 ||
       c->opl_timer_left[0]>256*OPL_TIMER1_DIVIDER || c->opl_timer_left[1]>256*OPL_TIMER2_DIVIDER ||
       ((c->opl_control&1)&&!c->opl_timer_left[0]) || ((c->opl_control&2)&&!c->opl_timer_left[1]))return 0;
    if((c->ymz.midi_rcv.read>15 && c->ymz.midi_rcv.read!=255) || c->ymz.midi_rcv.write>15 || (c->ymz.midi_trs.read>15 && c->ymz.midi_trs.read!=255) || c->ymz.midi_trs.write>15)return 0;
    for(unsigned i=0;i<2;++i){const ymz263b_pcm *p=&c->ymz.pcm[i];
        if(p->fifo_count>256 || (p->fifo_read>127 && p->fifo_read!=255) || p->fifo_write>127 || p->read_nibble>255 || p->write_nibble>255)return 0;
    }
    if(c->opl.vibpos>7 || c->opl.tremolopos>=210 || c->opl.eg_add>13 || c->opl.eg_timer_lo>3 || c->opl.vibshift>1 || c->opl.tremoloshift>4 || c->opl.eg_state>1)return 0;
    for(unsigned i=0;i<36;++i){const opl3_slot *s=&c->opl.slot[i];
        if(s->eg_gen>3 || s->reg_wf>7 || s->reg_mult>15 || s->reg_ksl>3 || s->reg_ar>15 || s->reg_dr>15 || s->reg_rr>15 || s->reg_ksr>1 || s->reg_vib>1 || s->reg_type>1 || s->reg_tl>63 || s->reg_sl>31 || s->slot_num!=i)return 0;
    }
    for(unsigned i=0;i<18;++i){const opl3_channel *ch=&c->opl.channel[i];
        if(ch->fb>7 || ch->block>7 || ch->f_num>1023 || ch->ksv>15 || ch->block_reg>7 || ch->f_num_reg>1023 || ch->ch_num!=i)return 0;
    }
    return 1;
}
int copera_chips_load(CoperaChips *c,const uint8_t *in) {
    if(!c||!in||memcmp(in,"KRCOP001",8))return 0;
    /* Validate before touching the live context. Re-decode to rebuild references
       against the destination, never copy pointers from temporary state. */
    CoperaChips next;memset(&next,0,sizeof(next));next.master_hz=c->master_hz;next.ymz_hz=YMZ_CLOCK;next.opl_hz=OPL_CLOCK;
    copera_chips_reset(&next);StateIO io={NULL,in,8,1,1};fields(&next,&io);
    if(!io.ok || !valid(&next) || next.master_hz!=c->master_hz)return 0;
    copera_chips_reset(c);io.pos=8;fields(c,&io);return io.ok;
}
