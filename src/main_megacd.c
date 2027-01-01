/*
 * Mega-CD core for Retro-Go SD: the platform layer.
 *
 * Gwenesis (the Mega Drive) + Genesis Plus GX's CD hardware (src/cd), with
 * the frame loop of Gwenesis' main_gwenesis.c and host/mcd_host.c (the PC
 * build this is checked against). The code runs from external flash (XIP,
 * src/xip_boot.c); the RAM is the Mega-CD's:
 *
 *   LCD bonus (LUT8 mode)
 *   and RAM_EMU, in one piece   PRG-RAM 512 KB, Word RAM 256 KB, PCM RAM; this
 *                               image at the end (ld/megacd_core.ld)
 *   DTCM                        VRAM
 *   AHB                         the 68000 RAM, the YM2612 tables
 *
 * The screen is 8-bit indexed (LUT8: it frees the 150 KB above); Gwenesis
 * draws palette indices (gwenesis_vdp_set_buffer8) and the palette is set
 * once per frame.
 *
 * Disc images: /roms/megacd/ (.cue with their .bin, .iso, or .chd), BIOS in /bios/megacd/
 * (bios_CD_U.bin, bios_CD_E.bin, bios_CD_J.bin, chosen by the disc's region).
 */
#include <odroid_system.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "main.h"
#include "stm32h7xx.h"
#include "gw_lcd.h"
#include "gw_malloc.h"

#include "common.h"
#include "rom_manager.h"
#include "odroid_settings.h"
#include "appid.h"

#include "m68k.h"
#include "z80inst.h"
#include "ym2612.h"
#include "gwenesis_sn76489.h"
#include "gwenesis_bus.h"
#include "gwenesis_io.h"
#include "gwenesis_vdp.h"
#include <strings.h>
#include "mcd.h"
#include "mcd_blip.h"
#include "mcd_prof.h"

#include "gw_core_bridge.h"
#include "md_i18n.h"
#include "xip.h"

bool get_ofw_is_mario(void);

/* Gwenesis maps ROM_DATA at $000000: for the Mega-CD it is the BIOS */
const unsigned char *ROM_DATA = NULL;
unsigned ROM_DATA_LENGTH = 0;
const char *ROM_EXT = NULL;

static bool isZelda;

unsigned int gwenesis_audio_freq;
unsigned int gwenesis_audio_buffer_lenght;
unsigned int gwenesis_refresh_rate;

static int hint_counter = 0xff;
static int skip_first_vint = 1;

#define Z80_BATCH 8   /* lines (megacd_frame) */
#define VINT_H32_CYCLES 770u
#define VINT_H40_CYCLES 788u

int system_clock;
extern int mode_pal;

int16_t gwenesis_sn76489_buffer[GWENESIS_AUDIO_BUFFER_CAPACITY];
int sn76489_index;
int sn76489_clock;
int16_t gwenesis_ym2612_buffer[GWENESIS_AUDIO_BUFFER_CAPACITY];
int ym2612_index;
int ym2612_clock;

unsigned int lines_per_frame = LINES_PER_FRAME_NTSC;
unsigned int scan_line;
unsigned int drawFrame = 1;

static odroid_gamepad_state_t joystick;

/* ------------------------------------------------------------------ */
/* memory                                                              */
/* ------------------------------------------------------------------ */

/* Free RAM, in the order mcd_alloc() tries it. All of it is zeroed. */
typedef struct { const char *name; uint8_t *p; size_t left; } mcd_region_t;
static mcd_region_t regions[3];   /* what is left after this image, SmartRun SRAM, what the big blocks leave */

static void *region_alloc(mcd_region_t *r, size_t size)
{
  if (!r->p || r->left < size) return NULL;
  void *p = r->p;
  memset(p, 0, size);
  r->p += size;
  r->left -= size;
  return p;
}

/* Everything that is not one of the big blocks: DTCM first (zero wait), then
 * the regions. Never freed. Nothing should get to AHB, which is the firmware's
 * heap (AHB_LEAVE, below), and nothing does: the most there can be is a .chd at
 * 50 Hz, and with 4 KB of the PCM chip's RAM in the tail (ld/megacd_core.ld sees
 * to it) the RAM has room for the rest, sound buffers of 9 KB included, and 680
 * bytes more. */
void *mcd_alloc(size_t size)
{
  size = (size + 7) & ~7u;
  void *p = NULL;
  if (size <= dtc_get_free_size()) p = dtc_calloc(1, size);
  for (int i = 0; !p && i < 3; i++) p = region_alloc(&regions[i], size);
  if (!p && size <= ahb_get_free_size()) {
    p = ahb_calloc(1, size);
    printf("MEGACD: %u bytes from AHB: the firmware's menus may be short of it\n", (unsigned)size);
  }
  if (!p) printf("MEGACD: out of memory (%u bytes)\n", (unsigned)size);
  return p;
}

/* Gwenesis' 68000 RAM (gwenesis_bus.c, GWENESIS_MCD): AHB, it is too big for
 * what DTCM has left after the VRAM */
void *gwenesis_mcd_calloc(size_t n, size_t size)
{
  void *p = NULL;
  if (n * size <= ahb_get_free_size()) p = ahb_calloc(n, size);
  return p ? p : mcd_alloc(n * size);
}

static mcd_mem_t mem;

static bool megacd_memory(void)
{
  extern unsigned char *VRAM;

  lcd_setup_framebuffers(LCD_MODE_LUT8);
  lcd_clear_buffers();
  uint8_t *bonus = NULL;
  size_t bonus_size = 0;
  lcd_get_bonus_pool(&bonus, &bonus_size);

  /* SmartRun domain SRAM (32 KB at 0x38000000): the firmware does not use it;
     its clock may be off */
  RCC->AHB4ENR |= RCC_AHB4ENR_SRDSRAMEN;
  (void)RCC->AHB4ENR;
  regions[1] = (mcd_region_t){ "SRD", (uint8_t *)SRD_SRAM_BASE, 32 * 1024 };

  /* From the LCD's bonus to this image: the bonus ends where RAM_EMU starts,
     and the firmware put there only what core_start.S has moved already. The
     Word RAM and the PRG-RAM must each be in one piece: the 68000s run code,
     and read longs, across their banks. */
  extern uint8_t __RAM_EMU_START__[], __RAM_EMU_END__[], __CORE_HI_START__[], __CORE_HI_BSS_END__[];
  if (!bonus || bonus + bonus_size != __RAM_EMU_START__) return false;
  ram_start = (uint32_t)(uintptr_t)__RAM_EMU_END__;      /* nothing there for ram_malloc() */
  regions[0] = (mcd_region_t){ "tail", __CORE_HI_BSS_END__, (size_t)(__RAM_EMU_END__ - __CORE_HI_BSS_END__) };
  regions[2] = (mcd_region_t){ "RAM", bonus, (size_t)(__CORE_HI_START__ - bonus) };
  printf("MEGACD: free: RAM %u KB, AHB %u KB, DTCM %u KB, ITCM %u KB\n",
         (unsigned)(regions[2].left >> 10), (unsigned)(ahb_get_free_size() >> 10),
         (unsigned)(dtc_get_free_size() >> 10), (unsigned)(itc_get_free_size() >> 10));
  /* (not the ITCM pool: on gwemu itc_malloc() handed out the start of ITCM,
     where the 68000 core's segment is) */

  VRAM = dtc_calloc(1, 0x10000);
  mem.prg_ram = region_alloc(&regions[2], 0x80000);
  mem.wram = region_alloc(&regions[2], 0x40000);       /* (after it, as the SUB-CPU sees them) */
  if (!VRAM || !mem.prg_ram || !mem.wram) return false;
  mcd_alloc_state();   /* hot: DTCM, after the VRAM */
  for (int b = 0; b < 16; b++)
    if (!(mem.pcm_ram[b] = mcd_alloc(0x1000))) return false;
  mcd_alloc_tables();
  return true;
}

/* What nobody took: the words written to the VRAM while lines wait to be drawn.
 * From DTCM, or the RAM if it has twice as much left. The AHB heap is the firmware's
 * too: its menu of saved games asks for 2136 bytes there (and faults if it does
 * not get them) with a file open, 1032 more, and a card with many cores leaves
 * little of it. So nothing small goes there, unless 12 KB stay free. */
#define AHB_LEAVE (12 * 1024)
static void megacd_vdp_queue(void)
{
  size_t dtc = dtc_get_free_size() & ~7u, ram = regions[2].left & ~7u;
  size_t size;
  void *room;
  ram = ram > 256 ? ram - 256 : 0;
  if (ahb_get_free_size() >= AHB_LEAVE + 4096 + 8) room = ahb_calloc(1, size = 4096);
  else if (dtc >= ram / 2) room = dtc_calloc(1, size = dtc < 4096 ? dtc : 4096);
  else room = region_alloc(&regions[2], size = ram < 4096 ? ram : 4096);
  if (room && size >= 256) gwenesis_vdp_set_queue(room, (int)(size / 4));
}

static void megacd_memory_report(void)
{
  printf("MEGACD: bytes left: RAM %u, tail %u, AHB %u, DTCM %u, SRD %u\n",
         (unsigned)(regions[2].left), (unsigned)(regions[0].left), (unsigned)(ahb_get_free_size()),
         (unsigned)(dtc_get_free_size()), (unsigned)(regions[1].left));
}

/* ------------------------------------------------------------------ */
/* input, sound                                                        */
/* ------------------------------------------------------------------ */

/* "Keys: A-B-C" in the pause menu, as in gwenesis: which buttons are the pad's
   A, B and C. 0 = B, 1 = A, 2 = the third one (START on the Zelda console,
   PAUSE/SET on the Mario one). One choice for every game, kept on the card. */
