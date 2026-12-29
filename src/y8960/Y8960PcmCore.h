/*
   The turboR PCM of the Y8960 cartridge (I/O A4h and A5h), 2026 by madscient.
   MIT License, as the rest of this repository.

   Written from the behaviour of the cartridge's RTL (tr_pcm.v as of
   hra1129/Y8960_Cartridge v0.9.23). No code is taken from it. Only what
   reaches the sound output is modelled: the sample-and-hold, the comparator
   and the 2 bit counter are only read back, and FmEngineApi has no reads. The
   mute bit of the RTL silences the whole cartridge; here it silences only this
   chip, as the others are separate instances.

   The caller decodes the I/O address: Y8960PCM_writeData is A4h and
   Y8960PCM_writeControl is A5h.
*/
#ifndef _Y8960_PCM_CORE_H_
#define _Y8960_PCM_CORE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct __Y8960PCM {
  uint32_t clk, rate;
  uint8_t da0;    /* written by A4h */
  uint8_t da1;    /* the second buffer, loaded from da0 at each hand-over */
  uint8_t ctrl;   /* A5h */
  uint64_t phase; /* time since the last hand-over, in units of 1 / rate clock */
} Y8960PCM;

Y8960PCM *Y8960PCM_new(uint32_t clk, uint32_t rate);
void Y8960PCM_delete(Y8960PCM *pcm);
void Y8960PCM_reset(Y8960PCM *pcm);
void Y8960PCM_writeData(Y8960PCM *pcm, uint8_t val);
void Y8960PCM_writeControl(Y8960PCM *pcm, uint8_t val);
int16_t Y8960PCM_calc(Y8960PCM *pcm);

#ifdef __cplusplus
}
#endif

#endif
