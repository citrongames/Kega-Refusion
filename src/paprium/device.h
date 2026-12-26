/* This replaces the unused tail of the old delay line in v1 snapshots.
 * Only emulated state belongs here. ROM-derived buffers are reconstructed. */
typedef struct {
    uint8_t rate, count;
    int16_t delta;
} PapSlide;
typedef struct {
    PapSlide slide[3];
    uint8_t arp, arp_period, arp_time, arp_phase, restrike;
    uint8_t mode, period, age, oscillate, mute, sax, scatter, random_pan;
    int16_t amount, fine, sent_level, sent_pan;
    uint8_t env[7], reserved;
    int16_t last_l, last_r, ramp;
} PapEffects;
typedef struct {
    uint16_t code, params[16];
} PapPost;
typedef struct {
    PapEffects fx[26];
    int length, speed, swing, repeat, tempo, transpose, crisis, sax, next;
    int tick60, block, stop, target[2], fade[2], pan[2], pan_target[2];
    uint32_t programs, psg;
    uint8_t dac[320], packet[256];
    int packet_len, dac_count, reset_chips;
    int echo_enabled, echo_gain, echo_delay, boost;
    int32_t deadline;
    uint16_t ctrl, error, count, pending, scale_open, initialized, frame_open;
    PapPost fifo[16];
    uint8_t scale_backup[0x800];
    uint32_t prev[64], queued[64], extended[15];
    uint16_t loads, slots, tile[54], age[54], phase, stream_latch, stream_lane;
} PapDevice;
_Static_assert(sizeof(PapDevice) <= 4000 * sizeof(int), "Paprium state overflow");
#define PAP (punchium_s.device)