#define KEYS_FILE "/data/megacd/keys.bin"
#define KEYS_N 6
static const uint8_t keys_map[KEYS_N][3] = { {0,1,2}, {1,0,2}, {0,2,1}, {1,2,0}, {2,1,0}, {2,0,1} };
static uint8_t keys_now, keys_saved;
static char keys_str[12];

/* an option of one byte in its file; n: how many values it has */
static void megacd_option_load(const char *file, uint8_t *now, uint8_t *saved, int n)
{
  FILE *f = fopen(file, "rb");
  uint8_t k;
  if (!f) return;
  if (fread(&k, 1, 1, f) == 1 && k < n) *now = *saved = k;
  fclose(f);
}

/* after the menu, not at every press in it */
static void megacd_option_save(const char *file, uint8_t *now, uint8_t *saved)
{
  if (*now == *saved) return;
  *saved = *now;                               /* (tried once: no card, no loop) */
  rg_storage_mkdir("/data/megacd");
  FILE *f = fopen(file, "wb");
  if (!f) return;
  fwrite(now, 1, 1, f);
  fclose(f);
}

static bool megacd_submenu_keys(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (event == ODROID_DIALOG_PREV) keys_now = (keys_now + KEYS_N - 1) % KEYS_N;
  if (event == ODROID_DIALOG_NEXT) keys_now = (keys_now + 1) % KEYS_N;
  const char *name[3] = { "B", "A", isZelda ? "START" : "PAUSE" };
  const uint8_t *k = keys_map[keys_now];
  snprintf(option->value, sizeof keys_str, "%s-%s-%s", name[k[0]], name[k[1]], name[k[2]]);
  return event == ODROID_DIALOG_ENTER;
}

static uint8_t pad_now = 0xff;   /* (the last one, while VOLUME or SELECT is pressed) */

static uint8_t megacd_pad(void)
{
  odroid_gamepad_state_t host_joystick;
  odroid_input_read_gamepad(&host_joystick);
  if (isZelda) {
    if (host_joystick.values[ODROID_INPUT_VOLUME]) return pad_now;
  } else {
    if (host_joystick.values[ODROID_INPUT_SELECT]) return pad_now;
  }
  const int key[3] = { ODROID_INPUT_B, ODROID_INPUT_A, isZelda ? ODROID_INPUT_X : ODROID_INPUT_VOLUME };
  const uint8_t *k = keys_map[keys_now];
#ifdef MCD_HUD
  {   /* scripted START, as host/mcd_host MCD_REPEAT=start:1620:180:4500 (press = 6 frames) */
    extern unsigned mcd_emu_frame;
    unsigned fr = mcd_emu_frame;
    if (fr >= 1620 && fr <= 4506 && (fr - 1620) % 180 < 6) host_joystick.values[ODROID_INPUT_START] = 1;
  }
#endif
  return pad_now = ~(host_joystick.values[ODROID_INPUT_UP] << PAD_UP |
                     host_joystick.values[ODROID_INPUT_DOWN] << PAD_DOWN |
                     host_joystick.values[ODROID_INPUT_LEFT] << PAD_LEFT |
                     host_joystick.values[ODROID_INPUT_RIGHT] << PAD_RIGHT |
                     host_joystick.values[key[k[0]]] << PAD_A |
                     host_joystick.values[key[k[1]]] << PAD_B |
                     host_joystick.values[key[k[2]]] << PAD_C |
                     host_joystick.values[ODROID_INPUT_START] << PAD_S);
}

void gwenesis_io_get_buttons(void)
{
  button_state[0] = mcd_hold_pad(megacd_pad());
}

/* The sound goes through the firmware's PCM ring (pcm_attach): its DMA
 * interrupt takes a frame of samples every 1/60 s, so a frame that takes
 * longer than that to emulate (a drawn one) lives off the stock instead of
 * repeating the last 16 ms, and the quick ones after it fill it again. The
 * stock is also the clock: the loop waits while it is full, and a frame is
 * drawn only if there is enough of it. */
#define SND_RING 4096   /* a power of 2; 4.6 frames at 60 Hz, 3.8 at 50 */
static int16_t snd_ring[SND_RING];
static volatile uint16_t snd_head, snd_tail;

static unsigned snd_stock(void) { return (uint16_t)(snd_head - snd_tail) & (SND_RING - 1); }

/* the speed-up option keeps the firmware's own pacing */
static bool snd_paced(void) { return odroid_system_get_app()->speedupEnabled == SPEEDUP_1x; }

static void megacd_sound_start(void)
{
  snd_head = snd_tail = 0;
  audio_start_playing(gwenesis_audio_buffer_lenght);
  pcm_attach(snd_ring, SND_RING, &snd_head, &snd_tail);
}

static void megacd_sound_submit(void)
{
  unsigned n = gwenesis_audio_buffer_lenght;
  bool muted = common_emu_sound_loop_is_muted();
  /* (every frame: the firmware lets go of the ring when it restarts the DMA) */
  pcm_audio_set(muted ? 0 : common_emu_sound_get_volume(), 1);
  pcm_audio_enable(1);
  int16_t *mix = gwenesis_ym2612_buffer;
  /* Muted too: this is what runs the PCM chip and plays the disc, and a game that
   * waits for either (Silpheed's video) goes wrong if they stand still. */
  mcd_audio(mix, gwenesis_sn76489_buffer, n);
  if (muted) memset(mix, 0, n * sizeof *mix);
  unsigned room = SND_RING - 1 - snd_stock(), h = snd_head;
  if (n > room) n = room;   /* only with the speed-up option */
  for (unsigned i = 0; i < n; i++) {
    snd_ring[h] = mix[i];
    h = (h + 1) & (SND_RING - 1);
  }
  __asm volatile("dmb" ::: "memory");      /* the samples before the head */
  snd_head = (uint16_t)h;
}

static uint32_t frame_t0;                /* when the last frame started, ms */
static bool frame_drew = true;
static int drawn_ms16, skipped_ms16;     /* mean time of a drawn frame and of a skipped one, ms / 16 */

/* wait until the next frame fits with two in stock */
static void megacd_sound_wait(void)
{
  int *mean = frame_drew ? &drawn_ms16 : &skipped_ms16;
  int took = (int)(HAL_GetTick() - frame_t0);
  *mean += (((took < 100 ? took : 100) * 16) - *mean) / 16;
  if (!snd_paced()) { common_emu_sound_sync(false); return; }
  uint32_t t0 = HAL_GetTick();
  while (snd_stock() > 2 * gwenesis_audio_buffer_lenght && HAL_GetTick() - t0 < 100)
    cpumon_sleep();
}

/* Would one frame in two be drawn, more or less? With the stock alone they
 * are then drawn in no order (1, 2, 1, 1, 2 frames apart), and a background
 * that moves is seen to stumble (Fatal Fury Special): better one in two, all
 * of them. Not when nearly all of them fit, nor when not even half do. */
static bool megacd_draw_half(void)
{
  static bool half;
  static uint8_t hold;
  if (hold) { hold--; return half; }
  int frame = 16000 / gwenesis_refresh_rate, room = frame - skipped_ms16, cost = drawn_ms16 - skipped_ms16;
  bool fits = drawn_ms16 <= frame || cost <= 0;
  bool was = half;
  half = !fits && room * 100 < cost * (half ? 80 : 72);
  if (half != was) hold = half ? 60 : 30;
  return half;
}

/* Draw this frame? A drawn frame takes up to 1.7 times 1/60 s here: yes with
 * two frames in stock. Below that, skip until the stock recovers, for at
 * most 7 frames. If the skipped ones alone take longer than real time the
 * machine cannot keep up (Batman Returns' car): then one in four. */
static bool megacd_sound_draw(bool firmware_says)
{
  static unsigned skipped, t0, skip_ms16;   /* mean time of a skipped frame, waits and all */
  uint32_t now = HAL_GetTick();
  if (!frame_drew) skip_ms16 += (int)(((now - t0) * 16) - skip_ms16) / 8;
  t0 = frame_t0 = now;
  bool draw;
  if (!snd_paced())
    draw = firmware_says;
  else {
    bool half = megacd_draw_half();
    draw = (snd_stock() >= 2 * gwenesis_audio_buffer_lenght && !(half && !skipped)) ||
           skipped >= (skip_ms16 > 16000u / gwenesis_refresh_rate + 16 ? 3 : 7);
  }
  skipped = draw ? 0 : skipped + 1;
  return frame_drew = draw;
}

/* The pause menu shows the frames skipped by the firmware's own pacing: tell it
 * ours instead. It counts at most three skipped frames in a row: the rest are
 * owed to the next ones. */
static void megacd_count_skipped(void)
{
  static uint8_t owed, row;
  if (!snd_paced()) return;
  if (!drawFrame && owed < 16) owed++;
  bool skipped = owed && row < 3;
  if (skipped) owed--;
  row = skipped ? row + 1 : 0;
  common_emu_state.skip_frames = skipped ? 2 : 0;
}

/* ------------------------------------------------------------------ */
/* video                                                               */
/* ------------------------------------------------------------------ */

static unsigned int clut[128];

/* ------------------------------------------------------------------ */
/* profiler (make PROF=1 only; pause menu: Profiler)                   */
/* ------------------------------------------------------------------ */

#ifdef MCD_PROF
unsigned mcd_prof_cat, mcd_prof_t0, mcd_prof_acc[PROF_N];
uint32_t get_SystemCoreClock(void);   /* firmware ABI */
static bool prof_show;
static char prof_str[2] = "\x05";
static char prof_line[2][48];

