#define _GNU_SOURCE   /* (fopencookie, on the PC) */
/*
 * Mega-CD on Gwenesis: the pieces of Genesis Plus GX's system.c / loadrom.c
 * / s68kcpu.c that the CD hardware needs, and the frame loop.
 *
 *   mcd_init(bios)    after Gwenesis' load_cartridge() + power_on(); the BIOS
 *                     must already be ROM_DATA (Gwenesis maps it like a cart)
 *   mcd_load_cd(cue)  insert a disc (.cue/.iso/.bin)
 *   mcd_reset()       after Gwenesis' reset_emulation()
 *   mcd_frame(cb)     one video frame (cb renders a line)
 *   mcd_audio(fm,psg,n)  the mix of a frame, n mono samples: fm (what the chip gave) becomes
 *                     FM + PSG + PCM + CD audio
 */
#include <math.h>
#include "shared.h"
#include "mcd.h"
#include "z80inst.h"
#include "gwenesis_bus.h"
#include "gwenesis_io.h"
#include "chd/chd_file.h"
#ifdef CPU68K
#include "cpu68k.h"
#endif

#ifdef GW_MCD_ALLOC
cd_hw_t *scd_hw;                           /* from the platform's allocator (zeroed) */
void *mcd_alloc(size_t size);
#define MCD_HW_ALLOC() do { if (!scd_hw) scd_hw = mcd_alloc(sizeof(cd_hw_t)); } while (0)
#else
#define MCD_HW_ALLOC() do { } while (0)
static cd_hw_t scd_hw_static;
cd_hw_t *scd_hw = &scd_hw_static;
#endif
mcd_config_t config = { 1, 100, 100 };     /* cd_latency, cdda_volume, pcm_volume */
t_snd snd;
int mcd_blip_rem[4];
#ifdef GW_MCD_ALLOC
t_zbank_memory_map *zbank_memory_map;      /* 2 KB, for a piece of memory that nothing else fits in */
void mcd_alloc_tables(void)
{
  if (!zbank_memory_map) zbank_memory_map = mcd_alloc(256 * sizeof *zbank_memory_map);
}
#else
t_zbank_memory_map zbank_memory_map[256];
void mcd_alloc_tables(void) { }
#endif
unsigned int mcd_master_clock = MCLOCK_NTSC;

#ifdef CPU68K
static uintptr_t s68k_maps[3][256];
#endif

/* ---- setup ---- */
static int mcd_rate;

void mcd_init(const mcd_mem_t *mem, int pal, int samplerate)
{
  mcd_master_clock = pal ? MCLOCK_PAL : MCLOCK_NTSC;
  mcd_rate = samplerate;

  MCD_HW_ALLOC();
  mcd_alloc_tables();

  /* the big memories (mcd.h) */
  scd.bootrom = (uint8 *)mem->bios;
  scd.prg_ram = mem->prg_ram;
  scd.wram[0] = mem->wram;
  scd.wram[1] = mem->wram + 0x20000;
  for (int b = 0; b < 16; b++) scd.pcm_hw.ram[b] = mem->pcm_ram[b];

  /* SUB-CPU: same code as the main CPU, its own context and maps */
#ifdef CPU68K
  s68k.asm_maps = s68k_maps;
#endif
  s68k_init();
  s68k_set_int_ack_callback(scd_68k_irq_ack);

  /* Mega-CD memory maps (MAIN-CPU $000000-$7FFFFF, all of the SUB-CPU's) */
  scd_init();

  /* PCM and CD-DA output, resampled to the YM2612's rate (GPGX system.c) */
  /* a frame of samples and a little more: the console is short of memory (and
     shorter the first time, when the firmware copies the BIOS to flash and
     keeps 3 KB for the letters of its message) */
  {
    int size = samplerate / (pal ? 50 : 60) + 60;
    if (!snd.blips[1]) snd.blips[1] = blip_new(size);
    if (!snd.blips[2]) snd.blips[2] = blip_new(size);
  }
  pcm_init((double)SCD_CLOCK, samplerate);
  cdd_init(samplerate);
  mcd_bram_check();
  mcd_maps_changed();
}

/* ---- internal backup RAM (8 KB): what the console saves ----
 * A blank one is formatted as Genesis Plus GX's frontends do: games refuse to
 * start on an unformatted one ("Internal RAM is not initialized"). */
static const uint8 brm_format[0x40] =
{
  0x5f,0x5f,0x5f,0x5f,0x5f,0x5f,0x5f,0x5f,0x5f,0x5f,0x5f,0x00,0x00,0x00,0x00,0x40,
  0x00,0x7d,0x00,0x7d,0x00,0x7d,0x00,0x7d,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,  /* sizes: 0x2000/64 - 3 */
  0x53,0x45,0x47,0x41,0x5f,0x43,0x44,0x5f,0x52,0x4f,0x4d,0x00,0x01,0x00,0x00,0x00,
  0x52,0x41,0x4d,0x5f,0x43,0x41,0x52,0x54,0x52,0x49,0x44,0x47,0x45,0x5f,0x5f,0x5f
};

