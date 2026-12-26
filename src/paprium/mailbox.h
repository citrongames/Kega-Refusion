/* Time is in Mega Drive master clocks relative to the start of VBlank.
 * Cartridge timers advance only while emulation runs. */
static int pap_delay(unsigned ns)
{
    return (int)(((uint64_t)pap_clock_hz()*ns)/1000000000);
}

static int pap_period_check(unsigned frames)
{
    unsigned t=pap_stamp(m68k.cycles);
    if (!frames) {
        PAP.stamp=t;
        return 1;
    }
    unsigned us=((t-PAP.stamp)&0xffffff)/(96*frames);
    return (us>=15489 && us<17888) || (us>=18621 && us<21620);
}

static int pap_boot_delay(void)
{
    /* The game polls once per VBlank. Count VS edges, including the
     * boundary case where the first poll precedes this frame's VS. */
    int period=lines_per_frame*MCYCLES_PER_LINE;
    int pos=m68k.cycles%period;
    int vs=10*MCYCLES_PER_LINE+3372;
    int edges=79+(pos+96*7<vs);
    return (edges-(pos<vs))*period+vs+120*MCYCLES_PER_LINE-pos;
}

static int pap_duration(const PapPost *post)
{
    switch (post->code>>8) {
        case 0x8c: {
            unsigned bytes=pap_module_size(post->code&63);
            return pap_delay(106344+bytes*115625u/1000);
        }
        case 0xc6: return PAP.job_delay;
        /* Approximate duration of a measured CPU unpack. The FPGA path
         * bypasses this queue entirely. */
        case 0xda: return pap_delay(650000);
        default: return 1;
    }
}

static void pap_halt(int now, int watchdog)
{
    PAP.halted=watchdog ? 0x4200 : 0x4000;
    PAP.arm=PAP.watchdog=0;
    PAP.deadline=PAP.interrupted=PAP.pending=0;
    PAP.count=PAP.setup_jobs=0;
    pap_stop();
    memset(punchium_s.effects,0,sizeof punchium_s.effects);
    if (watchdog && (PAP.ctrl&16)) PAP.restart=now+pap_delay(300000000);
    else {
        PAP_WORD(0x1fee)=0xaf5b;
        punchium_mapper(0);
    }
}

static void pap_watchdog(int now)
{
    /* TIM7 is free-running. 81 arms, a frame tick reloads to two, and
     * the 39th missed timer interrupt trips the cartridge, not the MD. */
    int interval=pap_delay(102103750);
    if (PAP.watchdog+now>=interval) {
        PAP.watchdog-=interval;
        if (PAP.arm>1 && ++PAP.arm>40) pap_halt(now,1);
    }
}

/* One FIFO shared by the two command ports. A queued job keeps its
 * arguments until completion; urgent (audio tick, sprite) commands can
 * still be served while a decode is running. */
static void pap_service(int now)
{
    while (PAP.deadline && now>=PAP.deadline) {
        pap_watchdog(PAP.deadline);
        if (PAP.halted) return;
        int start=PAP.deadline;
        PAP.deadline=0;
        if (PAP.pending) {
            /* 84 owns the mailbox during its 100 us wait. The other
             * pending values are already executed jobs from v3 states. */
            if (PAP.pending==0x84) {
                punchium_mapper(0);
                PAP_WORD(6)=0x8200;
                PAP_WORD(0x1fee)=0xaf5b;
                PAP_WORD(0x1fe8)=PAP_WORD(0x1fea)=PAP_WORD(0x1fec)=0;
                punchium_s.decoder_size=0;
                PAP.ctrl&=~16;
                PAP.arm=0;
            }
            PAP.pending=0;
        } else if (PAP.count) {
            PapPost *p=PAP.fifo;
            uint16_t saved[16];
            memcpy(saved,punchium_s.ram+0x1e10,sizeof saved);
            memcpy(punchium_s.ram+0x1e10,p->params,sizeof saved);
            switch (p->code>>8) {
                case 0xc6:
                    punchium_boot(0);
                    pap_sprite_reset();
                    PAP.initialized=1;
                    PAP.job_delay=0;
                    break;
                default: punchium_cmd(p->code); break;
            }
            memcpy(punchium_s.ram+0x1e10,saved,sizeof saved);
            if ((p->code>>8)==0xf4 && PAP.setup_jobs) PAP.setup_jobs--;
            memmove(p,p+1,--PAP.count*sizeof *p);
            memset(p+PAP.count,0,sizeof *p);
        }
        if (PAP.count)
            PAP.deadline=start+(PAP.interrupted ? PAP.interrupted : pap_duration(PAP.fifo));
        PAP.interrupted=0;
    }
    if (!PAP.halted) pap_watchdog(now);
}