/* every 30 frames: the mean of each part in tenths of a millisecond */
static void megacd_prof_frame(void)
{
  static unsigned frames;
  if (++frames < 30) return;
  unsigned mhz = get_SystemCoreClock() / 1000000;
  unsigned v[PROF_N];
  (void)mcd_prof_enter(mcd_prof_cat);
  for (int i = 0; i < PROF_N; i++) {
    v[i] = mcd_prof_acc[i] / (mhz * 100 * frames);   /* cycles -> 0.1 ms a frame */
    mcd_prof_acc[i] = 0;
  }
  frames = 0;
  snprintf(prof_line[0], sizeof prof_line[0], "68k%3u sub%3u z80%3u vdp%3u",
           v[PROF_MAIN], v[PROF_SUB], v[PROF_Z80], v[PROF_VDP]);
  snprintf(prof_line[1], sizeof prof_line[1], "fm%3u psg%3u cd%3u out%3u wt%3u",
           v[PROF_FM], v[PROF_PSG], v[PROF_CD], v[PROF_OUT], v[PROF_WAIT]);
}

static void megacd_prof_draw(void)
{
  if (!prof_show) return;
  odroid_overlay_draw_text(0, 240 - 16, 320, prof_line[0], C_GW_YELLOW, C_GW_RED);
  odroid_overlay_draw_text(0, 240 - 8, 320, prof_line[1], C_GW_YELLOW, C_GW_RED);
}

static bool megacd_submenu_prof(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (event == ODROID_DIALOG_PREV || event == ODROID_DIALOG_NEXT) prof_show = !prof_show;
  strcpy(option->value, prof_show ? "\x06" : "\x05");
  return event == ODROID_DIALOG_ENTER;
}
#endif

/* normal and highlight colours (gwenesis_vdp_gfx.c): the firmware darkens
   them into the shadows. With 128 colours an upload is cheap (the darkening
   map is a table; with 256 it was a nearest-colour search, ~3 ms a frame). */
static void megacd_palette(void)
{
  gwenesis_vdp_lut8_clut(clut, 128);
#ifdef MCD_HUD
  clut[0x7e] = 0xffffff;
  clut[0x7d] = 0x800000;
#endif
  lcd_set_clut((const uint32_t *)clut, 128);
}

#ifdef MCD_HUD
/* gwemu runs: state hashes every 50 frames into /mcdlog.bin (a file the SD
   image already has, written in place), to compare with host/mcd_m7 MCD_SH */
static uint32_t fnv(uint32_t h, const uint8_t *p, size_t n)
{
  for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}
unsigned mcd_emu_frame;   /* emulated frames, from 1 after the first */
unsigned mcd_dbg_bad[4], mcd_dbg_cyc[4];
static char log_lines[8][48];
#ifndef MCD_LOG_FROM
#define MCD_LOG_FROM 100
#define MCD_LOG_STEP 100
#define MCD_LOG_TO   100000
#endif
static void megacd_log_frame(unsigned frame)
{
  if (frame < MCD_LOG_FROM || frame > MCD_LOG_TO || (frame - MCD_LOG_FROM) % MCD_LOG_STEP) return;
  extern unsigned char *M68K_RAM;
  uint32_t w = fnv(2166136261u, mem.wram, 0x40000);
  uint32_t p = fnv(2166136261u, mem.prg_ram, 0x80000);
  uint32_t r = fnv(2166136261u, M68K_RAM, 0x10000);
  memmove(log_lines[0], log_lines[1], sizeof log_lines[0] * 7);
#ifdef MCD_LOG_REGS
  (void)w; (void)p;
  snprintf(log_lines[7], sizeof log_lines[7], "%u %x %x %x %x %x", frame % 100,
           m68k_get_reg(M68K_REG_PC) & 0xffff, (unsigned)m68k.cycles, (unsigned)m68k.cycle_end,
           (unsigned)m68k.refresh_cycles, (unsigned)m68k.stopped);
#else
  snprintf(log_lines[7], sizeof log_lines[7], "%u %08lx %08lx %08lx %06x %06x", frame,
           (unsigned long)w, (unsigned long)p, (unsigned long)r, m68k_get_reg(M68K_REG_PC), s68k_get_reg(M68K_REG_PC));
#endif
}

/* gwemu has no clock: the emulated frame number, 16 bits as blocks, MSB first */
static void megacd_hud(void)
{
  static unsigned frames;
  uint8_t *fb = lcd_get_active_buffer();
  frames++;
  for (int b = 0; b < 16; b++)
    for (int y = 0; y < 6; y++)
      memset(&fb[y * 320 + b * 8], (frames >> (15 - b)) & 1 ? 0x7e : 0x7d, 7);
  char t[64];
  snprintf(t, sizeof t, "f%u m%06x %d s%06x %d", frames, m68k_get_reg(M68K_REG_PC), m68k.stopped,
           s68k_get_reg(M68K_REG_PC), s68k.stopped);
  odroid_overlay_draw_text(0, 240 - 8, 320, t, C_GW_YELLOW, C_GW_RED);
  for (int i = 0; i < 8; i++)
    if (log_lines[i][0]) odroid_overlay_draw_text(0, 16 + i * 10, 320, log_lines[i], C_GW_YELLOW, C_GW_RED);
  if (mcd_dbg_cyc[0]) {
    snprintf(t, sizeof t, "CYC f%u id%x %x pc%x", mcd_dbg_cyc[0], mcd_dbg_cyc[1], mcd_dbg_cyc[2], mcd_dbg_cyc[3]);
    odroid_overlay_draw_text(0, 240 - 32, 320, t, C_GW_YELLOW, C_GW_RED);
  }
  if (mcd_dbg_bad[0]) {
    snprintf(t, sizeof t, "BAD f%u pc%x %x>%x", mcd_dbg_bad[0], mcd_dbg_bad[1], mcd_dbg_bad[2], mcd_dbg_bad[3]);
    odroid_overlay_draw_text(0, 240 - 20, 320, t, C_GW_YELLOW, C_GW_RED);
  }
}
#endif

static void megacd_set_buffer(void)
{
  extern int screen_height;
  uint8_t *fb = lcd_get_active_buffer();
  /* the lines above and below the picture: black, whatever the game's colour 0 is */
  size_t border = 320 * (240 - screen_height) / 2;
  memset(fb, GWENESIS_LUT8_BLACK, border);
  memset(fb + 320 * 240 - border, GWENESIS_LUT8_BLACK, border);
  gwenesis_vdp_set_buffer8(&fb[border]);
}

/* The pause menu's battery is pure green, red or orange, which the firmware
 * looks for in the game's palette: without them the level takes the nearest
 * colour, often the bar's own. They go in three indices (past the menu's own,
 * 0x40-0x46) that the picture does not use. */
static void megacd_menu_palette(void)
{
  static const unsigned int menu[3] = { 0x00ff00, 0xff0000, 0xffa400 };
  const uint8_t *fb = lcd_get_active_buffer();
  bool used[256] = { false };
  for (int i = 0; i < 320 * 240; i++) used[fb[i] & 0x7f] = true;
  gwenesis_vdp_lut8_clut(clut, 128);
  for (int i = 0x47, n = 0; i < GWENESIS_LUT8_BLACK && n < 3; i++)
    if (!used[i]) clut[i] = menu[n++];
  lcd_set_clut((const uint32_t *)clut, 128);
}

/* The picture again, as the VDP is now, between two frames. Some games (Jaguar
 * XJ220) have the display off there and turn it on at the top of the next one:
 * what counts is how it was halfway down. */
static uint8_t display_on;

static void megacd_draw_again(void)
{
  extern unsigned char gwenesis_vdp_regs[0x20];
  uint8_t reg1 = gwenesis_vdp_regs[1];
  megacd_set_buffer();
  gwenesis_vdp_regs[1] |= display_on;
  for (int l = 0; l < (int)lines_per_frame; l++)
    gwenesis_vdp_render_line(l);
  gwenesis_vdp_regs[1] = reg1;
}

static void megacd_repaint(void)
{
  megacd_draw_again();
  megacd_menu_palette();
  common_ingame_overlay();
}

/* The firmware keeps 32 colours with the picture of a saved game, and takes
 * the dots from 32 on for darkened ones: leave it 32, joining the two that
 * will be missed the least until there are no more. */
static __attribute__((noinline)) void megacd_shot_colours(uint8_t *fb)
{
  struct { uint8_t c[3]; uint32_t dots; } p[128];
  uint8_t in[256];                         /* dot -> colour of p */
  int n = 0;
  gwenesis_vdp_lut8_clut(clut, 128);
  memset(in, 0xff, sizeof in);
  for (int i = 0; i < 320 * 240; i++) {
    uint8_t v = fb[i];
    if (in[v] == 0xff) {                   /* a new one: the same colour as another? */
      unsigned rgb = clut[v & 0x7f];
      if (v & 0x80) rgb = rgb >> 1 & 0x7f7f7f;                /* a shadow */
      uint8_t c[3] = { rgb >> 16, rgb >> 8, rgb };
      int k = 0;
      while (k < n && memcmp(p[k].c, c, 3)) k++;
      if (k == 128) k = 127;
      else if (k == n) { memcpy(p[n].c, c, 3); p[n++].dots = 0; }
      in[v] = k;
    }
    p[in[v]].dots++;
  }
  for (int left = n; left > LCD_SCREENSHOT_CLUT_ENTRIES; left--) {
    float best = 1e30f;
    int a = 0, b = 0;
    for (int i = 1; i < n; i++)
      for (int j = 0; j < i && p[i].dots; j++) {
        if (!p[j].dots) continue;
        int d = 0;
        for (int k = 0; k < 3; k++) d += (p[i].c[k] - p[j].c[k]) * (p[i].c[k] - p[j].c[k]);
        float x = (float)p[i].dots * p[j].dots / (p[i].dots + p[j].dots) * d;
        if (x < best) { best = x; a = i; b = j; }
      }
    uint32_t w = p[a].dots + p[b].dots;
    for (int k = 0; k < 3; k++) p[b].c[k] = (p[a].c[k] * p[a].dots + p[b].c[k] * p[b].dots + w / 2) / w;
    p[b].dots = w;
    p[a].dots = 0;
    for (int v = 0; v < 256; v++) if (in[v] == a) in[v] = b;
  }
  memset(clut, 0, sizeof clut);
  for (int k = 0, m = 0; k < n; k++) {     /* (m <= k: in[] is changed in place) */
    if (!p[k].dots) continue;
    clut[m] = p[k].c[0] << 16 | p[k].c[1] << 8 | p[k].c[2];
    for (int v = 0; v < 256; v++) if (in[v] == k) in[v] = m;
    m++;
  }
  for (int i = 0; i < 320 * 240; i++) fb[i] = in[fb[i]];
}

