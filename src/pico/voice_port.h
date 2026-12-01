#ifndef SEGAPICO_VOICE_PORT_H
#define SEGAPICO_VOICE_PORT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Deterministic Voice Pico register model, not Japanese speech recognition.
 * Register offsets0(data),2(status),4(reset) accept full bus addresses too.
 * Native result0 means no match; virtual word_index0..9 maps to result1..10.
 * Word names must be bound separately using per-game/manual evidence. */
typedef struct {
  uint16_t responses[8];
  uint16_t enabled_word_mask, last_result_word;
  uint8_t head, count, listening, recognition_mode, sensitivity;
  uint8_t volume_active, have_result, detail_index;
  uint32_t unsupported_commands, dropped_responses;
} SPEVoicePort;
void spe_voice_port_init(SPEVoicePort *port);
void spe_voice_port_reset(SPEVoicePort *port);
uint16_t spe_voice_port_read(SPEVoicePort *port, uint32_t reg);
void spe_voice_port_write(SPEVoicePort *port, uint32_t reg, uint16_t value);
void spe_voice_port_set_volume_active(SPEVoicePort *port, int active);
/* Explicit virtual recognition event; returns1 only if listening, enabled and
 * accepted. Index0 is a valid event. No result is generated from volume/noise. */
int spe_voice_port_submit_word(SPEVoicePort *port, uint8_t word_index);
int spe_voice_port_listening(const SPEVoicePort *port);
uint16_t spe_voice_port_word_mask(const SPEVoicePort *port);
unsigned spe_voice_port_word_count(const SPEVoicePort *port);
#ifdef __cplusplus
}
#endif
#endif
