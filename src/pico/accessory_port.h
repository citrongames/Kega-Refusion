#ifndef SEGAPICO_ACCESSORY_PORT_H
#define SEGAPICO_ACCESSORY_PORT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Input-only transports evidenced by the original ROM readers at $200001.
 * This enum does not identify a cartridge, select a profile, or implement AT
 * keyboards, mice, Copera, feedback motors, or an unidentified accessory. */
typedef enum {
  SPE_ACCESSORY_NONE = 0,
  SPE_ACCESSORY_DIRECT8,
  SPE_ACCESSORY_CLINIC5,
  SPE_ACCESSORY_DRIVE8,
  SPE_ACCESSORY_DANCE_SERIAL9,
  SPE_ACCESSORY_BANK16_HIGH_FIRST,
  SPE_ACCESSORY_BANK16_LOW_FIRST,
  SPE_ACCESSORY_HAIR16,
  SPE_ACCESSORY_DORA_SERIAL5,
  SPE_ACCESSORY_TOMICA_SERIAL10,
  SPE_ACCESSORY_RESCUE_SERIAL14,
  SPE_ACCESSORY_PHONE_KEYPAD13,
  SPE_ACCESSORY_RHYTHM24
} SPEAccessoryTransport;

typedef struct {
  SPEAccessoryTransport transport;
  uint32_t pressed;
  uint16_t dance_frame;
  uint32_t rhythm_frame;
  uint8_t rhythm_position, rhythm_latch_phase, rhythm_clock;
  uint8_t select;
  uint8_t dance_index, dance_sample, dance_low, dance_active;
  uint8_t serial_index, serial_sample, serial_low, serial_data, serial_tx;
  uint8_t serial_expect_command, serial_reply_valid, serial_reply;
  uint8_t microphone_active;
} SPEAccessoryPort;

/* Sampled logical input bits; physical names still require title-specific evidence. */
static inline uint32_t spe_accessory_port_button_mask(SPEAccessoryTransport transport) {
  switch (transport) {
    case SPE_ACCESSORY_DIRECT8:
    case SPE_ACCESSORY_DRIVE8:
    case SPE_ACCESSORY_DANCE_SERIAL9: return 0x00ff;
    case SPE_ACCESSORY_CLINIC5:
    case SPE_ACCESSORY_DORA_SERIAL5: return 0x001f;
    case SPE_ACCESSORY_BANK16_HIGH_FIRST:
    case SPE_ACCESSORY_HAIR16: return 0xffff;
    case SPE_ACCESSORY_BANK16_LOW_FIRST: return 0x0f0f;
    case SPE_ACCESSORY_TOMICA_SERIAL10: return 0x01ff;
    case SPE_ACCESSORY_RESCUE_SERIAL14:
    case SPE_ACCESSORY_PHONE_KEYPAD13: return 0x1fff;
    case SPE_ACCESSORY_RHYTHM24: return 0x001fffff;
    default: return 0;
  }
}

void spe_accessory_port_init(SPEAccessoryPort *port, SPEAccessoryTransport transport);
void spe_accessory_port_reset(SPEAccessoryPort *port);
/* Active-high logical bit mask. DIRECT8 uses raw active-low pin positions;
 * Banked16 modes use assembled word order; LOW_FIRST consumes0x0f0f.
 * CLINIC5/DRIVE8/DANCE_SERIAL9 use the ROM reader's assembled low-bit order.
 * PHONE_KEYPAD13: bits0..11 are keypad codes0..11, bit12 is call/on-off.
 * Microphone activity is a separate status bit, not a keypad button.
 * Physical numeric legends beyond those codes are unproven.
 * RHYTHM24: bits0..13=digital bytes,14..15=position enum,16=active-high
 * switch,17..20=live motion wire levels1..4; physical labels are not guessed.
 * Physical meanings such as pedal/horn/direction are not implied by a bit name.
 * Dance input is latched at the first clock of the next nine-bit poll. */
void spe_accessory_port_set_input(SPEAccessoryPort *port, uint32_t pressed);
/* PHONE_KEYPAD13 status bit5, latched with the next serial reply. */
void spe_accessory_port_set_microphone(SPEAccessoryPort *port, int active);
void spe_accessory_port_write(SPEAccessoryPort *port, uint8_t value);
uint8_t spe_accessory_port_read(const SPEAccessoryPort *port);

#ifdef __cplusplus
}
#endif
#endif
