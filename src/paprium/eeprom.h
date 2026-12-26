/* DATENMEISTER battery memory. The directory is immutable ROM data,
 * shared across resets. The actual records live only in GPX save RAM. */
typedef struct {
    uint16_t id, offset, length;
} PapRecord;

static PapRecord pap_records[32];
static unsigned pap_record_count;

static void pap_read_directory(void)
{
    /* Reuse the animation workspace before the object directory is built.
     * The firmware table consists of little-endian halfwords, while the
     * existing unpacker stores pairs in 68000 word order. */
    const unsigned start=0x1e2a4;
    pap_record_count=0;
    punchium_decoder_type(0x101a18,punchium_obj_ram,0x30000);
    unsigned end=punchium_s.decoder_size;
    for (unsigned i=0;i<32 && start+8*i+8<=end;i++) {
        const uint8_t *p=punchium_obj_ram+start+8*i;
        PapRecord r={p[0]*256+p[1],p[2]*256+p[3],p[4]*256+p[5]};
        if (!r.id) { pap_record_count=i; break; }
        if (r.id>255 || r.length<8 || r.length>1024 || (r.length&1) ||
            r.offset+r.length>PAPRIUM_EEPROM_BYTES) break;
        unsigned j=0;
        for (;j<i;j++) {
            const PapRecord *other=&pap_records[j];
            if ((other->id==r.id && other->length!=r.length) ||
                (r.offset<other->offset+other->length && other->offset<r.offset+r.length)) break;
        }
        if (j<i) break;
        pap_records[i]=r;
    }
    memset(punchium_obj_ram,0,0x30000);
    punchium_s.decoder_size=0;
}

static uint8_t pap_checksum(const uint8_t *bytes, unsigned n)
{
    uint8_t sum=0;
    for (unsigned i=0;i<n;i++) sum^=bytes[i];
    return sum;
}

/* Return zero for an unusable copy. The two reserved sequence values
 * cannot be produced by normal writes. */
static uint32_t pap_sequence(const uint8_t *memory, const PapRecord *r)
{
    const uint8_t *data=memory+r->offset;
    const uint8_t *t=data+r->length-8;
    if (t[4]!=r->id || t[6]!=0xc2 || t[7]!=0x3f || pap_checksum(data,r->length)) return 0;
    uint32_t seq=t[0]|(t[1]<<8)|(t[2]<<16)|((uint32_t)t[3]<<24);
    return seq==UINT32_MAX ? 0 : seq;
}

/* Byte layout of the EEPROM payload. The trailer is always stored raw. */
static void pap_payload(uint8_t *out, const uint8_t *in, unsigned length)
{
    const uint8_t mask[4]={0xc4,0x3f,0x54,0x8c};
    for (unsigned i=0;i<length;i++) out[i]=in[i]^(uint8_t)(~i|mask[i&3]);
}

static int pap_store_record(uint8_t *memory, unsigned id, const uint8_t *source)
{
    const PapRecord *target=NULL;
    uint32_t oldest=UINT32_MAX;
    for (unsigned i=0;i<pap_record_count;i++) {
        const PapRecord *r=&pap_records[i];
        if (r->id!=id) continue;
        uint32_t seq=pap_sequence(memory,r);
        /* Prefer the oldest valid copy, even if an empty one exists. */
        if (!target || (seq && seq<oldest)) target=r;
        if (seq && seq<oldest) oldest=seq;
    }
    if (!target) return 0;
    uint32_t next=oldest==UINT32_MAX ? 2 : oldest<0xfffffffd ? oldest+1 : 0xfffffffd;
    uint8_t *out=memory+target->offset;
    unsigned n=target->length-8;
    pap_payload(out,source,n);
    for (unsigned k=0;k<4;k++) out[n+k]=(uint8_t)(next>>(8*k));
    out[n+4]=id;
    out[n+5]=0;
    out[n+6]=0xc2;
    out[n+7]=0x3f;
    out[n+5]=pap_checksum(out,target->length);
    return 1;
}

static void pap_load_record(unsigned id, uint8_t *dest)
{
    const uint8_t *match=NULL;
    unsigned length=0;
    uint32_t newest=0;
    for (unsigned i=0;i<pap_record_count;i++) {
        const PapRecord *r=&pap_records[i];
        if (r->id!=id) continue;
        length=r->length;
        uint32_t seq=pap_sequence(sram.sram,r);
        if (seq>newest) {
            newest=seq;
            match=sram.sram+r->offset;
        }
    }
    if (!match) memset(dest,0,length);
    else {
        pap_payload(dest,match,length-8);
        memcpy(dest+length-8,match+length-8,8);
    }
}

/* Older Kega builds saved four raw RAM windows with a $780 stride.
 * Ignore the unrelated bytes captured beyond each actual record. Never
 * reinterpret a native 8 KiB image, even if one of its copies is bad. */
int paprium_import_legacy(const void *bytes, size_t size)
{
    if (!paprium_active() || !bytes || !pap_record_count || size!=0x10000) return 0;
    const uint8_t *old=bytes;
    uint8_t image[PAPRIUM_EEPROM_BYTES];
    memset(image,0xff,sizeof image);
    for (unsigned k=4*0x780;k<size;k++) if (old[k]!=0xff) return 0;
    for (unsigned id=1;id<=4;id++) {
        const uint8_t *src=old+(id-1)*0x780;
        unsigned length=0;
        for (unsigned j=0;j<pap_record_count;j++)
            if (pap_records[j].id==id) { length=pap_records[j].length; break; }
        if (!length) return 0;
        unsigned n=length-8, i=0;
        while (i<n && src[i]==src[0]) i++;
        if (i==n && (!src[0] || src[0]==0xff)) continue;
        if (!pap_store_record(image,id,src)) return 0;
    }
    memcpy(sram.sram,image,sizeof image);
    return 1;
}
