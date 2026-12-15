/* GPGX's sound output for the Mega-CD chips: blip_buf (LGPL, Shay Green),
 * the same buffers GPGX keeps in snd.blips (1 = PCM, 2 = CD-DA). */
#ifndef MCD_BLIP_H
#define MCD_BLIP_H
#include "blip_buf.h"


typedef struct
{
  int sample_rate;
  double frame_rate;
  int enabled;
  blip_t *blips[4];
} t_snd;
extern t_snd snd;

/* GW_MCD: the buffers are mono (blip_buf.c built with BLIP_MONO: half the
 * memory, and the output is mono anyway); the chips still give left and
 * right, mixed here. */
#ifdef BLIP_MONO
extern int mcd_blip_rem[4];   /* mcd.c: what halving left over, per buffer */
static inline void mcd_blip_add_delta_fast(blip_t *m, unsigned int t, int l, int r)
{
  /* (l + r) / 2 without drift: the deltas add up to exactly half the sum */
  int *rem = &mcd_blip_rem[m == snd.blips[1] ? 1 : 2];
  int s = l + r + *rem;
  *rem = s & 1;
  blip_add_delta_fast(m, t, s >> 1);
}
#define blip_add_delta_fast(m, t, l, r) mcd_blip_add_delta_fast(m, t, l, r)
#endif
#endif