static void *megacd_screenshot(void)
{
  lcd_wait_for_vblank();
  lcd_clear_active_buffer();
  megacd_draw_again();
  megacd_shot_colours(lcd_get_active_buffer());
  lcd_set_clut((const uint32_t *)clut, 128);
  return lcd_get_active_buffer();
}

/* The firmware writes that picture as 8-bit dots and their 32 colours, which
 * its list of saved games draws from the menu of games, but not from the pause
 * menu (the screen is 8-bit there: it leaves it black). Both draw one of 16-bit
 * dots: make it that. The firmware writes it after megacd_save() returns, so
 * this is once the menu is gone; and at the start of a game, for "save and
 * quit" and for the pictures of older versions. Only the stack is used: the
 * game's memory is its own again by then. */
static bool shot_new;

static __attribute__((noinline)) bool megacd_shot_16bit(const char *path)
{
  enum { DOTS = 320 * 240, N = LCD_SCREENSHOT_CLUT_ENTRIES };
  uint16_t colour[256] = { 0 }, line[320];   /* from 2 * N on: black, as the firmware does */
  char tmp[300];
  FILE *f = fopen(path, "rb"), *g = NULL;
  if (!f) return false;
  bool ok = !fseek(f, 0, SEEK_END) && ftell(f) == DOTS + 2 * N && !fseek(f, DOTS, SEEK_SET) &&
            fread(colour, 2, N, f) == N && !fseek(f, 0, SEEK_SET) &&
            snprintf(tmp, sizeof tmp, "%s~", path) < (int)sizeof tmp && (g = fopen(tmp, "wb"));
  for (int i = 0; i < N; i++) {              /* the darkened ones, 60% */
    unsigned c = colour[i];
    colour[N + i] = (c >> 11) * 60 / 100 << 11 | (c >> 5 & 0x3f) * 60 / 100 << 5 | (c & 0x1f) * 60 / 100;
  }
  for (int y = 0; ok && y < 240; y++) {
    uint8_t *dots = (uint8_t *)line + 320;   /* read into the second half: each is used before it is written over */
    wdog_refresh();
    ok = fread(dots, 1, 320, f) == 320;
    for (int x = 0; ok && x < 320; x++) line[x] = colour[dots[x]];
    ok = ok && fwrite(line, 2, 320, g) == 320;
  }
  fclose(f);
  if (!g) return false;
  if (fclose(g)) ok = false;
  if (ok) ok = rg_storage_rename(tmp, path);
  if (!ok) remove(tmp);                      /* (the one there was stays) */
  return ok;
}

static void megacd_shots(void)
{
  mcd_stream_release();                      /* room for two files; the disc's opens again when it is read */
  audio_clear_buffers();
  for (int i = 0; i < 4; i++) {
    char *path = odroid_system_get_path(ODROID_PATH_SCREENSHOT + i, ACTIVE_FILE->path);
    if (!path) continue;
    uint32_t t = HAL_GetTick();
    if (megacd_shot_16bit(path)) printf("MEGACD: picture %d made 16-bit, %lu ms\n", i, (unsigned long)(HAL_GetTick() - t));
    free(path);
  }
  shot_new = false;
}

static void megacd_sleep_wake_up(void)
{
  if (odroid_settings_cpu_oc_level_get() == 0) {
    SystemClock_Config(2);
    odroid_audio_init(odroid_audio_sample_rate_get());
    audio_start_playing_full_length(audio_get_buffer_full_length());
  }
}

/* ---- games on more than one disc ----
 * The other discs are the files with another number after "disc", "disk" or
 * "cd" in the name, and in the folder's if it has one too:
 * "Night Trap Disc 1/Night Trap Disc 1.cue" -> "Night Trap Disc 2/...". */
static const gw_i18n_entry_t md_disc[] = {
  { "en", "Change disc" }, { "es", "Cambiar disco" }, { "fr", "Changer de disque" },
  { "pt", "Trocar disco" }, { "de", "CD wechseln" }, { "it", "Cambia disco" }, GW_I18N_END };
static char disc_path[256], disc_str[8];
static uint8_t disc_now, disc_next;

/* where the numbers are in path: up to 4 */
static int disc_digits(const char *path, int *at)
{
  int n = 0;
  for (int i = 1; path[i] && n < 4; i++) {
    if (path[i] < '1' || path[i] > '9' || (path[i + 1] >= '0' && path[i + 1] <= '9')) continue;
    int j = i;
    if (path[j - 1] == ' ' || path[j - 1] == '_' || path[j - 1] == '-') j--;
    if ((j >= 4 && (!strncasecmp(&path[j - 4], "disc", 4) || !strncasecmp(&path[j - 4], "disk", 4))) ||
        (j >= 2 && !strncasecmp(&path[j - 2], "cd", 2)))
      at[n++] = i;
  }
  return n;
}

/* path = disc d of this game; false if there is none */
static bool disc_find(int d, char path[256])
{
  int at[4], n = disc_digits(ACTIVE_FILE->path, at);
  if (!n || strlen(ACTIVE_FILE->path) >= 256) return false;
  for (int first = 0; first < n; first = first < n - 1 ? n - 1 : n) {   /* all the numbers, then only the last */
    strcpy(path, ACTIVE_FILE->path);
    for (int k = first; k < n; k++) path[at[k]] = '0' + d;
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return true; }
  }
  return false;
}

/* disc_next = the disc that the menu offers: the one after disc_now, or back to the first */
static void disc_look(void)
{
  char path[256];
  int at[4], n = disc_digits(ACTIVE_FILE->path, at);
  disc_next = 0;
  if (!n) return;
  if (!disc_now) disc_now = ACTIVE_FILE->path[at[n - 1]] - '0';
  for (int d = disc_now < 9 ? disc_now + 1 : 1; !disc_next && d != disc_now; d = d == disc_now + 1 ? 1 : d + 1)
    if (disc_find(d, path)) disc_next = d;
}

static bool megacd_submenu_disc(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  option->value[0] = '0' + disc_next;
  option->value[1] = 0;
  if (event != ODROID_DIALOG_ENTER || !disc_find(disc_next, disc_path)) return false;
  printf("MEGACD: disc %d: %s\n", disc_next, disc_path);
  mcd_swap_cd(disc_path);
  disc_now = disc_next;
  disc_look();
  return true;
}

/* ---- what the games save ----
 * The Mega-CD's backup RAM (8 KB), a file for each game in /data/megacd/, the
 * same for all its discs. Written a second after the game's last write, and
 * on leaving or sleeping: to another file first, which then takes the name,
 * so that there is always a whole one. */
#define BRAM_SIZE 0x2000
static bool bram_loaded;

/* The E-BIOS (modified BIOS) keep their options in the backup RAM too, and here each game
 * has its own: they had to be chosen again in every game. So, while one of them is on and
 * until the disc's program starts, the memory is another one, the same for all the games.
 * Nothing is ever copied from one to the other. One for 1.27 and one for 2.27: each starts
 * with its own model's opening. */
#define EBIOS_FILE "/data/megacd/ebios%c.sram%s"
static bool bram_bios;                         /* that one is in now */
static char ebios_model;                       /* '1' or '2', as its version */

static bool game_path(char *out, size_t size, const char *ext)
{
  char path[256];
  if (!disc_find(1, path)) snprintf(path, sizeof path, "%s", ACTIVE_FILE->path);
  char *sram = odroid_system_get_path(ODROID_PATH_SAVE_SRAM, path);   /* strdup()ed: ours to free */
  out[0] = 0;
  if (!sram) return false;
  snprintf(out, size, "%s%s", sram, ext);
  free(sram);
  return true;
}

static bool bram_path(char *out, size_t size, const char *ext)
{
  if (!bram_bios) return game_path(out, size, ext);
  snprintf(out, size, EBIOS_FILE, ebios_model, ext);
  return true;
}

static bool bram_read(const char *path)
{
  FILE *f = fopen(path, "rb");
  if (!f) return false;
  bool ok = fread(mcd_bram(), 1, BRAM_SIZE, f) == BRAM_SIZE;
  fclose(f);
  printf("MEGACD: saves %s: %s\n", path, ok ? "read" : "cut short");
  return ok;
}

static void megacd_bram_load(void)
{
  char path[300];
  bram_path(path, sizeof path, "");
  if (!bram_read(path)) {
    bram_path(path, sizeof path, ".new");      /* switched off between the last two steps below */
    if (!bram_read(path)) memset(mcd_bram(), 0, BRAM_SIZE);
  }
  mcd_bram_check();
  mcd_bram_written = mcd_bram_drive = 0;
  bram_loaded = true;
}

/* A save is done in steps, some frames apart for the sound to catch up: all at once it
 * stopped the game for 0.3 seconds (now, as long as the card takes for one of them).
 * 0: none under way. */
static uint8_t bram_step, bram_wait, bram_again;
static FILE *bram_file;
static void megacd_bram_save(void);

