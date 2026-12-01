#include "accessory_port.h"
#include <string.h>

void spe_accessory_port_reset(SPEAccessoryPort *port) {
  SPEAccessoryTransport transport;
  if (!port) return;
  transport = port->transport;
  memset(port, 0, sizeof(*port));
  port->transport = transport;
  port->dance_sample = 1;
}

void spe_accessory_port_init(SPEAccessoryPort *port, SPEAccessoryTransport transport) {
  if (!port) return;
  memset(port, 0, sizeof(*port));
  port->transport = transport;
  port->dance_sample = 1;
}


void spe_accessory_port_set_input(SPEAccessoryPort *port, uint32_t pressed) {
  if (!port) return;
  port->pressed = pressed & spe_accessory_port_button_mask(port->transport);
}

void spe_accessory_port_set_microphone(SPEAccessoryPort *port, int active) {
  if (port) port->microphone_active = !!active;
}

static uint16_t dance_frame(uint16_t pressed) {
  /* Dance ROM $198cc..$19920 remaps these eight sampled wire bits, then NOTs
   * the result. Its first (ninth) sample is a zero framing/validity bit. */
  uint16_t released = (uint16_t)~pressed;
  return (uint16_t)(((released & 0x01u) << 7) |
                    ((released & 0x02u) << 5) |
                    ((released & 0x04u) >> 1) |
                    ((released & 0x08u) >> 3) |
                    ((released & 0xf0u) >> 2));
}

/* Doraemon software sends prefix57 + command70(reset)/71(poll), LSB first.
 * Its startup gates require readybit5 and clear errorbit7; low5 inputs are
 * active-low. This is an input-only connected-device model, not toy audio.
 * Proven output setters0..2A/3F with builder flags0/80/C0 are ACKed without
 * rendering toy audio; FF sentinel, unsupported commands and malformed frames
 * preserve the idle/errorFF reply. */
static uint8_t command_reply(const SPEAccessoryPort *port) {
  if (!port->serial_reply_valid) return 0xff;
  if (port->transport == SPE_ACCESSORY_PHONE_KEYPAD13) {
    unsigned key;
    uint8_t code = 0x0f;
    for (key = 0; key < 12; ++key) if (port->pressed & (1u << key)) { code = (uint8_t)key; break; }
    /* Telephone status: low4 keypad, bit4 call, bit5 microphone envelope.
     * Denwa native poll $2e7a retains the high nibble; its input monitor
     * $3636 and gameplay consumers $a7ec/$79d88 test bit5 independently. */
    return (uint8_t)(code | ((port->pressed & 0x1000u) ? 0x10u : 0) |
                     (port->microphone_active ? 0x20u : 0));
  }
  return (uint8_t)(0x20u | ((~port->pressed) & 0x1fu));
}

static void command_serial_write(SPEAccessoryPort *port, uint8_t value) {
  if (value == 0 || value == 0x20) {
    port->serial_low = 1;
    port->serial_data = (uint8_t)((value >> 5) & 1u);
  } else if (value == 0x40 || value == 0x60) {
    if (port->serial_low) {
      if (port->serial_index >= 8) { port->serial_index = 0; port->serial_tx = 0; }
      if (!port->serial_index)
        port->serial_reply = command_reply(port);
      port->serial_tx |= (uint8_t)(port->serial_data << port->serial_index);
      port->serial_sample = (uint8_t)((port->serial_reply >> port->serial_index) & 1u);
      ++port->serial_index;
      port->serial_low = 0;
    } else if (value == 0x60) {
      if (port->serial_index == 8) {
        if (port->serial_expect_command) {
          if (port->transport == SPE_ACCESSORY_PHONE_KEYPAD13) {
            port->serial_reply_valid = port->serial_tx == 0x80 || port->serial_tx == 0x81;
          } else {
            unsigned command = port->serial_tx, id = command & 0x3fu, flags = command & 0xc0u;
            /* ROMbd90..bdd8 builds0/80/C0 flag combinations; bf26 accepts
             * output IDs1..2A,0=stop,3F=combined sentinel. FF means no queued
             * command, and flag40 alone is not produced by these builders.
             * ACK valid setters as connected even though toy audio is absent. */
            port->serial_reply_valid = command == 0x70 || command == 0x71 ||
              (command != 0xff && flags != 0x40 && (id <= 0x2a || id == 0x3f));
          }
          port->serial_expect_command = 0;
        } else {
          port->serial_reply_valid = 0;
          port->serial_expect_command = port->serial_tx == (port->transport == SPE_ACCESSORY_PHONE_KEYPAD13 ? 0x51 : 0x57);
        }
      } else {
        port->serial_reply_valid = 0;
        port->serial_expect_command = 0;
      }
      port->serial_index = 0;
      port->serial_tx = 0;
      port->serial_sample = 1;
    }
  }
}

static void town_write(SPEAccessoryPort *port, uint8_t value) {
  if (value == 0 || value == 0x20) {
    port->dance_low = 1;
  } else if (value == 0x40 || value == 0x60) {
    if (port->dance_low) {
      if (!port->dance_index) {
        unsigned bit;
        port->dance_frame = 0;
        /* Sample0 is framing0; samples1..9 map directly to logical0..8. */
        for (bit = 0; bit < 9; ++bit)
          if (!(port->pressed & (1u << bit))) port->dance_frame |= (uint16_t)(1u << (8-bit));
      }
      if (port->dance_index < 10) {
        port->dance_sample = (uint8_t)((port->dance_frame >> (9-port->dance_index)) & 1u);
        ++port->dance_index;
        port->dance_active = 1;
      }
      port->dance_low = 0;
    } else if (value == 0x60) {
      port->dance_index = 0; port->dance_sample = 1; port->dance_active = 0;
    }
  }
}