/* the last 64 bytes of one of size bytes */
void mcd_bram_format(uint8 *at, int size)
{
  int i, n = size / 64 - 3;
  memcpy(at, brm_format, 0x40);
  for (i = 0x10; i < 0x18; i += 2)
  {
    at[i] = n >> 8;
    at[i + 1] = n;
  }
}

void mcd_bram_check(void)
{
  if (memcmp(scd.bram + 0x2000 - 0x20, brm_format + 0x20, 0x20))
  {
    memset(scd.bram, 0x00, 0x200);
    mcd_bram_format(scd.bram + 0x2000 - 0x40, 0x2000);
  }
}

unsigned char *mcd_bram(void) { return scd.bram; }   /* 8 KB, to load or save */

static unsigned char region_code;

/* The disc's region, from its security code (Genesis Plus GX get_region()):
 * 'E' Europe, 'J' Japan, 'U' the rest. Valid after mcd_load_cd(). */
int mcd_disc_region(void)
{
  switch (region_code)
  {
    case 0x64: return 'E';
    case 0xa1: return 'J';
    default:   return 'U';
  }
}

/* the CD hardware's state (~31 KB): allocated now, before anything else */
void mcd_alloc_state(void)
{
  MCD_HW_ALLOC();
}

int mcd_load_cd(const char *path)
{
  char header[0x210 + 1] = "";                /* what cdd_load() fills, and an end */
  MCD_HW_ALLOC();
  int r = cdd_load((char *)path, header);
  region_code = (unsigned char)header[0x20b];
  if (getenv("MCD_TRACE"))
    fprintf(stderr, "cdd_load %d: loaded %d, %d tracks, end %d, sector %d\n", r, cdd.loaded,
            cdd.toc.last, cdd.toc.end, cdd.sectorSize);
  return r;
}

/* ---- the BIOS' intro until a button ----
 * With a disc in, the CDX's and the Multi-Mega's leave theirs for the game a
 * second after it starts, and others stay in it until START. With this on, the
 * drive says from the reset that it is looking for a track, and all of them go
 * on with their picture and their music, as with no disc in. After 20 seconds
 * they give the disc up, and one that came later would not do: a button turns
 * the console off and on, with the disc there from the start. And START is
 * pressed for the player: after one second, when all know of the disc, and
 * twice more, as the first Japanese ones and JVC's have their control panel
 * before the game. No game starts in less than six. */
#define HOLD_END 306
/* The E-BIOS have their options in the CD player, and A, B or C open it from the intro:
 * with one of them, any button but START does that, with A. When they attend to it depends
 * on their options and on the disc: with DISC ID on, A does nothing while the disc's title
 * is there, and START before the disc is read can stop them for some seconds. So it is
 * pressed twice a second, from the fourth one, until they leave the intro: they turn the
 * picture off, a quarter of a second after the press. */
#define EBIOS_AT 240
#define EBIOS_EVERY 30
#define EBIOS_END 1200
static unsigned char hold_on, hold_was;
static int hold_frames;   /* 0: no; -1: until a button; since that button */
static int hold_player;   /* that button was not START, and the BIOS has a menu of its own (mcd_bios_memory) */
static int hold_shown;    /* the intro's picture is there (the E-BIOS') */
static int own_memory, in_bios;      /* mcd_bios_memory() */
static void mcd_power_on(int hold);
static int mute_left;
static void mute_frame(void);
extern unsigned char gwenesis_vdp_regs[0x20];

int mcd_held(void) { return hold_frames < 0; }

void mcd_hold_intro(int on) { hold_on = on != 0; }

void mcd_hold_frame(unsigned char pad, int menu)
{
  unsigned char now = menu ? 0xf0 : ~pad & 0xf0;   /* START, A, C, B */
  unsigned char pressed = menu ? 0 : now & ~hold_was;
  hold_was = now;
  if (mute_left < 0) mute_frame();
  if (hold_frames < 0 && pressed)
  {
    hold_player = own_memory && !(pressed & 0x80);
    Z80_IDLE_FLUSH();
    reset_emulation();
    mcd_power_on(1);
  }
  else if (hold_frames > 0)
  {
    int shown = gwenesis_vdp_regs[1] & 0x40;
    if (++hold_frames > (own_memory ? EBIOS_END : HOLD_END)) hold_frames = 0;
    if (own_memory && ((hold_shown && !shown) || !in_bios)) hold_frames = 0;
    hold_shown = shown;
  }
}

unsigned char mcd_hold_pad(unsigned char pad)
{
  if (!hold_frames) return pad;
  if (own_memory)
    return hold_frames >= EBIOS_AT && (hold_frames - EBIOS_AT) % EBIOS_EVERY < 6 ? (hold_player ? 0xbf : 0x7f) : 0xff;
  return (unsigned)(hold_frames % 120 - 60) < 6 ? 0x7f : 0xff;
}

/* ---- another disc in the drive ----
 * The tray stays open for a while, so that the BIOS and the game see it. */
static const char *swap_path;
static unsigned swap_frames;

void mcd_swap_cd(const char *path)
{
  swap_path = path;
  swap_frames = 90;
  hold_frames = 0;
  cdd.status = CD_OPEN;
  cdd.pending = 0;
  cdd.latency = 0;
  cdd.index = cdd.lba = 0;
  scd.regs[0x36>>1].byte.h = 0x01;             /* no music */
  cdd_unload();
}