static void megacd_bram_step(void)
{
  char path[300], tmp[300];
  bool ok = bram_path(path, sizeof path, "") && bram_path(tmp, sizeof tmp, ".new");
  const int step = bram_step++;
  bram_wait = 12;
  if (!ok) { }                                 /* (no memory) */
  else if (step == 0) {
    *strrchr(path, '/') = 0;
    rg_storage_mkdir(path);
    path[strlen(path)] = '/';
    bram_file = fopen(tmp, "wb");
    ok = bram_file != NULL;
    mcd_bram_written = 0;
  } else if (step <= 4) {
    if (mcd_bram_written) {                    /* the game is at it again: from the start, when it ends */
      fclose(bram_file);
      bram_file = NULL;
      bram_step = 0;
      if (++bram_again == 4) megacd_bram_save();
      return;
    }
    ok = fwrite(mcd_bram() + (step - 1) * (BRAM_SIZE / 4), 1, BRAM_SIZE / 4, bram_file) == BRAM_SIZE / 4;
  } else if (step == 5) {
    ok = !fclose(bram_file);
    bram_file = NULL;
  } else if (step == 6) {
    remove(path);
  } else {
    ok = rg_storage_rename(tmp, path);
    bram_step = bram_again = 0;
    if (ok) mcd_bram_drive = 0;
  }
  if (!ok) {
    if (bram_file) fclose(bram_file);
    bram_file = NULL;
    bram_step = 0;
    mcd_bram_written = 255;                    /* again in four seconds */
  }
  if (!bram_step) printf("MEGACD: saves %s: %s\n", path, ok ? "written" : "NOT WRITTEN");
}

/* all of it, now */
static void megacd_bram_save(void)
{
  if (!bram_loaded) return;
  cd_cart_flush();
  while (bram_step) megacd_bram_step();        /* the one under way */
  if (mcd_bram_written) do megacd_bram_step(); while (bram_step);
}

static void megacd_bram_frame(void)
{
  if (mcd_bram_written > 1) mcd_bram_written--;
  if (bram_step) {
    if (!--bram_wait) megacd_bram_step();
  } else if (mcd_bram_written == 1) megacd_bram_step();
}

/* before every frame: the one that goes, to its file; the other, from its own */
static void megacd_bram_turn(void)
{
  if (bram_bios == (mcd_in_bios() != 0)) return;
  if (!bram_bios && mcd_bram_drive && !mcd_bram_written) mcd_bram_written = 1;
  megacd_bram_save();
  if (!bram_bios && mcd_bram_written) {        /* not written: the game's stays, as with any other BIOS */
    mcd_bios_over();
    return;
  }
  bram_bios = !bram_bios;
  megacd_bram_load();
}

/* on leaving or sleeping. The card is switched off then, and the files that
   were open are no good after it: the disc's is opened again when it is read. */
static void megacd_before_sleep(void)
{
  if (mcd_bram_drive && !mcd_bram_written) mcd_bram_written = 1;
  megacd_bram_save();
  mcd_stream_release();
}

/* ---- the backup RAM cartridge (src/cd/cd_cart.c) ----
 * A file beside the game's saves: ".cart" instead of ".sram". The pause menu
 * puts it (a new one, or the one that was taken out) and takes it out
 * (".cart.off"): nothing is deleted. The game sees it after a reset. */
static const gw_i18n_entry_t md_cart[] = {
  { "en", "RAM cartridge" }, { "es", "Cartucho RAM" }, { "fr", "Cartouche RAM" },
  { "pt", "Cartucho RAM" }, { "de", "RAM-Modul" }, { "it", "Cartuccia RAM" }, GW_I18N_END };
static const gw_i18n_entry_t md_yes[] = {
  { "en", "Yes" }, { "es", "Si" }, { "fr", "Oui" }, { "pt", "Sim" }, { "de", "Ja" }, { "it", "Si" }, GW_I18N_END };
static const gw_i18n_entry_t md_no[] = {
  { "en", "No" }, { "fr", "Non" }, { "pt", "Nao" }, { "de", "Nein" }, GW_I18N_END };
static char cart_str[8];
static bool cart_in;

static bool cart_path(char path[300])
{
  if (!game_path(path, 290, "")) return false;
  strcpy(strrchr(path, '.'), ".cart");
  return true;
}

static void megacd_cart_load(void)
{
  static char path[300];
  cart_in = cart_path(path) && cd_cart_plug(path);
  if (cart_in) printf("MEGACD: cartridge %s\n", path);
}

static bool megacd_submenu_cart(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (event == ODROID_DIALOG_ENTER || event == ODROID_DIALOG_PREV || event == ODROID_DIALOG_NEXT) {
    char path[300], off[310];
    if (!cart_path(path)) return false;
    snprintf(off, sizeof off, "%s.off", path);
    if (cart_in) {
      cd_cart_flush();
      rg_storage_rename(path, off);
    } else if (!rg_storage_rename(off, path)) {
      *strrchr(path, '/') = 0;
      rg_storage_mkdir(path);
      path[strlen(path)] = '/';
      cd_cart_make(path);
    }
    megacd_cart_load();
    cd_cart_init();
    mcd_maps_changed();
  }
  snprintf(option->value, sizeof cart_str, "%s", gw_i18n(cart_in ? md_yes : md_no));
  return false;
}

/* "Hiss filter" in the pause menu, on unless taken off: the PCM chip's
   low-pass (mcd.c), fourth order at 4 kHz -- chosen by ear on the console
   (Power Rangers' videos: 5 kHz still left a "shhh", 3 kHz dulls the voices).
   One choice for every game, kept on the card: a 0 in the file is off. */
#define FILTER_FILE "/data/megacd/filter.bin"
#define FILTER_HZ (-4000)
static const gw_i18n_entry_t md_filter[] = {
  { "en", "Hiss filter" }, { "es", "Filtro siseo" }, { "fr", "Filtre souffle" },
  { "pt", "Filtro chiado" }, { "de", "Rauschfilter" }, { "it", "Filtro fruscio" }, GW_I18N_END };
static char filter_str[8];
static uint8_t filter_on = 1, filter_saved = 1;

/* "BIOS intro" in the pause menu. Normal: what each BIOS does, and the CDX's and
   the Multi-Mega's leave theirs for the game after a second. Or in a loop, as a
   console with no disc in, until a button (mcd_hold_intro): from the next start
   or reset. One choice for every game, kept on the card. */
#define INTRO_FILE "/data/megacd/intro.bin"
static const gw_i18n_entry_t md_intro[] = {
  { "en", "BIOS intro" }, { "es", "Intro BIOS" }, { "fr", "Intro BIOS" },
  { "pt", "Intro BIOS" }, { "de", "BIOS-Intro" }, { "it", "Intro BIOS" }, GW_I18N_END };
static const gw_i18n_entry_t md_normal[] = {
  { "en", "Normal" }, { "fr", "Normale" }, { "it", "Normale" }, GW_I18N_END };
static const gw_i18n_entry_t md_loop[] = {
  { "en", "Loop" }, { "es", "En bucle" }, { "fr", "En boucle" },
  { "pt", "Repetida" }, { "de", "Schleife" }, { "it", "Ripetuta" }, GW_I18N_END };
static char intro_str[12];
static uint8_t intro_loop, intro_saved;

static bool megacd_submenu_intro(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (event == ODROID_DIALOG_ENTER || event == ODROID_DIALOG_PREV || event == ODROID_DIALOG_NEXT) intro_loop = !intro_loop;
  snprintf(option->value, sizeof intro_str, "%s", gw_i18n(intro_loop ? md_loop : md_normal));
  return false;
}

/* ---- the E-BIOS' own, only with one of them ----
 * Two of their options, in their file (AUTORUN, and DISC ID, the disc's title in the intro);
 * the music of that intro, which is kept here; and their CD player, where the rest are.
 * "BIOS intro" is not used with them: without AUTORUN theirs goes on until a button. */
#define MUSIC_FILE "/data/megacd/music.bin"
static const gw_i18n_entry_t md_auto[] = {
  { "en", "Auto start" }, { "es", "Arranque automático" }, { "fr", "Démarrage auto" },
  { "pt", "Início automático" }, { "de", "Autostart" }, { "it", "Avvio automatico" }, GW_I18N_END };
static const gw_i18n_entry_t md_title[] = {
  { "en", "Disc title" }, { "es", "Nombre del disco" }, { "fr", "Titre du disque" },
  { "pt", "Nome do disco" }, { "de", "CD-Titel" }, { "it", "Titolo del disco" }, GW_I18N_END };
static const gw_i18n_entry_t md_music[] = {
  { "en", "Intro music" }, { "es", "Música intro" }, { "fr", "Musique intro" },
  { "pt", "Música intro" }, { "de", "Intro-Musik" }, { "it", "Musica intro" }, GW_I18N_END };
static const gw_i18n_entry_t md_player[] = {
  { "en", "CD player" }, { "es", "Reproductor CD" }, { "fr", "Lecteur CD" },
  { "pt", "Leitor de CD" }, { "de", "CD-Player" }, { "it", "Lettore CD" }, GW_I18N_END };
static char auto_str[8], title_str[8], music_str[8];
static uint8_t music_on = 1, music_saved = 1;
static int ebios_options, ebios_options_saved;

static bool megacd_ebios_turn(odroid_dialog_event_t event)
{
  return event == ODROID_DIALOG_ENTER || event == ODROID_DIALOG_PREV || event == ODROID_DIALOG_NEXT;
}

static bool megacd_submenu_auto(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (megacd_ebios_turn(event)) ebios_options ^= MCD_BIOS_WAITS;
  snprintf(option->value, sizeof auto_str, "%s", gw_i18n(ebios_options & MCD_BIOS_WAITS ? md_no : md_yes));
  return false;
}

static bool megacd_submenu_title(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (megacd_ebios_turn(event)) ebios_options ^= MCD_BIOS_TITLE;
  snprintf(option->value, sizeof title_str, "%s", gw_i18n(ebios_options & MCD_BIOS_TITLE ? md_yes : md_no));
  return false;
}

static bool megacd_submenu_music(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (megacd_ebios_turn(event)) music_on = !music_on;
  snprintf(option->value, sizeof music_str, "%s", gw_i18n(music_on ? md_yes : md_no));
  return false;
}

