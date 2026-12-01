#include "voice_port.h"
#include <string.h>
static int queue(SPEVoicePort *port, uint16_t response) {
  if (port->count == 8) { ++port->dropped_responses; return 0; }
  port->responses[(port->head+port->count)&7u] = response;
  ++port->count; return 1;
}
static void discard_recognition(SPEVoicePort *port) {
  uint16_t keep[8]; unsigned i, count = 0;
  for (i = 0; i < port->count; ++i) {
    uint16_t response = port->responses[(port->head+i)&7u];
    if ((response & 0xe000u) != 0x4000u) keep[count++] = response;
  }
  port->head = 0; port->count = (uint8_t)count;
  for (i = 0; i < count; ++i) port->responses[i] = keep[i];
}
void spe_voice_port_reset(SPEVoicePort *port) { if (port) memset(port,0,sizeof(*port)); }
void spe_voice_port_init(SPEVoicePort *port) { spe_voice_port_reset(port); }
int spe_voice_port_listening(const SPEVoicePort *port) { return port && port->listening; }
uint16_t spe_voice_port_word_mask(const SPEVoicePort *port) { return port ? port->enabled_word_mask : 0; }
unsigned spe_voice_port_word_count(const SPEVoicePort *port) {
  unsigned count = 0; uint16_t mask = spe_voice_port_word_mask(port);
  while (mask) { count += mask&1u; mask >>= 1; } return count;
}
void spe_voice_port_set_volume_active(SPEVoicePort *port, int active) {
  if (port) port->volume_active = active != 0;
}
int spe_voice_port_submit_word(SPEVoicePort *port, uint8_t word_index) {
  if (!port || !port->listening || word_index >= 10 || !(port->enabled_word_mask & (1u<<word_index))) return 0;
  /* ROM2374: low4 is wordID; flags6..7=0 means success; score8..12=31 is
   * the strongest virtual match (native threshold comparison accepts>=). */
  if (!queue(port,(uint16_t)(0x5f00u+word_index+1u))) return 0;
  port->last_result_word = (uint16_t)(word_index+1u);
  port->have_result = 1; port->detail_index = 0; port->listening = 0;
  return 1;
}
uint16_t spe_voice_port_read(SPEVoicePort *port, uint32_t reg) {
  uint16_t result;
  if (!port) return 0xffff;
  switch (reg & 0xffffu) {
    case 0:
      if (!port->count) return 0xffff;
      result = port->responses[port->head]; port->head = (uint8_t)((port->head+1)&7u); --port->count;
      return result;
    case 2:
      /* Bit1=data available; bit0=transmit busy. Virtual command processing is
       * immediate, so busy stays clear; data-ready is never unconditional. */
      return port->count ? 2 : 0;
    default: return 0xffff;
  }
}
void spe_voice_port_write(SPEVoicePort *port, uint32_t reg, uint16_t value) {
  if (!port) return;
  if ((reg & 0xffffu) == 4) {
    if (value == 0xffff) spe_voice_port_reset(port); else ++port->unsupported_commands;
    return;
  }
  if ((reg & 0xffffu) != 0) { ++port->unsupported_commands; return; }
  if (value == 0x2000) {
    /* Packetd974 tests only threshold/volume-detected bit2 of this response.
     * No linear ADC range or calibrated sensitivity relationship is invented. */
    queue(port,(uint16_t)(0x2000u | (port->volume_active ? 4u : 0u)));
  } else if ((value & 0xf000u) == 0x4000u) {
    discard_recognition(port);
    port->enabled_word_mask = value & 0x03ffu;
    port->recognition_mode = (uint8_t)((value >> 10)&3u);
    port->listening = port->enabled_word_mask != 0;
    port->have_result = 0; port->detail_index = 0;
    /* Recognition has no completion until an explicit enabled word event. */
  } else if (value == 0x6000) {
    discard_recognition(port); port->listening = 0; port->have_result = 0;
    queue(port,0x6000);
  } else if ((value & 0xffc0u) == 0x8000u) {
    port->sensitivity = (uint8_t)(value & 0x3fu);
    queue(port,value);
  } else if (value == 0xa000 && port->have_result && port->detail_index < 3) {
    /* Virtual result continuation: retain the explicitly chosen word identifier
     * for the first detail; remaining virtual quality/detail payloads are zero.
     * These values are not a reconstruction of physical recognizer firmware. */
    queue(port,(uint16_t)(0x4000u | (port->detail_index ? 0u : port->last_result_word)));
    ++port->detail_index;
  } else {
    ++port->unsupported_commands; /* No fabricated ready/result for unknown commands. */
  }
}
