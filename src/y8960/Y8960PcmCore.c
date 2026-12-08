/*
   The turboR PCM of the Y8960 cartridge, 2026 by madscient.
   MIT License, as the rest of this repository. See Y8960PcmCore.h.
*/
#include <stdlib.h>

#include "Y8960PcmCore.h"

/* A5h. FILT (b2) and SMPL (b4) only steer the sample-and-hold, which no
   output depends on. */
#define PCM_ADDA     0x01 /* 1: the output follows A4h at once, 0: double buffered */
#define PCM_MUTE_OFF 0x02
#define PCM_SEL      0x08

/* Clocks between hand-overs of the double buffer, counted from reset. The RTL
   counts them with an LFSR, whose period is 1364. */
#define PCM_PERIOD 1364

/* The RTL mixer adds the byte x64 at a fixed gain of 128, the scale of one SCC
   channel. The other Y8960 cores come out at a quarter of what their blocks
   feed the RTL mixer, so this one does too. */
#define PCM_SCALE 16

static int32_t
level (const Y8960PCM *pcm)
{
  if (!(pcm->ctrl & PCM_MUTE_OFF))
    return 0;
  /* SEL routes the recording input to the output. The cartridge ties that
     input to silence, but the RTL turns it into 127 - 0, a DC near the top of
     the range; this follows the intent, silence. */
  if (pcm->ctrl & PCM_SEL)
    return 0;
  /* The RTL outputs 127 - byte, so a larger byte is a lower level. */
  return 127 - (int32_t)((pcm->ctrl & PCM_ADDA) ? pcm->da0 : pcm->da1);
}

/* a / b rounded to the nearest, halves up. b > 0. */
static int64_t
round_div (int64_t a, int64_t b)
{
  const int64_t n = 2 * a + b, d = 2 * b;
  return n >= 0 ? n / d : -((-n + d - 1) / d);
}

Y8960PCM *
Y8960PCM_new (uint32_t clk, uint32_t rate)
{
  Y8960PCM *pcm;

  if (clk == 0 || rate == 0)
    return NULL;
  pcm = (Y8960PCM *)calloc (1, sizeof (Y8960PCM));
  if (pcm == NULL)
    return NULL;
  pcm->clk = clk;
  pcm->rate = rate;
  Y8960PCM_reset (pcm);
  return pcm;
}

void
Y8960PCM_delete (Y8960PCM *pcm)
{
  free (pcm);
}

void
Y8960PCM_reset (Y8960PCM *pcm)
{
  /* 127 is level 0. */
  pcm->da0 = 127;
  pcm->da1 = 127;
  pcm->ctrl = 0;
  pcm->phase = 0;
}

void
Y8960PCM_writeData (Y8960PCM *pcm, uint8_t val)
{
  pcm->da0 = val;
}

void
Y8960PCM_writeControl (Y8960PCM *pcm, uint8_t val)
{
  pcm->ctrl = val;
}

int16_t
Y8960PCM_calc (Y8960PCM *pcm)
{
  /* One output sample lasts clk units of 1 / rate clock. The hand-over falls
     anywhere inside a sample, so the sample is the mean level over it. */
  const uint64_t period = (uint64_t)PCM_PERIOD * pcm->rate;
  uint64_t left = pcm->clk;
  int64_t sum = 0;

  while (pcm->phase + left >= period)
  {
    const uint64_t part = period - pcm->phase;
    sum += (int64_t)level (pcm) * (int64_t)part;
    left -= part;
    pcm->da1 = pcm->da0;
    pcm->phase = 0;
  }
  sum += (int64_t)level (pcm) * (int64_t)left;
  pcm->phase += left;

  return (int16_t)round_div (sum * PCM_SCALE, (int64_t)pcm->clk);
}