/* the two pieces of their memory with the options (mcd_bios_options), from their file or to it */
static bool megacd_ebios_io(FILE *f, uint8_t at[64], uint8_t end[128], size_t (*io)(void *, size_t, size_t, FILE *))
{
  return !fseek(f, 0x40, SEEK_SET) && io(at, 1, 64, f) == 64 &&
         !fseek(f, BRAM_SIZE - 128, SEEK_SET) && io(end, 1, 128, f) == 128;
}

/* as they are: in the memory that is in, if it is theirs; if not (a game), in their file */
static void megacd_ebios_look(void)
{
  if (bram_bios) ebios_options = mcd_bios_options(mcd_bram() + 0x40, mcd_bram() + BRAM_SIZE - 128);
  else {
    char path[40];
    uint8_t at[64], end[128];
    snprintf(path, sizeof path, EBIOS_FILE, ebios_model, "");
    FILE *f = fopen(path, "rb");
    ebios_options = f && megacd_ebios_io(f, at, end, fread) ? mcd_bios_options(at, end) : -1;
    if (f) fclose(f);
  }
  if (ebios_options < 0) ebios_options = ebios_model - '0';   /* none yet: what they do then, their own model's opening */
  ebios_options_saved = ebios_options;
}

static void megacd_restart(bool player)
{
  Z80_IDLE_FLUSH();
  reset_emulation();
  if (player) mcd_reset_player();
  else mcd_reset();
}

/* After the menu, or before a reset from it. They look at them only when they start, and go
 * on with that copy (their own screen would show the old ones, and write them): true if they
 * are on, and have to start again. */
static bool megacd_ebios_save(void)
{
  char path[40];
  uint8_t at[64] = { 0 }, end[128] = { 0 };
  if (ebios_options == ebios_options_saved) return false;
  ebios_options_saved = ebios_options;
  if (bram_bios) {
    if (!mcd_bios_options_set(mcd_bram() + 0x40, mcd_bram() + BRAM_SIZE - 128, ebios_options)) return false;
    mcd_bram_written = 1;
    return true;
  }
  snprintf(path, sizeof path, EBIOS_FILE, ebios_model, "");
  FILE *f = fopen(path, "r+b");
  bool ok = f && megacd_ebios_io(f, at, end, fread);
  if (!ok) {                                   /* they have not kept any */
    if (f) fclose(f);
    rg_storage_mkdir("/data/megacd");
    f = fopen(path, "wb");
    if (!f) return false;
    memset(at, 0, sizeof at);
    memset(end, 0, sizeof end);
    for (int i = 0; i < BRAM_SIZE; i += sizeof at) fwrite(at, 1, sizeof at, f);
  }
  ok = mcd_bios_options_set(at, end, ebios_options) && megacd_ebios_io(f, at, end, (size_t (*)(void *, size_t, size_t, FILE *))fwrite);
  if (fclose(f)) ok = false;
  if (!ok) megacd_ebios_look();
  printf("MEGACD: BIOS options %02x in %s: %s\n", ebios_options, path, ok ? "written" : "NOT WRITTEN");
  return false;
}

static bool megacd_submenu_player(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)option; (void)repeat;
  if (event == ODROID_DIALOG_ENTER) {
    megacd_ebios_save();
    megacd_restart(true);
  }
  return event == ODROID_DIALOG_ENTER;
}

/* "BIOS intro" in a loop: not with them */
static void megacd_intro_set(void)
{
  mcd_hold_intro(intro_loop && !ebios_model);
}

static void megacd_options_load(void)
{
  megacd_option_load(KEYS_FILE, &keys_now, &keys_saved, KEYS_N);
  megacd_option_load(FILTER_FILE, &filter_on, &filter_saved, 2);
  megacd_option_load(INTRO_FILE, &intro_loop, &intro_saved, 2);
  mcd_pcm_lowpass(filter_on ? FILTER_HZ : 0);
  megacd_intro_set();
  if (!ebios_model) return;
  megacd_option_load(MUSIC_FILE, &music_on, &music_saved, 2);
  mcd_intro_mute(!music_on);
  megacd_ebios_look();
}

static void megacd_options_save(void)
{
  if (ebios_model) {
    mcd_intro_mute(!music_on);
    megacd_option_save(MUSIC_FILE, &music_on, &music_saved);
    if (megacd_ebios_save()) megacd_restart(false);
  }
  megacd_intro_set();
  megacd_option_save(KEYS_FILE, &keys_now, &keys_saved);
  megacd_option_save(FILTER_FILE, &filter_on, &filter_saved);
  megacd_option_save(INTRO_FILE, &intro_loop, &intro_saved);
}

static bool megacd_submenu_filter(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  (void)repeat;
  if (event == ODROID_DIALOG_ENTER || event == ODROID_DIALOG_PREV || event == ODROID_DIALOG_NEXT) {
    filter_on = !filter_on;
    mcd_pcm_lowpass(filter_on ? FILTER_HZ : 0);
  }
  snprintf(option->value, sizeof filter_str, "%s", gw_i18n(filter_on ? md_yes : md_no));
  return false;
}

/* ---- save states (src/cd/mcd_state.c): about 1 MB each ---- */
static void megacd_state_of(const char *bios);
static bool megacd_save(const char *path)
{
  if (!path) return false;
  megacd_bram_save();
  mcd_stream_release();
  uint32_t t = HAL_GetTick();
  int extra[2] = { hint_counter, skip_first_vint };
  FILE *f = fopen(path, "wb");
  bool ok = f && mcd_state_save(f, disc_now, extra, sizeof extra);
  if (f && fclose(f)) ok = false;
  if (ok) shot_new = true;
  printf("MEGACD: state %s: %s, %lu ms\n", path, ok ? "written" : "NOT WRITTEN", (unsigned long)(HAL_GetTick() - t));
  return ok;
}

static bool megacd_load(const char *path)
{
  if (!path) return false;
  mcd_stream_release();
  uint32_t t = HAL_GetTick();
  int extra[2];
  unsigned int disc;
  char made_with[15];
  FILE *f = fopen(path, "rb");
  int fits = f ? mcd_state_check(f, &disc, made_with) : 0;
  bool ok = fits > 0;
  if (fits < 0) megacd_state_of(made_with);
  if (ok && disc != disc_now) {                /* saved with another disc in */
    fclose(f);
    ok = disc && disc_find(disc, disc_path);
    if (ok) {
      mcd_load_cd(disc_path);
      disc_now = disc;
      disc_look();
      mcd_stream_release();
    }
    f = ok ? fopen(path, "rb") : NULL;
    ok = f != NULL;
  }
  bool whole = ok && mcd_state_load(f, extra, sizeof extra);
  if (f) fclose(f);
  if (whole) {
    hint_counter = extra[0];
    skip_first_vint = extra[1];
  } else if (ok) {                             /* half of it is in: from the start */
    Z80_IDLE_FLUSH();
    reset_emulation();
    mcd_reset();
  }
  printf("MEGACD: state %s: %s, %lu ms\n", path, whole ? "read" : "NOT READ", (unsigned long)(HAL_GetTick() - t));
  return whole;
}

static bool megacd_submenu_reset(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  if (event == ODROID_DIALOG_ENTER) {
    megacd_intro_set();                        /* (changed in this same menu) */
    if (ebios_model) megacd_ebios_save();
    megacd_restart(false);
  }
  return event == ODROID_DIALOG_ENTER;
}

/* ------------------------------------------------------------------ */
/* the BIOS and the disc                                              */
/* ------------------------------------------------------------------ */

/* CRC32 of the known Mega-CD BIOS (MAME's list, mdconsole.cpp: all the
 * regions, Wondermega, X'Eye, Aiwa and CDX), without the LaserActive's, which
 * stay in their own screen, nor 340b4be4, a bad dump that does not start. Some
 * of MAME's dumps have the bytes of each word swapped: both orders are looked
 * up. The last line: dumps read from a running console, two bytes apart from
 * the chip's (0x72, where the hardware puts a register). */
static const uint32_t bios_crcs[] = {
  0x03134289, 0x1e4344e6, 0x290f8e33, 0x2b19972f, 0x2e49d72c, 0x3773d5aa,
  0x391a80d2, 0x41af44c4, 0x4be18ff6, 0x529ac15a, 0x53f1757c, 0x550f30bb,
  0x69ed6ccd, 0x8052c7a0, 0x8af65f58, 0x9d2da8f2, 0x9f6f6276, 0xaacb851e,
  0xc6d10268, 0xcb76f114, 0xd21fe71d, 0xd48c44b5, 0xdfa95ee9,
  0x34d3cce1, 0x4a940d4a, 0x9b1ffc6f, 0xb0519ed3, 0xd344f125,
};

/* Electroanalog's E-BIOS 1.27 and 2.27 (its first patch, and the one that took its place a
 * day later), with a backup RAM of their own (megacd_bram_turn) */
static const uint32_t ebios_crcs[] = { 0xaba959ed, 0xae9da582, 0x50e9ad33 };

static const gw_i18n_entry_t md_bios_unknown[] = {
  { "en", "Unknown or modified BIOS" }, { "es", "BIOS desconocida o modificada" }, { "fr", "BIOS inconnu ou modifié" },
  { "pt", "BIOS desconhecida ou modificada" }, { "de", "BIOS unbekannt oder verändert" }, { "it", "BIOS sconosciuto o modificato" }, GW_I18N_END };
static const gw_i18n_entry_t md_bios_bad[] = {
  { "en", "Not a Mega-CD BIOS:" }, { "es", "No es una BIOS de Mega-CD:" }, { "fr", "Pas un BIOS Mega-CD :" },
  { "pt", "Não é uma BIOS de Mega-CD:" }, { "de", "Kein Mega-CD-BIOS:" }, { "it", "Non è un BIOS Mega-CD:" }, GW_I18N_END };