static void pap_end_frame(void)
{
    int period=MCYCLES_PER_LINE*lines_per_frame;
    uint64_t ticks=(uint64_t)period*96000000+PAP.fraction;
    if (!PAP.halted) pap_service(period);
    PAP.systick=(PAP.systick+ticks/pap_clock_hz())&0xffffff;
    PAP.fraction=ticks%pap_clock_hz();
    if (PAP.halted) {
        if (PAP.restart && (PAP.restart-=period)<=0) punchium_init();
        return;
    }
    if (PAP.deadline>period) PAP.deadline-=period;
    PAP.watchdog+=period;
}

/* F4 occupies two entries (unpack, then prepare the scaler). The HLE
 * completes both together but reserves both until the job retires. */
static int pap_full(unsigned entries)
{
    return PAP.count+PAP.setup_jobs+entries>15;
}

static void pap_post(unsigned address, unsigned data)
{
    if (!PAP.halted) pap_watchdog(m68k.cycles);
    if (PAP.halted) return;
    int port_a=address==0x1fec;
    if (!(data & (port_a ? 128 : 32768))) return;
    if (port_a) data=(data&0x3f00)|0x8000;
    unsigned op=data>>8;
    unsigned kind=op&~64u;
    unsigned error=port_a ? 0x400 : 0x200;
    PAP.error&=~error;
    PAP_WORD(address)=0;
    /* Commands with and without an argument page share the same audio
     * registers. Refuse malformed requests instead of touching channel 0. */
    unsigned id=data&255;
    if (!PAP.initialized && kind>=0x88 && kind<=0x96 && kind!=0x94) {
        PAP.error|=error;
        return;
    }
    switch (kind) {
    case 0x8c: case 0x8e: {
        if (kind==0x8e && !(id&63)) break;
        unsigned src;
        if ((kind==0x8c && pap_full(1)) || !pap_module_address(id&63,&src)) {
            PAP.error|=error;
            return;
        }
        if (!src) return;
        if (kind==0x8c && cart.rom[src^1]!=0x81 && cart.rom[(src+2)^1]!=0x0e) {
            PAP.error|=error;
            return;
        }
        break;
    }
    case 0x91:
        if (!(id&127) || (op==0xd1 && !(pap_arg(0)&255))) { PAP.error|=error; return; }
        break;
    case 0x92: case 0x93:
        if (!id || op==0x93) { PAP.error|=error; return; }
        break;
    case 0x95:
        if (id>1 || (id && op==0x95)) { PAP.error|=error; return; }
        break;
    case 0x96:
        if (id>7 || (id==5 && (op==0x96 || (pap_arg(0)&127)>=26))) { PAP.error|=error; return; }
        break;
    }
    if (kind>=0xad && kind<=0xb1 && !PAP.initialized) { PAP.error|=error; return; }
    if (kind>=0xad && kind<=0xb1) op=kind;
    switch (op) {
    case 0x81: PAP.ctrl=id; PAP.arm=1; return;
    case 0x82: if (!(data&1)) punchium_s.decoder_size=0; return;
    case 0x83:
        if (!pap_period_check(id&15)) PAP.error|=error;
        return;
    case 0x85: pap_halt(m68k.cycles,0); return;
    case 0x84:
        if (!PAP.pending && PAP.count) PAP.interrupted=PAP.deadline-m68k.cycles;
        PAP_WORD(address)=data;
        PAP.pending=op;
        PAP.deadline=m68k.cycles+pap_delay(100000);
        return;
    case 0xc6:
        if (PAP.initialized || PAP.job_delay) return;
        for (int i=0;i<7;i++) {
            uint32_t src=pap_long(punchium_s.ram,0x1e10+i*4);
            if ((src&1) || src>=cart.romsize) { PAP.error|=error; return; }
        }
        if (pap_full(1)) { PAP.error|=error; return; }
        PAP_WORD(0x1800)=PAP_WORD(0x1802)=0;
        PAP.job_delay=pap_boot_delay();
        break;
    case 0xda: {
        unsigned src=pap_long(punchium_s.ram,0x1e12)&~1u;
        if (src>=cart.romsize || (id!=2 && id!=6 && id!=7) || pap_full(1)) {
            PAP.error|=error;
            return;
        }
        unsigned codec=cart.rom[src^1];
        if (codec<0x80 || codec>0x82 || (id==6 && codec!=0x80)) { PAP.error|=error; return; }
        if (id!=2 && codec==0x80) { punchium_decoder(id); PAP.ready=0x100; return; }
        break;
    }
    case 0xdb: punchium_decoder_copy(id); return;
    case 0xf2:
        if (!PAP.initialized) { PAP.error|=error; return; }
        pap_single_tile(pap_arg(0));
        return;
    case 0xf4: {
        unsigned src=pap_long(punchium_s.ram,0x1e10)&~1u;
        if (pap_full(2) || src>=cart.romsize || (cart.rom[src^1]&0xfe)!=0x80) {
            PAP.error|=error; return;
        }
        PAP.scale_open=PAP.scale_pending=0;
        break;
    }
    case 0xf5:
        if (!PAP.scale_open || PAP.scale_pending) return;
        if (pap_full(1)) { PAP.error|=error; return; }
        PAP.scale_pending=1;
        break;
    case 0xb6:
        if (!PAP.scale_open) return;
        if (pap_full(1)) { PAP.error|=error; return; }
        PAP.scale_open=0;
        break;
    case 0xec:
        if (!PAP.initialized) { PAP.error|=error; return; }
        punchium_cmd(data);
        return;
    case 0xdf: case 0xe0:
        if ((op==0xe0 && pap_arg(0)!=0xbeef) ||
            pap_arg(op==0xe0)>0x1dff) { PAP.error|=error; return; }
        break;
    case 0x8c: case 0xcc:
        /* 8C stops the sequencer when accepted. Unpacking is queued.
         * Leave the current voices alone until the new module starts. */
        PAP.length=PAP.next=PAP.stop=0;
        PAP.repeat=id&128;
        PAP.pan[0]=PAP.pan_target[0];
        punchium_s.music_volume=PAP.target[0];
        punchium_s.music_track=id&63;
        data&=~0x4000;
        break;
    case 0xad: if ((data&255)>=64) PAP.error|=error; else punchium_sprite(data&63); return;
    case 0xae: PAP.ready=0; PAP.frame_open=1; pap_begin_sprites(); return;
    case 0xaf: if (PAP.frame_open) punchium_sprite_stop(data&3); PAP.frame_open=0; return;
    case 0xb0: PAP.ready=PAP.frame_open=0; pap_sprite_reset(); return;
    case 0xb1: pap_flush_tiles(); return;
    case 0x90: case 0x91: case 0x92: case 0x93: case 0xd0: case 0xc8:
    case 0x88: case 0x89: case 0xc9: case 0x8a: case 0xca: case 0x8d: case 0x8e:
    case 0x94: case 0xd4: case 0xd1: case 0xd2: case 0xd3:
    case 0x95: case 0xd5: case 0x96: case 0xd6:
        if (kind==0x94) {
            if (PAP.arm) PAP.arm=2;
            if (PAP.initialized) PAP.mix.packet_ready=0;
        }
        punchium_cmd(data);
        return;
    case 0xa4: case 0xa9: return; /* No MegaWire peripheral attached. */
    default: PAP.error|=error; return;
    }
    if (pap_full(1)) { PAP.error|=error; return; }
    PapPost *p=PAP.fifo+PAP.count++;
    if (op==0xf4) PAP.setup_jobs++;
    p->code=data;
    memcpy(p->params,punchium_s.ram+0x1e10,sizeof p->params);
    PAP.error&=~0x100;
    if (!PAP.deadline) PAP.deadline=m68k.cycles+pap_duration(p);
}

