#ifndef KEGA_PAPRIUM_BRIDGE_H
#define KEGA_PAPRIUM_BRIDGE_H
#include <stdint.h>
#include <stddef.h>
int paprium_active(void);
int paprium_cd_active(void);
size_t paprium_extra_state_size(void);
void paprium_shutdown(void);
void punchium_audio(int output_samples);
#endif