static void mcd_swap_frame(void)
{
  if (!swap_frames || --swap_frames) return;
  mcd_load_cd(swap_path);
  if (cdd.status == CD_OPEN) cdd.status = cdd.loaded ? CD_TOC : NO_DISC;
}

static int intro;   /* 1 from the reset to the game's start (pcm_level) */

/* ---- a BIOS with a backup RAM of its own ----
 * (the E-BIOS, which keep their options there: main_megacd.c). From the reset until the
 * disc's program starts: the main 68000 is then at $FF0000, where every disc's boot code
 * goes, or in the Word RAM. The BIOS runs code from RAM as well, but from $FF6000 on. Looked
 * at on every line: that code stays there for some frames, and no game has touched the
 * backup RAM until 70 frames later. Not after a state is loaded: the BIOS that may be in it
 * has the options of when it was saved. */
void mcd_bios_memory(int on) { own_memory = on; }
int mcd_in_bios(void) { return in_bios; }
void mcd_bios_over(void) { in_bios = 0; }

/* A reset, and the E-BIOS' CD player: A is pressed in their intro, as from the looped one. */
void mcd_reset_player(void)
{
  mcd_power_on(1);
  hold_player = 1;
}

/* The E-BIOS' options are a file of their backup RAM, its first one: 64 bytes at 0x40 (at):
 * "BSET", a 4, the options, the same inverted, and at the end their CRC-16 (CCITT, from
 * 0xffff). In the options, bits 0 and 1 are the picture and the music of the intro, and the
 * rest in mcd.h. And its entry among the last 128 bytes (end), as they write it, for when
 * there is none yet. */
static const uint8 options_entry[0x40] =
{
  0x0c,0xa6,0x21,0x00,0x03,0x03,0x03,0x00,0x03,0x03,0x00,0x03,0x03,0x00,0x00,0x00,
  0x00,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x50,0xd1,0x56,0x1d,0x42,0x53,0x35,0x11,
  0x5c,0xd1,0x24,0x4d,0x44,0x55,0x42,0x00,0x03,0x03,0x11,0x03,0x03,0x7e,0x17,0xb4,
  0xfc,0x96,0x9c,0x22,0xf0,0x9c,0x3f,0x0f,0xd4,0x33,0x18,0x17,0xe2,0x96,0xe2,0xf9
};

int mcd_bios_options(const unsigned char *at, const unsigned char *end)       /* -1: none */
{
  return (end[0x58] | end[0x59]) && !memcmp(at, "BSET\4", 5) && (at[5] ^ at[6]) == 0xff ? at[5] : -1;
}

int mcd_bios_options_set(unsigned char *at, unsigned char *end, int options)  /* 0: it cannot be */
{
  unsigned int crc = 0xffff;
  if (mcd_bios_options(at, end) < 0)
  {
    if (!memcmp(end + 0x60, brm_format + 0x20, 0x20) && (end[0x58] | end[0x59])) return 0;   /* other files */
    memset(at, 0, 64);
    memcpy(end, options_entry, 0x40);
    mcd_bram_format(end + 0x40, 0x2000);
    for (int i = 0x50; i < 0x58; i += 2) { end[i + 1]--; end[i + 9] = 1; }     /* one block less, one file */
  }
  memcpy(at, "BSET\4", 5);
  at[5] = options;
  at[6] = ~options;
  for (int i = 0; i < 62; i++)
  {
    crc ^= at[i] << 8;
    for (int k = 0; k < 8; k++) crc = crc << 1 ^ (crc & 0x8000 ? 0x1021 : 0);
    crc &= 0xffff;
  }
  at[62] = crc >> 8;
  at[63] = crc;
  return 1;
}

/* The E-BIOS' intro without its music: from the reset until they turn its picture off, and
 * then until the music, which fades out, is over. Not the CD player nor the game. */
static unsigned char mute_on, mute_shown, mute_quiet;
static int mute_left;    /* 0: no; -1: in the intro; frames since it was left */

void mcd_intro_mute(int on) { mute_on = on != 0; }

static void mute_frame(void)
{
  int shown = gwenesis_vdp_regs[1] & 0x40;
  if (mute_left < 0 && (!in_bios || (mute_shown && !shown))) mute_left = 1;
  mute_shown = shown != 0;
}

static void mute(int16_t *out, int samples)
{
  if (!mute_left) return;
  if (mute_left > 0)
  {
    int lo = out[0], hi = out[0];              /* (the chips may be still at some level) */
    for (int i = 1; i < samples; i++)
    {
      if (out[i] < lo) lo = out[i];
      if (out[i] > hi) hi = out[i];
    }
    mute_quiet = hi - lo < 400 ? mute_quiet + 1 : 0;
    if (mute_quiet >= 15 || ++mute_left > 480) mute_left = 0;
  }
  if (!mute_on) return;
  if (mute_left) memset(out, 0, samples * sizeof *out);
  else for (int i = 0; i < samples; i++) out[i] = out[i] * i / samples;   /* back without a click */
}

