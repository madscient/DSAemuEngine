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

/* The RTL keeps a pulse high for at least 512 of its 42.95454 MHz clocks
   (11.9 us), so that its output does not miss one that falls between two
   samples. */
#define KEYCLICK_CLOCK 42954540
#define KEYCLICK_MIN_HIGH 512

static void
set_bit (Y8960KEYCLICK *kc, uint8_t bit)
{
  if (bit && !kc->bit)
    kc->hold = (uint64_t)KEYCLICK_MIN_HIGH * kc->rate;
  kc->bit = bit;
}

Y8960KEYCLICK *
Y8960KEYCLICK_new (uint32_t rate)
{
  Y8960KEYCLICK *kc;

  if (rate == 0)
    return NULL;
  kc = (Y8960KEYCLICK *)calloc (1, sizeof (Y8960KEYCLICK));
  if (kc != NULL)
    kc->rate = rate;
  return kc;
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
  kc->hold = 0;
}

void
Y8960KEYCLICK_writePortC (Y8960KEYCLICK *kc, uint8_t val)
{
  set_bit (kc, val >> 7);
}

void
Y8960KEYCLICK_writeControl (Y8960KEYCLICK *kc, uint8_t val)
{
  if (val & 0x80)
    /* A mode set of the 8255 clears every output latch. */
    set_bit (kc, 0);
  else if (((val >> 1) & 7) == 7)
    /* Bit set/reset of port C bit 7. Bits 6-4 are not looked at. */
    set_bit (kc, val & 1);
}

int16_t
Y8960KEYCLICK_calc (Y8960KEYCLICK *kc)
{
  /* One output sample lasts KEYCLICK_CLOCK units of 1 / rate clock. The end of
     the shortest pulse falls inside a sample, which is the mean over it. */
  const uint64_t held = kc->hold < KEYCLICK_CLOCK ? kc->hold : KEYCLICK_CLOCK;

  kc->hold -= held;
  if (kc->bit)
    return KEYCLICK_LEVEL;
  return (int16_t)((held * KEYCLICK_LEVEL + KEYCLICK_CLOCK / 2) / KEYCLICK_CLOCK);
}