static void rhythm_latch(SPEAccessoryPort *port) {
  static const uint8_t positions[14] = {6,7,8,12,13,14,15,16,20,21,11,17,18,19};
  unsigned i, position = (port->pressed >> 14)&3u;
  uint32_t frame = (1u<<5)|(1u<<9)|(1u<<10);
  for (i = 0; i < 14; ++i) if (!(port->pressed & (1u<<i))) frame |= 1u<<positions[i];
  if (position) frame &= ~(1u<<(position==1?5:(position==2?9:10)));
  if (port->pressed & (1u<<16)) frame |= 1u<<22;
  /* Framing/presence positions0/23 are zero. Motion positions1..4 are read
   * live below, including the high-rate interrupt's samples2/3. */
  port->rhythm_frame = frame; port->rhythm_position = 0;
}
static void rhythm_write(SPEAccessoryPort *port, uint8_t value) {
  if (value == 0x20) {
    port->rhythm_latch_phase = port->rhythm_latch_phase == 2 ? 3 : 1;
    port->rhythm_clock = 0;
  } else if (value == 0x60) {
    port->rhythm_latch_phase = port->rhythm_latch_phase == 1 ? 2 : 0;
    port->rhythm_clock = 0;
  } else if (value == 0x40) {
    port->rhythm_latch_phase = 0; port->rhythm_clock = 1;
  } else if (value == 0) {
    if (port->rhythm_latch_phase == 3) rhythm_latch(port);
    else if (port->rhythm_clock && port->rhythm_position < 23) ++port->rhythm_position;
    port->rhythm_latch_phase = 0; port->rhythm_clock = 0;
  }
}

void spe_accessory_port_write(SPEAccessoryPort *port, uint8_t value) {
  if (!port) return;
  switch (port->transport) {
    case SPE_ACCESSORY_RHYTHM24:
      rhythm_write(port, value);
      break;
    case SPE_ACCESSORY_CLINIC5:
    case SPE_ACCESSORY_DRIVE8:
    case SPE_ACCESSORY_BANK16_HIGH_FIRST:
    case SPE_ACCESSORY_BANK16_LOW_FIRST:
    case SPE_ACCESSORY_HAIR16:
      if (value == 0 || value == 1) port->select = value;
      break;
    case SPE_ACCESSORY_PHONE_KEYPAD13:
    case SPE_ACCESSORY_DORA_SERIAL5:
      command_serial_write(port, value);
      break;
    case SPE_ACCESSORY_TOMICA_SERIAL10:
      town_write(port, value);
      break;
    case SPE_ACCESSORY_RESCUE_SERIAL14:
    case SPE_ACCESSORY_DANCE_SERIAL9:
      if (value == 0x40) {
        port->dance_low = 1;
      } else if (value == 0x60) {
        if (port->dance_low) {
          unsigned count = port->transport == SPE_ACCESSORY_RESCUE_SERIAL14 ? 14 : 9;
          if (!port->dance_index) port->dance_frame = port->transport == SPE_ACCESSORY_RESCUE_SERIAL14
            ? (uint16_t)((~port->pressed) & 0x1fffu) : dance_frame(port->pressed);
          if (port->dance_index < count) {
            port->dance_sample = (uint8_t)((port->dance_frame >> (count-1-port->dance_index)) & 1u);
            ++port->dance_index;
            port->dance_active = 1;
          }
          port->dance_low = 0;
        } else {
          /* Unclocked $60 before/after the ROM's nine-clock loop ends a poll. */
          port->dance_index = 0;
          port->dance_sample = 1;
          port->dance_active = 0;
        }
      }
      break;
    default:
      /* Direct-byte output/actuator writes have no evidenced input effect. */
      break;
  }
}

uint8_t spe_accessory_port_read(const SPEAccessoryPort *port) {
  uint16_t released;
  if (!port) return 0xff;
  released = (uint16_t)~port->pressed;
  switch (port->transport) {
    case SPE_ACCESSORY_RHYTHM24: {
      unsigned position = port->rhythm_position;
      unsigned sample = position>=1 && position<=4
        ? (unsigned)((port->pressed >> (16+position)) & 1u)
        : (unsigned)((port->rhythm_frame >> position) & 1u);
      return (uint8_t)(0xfeu | sample);
    }
    case SPE_ACCESSORY_DIRECT8:
      return (uint8_t)released;
    case SPE_ACCESSORY_CLINIC5:
      return port->select ? (uint8_t)(0xf0u | (released & 0x0fu))
                          : (uint8_t)(0xfeu | ((released >> 4) & 1u));
    case SPE_ACCESSORY_DRIVE8:
      return (uint8_t)(0xf0u | ((released >> (port->select ? 4 : 0)) & 0x0fu));
    case SPE_ACCESSORY_BANK16_HIGH_FIRST:
      return (uint8_t)(released >> (port->select ? 0 : 8));
    case SPE_ACCESSORY_BANK16_LOW_FIRST:
      return (uint8_t)(released >> (port->select ? 8 : 0));
    case SPE_ACCESSORY_HAIR16:
      return port->select ? (uint8_t)(released >> 8) : (uint8_t)(released ^ 8u);
    case SPE_ACCESSORY_PHONE_KEYPAD13:
    case SPE_ACCESSORY_DORA_SERIAL5:
      return (uint8_t)(0xfeu | (port->serial_index ? port->serial_sample : 1u));
    case SPE_ACCESSORY_TOMICA_SERIAL10:
    case SPE_ACCESSORY_RESCUE_SERIAL14:
    case SPE_ACCESSORY_DANCE_SERIAL9:
      return port->dance_active ? (uint8_t)(0xfeu | port->dance_sample) : 0xff;
    default:
      return 0xff;
  }
}
