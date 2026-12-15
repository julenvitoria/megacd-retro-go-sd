/* Mega-CD on Gwenesis (mcd.c). */
#ifndef MCD_H
#define MCD_H
#include <stdint.h>

/* bios: 128 KB, byte-swapped like Gwenesis' ROM_DATA */
void mcd_init(const unsigned char *bios, int pal, int samplerate);
int  mcd_load_cd(const char *path);   /* .cue, .iso or .bin; 0 = no CD image */
void mcd_reset(void);
void mcd_maps_changed(void);
void mcd_audio(int16_t *out, int samples);
void mcd_bram_check(void);            /* formats a blank backup RAM */
unsigned char *mcd_bram(void);         /* the 8 KB backup RAM */

/* the frame loop calls these instead of m68k_run (see mcd_host.c) */
void mcd_frame_start(void);
void mcd_line(unsigned int cycles);   /* run both CPUs to the end of a line */
void mcd_frame_end(void);
#endif
