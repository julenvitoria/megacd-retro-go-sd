/* Mega-CD on Gwenesis (mcd.c). */
#ifndef MCD_H
#define MCD_H
#include <stdint.h>

/* Where the Mega-CD's memories are: the platform puts each one where it fits.
 * All 16-bit words in host order (byte-swapped like Gwenesis' ROM_DATA). */
typedef struct {
  const unsigned char *bios;   /* 128 KB BOOT ROM (read only: may be in flash) */
  unsigned char *prg_ram;      /* 512 KB */
  unsigned char *wram;         /* Word RAM, 256 KB. In one piece, as the PRG-RAM: the 68000 core's PC is a
                                  host address, and code runs across the 128 KB (Sol-Feace) */
  unsigned char *pcm_ram[16];  /* 64 KB, in 4 KB pieces (each anywhere) */
} mcd_mem_t;

void mcd_alloc_state(void);   /* GW_MCD_ALLOC: allocate the state now (it is otherwise on demand) */
void mcd_alloc_tables(void);  /* the same, for the tables: after the big blocks, they fit in what those leave */
void mcd_init(const mcd_mem_t *mem, int pal, int samplerate);
int  mcd_load_cd(const char *path);   /* .cue, .iso or .bin; 0 = no CD image */
void mcd_swap_cd(const char *path);    /* open the tray, change the disc, close it (keeps path) */
int  mcd_disc_region(void);            /* 'U', 'E' or 'J', after mcd_load_cd() */
void mcd_reset(void);
/* A BIOS with a backup RAM of its own, from the next mcd_reset(): whether it is still on
 * (the one who calls changes what is in mcd_bram() at each turn), and not any more. */
void mcd_bios_memory(int on);
int  mcd_in_bios(void);
void mcd_bios_over(void);
void mcd_reset_player(void);            /* a reset, and its CD player */
#define MCD_BIOS_WAITS 0x08             /* its options: AUTORUN off */
#define MCD_BIOS_TITLE 0x10             /* and DISC ID on */
int  mcd_bios_options(const unsigned char *at, const unsigned char *end);       /* 64 bytes at 0x40 of that RAM, and its last 128; -1: none */
int  mcd_bios_options_set(unsigned char *at, unsigned char *end, int options);  /* 0: it cannot be */
void mcd_intro_mute(int on);            /* its intro without the music */
int  mcd_bios_race(void);               /* (mcd_main.c) */
/* The BIOS' intro, round and round until a button; from the next mcd_reset(). A
 * pad is as gwenesis_io.h has it, a bit at 0 is pressed. */
void mcd_hold_intro(int on);
void mcd_hold_frame(unsigned char pad, int menu);    /* every frame; menu: there has been one, its buttons do not count */
unsigned char mcd_hold_pad(unsigned char pad);       /* what the console is to see of it */
void mcd_maps_changed(void);
void mcd_audio(int16_t *fm, const int16_t *psg, int samples);
void mcd_pcm_lowpass(int hz);         /* a low-pass on the PCM chip alone, at hz (0 = off; -hz = fourth order) */
int  mcd_pcm_lowpass_hz(void);
int mcd_state_save(FILE *f, unsigned int disc, int *extra, unsigned int extra_size);   /* mcd_state.c */
int mcd_state_check(FILE *f, unsigned int *disc, char made_with[15]);
int mcd_state_load(FILE *f, int *extra, unsigned int extra_size);
void mcd_state_loaded(void);          /* what follows from the new state */
void mcd_stream_release(void);        /* closes the open track until it is read again */
void mcd_bram_check(void);            /* formats a blank backup RAM */
/* the backup RAM cartridge: a file of 8 to 512 KB (cd_cart.c) */
int cd_cart_plug(const char *path);   /* 1: there is one; before mcd_init(), or cd_cart_init() and a reset after it */
int cd_cart_make(const char *path);   /* a new one, 128 KB, formatted */
int cd_cart_flush(void);              /* what is not in the file yet */
void cd_cart_frame(void);             /* every frame: the same, a second after the last write */
void cd_cart_init(void);
unsigned char *mcd_bram(void);         /* the 8 KB backup RAM */
extern unsigned char mcd_bram_written; /* 60 at each write to it */
extern unsigned char mcd_bram_drive;   /* 1: only in the BIOS's own bytes */

/* the frame loop calls these instead of m68k_run (see mcd_host.c) */
void mcd_frame_start(void);
void mcd_line(unsigned int cycles);   /* run both CPUs to the end of a line */
void mcd_frame_end(void);
#endif