/* The model 2's BIOS has a race that the E-BIOS 2.27 loses at every start with the model 1's
 * music. The SUB-CPU, with its interrupts masked, loads the intro's driver, drops the
 * interrupt 2 that is pending and, three lines later, says with bit 0 of its flags that it is
 * there. If the main CPU's vertical interrupt comes in between, it sees no flag, and its
 * interrupt 2 stays pending: the driver takes it for the answer to its flag, and from the
 * next one on they wait for each other. So, an interrupt 2 that would only stay pending,
 * with that flag at 0, is dropped as the ones before it. Only in the E-BIOS' intro. */
int mcd_bios_race(void)
{
  return in_bios && !(scd.regs[0x0e>>1].byte.l & 1) && (s68k.int_mask & 0x700) >= 0x200;
}

static void bios_look(void)
{
  unsigned int pc = m68k_get_reg(M68K_REG_PC) & 0xffffff;
  if (pc - 0xff0000 < 0x6000 || pc - 0x200000 < 0x40000) in_bios = 0;
}

static void mcd_power_on(int hold)
{
  hold_frames = hold;
  hold_was = 0xf0;
  hold_shown = 0;
  mute_left = own_memory ? -1 : 0;
  mute_shown = mute_quiet = 0;
  /* The pads' control registers, by which a BIOS knows the power from the RESET
   * button: at the button, the ones of the first Mega-CDs open the tray. */
  for (int i = 4; i < 7; i++) gwenesis_io_set_reg(i, 0);
  scd_reset(1);
  intro = 1;
  in_bios = own_memory;
  mcd_maps_changed();
}

void mcd_reset(void) { mcd_power_on(hold_on && cdd.loaded ? -1 : 0); }

/* After any change to m68k/s68k.memory_map: the Thumb-2 core keeps its own
 * copy of which pages are plain memory. */
#ifdef CPU68K
static cpu_memory_map maps_was[6];       /* mcd_maps_switched()'s */
#endif

void mcd_maps_changed(void)
{
#ifdef CPU68K
  memset(maps_was, 0xff, sizeof(maps_was));
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k;  cpu68k_map_update();
  m68k_cur = &s68k;  cpu68k_map_update();
  m68k_cur = prev;
#endif
}

/* After a write to the SUB-CPU control or the memory mode: only the pages these
 * can change, the main CPU's window on the PRG-RAM and the Word-RAM of both, and
 * only if they have. Fatal Fury Special swaps the Word-RAM's banks 80 times a
 * frame, and Earthworm Jim writes the mode 1300 times, waiting, without a change:
 * all the pages of both CPUs were half of the console's time. */
#ifdef CPU68K
static inline int maps_moved(cpu_memory_map *now, cpu_memory_map *was)
{
  if (now->base == was->base && now->read8 == was->read8 && now->read16 == was->read16 &&
      now->write8 == was->write8 && now->write16 == was->write16) return 0;
  *was = *now;
  return 1;
}
#endif

/* The bank a CPU runs from has changed inside its run (the other CPU's turn, from an
 * access of this one): the core's PC is a host pointer, still in the old bank. The run
 * ends at the next look at the cycles, and the next one begins in the new bank. */
#ifdef CPU68K
static void refetch(m68ki_cpu_core *cpu, unsigned int bank)
{
  if (cpu->cycle_end && ((cpu->pc >> 16) & 0xfe) == bank + (cpu == &m68k ? scd.cartridge.boot : 0))
    cpu->cycle_end = cpu->cycles + 1;
}
#endif

void mcd_maps_switched(void)
{
#ifdef CPU68K
  /* the pages of a group change together */
  static const unsigned char main_from[] = { 0x02, 0x20, 0x22 }, sub_from[] = { 0x08, 0x0c, 0x0e };
  static const unsigned char sub_to[] = { 0x0c, 0x0e, 0x10 };
  m68ki_cpu_core *prev = m68k_cur;
  int moved = 0;
  for (int i = 0; i < 3; i++)
  {
    int from = scd.cartridge.boot + main_from[i];
    if (maps_moved(&m68k.memory_map[from], &maps_was[i]))
    {
      m68k_cur = &m68k;
      cpu68k_map_page(from); cpu68k_map_page(from + 1);
      moved |= 1 << i;
    }
    if (maps_moved(&s68k.memory_map[sub_from[i]], &maps_was[3 + i]))
    {
      m68k_cur = &s68k;
      for (int k = sub_from[i]; k < sub_to[i]; k++) cpu68k_map_page(k);
      moved |= 8 << i;
    }
  }
  m68k_cur = prev;
  if (moved & 1 << 1) refetch(&m68k, 0x20);
  if (moved & 1 << 4) refetch(&s68k, 0x0c);
#endif
}

/* A state has been loaded: a tray that was open when it was saved closes, as
 * the disc is already the new one. */
void mcd_state_loaded(void)
{
  /* not in the state: the idle SUB-CPU may be in a wait that looks at the
   * PRG-RAM (if it is not, waking it once does no harm); the drive is not busy */
  s68k_waits = 1;
  cdd_toc_wait = 0;
  intro = in_bios = mute_left = 0;
  hold_frames = cdd.status == CD_TRACK_MOVE ? -1 : 0;   /* saved in the intro */
  hold_was = 0xf0;
  swap_frames = 0;
  if (cdd.status == CD_OPEN && cdd.loaded) cdd.status = CD_TOC;
  mcd_maps_changed();
}

