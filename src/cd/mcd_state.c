/* Save states of the Mega-CD (~1 MB): everything that the emulated machine
 * remembers between two frames, straight to the file (no RAM for a copy).
 *
 *   "MCDS", version, bytes of the whole file, disc number, 16 bytes of the BIOS
 *   header; the CD side (scd_context_save() and what it calls, through
 *   save_param/load_param in shared.h); the Mega Drive side (Gwenesis' own
 *   functions); the end mark.
 *
 * Not in it: the backup RAM, which is a file of its own -- loading a state
 * must not undo a save made inside the game. Nor anything that is a pointer:
 * the maps and the disc's files stay those of this run.
 * Any change to what is written needs another MCD_STATE_VERSION. */
#include "shared.h"
#include "mcd.h"
#include "z80inst.h"
#include <stddef.h>

/* (Gwenesis' headers and shared.h define the same types) */
#define PART(p) void gwenesis_##p##_save_state(FILE *file); void gwenesis_##p##_load_state(FILE *file, int ss_version);
PART(io) PART(bus) PART(vdp_gfx) PART(vdp_mem) PART(z80inst) PART(ym2612) PART(sn76489)

#define MCD_STATE_VERSION 1
#define MCD_STATE_END     0x444e4521u
#define STATE_PIECE       0x4000          /* the watchdog, between pieces */

typedef struct {
  char magic[4];
  uint32 version, size, disc;
  uint8 bios[16];
} state_header_t;

static FILE *sf;
static uint8 state_bad;

#if defined(GW_MCD_ALLOC) && !defined(MCD_M7)   /* the console */
void wdog_refresh(void);
#else
#define wdog_refresh() ((void)0)
#endif

void mcd_state_write(const void *p, unsigned int n)
{
  while (n && !state_bad)
  {
    unsigned int k = n < STATE_PIECE ? n : STATE_PIECE;
    if (fwrite(p, 1, k, sf) != k) state_bad = 1;
    p = (const uint8 *)p + k;
    n -= k;
    wdog_refresh();
  }
}

void mcd_state_read(void *p, unsigned int n)
{
  while (n)
  {
    unsigned int k = n < STATE_PIECE ? n : STATE_PIECE;
    if (state_bad || fread(p, 1, k, sf) != k) { state_bad = 1; memset(p, 0, k); }
    p = (uint8 *)p + k;
    n -= k;
    wdog_refresh();
  }
}

/* a 68000: from its polling state to where the structure turns into host data */
#define CPU_BYTES (offsetof(m68ki_cpu_core, aerr_trap) - offsetof(m68ki_cpu_core, poll))

void mcd_state_cpu(m68ki_cpu_core *cpu, int load)
{
  void (*io)(void *, unsigned int) = load ? mcd_state_read : (void (*)(void *, unsigned int))mcd_state_write;
  io(&cpu->poll, CPU_BYTES);
  io(&cpu->tracing, sizeof cpu->tracing);
  io(&cpu->address_space, sizeof cpu->address_space);
  io(&cpu->irq_latency, sizeof cpu->irq_latency);
  io(&cpu->refresh_cycles, sizeof cpu->refresh_cycles);
}

static void state_bios(uint8 b[16]) { memcpy(b, ROM_DATA + 0x180, 16); }

/* the PCM's and the music's samples on their way out: as the PCM's position is
 * one that games read, without them the machine would not go on the same */
static void state_sound(int load)
{
  void (*io)(void *, unsigned int) = load ? mcd_state_read : (void (*)(void *, unsigned int))mcd_state_write;
  for (int b = 1; b <= 2; b++)
  {
    unsigned int size, have;
    void *p = blip_memory(snd.blips[b], &size);
    have = size;
    io(&have, sizeof have);
    if (have != size) { state_bad = 1; return; }
    io(p, size);
  }
  io(mcd_blip_rem, sizeof mcd_blip_rem);
  io(&scd.pcm_hw.cycles, sizeof scd.pcm_hw.cycles);
}

/* The frame loop's own variables come in extra[]. */
int mcd_state_save(FILE *f, unsigned int disc, int *extra, unsigned int extra_size)
{
  state_header_t h = { { 'M', 'C', 'D', 'S' }, MCD_STATE_VERSION, 0, disc, { 0 } };
  uint32 end = MCD_STATE_END;
  s68k_hold_settle();
  Z80_IDLE_FLUSH();   /* before the Z80's RAM goes by, not after it */
  sf = f;
  state_bad = 0;
  state_bios(h.bios);
  mcd_state_write(&h, sizeof h);
  mcd_state_write(extra, extra_size);
  scd_context_save(NULL);
  state_sound(0);
  mcd_state_cpu(&m68k, 0);
  gwenesis_io_save_state(f);
  gwenesis_bus_save_state(f);
  gwenesis_vdp_gfx_save_state(f);
  gwenesis_vdp_mem_save_state(f);
  gwenesis_z80inst_save_state(f);
  gwenesis_ym2612_save_state(f);
  gwenesis_sn76489_save_state(f);
  mcd_state_write(&end, sizeof end);
  /* the size last: a file cut short keeps a 0 */
  h.size = (uint32)ftell(f);
  if (fseek(f, 0, SEEK_SET)) state_bad = 1;
  mcd_state_write(&h, sizeof h);
  return !state_bad;
}

/* The state in f is whole and for this BIOS? *disc = the disc it needs.
 * -1: whole, but made with another BIOS: its number ("BR 000003-1.10"). */
int mcd_state_check(FILE *f, unsigned int *disc, char made_with[15])
{
  state_header_t h;
  uint8 bios[16];
  sf = f;
  state_bad = 0;
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  mcd_state_read(&h, sizeof h);
  state_bios(bios);
  *disc = h.disc;
  if (state_bad || memcmp(h.magic, "MCDS", 4) || h.version != MCD_STATE_VERSION ||
      !h.size || h.size > (uint32)size)
    return 0;
  if (!memcmp(h.bios, bios, sizeof bios)) return 1;
  for (int k = 0; k < 14; k++) made_with[k] = h.bios[k ^ 1];   /* (as in the ROM: each word swapped) */
  made_with[14] = 0;
  return -1;
}

/* After mcd_state_check(), with the right disc in. 0: it went wrong half way,
 * and the machine needs a reset. */
int mcd_state_load(FILE *f, int *extra, unsigned int extra_size)
{
  uint32 end = 0;
  s68k_hold_drop();
  Z80_IDLE_FLUSH();   /* before the Z80's RAM goes by, not after it */
  sf = f;
  state_bad = 0;
  fseek(f, sizeof(state_header_t), SEEK_SET);
  mcd_state_read(extra, extra_size);
  scd_context_load(NULL, "GENPLUS-GX 1.7.6");
  state_sound(1);
  mcd_state_cpu(&m68k, 1);
  gwenesis_io_load_state(f, 3);
  gwenesis_bus_load_state(f, 3);
  gwenesis_vdp_gfx_load_state(f, 3);
  gwenesis_vdp_mem_load_state(f, 3);
  gwenesis_z80inst_load_state(f, 3);
  gwenesis_ym2612_load_state(f, 3);
  gwenesis_sn76489_load_state(f, 3);
  mcd_state_read(&end, sizeof end);
  mcd_state_loaded();
  return !state_bad && end == MCD_STATE_END;
}
