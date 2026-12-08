/*
   The 1 bit sound port of the Y8960 cartridge, 2026 by madscient.
   MIT License, as the rest of this repository. See Y8960KeyClickCore.h.
*/
#include <stdlib.h>

#include "Y8960KeyClickCore.h"

/* The RTL mixer steps 2^14 for the bit, the swing of one SSG channel at the
   full level. The other Y8960 cores come out at a quarter of what their blocks
   feed the RTL mixer, so this one does too. The RTL mixer also cuts the DC of
   the bit; that is left to the application, as it is for the SSG. */
#define KEYCLICK_LEVEL 4096

Y8960KEYCLICK *
Y8960KEYCLICK_new (void)
{
  return (Y8960KEYCLICK *)calloc (1, sizeof (Y8960KEYCLICK));
}

void
Y8960KEYCLICK_delete (Y8960KEYCLICK *kc)
{
  free (kc);
}

void
Y8960KEYCLICK_reset (Y8960KEYCLICK *kc)
{
  kc->bit = 0;
}

void
Y8960KEYCLICK_writePortC (Y8960KEYCLICK *kc, uint8_t val)
{
  kc->bit = val >> 7;
}

void
Y8960KEYCLICK_writeControl (Y8960KEYCLICK *kc, uint8_t val)
{
  if (val & 0x80)
    /* A mode set of the 8255 clears every output latch. */
    kc->bit = 0;
  else if (((val >> 1) & 7) == 7)
    /* Bit set/reset of port C bit 7. Bits 6-4 are not looked at. */
    kc->bit = val & 1;
}

int16_t
Y8960KEYCLICK_calc (const Y8960KEYCLICK *kc)
{
  return kc->bit ? KEYCLICK_LEVEL : 0;
}