/* ---- frame (GPGX system_frame_scd) ---- */
void mcd_frame_start(void)
{
  scd.cycles = 0;
}

/* how far the main 68000 went past the end of the line, or of its last run: where an
 * interrupt that comes now found it (cpu68k.c, irq_in_wait). The runs that scd_update()
 * makes of a line may end before it. */
unsigned int mcd_main_over;

void mcd_line(unsigned int cycles)
{
  scd_update(cycles);
  mcd_main_over = m68k.cycles - cycles;
  if (in_bios) bios_look();
}

void mcd_frame_end(void)
{
  scd_end_frame(scd.cycles);
  mcd_swap_frame();
}

/* ---- audio ---- */
static inline int16_t sat16(int32_t v)
{
  return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
}

/* Straight up to 3/4 of the range; above, the louder the more it gives way, and it never gets to the top. */
static inline int16_t soft16(int32_t v)
{
  enum { KNEE = 24576, REST = 8191 };
  int32_t over = (v < 0 ? -v : v) - KNEE;
  if (over <= 0) return (int16_t)v;
  int32_t a = KNEE + over * REST / (over + REST);
  return (int16_t)(v < 0 ? -a : a);
}

/* The levels, for this console's speaker: it gives next to nothing below 700 Hz, where
 * most of the FM's music is, and what the PCM and the CD play is above and covers it. The
 * FM and the PSG as Genesis Plus GX has them, and the PCM and the CD audio at two thirds
 * of theirs; and all of it twice as loud: soft16 takes care of the peaks, one or two
 * samples in a thousand in the loudest games. */
#define MIX_CD 171   /* of 256 */

/* The American BIOS 1.x's music is the FM's, but for a note that the PCM holds at 787 Hz
 * from second 8 on: alone in this speaker, it was like a buzz. Lower while that music is
 * on, that is, until the main 68000 leaves the BIOS for the game. */
#define MIX_PCM_INTRO 77
static int pcm_level(void)
{
  if (intro && (m68k_get_reg(M68K_REG_PC) & 0xffffff) >= 0x20000) intro = 0;
  return intro && READ_BYTE(scd.bootrom, 0x1f0) == 'U' && READ_BYTE(scd.bootrom, 0x18a) == '1' ? MIX_PCM_INTRO : MIX_CD;
}

/* A low-pass on the PCM chip's output alone, before the mix (0 = off): its 8-bit
 * stream carries a flat hiss above 5 kHz (Power Rangers' videos) that this
 * console's speaker, loud between 4 and 8 kHz, plays as a steady "shhh"; a real
 * Mega-CD's analogue output softens it. Butterworth: second order at hz, or
 * fourth order (two stages) at -hz. */
static int lp_set, lp_stages;
static struct { float b0, b1, a1, a2, x1, x2, y1, y2; } lp[2];
void mcd_pcm_lowpass(int hz)
{
  static const float q2[1] = { 0.70710678f }, q4[2] = { 0.54119610f, 1.30656296f };
  int f = hz < 0 ? -hz : hz;
  lp_set = f > 0 && mcd_rate > 2 * f ? hz : 0;
  lp_stages = !lp_set ? 0 : hz < 0 ? 2 : 1;
  for (int k = 0; k < lp_stages; k++) {
    float w = 6.2831853f * f / mcd_rate, c = cosf(w), al = sinf(w) / (2 * (lp_stages == 2 ? q4[k] : q2[0])), n = 1 + al;
    lp[k].b0 = (1 - c) / 2 / n; lp[k].b1 = (1 - c) / n; lp[k].a1 = -2 * c / n; lp[k].a2 = (1 - al) / n;
    lp[k].x1 = lp[k].x2 = lp[k].y1 = lp[k].y2 = 0;
  }
}
int mcd_pcm_lowpass_hz(void) { return lp_set; }

static void pcm_lowpass(int16_t *s, int n)
{
  float x1 = lp[0].x1, x2 = lp[0].x2, y1 = lp[0].y1, y2 = lp[0].y2;
  float u1 = lp[1].x1, u2 = lp[1].x2, v1 = lp[1].y1, v2 = lp[1].y2;
  const float b0 = lp[0].b0, b1 = lp[0].b1, a1 = lp[0].a1, a2 = lp[0].a2;
  const float c0 = lp[1].b0, c1 = lp[1].b1, d1 = lp[1].a1, d2 = lp[1].a2;
  const int two = lp_stages == 2;
  for (int i = 0; i < n; i++) {
    float x = s[i], y = b0 * (x + x2) + b1 * x1 - a1 * y1 - a2 * y2;
    x2 = x1; x1 = x; y2 = y1; y1 = y;
    if (two) {
      float z = c0 * (y + u2) + c1 * u1 - d1 * v1 - d2 * v2;
      u2 = u1; u1 = y; v2 = v1; v1 = z; y = z;
    }
    s[i] = sat16((int32_t)y);
  }
  lp[0].x1 = x1; lp[0].x2 = x2; lp[0].y1 = y1; lp[0].y2 = y2;
  lp[1].x1 = u1; lp[1].x2 = u2; lp[1].y1 = v1; lp[1].y2 = v2;
}

