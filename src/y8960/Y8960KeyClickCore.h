/*
   The 1 bit sound port of the Y8960 cartridge, 2026 by madscient.
   MIT License, as the rest of this repository.

   The cartridge snoops the writes to the MSX's PPI (I/O AAh and ABh) for port
   C bit 7 and never answers a read. Written from the behaviour of the
   cartridge's RTL (ppi_1bit_sound.v as of hra1129/Y8960_Cartridge v0.9.23).
   No code is taken from it.

   The caller decodes the I/O address: Y8960KEYCLICK_writePortC is AAh and
   Y8960KEYCLICK_writeControl is ABh.
*/
#ifndef _Y8960_KEYCLICK_CORE_H_
#define _Y8960_KEYCLICK_CORE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct __Y8960KEYCLICK {
  uint32_t rate;
  uint8_t bit;
  uint64_t hold; /* what is left of the shortest pulse, in units of 1 / rate RTL clock */
} Y8960KEYCLICK;

/* rate: the output rate in Hz. NULL if 0. */
Y8960KEYCLICK *Y8960KEYCLICK_new(uint32_t rate);
void Y8960KEYCLICK_delete(Y8960KEYCLICK *kc);
void Y8960KEYCLICK_reset(Y8960KEYCLICK *kc);
void Y8960KEYCLICK_writePortC(Y8960KEYCLICK *kc, uint8_t val);
void Y8960KEYCLICK_writeControl(Y8960KEYCLICK *kc, uint8_t val);
int16_t Y8960KEYCLICK_calc(Y8960KEYCLICK *kc);

#ifdef __cplusplus
}
#endif

#endif