static const gw_i18n_entry_t md_bios_none[] = {
  { "en", "No Mega-CD BIOS in:" }, { "es", "No hay BIOS de Mega-CD en:" }, { "fr", "Aucun BIOS Mega-CD dans :" },
  { "pt", "Sem BIOS de Mega-CD em:" }, { "de", "Kein Mega-CD-BIOS in:" }, { "it", "Nessun BIOS Mega-CD in:" }, GW_I18N_END };

static const gw_i18n_entry_t md_bios_region[] = {
  { "en", "Another region's BIOS. The disc needs:" }, { "es", "BIOS de otra región. El disco pide:" },
  { "fr", "BIOS d'une autre région. Il faut :" }, { "pt", "BIOS de outra região. O disco pede:" },
  { "de", "BIOS einer anderen Region. Nötig:" }, { "it", "BIOS di un'altra regione. Serve:" }, GW_I18N_END };

static const gw_i18n_entry_t md_chd_bad[] = {
  { "en", "This .chd cannot be read. Make it with:" }, { "es", "Este .chd no se puede leer. Hazlo con:" },
  { "fr", "Ce .chd est illisible. Créez-le avec :" }, { "pt", "Este .chd não pode ser lido. Crie-o com:" },
  { "de", "Dieses .chd ist nicht lesbar. Erstellen mit:" }, { "it", "Questo .chd non si legge. Crealo con:" }, GW_I18N_END };

static const gw_i18n_entry_t md_bios_state[] = {
  { "en", "State saved with another BIOS:" }, { "es", "Estado guardado con otra BIOS:" },
  { "fr", "État enregistré avec un autre BIOS :" }, { "pt", "Estado gravado com outra BIOS:" },
  { "de", "Mit einem anderen BIOS gespeichert:" }, { "it", "Stato salvato con un altro BIOS:" }, GW_I18N_END };

static const char *bios_path = "", *bios_wanted;   /* (the disc's region's, when the one loaded is not of that region) */
static bool bios_unknown;

static void megacd_notice_repaint(void) {}     /* (so that the dialog clears the screen) */

static void megacd_notice(const char *text, const char *path)
{
  odroid_dialog_choice_t options[] = {
    {0, text, "", -1, NULL},
    {0, path, "", -1, NULL},
    {1, "OK", "", 1, NULL},
    ODROID_DIALOG_CHOICE_LAST};
  memset(clut, 0, sizeof clut);
  lcd_set_clut((const uint32_t *)clut, 128);   /* the dialog adds its own colours */
  odroid_overlay_dialog("Mega-CD", options, 2, &megacd_notice_repaint, 0);
  lcd_clear_buffers();
}

/* A state that is not loaded because it was saved with another BIOS: which one, to
 * put it back ("bios_CD_U.bin 1.10"). Told when the menu is closed. */
static char state_of[32];

static void megacd_state_of(const char *bios)      /* "BR 000003-1.10" */
{
  snprintf(state_of, sizeof state_of, "%s %s", strrchr(bios_path, '/') + 1, bios + 10);
}

static void megacd_state_notice(void)
{
  if (!state_of[0]) return;
  megacd_notice(gw_i18n(md_bios_state), state_of);
  state_of[0] = 0;
}

/* data: the BIOS as it is in flash, the bytes of each word swapped */
static bool megacd_bios_is_sega(const uint8_t *data, uint32_t size)
{
  return size == 0x20000 && data[0x101] == 'S' && data[0x100] == 'E' && data[0x103] == 'G' && data[0x102] == 'A';
}

static bool megacd_bios_is_known(const uint8_t *data)
{
  uint32_t crc = 0, swapped = crc32_le(0, data, 0x20000);
  for (uint32_t i = 0; i < 0x20000; i += 256) {
    uint8_t b[256];
    for (int k = 0; k < 256; k++) b[k] = data[(i + k) ^ 1];
    crc = crc32_le(crc, b, sizeof b);
  }
  bool known = false;
  for (unsigned i = 0; i < sizeof bios_crcs / sizeof bios_crcs[0]; i++)
    if (bios_crcs[i] == crc || bios_crcs[i] == swapped) known = true;
  for (unsigned i = 0; i < sizeof ebios_crcs / sizeof ebios_crcs[0]; i++)
    if (ebios_crcs[i] == crc) {
      known = true;
      ebios_model = data[0x18a ^ 1];
      mcd_bios_memory(1);
    }
  char name[17], serial[15];                 /* "MEGA-CD BOOT ROM", "BR 000004-1.00" */
  for (int k = 0; k < 16; k++) name[k] = data[(0x120 + k) ^ 1];
  for (int k = 0; k < 14; k++) serial[k] = data[(0x180 + k) ^ 1];
  name[16] = serial[14] = 0;
  printf("MEGACD: BIOS %s, %s, crc %08lx: %s\n", name, serial, (unsigned long)crc, known ? "known" : "UNKNOWN");
  return known;
}