void mcd_audio(int16_t *out, const int16_t *psg, int samples)
{
  static int16_t buf[1100];                    /* a PAL frame: 1061 */
  if (samples > 1100) samples = 1100;

  /* (768: what the FM gives when it is silent, its DAC's ladder) */
  for (int i = 0; i < samples; i++)
    out[i] = sat16(out[i] - 768 + psg[i] * 2 / 3);

  pcm_update(samples);
  cdd_update_audio(samples);

  for (int b = 1; b <= 2; b++)
  {
    int n = blip_read_samples(snd.blips[b], buf, samples), k = b == 1 ? pcm_level() : MIX_CD;
    if (b == 1 && lp_set) pcm_lowpass(buf, n);
    for (int i = 0; i < n; i++)
      out[i] = sat16(out[i] + (buf[i] * k >> 8));   /* (mono: mcd_blip.h) */
  }

  for (int i = 0; i < samples; i++)
    out[i] = soft16(out[i] * 2);
  mute(out, samples);
}

unsigned char *mcd_prg_ram(void) { return scd.prg_ram; }   /* debugging */
unsigned char *mcd_word_ram(int half) { return scd.wram[half & 1]; }   /* debugging */

/* ---- CD image files on the PC (the console's FatFs ignores case anyway) ---- */
#ifndef MCD_FATFS
#include <dirent.h>
#include <strings.h>
static FILE *chd_fp;
int mcd_chd_io(int map, uint32_t pos, uint8_t *dst, int n)
{
  (void)map;
  fseek(chd_fp, (long)pos, SEEK_SET);
  return (int)fread(dst, 1, (size_t)n, chd_fp);
}
static uint8 chd_work[CHD_WORK] __attribute__((aligned(4)));
static long chd_pos;
static ssize_t chd_f_read(void *ck, char *buf, size_t want)
{
  size_t done = 0;
  (void)ck;
  while (done < want && chd_pos < (long)chd_size())
  {
    long at = chd_pos % chd_hunk_bytes();
    size_t k = chd_hunk_bytes() - at;
    if (k > want - done) k = want - done;
    if (chd_hunk(chd_pos / chd_hunk_bytes(), chd_work)) { printf("CHD: bad hunk at %ld\n", chd_pos); memset(chd_work, 0, CHD_WORK); }
    memcpy(buf + done, chd_work + at, k);
    done += k; chd_pos += k;
  }
  return done;
}
static int chd_f_seek(void *ck, off64_t *off, int whence)
{
  (void)ck;
  chd_pos = whence == SEEK_SET ? *off : whence == SEEK_CUR ? chd_pos + *off : (long)chd_size() + *off;
  *off = chd_pos;
  return 0;
}
static FILE *chd_wrap(FILE *f)
{
  chd_fp = f;
  int r = chd_load(chd_work);
  if (r) { printf("CHD: error %d\n", r); fclose(f); return NULL; }
  chd_pos = 0;
  return fopencookie(&chd_pos, "rb", (cookie_io_functions_t){ .read = chd_f_read, .seek = chd_f_seek });
}
FILE *mcd_stream_open(const char *fname)
{
  FILE *f = fopen(fname, "rb");
  if (f && !strcasecmp(fname + strlen(fname) - 4, ".chd")) return chd_wrap(f);
  if (f) return f;
  /* a .cue written on Windows: "GAME.BIN" for game.bin */
  char dir[512];
  const char *slash = strrchr(fname, '/');
  const char *base = slash ? slash + 1 : fname;
  snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - fname) : 1, slash ? fname : ".");
  DIR *d = opendir(dir);
  if (!d) return NULL;
  struct dirent *e;
  while ((e = readdir(d)))
  {
    if (!strcasecmp(e->d_name, base))
    {
      char path[1024];
      snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
      f = fopen(path, "rb");
      break;
    }
  }
  closedir(d);
  return f;
}
#else
/* The console: one file open at a time. A disc of separate track files
 * (Batman Returns: 21) kept every one open, and each open file takes ~2 KB
 * of the small AHB heap -- the 68000 RAM then no longer fitted. A track is
 * a name and a position; its file is opened when it is read (the drive
 * reads one track at a time). FatFs ignores case.
 *
 * Everything is read 8 KB at a time in whole card sectors: CD audio takes
 * 3 KB of a track every frame and a game's data 2 KB a sector, at any
 * offset. The firmware's C library reads a file in pieces of its buffer's
 * size, 1 KB, each one an order to the card: ours is that buffer. */
#define RA_SIZE 8192
void *mcd_alloc(size_t size);
static mcd_vfile *vf_cur;
static FILE *vf_fp;
static long vf_fp_pos;
static uint8 ra[RA_SIZE] __attribute__((aligned(32)));
static mcd_vfile *ra_v;
static long ra_pos, ra_len;

static FILE *chd_map_fp;               /* a .chd: its map, open apart if jumps are dear */

