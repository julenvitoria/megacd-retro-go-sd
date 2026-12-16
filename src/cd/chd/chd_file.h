/* A disc in one .chd file (MAME's format, version 5), for little memory: hunks
 * of one or two sectors, "chdman createcd -hs 4896 -c cdzl,cdfl" (LZMA is
 * read too, but slow). The disc is seen as one
 * raw image, 2352 bytes a sector, music in little endian. */
#ifndef CHD_FILE_H
#define CHD_FILE_H
#include <stdint.h>

#define CHD_WORK 8192          /* what a hunk is read and decoded in */

enum { CHD_OK = 0, CHD_BAD = -1, CHD_BIG_HUNKS = -2, CHD_NO_MEMORY = -3, CHD_CODEC = -4 };
int chd_load(uint8_t *work);   /* the .chd the functions below read; work: CHD_WORK bytes */
void chd_unload(void);
int chd_track(int track, char text[256]);   /* its metadata, or 0: "TRACK:1 TYPE:..." in order from 0 */
void chd_music_from(uint32_t sector);       /* the first one of audio */
uint32_t chd_hunk_bytes(void);              /* as given out, 2352 a sector */
uint32_t chd_size(void);
int chd_hunk(uint32_t hunk, uint8_t *work); /* decoded at the start of work; 0: ok */

/* from whoever uses it: n bytes at pos, both multiples of 512, in one go; map:
 * the map and the metadata, which are far from the hunks. The bytes read. */
int mcd_chd_io(int map, uint32_t pos, uint8_t *dst, int n);
void *mcd_alloc(size_t size);
#endif