static uint16_t pap_status(unsigned address)
{
    pap_service(m68k.cycles);
    if (address==0x1fe4) {
        if (PAP.halted) return PAP.restart ? 0 : PAP.halted==0x4000 ? 0x4000 : 0x4200;
        unsigned op=PAP.count && !PAP.pending ? PAP.fifo[0].code>>8 : 0;
        unsigned eeprom=(op==0xdf || op==0xe0) ? 0x800 : 0;
        return PAP.ready | eeprom | (punchium_s.decoder_size>0 ? 0 : 4);
    }
    if (address==0x1fe6) return 0x8000 | PAP.error | (PAP.deadline ? 0x4000 : 0) |
        (PAP.mix.packet_ready ? 0x2000 : 0) | (PAP.length ? 8 : 0);
    return PAP_WORD(address);
}

static int pap_streaming(unsigned address)
{
    return address>=0xc000 && punchium_s.decoder_size>=2 &&
           (unsigned)punchium_s.decoder_ptr<=sizeof punchium_s.decoder_ram-2;
}

static uint16_t pap_read_stream(void)
{
    uint16_t value;
    const uint8_t *base=punchium_s.decoder_mode==0xf2 ? punchium_s.ram : punchium_s.decoder_ram;
    memcpy(&value,base+punchium_s.decoder_ptr,2);
    punchium_s.decoder_ptr+=2;
    punchium_s.decoder_size-=2;
    return value;
}