/* To go back, even one sector, to a cluster before, FatFs follows those of the
 * file from the first one: 0.1 ms for each MB if they are not all together.
 * And a game that stops the drive goes back a little when it starts it again.
 * So the cluster at 64 places of the disc's first file, the one with its data,
 * is noted when it is opened, and before a jump the firmware's object of the
 * open file is put at the nearest one, just as FatFs had left it there. That
 * object is looked for in the firmware's memory by what it has to hold: not
 * found, nothing of this is done. */
#ifndef MCD_M7
#include "ff.h"
#define WAYMARKS 64
static struct { mcd_vfile *v; FATFS *fs; uint32_t size, step, first, clust[WAYMARKS]; } way;
static FIL *vf_fil;                    /* of vf_fp */

static int vf_goes(FILE *f, FIL *o, uint32_t pos)
{
  f->_p = f->_bf._base;                /* (nothing of its buffer is of use) */
  f->_r = 0;
  return !fseek(f, (long)pos, SEEK_SET) && o->fptr == pos;
}

static FIL *fil_of(FILE *f, uint32_t size)
{
  for (uint8 *p = (uint8 *)0x30000000; p <= (uint8 *)0x30020000 - sizeof(FIL); p += 8)
  {
    FIL *o = (FIL *)p;
    if (o->obj.objsize == size && vf_goes(f, o, 1024) && vf_goes(f, o, 512) && vf_goes(f, o, 1536)) return o;
  }
  return NULL;
}

static void way_make(mcd_vfile *v, uint32_t size)
{
  if (way.v || size < 4u << 20) return;
  FIL *o = fil_of(vf_fp, size);
  if (!o) return;
  way.step = (size / WAYMARKS + 512) & ~511u;
  for (uint32_t k = 1; k * way.step < size; k++)
  {
    if (!vf_goes(vf_fp, o, k * way.step)) return;
    way.clust[k] = o->clust;
  }
  way.size = size;
  way.first = o->obj.sclust;
  way.fs = o->obj.fs;
  way.v = v;
  vf_fil = o;
}

/* 1: vf_fp is at pos */
static int way_to(uint32_t pos)
{
  FIL *o = vf_fil;
  if (!o || pos >= way.size) return 0;
  if (o->obj.fs == way.fs && o->obj.objsize == way.size && o->obj.sclust == way.first)
  {
    uint32_t k = pos / way.step, now = (uint32_t)o->fptr, cluster = way.fs->csize * 512u;
    if (k && ((pos - 1) / cluster < (now - 1) / cluster || (int32_t)(pos - now) > (int32_t)way.step))
    {
      o->fptr = k * way.step;
      o->clust = way.clust[k];
    }
    if (vf_goes(vf_fp, o, pos)) return 1;
  }
  vf_fil = NULL;
  return 0;
}

static void way_find(mcd_vfile *v) { if (v == way.v) vf_fil = fil_of(vf_fp, way.size); }
static void way_forget(mcd_vfile *v) { if (v == way.v) way.v = NULL; }
#else
static void *vf_fil;
static void way_make(mcd_vfile *v, uint32_t size) { (void)v; (void)size; }
static int way_to(uint32_t pos) { (void)pos; return 0; }
static void way_find(mcd_vfile *v) { (void)v; }
static void way_forget(mcd_vfile *v) { (void)v; }
#endif

/* A disc can be 99 files with nearly the same name, and what they take must not
 * get to the firmware's heap (mcd_alloc). Only the first one, the .cue, has its
 * whole name; the others, what is not in that one. The next disc uses them again. */
#define VF_PATH 256
static mcd_vfile *vf_all, *vf_first;

static const char *vf_name(const mcd_vfile *v, char *path)
{
  memcpy(path, vf_first->name, v->same);
  strcpy(path + v->same, v->name);
  return path;
}

static mcd_vfile *vf_new(const char *path)
{
  mcd_vfile *v, **at = &vf_all;
  size_t same = 0, n;
  int others = 0;
  for (v = vf_all; v; v = v->next) others |= v->used;
  if (others) while (path[same] && path[same] == vf_first->name[same]) same++;
  n = strlen(path + same) + 1;
  if (same + n > VF_PATH) return NULL;
  while ((v = *at) && (v->used || v->room < n || (others && v == vf_first))) at = &v->next;
  if (!v)
  {
    size_t size = (sizeof *v + n + 7) & ~7u;
    if (!(v = *at = mcd_alloc(size))) return NULL;
    v->room = size - sizeof *v;
  }
  if (!others) vf_first = v;
  v->used = 1;
  v->same = same;
  memcpy(v->name, path + same, n);
  return v;
}

static void vf_close(void)
{
  if (chd_map_fp) fclose(chd_map_fp);
  chd_map_fp = NULL;
  if (vf_fp) fclose(vf_fp);
  vf_fp = NULL;
  vf_fil = NULL;
  vf_cur = NULL;
}

static FILE *vf_open(const char *name)
{
  FILE *f = fopen(name, "rb");
  if (f && !f->_bf._base)        /* setvbuf(), which the firmware does not offer */
  {
    f->_p = f->_bf._base = ra;
    f->_bf._size = RA_SIZE;
  }
  return f;
}

/* n bytes of the file at pos, in one order to the card: as if dst were the
 * library's buffer, which it fills whole for one byte */
