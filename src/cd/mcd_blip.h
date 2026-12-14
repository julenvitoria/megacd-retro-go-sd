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
#endif
