/* Both command ports share a completion queue. Preserve the argument page
 * at acceptance. The 68000 may reuse that page while the cartridge is busy.
 * Times are in emulated master clocks, never host time. */
static int pap_delay(unsigned ns)
{
    return (int)(((uint64_t)(vdp_pal ? 53203424 : 53693175)*ns)/1000000000);
}

static void pap_service(int now)
{
    while (PAP.deadline && now>=PAP.deadline) {
        int start=PAP.deadline;
        PAP.deadline=0;
        if (PAP.pending==0x84) {
            punchium_mapper(0);
            PAP_WORD(6)=0x8200;
            PAP_WORD(0x1fee)=0xaf5b;
            PAP_WORD(0x1fe8)=0;
            PAP_WORD(0x1fea)=0;
            punchium_s.decoder_size=0;
        }
        PAP.pending=0;
        if (!PAP.count) break;
        PapPost post=PAP.fifo[0];
        memmove(PAP.fifo,PAP.fifo+1,--PAP.count*sizeof post);
        memset(&PAP.fifo[PAP.count],0,sizeof post);
        uint16_t saved[16];
        memcpy(saved,punchium_s.ram+0x1e10,sizeof saved);
        memcpy(punchium_s.ram+0x1e10,post.params,sizeof post.params);
        punchium_cmd(post.code);
        memcpy(punchium_s.ram+0x1e10,saved,sizeof saved);
        if ((post.code>>8)==0x8c && PAP.length) {
            PAP.pending=0x8c;
            PAP.deadline=start+pap_delay(106344+115625*(PAP.length/1024));
        } else if (PAP.count) PAP.deadline=start;
    }
}

static void pap_end_frame(void)
{
    int period=MCYCLES_PER_LINE*lines_per_frame;
    pap_service(period);
    if (PAP.deadline>period) PAP.deadline-=period;
}

static void pap_post(unsigned address, unsigned data)
{
    int port_a=address==0x1fec;
    if (!(data & (port_a ? 128 : 32768))) return;
    if (port_a) data=(data&0x3f00)|0x8000;
    unsigned op=data>>8;
    unsigned error=port_a ? 0x400 : 0x200;
    PAP.error&=~error;
    PAP_WORD(address)=0;
    /* Commands with and without an argument page share the same audio
     * registers. Refuse malformed requests instead of touching channel 0. */
    unsigned id=data&255;
    switch (op&~64u) {
    case 0x8c: case 0x8e:
        if ((id&63)>62 || ((op&~64u)==0x8c && !(id&63))) { PAP.error|=error; return; }
        break;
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
    switch (op) {
    case 0x81: PAP.ctrl=data&255; return;
    case 0x82: if (!(data&1)) punchium_s.decoder_size=0; return;
    case 0x83: return;
    case 0x84:
        PAP_WORD(address)=data;
        PAP.pending=op;
        PAP.deadline=m68k.cycles+pap_delay(100000);
        return;
    case 0xc6:
        if (PAP.initialized) return;
        for (int i=0;i<7;i++) {
            uint32_t src=pap_long(punchium_s.ram,0x1e10+i*4);
            if ((src&1) || src>=cart.romsize) { PAP.error|=error; return; }
        }
        punchium_boot(0);
        PAP.initialized=1;
        PAP.pending=op;
        /* Measured C6 setup interval, including decoding the sample bank. */
        PAP.deadline=m68k.cycles+79*MCYCLES_PER_LINE*lines_per_frame;
        return;
    case 0xdf: case 0xe0:
        if (!(data&255) || (data&255)>4 || (op==0xe0 && pap_arg(0)!=0xbeef) ||
            pap_arg(op==0xe0)>0x1dff) { PAP.error|=error; return; }
        break;
    case 0x8c: case 0xec: case 0xda: case 0xdb: case 0xf4: case 0xf5: case 0xb6: break;
    case 0xad: if ((data&255)>=64) PAP.error|=error; else punchium_sprite(data&63); return;
    case 0xae: PAP.frame_open=1; pap_begin_sprites(); return;
    case 0xaf: if (PAP.frame_open) punchium_sprite_stop(data&3); PAP.frame_open=0; return;
    case 0xb0: PAP.frame_open=0; pap_sprite_reset(); return;
    case 0xb1: PAP.loads=0; return;
    case 0x90: case 0x91: case 0x92: case 0x93: case 0xd0: case 0xc8:
    case 0x88: case 0x89: case 0xc9: case 0x8a: case 0xca: case 0x8d: case 0x8e:
    case 0x94: case 0xd4: case 0xd1: case 0xd2: case 0xd3:
    case 0x95: case 0xd5: case 0x96: case 0xd6:
        punchium_cmd(data);
        return;
    case 0xa4: case 0xa9: return; /* No MegaWire peripheral attached. */
    default: PAP.error|=error; return;
    }
    if (PAP.count>=15) { PAP.error|=error; return; }
    PapPost *p=PAP.fifo+PAP.count++;
    p->code=data;
    memcpy(p->params,punchium_s.ram+0x1e10,sizeof p->params);
    if (!PAP.deadline) PAP.deadline=m68k.cycles+1;
}

static uint16_t pap_status(unsigned address)
{
    pap_service(m68k.cycles);
    if (address==0x1fe4) return punchium_s.decoder_size>0 ? 0 : 4;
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
    memcpy(&value,punchium_s.decoder_ram+punchium_s.decoder_ptr,2);
    punchium_s.decoder_ptr+=2;
    punchium_s.decoder_size-=2;
    return value;
}
