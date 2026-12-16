/* The codecs of a CHD of a CD, written for little memory. Each decodes a whole
 * hunk from memory; the return value is the bytes of src taken, or -1. */
#ifndef CHD_CODECS_H
#define CHD_CODECS_H
#include <stdint.h>

#define CHD_LZMA_WORK (2 * (1846 + (0x300 << 3)))   /* lc 3, lp 0: chdman's only choice */
#define CHD_INFLATE_WORK 2560
int chd_lzma(uint8_t *dst, int size, const uint8_t *src, int len, uint16_t *work);
int chd_inflate(uint8_t *dst, int size, const uint8_t *src, int len, void *work);
/* 16-bit stereo, samples in big endian (as a CHD keeps them) or little */
int chd_flac(uint8_t *dst, int size, const uint8_t *src, int len, int big_endian);
#endif