static bool megacd_load_bios(int region)
{
  static const char *const names[3] = { "bios_CD_U.bin", "bios_CD_E.bin", "bios_CD_J.bin" };
  int first = region == 'E' ? 1 : region == 'J' ? 2 : 0;
  static char path[40], wanted[40];
  bios_path = path;
  for (int k = 0; k < 3; k++) {
    snprintf(path, sizeof path, "/bios/megacd/%s", names[(first + k) % 3]);
    FILE *f = fopen(path, "rb");
    if (!f) continue;
    fclose(f);
    uint32_t size = 0;
    /* byte-swapped, as Gwenesis keeps the cartridge ROM */
    const unsigned char *data = odroid_overlay_cache_file_in_flash(path, &size, true);
    if (data) {
      mcd_dcache_flush();
      printf("MEGACD: BIOS %s\n", path);
      if (!megacd_bios_is_sega(data, size)) {
        printf("MEGACD: not a BIOS (%lu bytes)\n", (unsigned long)size);
        megacd_notice(gw_i18n(md_bios_bad), path);
        return false;
      }
      bios_unknown = !megacd_bios_is_known(data);
      /* that file is missing, or it is another region's: the disc will not start. But with the E-BIOS, which start all */
      if (!ebios_model && data[0x1f0 ^ 1] != names[first][8]) {
        snprintf(wanted, sizeof wanted, "/bios/megacd/%s", names[first]);
        bios_wanted = wanted;
      }
      ROM_DATA = data;
      ROM_DATA_LENGTH = size;
      ROM_EXT = "bin";
      return true;
    }
  }
  printf("MEGACD: no BIOS in /bios/megacd/\n");
  megacd_notice(gw_i18n(md_bios_none), "/bios/megacd/");
  return false;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

static void megacd_frame(void)
{
  extern unsigned char gwenesis_vdp_regs[0x20];
  extern unsigned short gwenesis_vdp_status;
  extern int screen_width, screen_height;
  extern int hint_pending, gwenesis_vdp_vint_at;
  const unsigned vint = REG12_MODE_H40 ? VINT_H40_CYCLES : VINT_H32_CYCLES;

  screen_height = REG1_PAL ? 240 : 224;
  screen_width = REG12_MODE_H40 ? 320 : 256;
  lines_per_frame = mode_pal ? LINES_PER_FRAME_PAL : LINES_PER_FRAME_NTSC;
  megacd_set_buffer();
  gwenesis_vdp_render_config();

  system_clock = 0;
  Z80_IDLE_FLUSH();
  zclk = 0;
  ym2612_clock = 0;
  ym2612_index = 0;
  sn76489_clock = 0;
  sn76489_index = 0;
  mcd_frame_start();

  /* (the field bit: 0, or every other frame in the interlaced modes) */
  unsigned int field = gwenesis_vdp_regs[12] & 2 ? ~gwenesis_vdp_status & STATUS_ODDFRAME : 0;
  gwenesis_vdp_status = (unsigned short)((gwenesis_vdp_status & (unsigned short)~0x0112u) | STATUS_VBLANK | field);

  /* first vblank line (VINT, after a delay): the main CPU alone up to the
     interrupt, as Genesis Plus GX */
  scan_line = screen_height;
  if (hint_counter == 0) {               /* (the line counter also counts this one) */
    hint_pending = 1;
    if (REG0_LINE_INTERRUPT) m68k_update_irq(4);
  }
  if (!skip_first_vint) {
    gwenesis_vdp_vint_at = (int)(system_clock + vint);
    m68k_run((int)(system_clock + vint));
    z80_run((int)(system_clock + vint));
    gwenesis_vdp_vint_at = 0x7FFFFFFF;
    gwenesis_vdp_status |= STATUS_VIRQPENDING;
    if (REG1_VBLANK_INTERRUPT) m68k_set_irq(6);
    z80_irq_pulse((int)(system_clock + vint));
  }
  mcd_line(system_clock + VDP_CYCLES_PER_LINE);
  z80_run((int)(system_clock + VDP_CYCLES_PER_LINE));
  system_clock += VDP_CYCLES_PER_LINE;

  /* The Z80 runs in batches of 8 lines (Z80_BATCH): its code stays in the
     cache, and whatever the 68000 does to it (bus request, reset, its RAM)
     brings it up to date first (z80_sync), as do its YM2612 writes. */
  for (int line = (int)screen_height + 1; line < (int)lines_per_frame - 1; line++) {
    scan_line = (unsigned)line;
    mcd_line(system_clock + VDP_CYCLES_PER_LINE);
    if ((line & (Z80_BATCH - 1)) == Z80_BATCH - 1) z80_run((int)(system_clock + VDP_CYCLES_PER_LINE));
    system_clock += VDP_CYCLES_PER_LINE;
  }

  scan_line = lines_per_frame - 1;
  hint_counter = (int)REG10_LINE_COUNTER;
  gwenesis_vdp_status &= (unsigned short)~STATUS_VBLANK;
  mcd_line(system_clock + VDP_CYCLES_PER_LINE);
  z80_run((int)(system_clock + VDP_CYCLES_PER_LINE));
  system_clock += VDP_CYCLES_PER_LINE;

  for (int line = 0; line < (int)screen_height; line++) {
    scan_line = (unsigned)line;
    if (drawFrame) gwenesis_vdp_line_start(line);
    else if (line >= (int)screen_height - 2) gwenesis_vdp_latch_line_scroll(line);   /* (the next frame's first lines look back two) */
    if (hint_counter == 0) {
      hint_counter = (int)REG10_LINE_COUNTER;
      hint_pending = 1;
      if (REG0_LINE_INTERRUPT) m68k_update_irq(4);
    } else {
      hint_counter--;
    }
    mcd_line(system_clock + VDP_CYCLES_PER_LINE);
    if ((line & (Z80_BATCH - 1)) == Z80_BATCH - 1) z80_run((int)(system_clock + VDP_CYCLES_PER_LINE));
    if (drawFrame) gwenesis_vdp_line_end(line);
    if (line == 112) display_on = gwenesis_vdp_regs[1] & 0x40;
    system_clock += VDP_CYCLES_PER_LINE;
  }
  if (drawFrame) gwenesis_vdp_lines_end((int)screen_height);
  skip_first_vint = 0;
  z80_run((int)system_clock);
#ifdef MCD_HUD
  if (!mcd_dbg_cyc[0] && m68k.cycles > 0x00400000u) { mcd_dbg_cyc[0] = mcd_emu_frame + 1; mcd_dbg_cyc[1] = 0x10; mcd_dbg_cyc[2] = m68k.cycles; }
#endif

  gwenesis_SN76489_run(system_clock);
  ym2612_run(system_clock);
  m68k.cycles -= system_clock;
#ifndef CPU68K   /* (cpu68k: a count, not a time) */
  m68k.refresh_cycles -= system_clock;
#endif
  mcd_frame_end();
}

int mcd_main(uint8_t load_state, uint8_t start_paused, int8_t save_slot)
{
  printf("Mega-CD start\n");

  if (odroid_settings_cpu_oc_level_get() == 0)
    SystemClock_Config(2);

  odroid_system_init(APPID_CORE, GWENESIS_AUDIO_FREQ_NTSC);
  odroid_system_emu_init(&megacd_load, &megacd_save, &megacd_screenshot, NULL,
                         &megacd_sleep_wake_up, &megacd_before_sleep, NULL);

  if (start_paused) {
    common_emu_state.pause_after_frames = 2;
    odroid_audio_mute(true);
  } else {
    common_emu_state.pause_after_frames = 0;
  }
  isZelda = !get_ofw_is_mario();

  if (!megacd_memory()) {
    printf("MEGACD: not enough memory\n");
    return 0;
  }

  /* the 68000 RAM before the disc: it needs 64 KB in one piece of the AHB
     heap, which open files would split (gwenesis_bus.c takes it from here) */
  {
    extern unsigned char *M68K_RAM;
    if (!M68K_RAM) M68K_RAM = gwenesis_mcd_calloc(1, 0x10000 + 4);
    if (!M68K_RAM) { printf("MEGACD: no room for the 68000 RAM\n"); return 0; }
  }

  /* the disc first: its region picks the BIOS */
  int disc = mcd_load_cd(ACTIVE_FILE->path);
  printf("MEGACD: disc %s: %d, region %c\n", ACTIVE_FILE->path, disc, mcd_disc_region());
  const char *ext = strrchr(ACTIVE_FILE->path, '.');
  if (disc != 1 && ext && !strcasecmp(ext, ".chd")) {
    megacd_notice(gw_i18n(md_chd_bad), "chdman createcd -hs 4896 -c cdzl,cdfl");
    odroid_system_switch_app(0);
  }
  if (!megacd_load_bios(mcd_disc_region()))
    odroid_system_switch_app(0);    /* told already: back to the menu */

  load_cartridge();
  mem.bios = ROM_DATA;
  megacd_memory_report();

  if (mode_pal) {
    gwenesis_audio_freq = GWENESIS_AUDIO_FREQ_PAL;
    gwenesis_audio_buffer_lenght = GWENESIS_AUDIO_BUFFER_LENGTH_PAL;
    gwenesis_refresh_rate = GWENESIS_REFRESH_RATE_PAL;
  } else {
    gwenesis_audio_freq = GWENESIS_AUDIO_FREQ_NTSC;
    gwenesis_audio_buffer_lenght = GWENESIS_AUDIO_BUFFER_LENGTH_NTSC;
    gwenesis_refresh_rate = GWENESIS_REFRESH_RATE_NTSC;
  }
  memset(gwenesis_sn76489_buffer, 0, sizeof(gwenesis_sn76489_buffer));
  memset(gwenesis_ym2612_buffer, 0, sizeof(gwenesis_ym2612_buffer));
  odroid_audio_init(gwenesis_audio_freq);
  lcd_set_refresh_rate(gwenesis_refresh_rate);
  common_emu_state.frame_time_10us = (uint16_t)(100000 / (mode_pal ? 50.0f : 60.0f) + 0.5f);

  { extern uint32_t mcd_xip_delta; printf("MEGACD: xip delta %08lx\n", (unsigned long)mcd_xip_delta); }
  power_on();
  megacd_cart_load();
  mcd_init(&mem, mode_pal, gwenesis_audio_freq);
  megacd_vdp_queue();
  megacd_memory_report();
  {
    extern t_snd snd;
    if (!snd.blips[1] || !snd.blips[2]) {   /* without them the reset faults */
      printf("MEGACD: not enough memory for the sound buffers\n");
      return 0;
    }
  }
  megacd_bram_load();
  megacd_options_load();
  Z80_IDLE_FLUSH();
  reset_emulation();
  mcd_reset();
  hint_counter = 0xff;
  skip_first_vint = 1;

  disc_look();

  /* only now: the dialog takes memory that the sound buffers need */
  if (bios_unknown) megacd_notice(gw_i18n(md_bios_unknown), bios_path);
  if (bios_wanted) megacd_notice(gw_i18n(md_bios_region), bios_wanted);

  if (load_state) odroid_system_emu_load_state(save_slot);
  megacd_state_notice();

  megacd_shots();

  common_emu_enable_dwt_cycles();
  lcd_wait_for_vblank();
  megacd_sound_start();

  while (true) {
    wdog_refresh();
    odroid_input_read_gamepad(&joystick);
    if (!isZelda) {
      unsigned int k = joystick.values[ODROID_INPUT_VOLUME];
      joystick.values[ODROID_INPUT_VOLUME] = joystick.values[ODROID_INPUT_SELECT];
      joystick.values[ODROID_INPUT_SELECT] = k;
    }
    if (bram_bios) megacd_ebios_look();        /* (chosen in their player) */
    odroid_dialog_choice_t options[14] = {
      {300, gw_i18n(md_i18n_reset), NULL, 1, &megacd_submenu_reset},
      {303, gw_i18n(md_i18n_keydefine), keys_str, 1, &megacd_submenu_keys},
#ifdef MCD_PROF
      {301, "Profiler", prof_str, 1, &megacd_submenu_prof},
#endif
      {305, gw_i18n(md_filter), filter_str, 1, &megacd_submenu_filter}};
    int n = 0;
    while (options[n].id) n++;
    if (ebios_model) {
      options[n++] = (odroid_dialog_choice_t){310, gw_i18n(md_auto), auto_str, 1, &megacd_submenu_auto};
      options[n++] = (odroid_dialog_choice_t){308, gw_i18n(md_title), title_str, 1, &megacd_submenu_title};
      options[n++] = (odroid_dialog_choice_t){309, gw_i18n(md_music), music_str, 1, &megacd_submenu_music};
      options[n++] = (odroid_dialog_choice_t){307, gw_i18n(md_player), "Reset", 1, &megacd_submenu_player};
    } else options[n++] = (odroid_dialog_choice_t){306, gw_i18n(md_intro), intro_str, 1, &megacd_submenu_intro};
    options[n++] = (odroid_dialog_choice_t){304, gw_i18n(md_cart), cart_str, 1, &megacd_submenu_cart};
    if (disc_next) options[n++] = (odroid_dialog_choice_t){302, gw_i18n(md_disc), disc_str, 1, &megacd_submenu_disc};   /* a game on several */
    options[n] = (odroid_dialog_choice_t)ODROID_DIALOG_CHOICE_LAST;
    uint32_t t = HAL_GetTick();
    common_emu_input_loop(&joystick, options, &megacd_repaint);
    megacd_state_notice();
    if (shot_new) megacd_shots();
    megacd_options_save();
    mcd_hold_frame(megacd_pad(), HAL_GetTick() - t > 100);   /* (the menu goes at a press, not when it is let go) */
    common_emu_input_loop_handle_turbo(&joystick);
    /* a frame is drawn or skipped (no VDP lines, no swap) to keep up with
       the sound */
    megacd_count_skipped();
    drawFrame = megacd_sound_draw(common_emu_frame_loop());
#ifdef MCD_NOSKIP
    drawFrame = 1;
#endif

    megacd_bram_turn();
    megacd_frame();
    cd_cart_frame();
    megacd_bram_frame();
#ifdef MCD_HUD
    megacd_log_frame(++mcd_emu_frame);
#endif
    {
      PROF_ENTER(PROF_OUT);
      megacd_sound_submit();
#ifdef MCD_PROF
      megacd_prof_frame();
#endif
      if (drawFrame) {
        megacd_palette();
#ifdef MCD_HUD
        megacd_hud();
#endif
#ifdef MCD_PROF
        megacd_prof_draw();
#endif
        common_ingame_overlay();
        lcd_swap();
      }
      PROF_LEAVE();
    }
    {
      PROF_ENTER(PROF_WAIT);
      megacd_sound_wait();
      PROF_LEAVE();
    }
  }
}