static int vf_read(FILE *f, long pos, uint8 *dst, int n)
{
  uint8 first;
  f->_p = f->_bf._base = dst;
  f->_bf._size = n;
  f->_r = 0;
  if (f != vf_fp || !way_to((uint32_t)pos)) fseek(f, pos, SEEK_SET);
  if (fread(&first, 1, 1, f) != 1) return 0;
  if (f->_p == dst + 1 && f->_r >= 0 && f->_r < n)
  {
    n = f->_r + 1;
    f->_p += f->_r;
    f->_r = 0;
    return n;
  }
  dst[0] = first;
  return 1 + (int)fread(dst + 1, 1, (size_t)n - 1, f);
}

int mcd_chd_io(int map, uint32_t pos, uint8_t *dst, int n)
{
  if (vf_fil) map = 0;
  if (map && !chd_map_fp)
  {
    char path[VF_PATH];
    if (!(chd_map_fp = vf_open(vf_name(vf_cur, path)))) return 0;
  }
  return vf_read(map ? chd_map_fp : vf_fp, (long)pos, dst, n);
}

/* ra: the 8 KB of the file from the card sector pos is in */
static void ra_fill(mcd_vfile *v, long pos)
{
  uint8 first;
  ra_v = NULL;
  ra_pos = pos & ~511L;
  if (v != vf_cur)
  {
    vf_close();
    char path[VF_PATH];
    vf_fp = vf_open(vf_name(v, path));
    if (!vf_fp) return;
    vf_cur = v;
    vf_fp_pos = -1;
    way_find(v);
  }
  if (v->chd)
  {
    ra_len = (long)chd_hunk_bytes();
    ra_pos = pos - pos % ra_len;
    if (pos >= v->size) return;
    if (chd_hunk((uint32_t)(ra_pos / ra_len), ra)) memset(ra, 0, (size_t)ra_len);
    ra_v = v;
    return;
  }
  if (vf_fp_pos != ra_pos && !way_to((uint32_t)ra_pos)) fseek(vf_fp, ra_pos, SEEK_SET);
  vf_fp_pos = -1;
  if (fread(&first, 1, 1, vf_fp) != 1) return;
  if (vf_fp->_p == ra + 1 && vf_fp->_r >= 0 && vf_fp->_r < RA_SIZE)
  {
    /* the library has just filled it: all of it taken */
    ra_len = vf_fp->_r + 1;
    vf_fp->_p += vf_fp->_r;
    vf_fp->_r = 0;
  }
  else
  {
    /* (not the library this knows: its own buffer, and a copy) */
    ra[0] = first;
    ra_len = 1 + (long)fread(ra + 1, 1, RA_SIZE - 1, vf_fp);
  }
  if (ra_len == RA_SIZE) vf_fp_pos = ra_pos + ra_len;
  ra_v = v;
}

mcd_vfile *mcd_stream_open(const char *fname)
{
  vf_close();
  FILE *f = vf_open(fname);
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  mcd_vfile *v = vf_new(fname);
  if (!v) { fclose(f); return NULL; }
  v->pos = 0;
  v->size = size;
  vf_fp = f; vf_cur = v; vf_fp_pos = -1;
  ra_v = NULL;                               /* (fseek may have used it) */
  way_make(v, (uint32_t)size);
  size_t n = strlen(fname);
  v->chd = n > 4 && !strcasecmp(fname + n - 4, ".chd");
  if (v->chd)
  {
    int r = chd_load(ra);
    if (r) { printf("MEGACD: .chd: error %d\n", r); mcd_stream_close(v); return NULL; }
    v->size = (long)chd_size();
  }
  return v;
}

size_t mcd_stream_read(void *buf, size_t size, size_t n, mcd_vfile *v)
{
  size_t want = size * n, done = 0;
  while (done < want)
  {
    if (v != ra_v || v->pos < ra_pos || v->pos >= ra_pos + ra_len)
    {
      ra_fill(v, v->pos);
      if (v != ra_v || v->pos >= ra_pos + ra_len) break;   /* the end of the file */
    }
    size_t k = (size_t)(ra_pos + ra_len - v->pos);
    if (k > want - done) k = want - done;
    memcpy((uint8 *)buf + done, ra + (v->pos - ra_pos), k);
    v->pos += (long)k;
    done += k;
  }
  return size ? done / size : 0;
}

int mcd_stream_seek(mcd_vfile *v, long off, int whence)
{
  if (whence == SEEK_SET) v->pos = off;
  else if (whence == SEEK_CUR) v->pos += off;
  else v->pos = v->size + off;
  return 0;
}

long mcd_stream_tell(mcd_vfile *v)
{
  return v->pos;
}

char *mcd_stream_gets(char *s, int n, mcd_vfile *v)
{
  int i = 0;
  while (i < n - 1 && mcd_stream_read(s + i, 1, 1, v) == 1)
    if (s[i++] == '\n') break;
  s[i] = 0;
  return i ? s : NULL;
}

/* closes the open track, until it is next read: room for another file */
void mcd_stream_release(void)
{
  vf_close();
}

int mcd_stream_close(mcd_vfile *v)
{
  if (v && v == vf_cur) vf_close();
  if (v)
  {
    way_forget(v);
    v->used = 0;
  }
  return 0;
}
#endif
