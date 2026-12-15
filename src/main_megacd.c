/*
 * Mega-CD core for Retro-Go SD: the platform layer.
 *
 * Gwenesis (the Mega Drive) + Genesis Plus GX's CD hardware (src/cd), with
 * the frame loop of Gwenesis' main_gwenesis.c and host/mcd_host.c (the PC
 * build this is checked against). The code runs from external flash (XIP,
 * src/xip_boot.c); the RAM is the Mega-CD's:
 *
 *   RAM_EMU (after this image)  PRG-RAM 512 KB, Word RAM $00000-$1FFFF, PCM RAM
 *   LCD bonus (LUT8 mode)       Word RAM $20000-$3FFFF
 *   DTCM                        VRAM
 *   AHB                         the 68000 RAM, the YM2612 tables
 *
 * The screen is 8-bit indexed (LUT8: it frees the 150 KB above); Gwenesis
 * draws palette indices (gwenesis_vdp_set_buffer8) and the palette is set
 * once per frame.
 *
 * Disc images: /roms/megacd/ (.cue with their .bin, or .iso), BIOS in /bios/megacd/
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
#include "mcd.h"
#include "mcd_blip.h"
#include "mcd_prof.h"

#include "gw_core_bridge.h"
#include "md_i18n.h"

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
static mcd_region_t regions[3];   /* LCD bonus tail, SmartRun SRAM, ITCM tail */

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
 * the small regions, then RAM_EMU, then AHB. Never freed. */
void *mcd_alloc(size_t size)
{
  size = (size + 7) & ~7u;
  void *p = NULL;
  if (size <= dtc_get_free_size()) p = dtc_calloc(1, size);
  for (int i = 0; !p && i < 3; i++) p = region_alloc(&regions[i], size);
  if (!p && size <= ram_get_free_size()) p = ram_calloc(1, size);
  if (!p && size <= ahb_get_free_size()) p = ahb_calloc(1, size);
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

  printf("MEGACD: free: LUT8 bonus %u KB, RAM_EMU %u KB, AHB %u KB, DTCM %u KB, ITCM %u KB\n",
         (unsigned)(bonus_size >> 10), (unsigned)(ram_get_free_size() >> 10),
         (unsigned)(ahb_get_free_size() >> 10), (unsigned)(dtc_get_free_size() >> 10),
         (unsigned)(itc_get_free_size() >> 10));

  if (!bonus || bonus_size < 0x20000) return false;
  mem.wram[1] = bonus;
  regions[0] = (mcd_region_t){ "bonus", bonus + 0x20000, bonus_size - 0x20000 };
  /* (not the ITCM pool: on gwemu itc_malloc() handed out the start of ITCM,
     where the 68000 core's segment is) */

  VRAM = dtc_calloc(1, 0x10000);
  mem.prg_ram = ram_calloc(1, 0x80000);
  mem.wram[0] = ram_calloc(1, 0x20000);
  if (!VRAM || !mem.prg_ram || !mem.wram[0]) return false;
  mcd_alloc_state();   /* hot: DTCM, after the VRAM */
  for (int b = 0; b < 16; b++)
    if (!(mem.pcm_ram[b] = mcd_alloc(0x1000))) return false;
  return true;
}

static void megacd_memory_report(void)
{
  printf("MEGACD: left: RAM_EMU %u KB, AHB %u KB, DTCM %u KB, bonus %u KB, SRD %u KB, ITCM %u KB\n",
         (unsigned)(ram_get_free_size() >> 10), (unsigned)(ahb_get_free_size() >> 10),
         (unsigned)(dtc_get_free_size() >> 10), (unsigned)(regions[0].left >> 10),
         (unsigned)(regions[1].left >> 10), (unsigned)(regions[2].left >> 10));
}

/* ------------------------------------------------------------------ */
/* input, sound                                                        */
/* ------------------------------------------------------------------ */

void gwenesis_io_get_buttons(void)
{
  odroid_gamepad_state_t host_joystick;
  odroid_input_read_gamepad(&host_joystick);
  if (isZelda) {
    if (host_joystick.values[ODROID_INPUT_VOLUME]) return;
  } else {
    if (host_joystick.values[ODROID_INPUT_SELECT]) return;
  }
  int c = isZelda ? ODROID_INPUT_X : ODROID_INPUT_VOLUME;
#ifdef MCD_HUD
  {   /* scripted START, as host/mcd_host MCD_REPEAT=start:1620:180:4500 (press = 6 frames) */
    extern unsigned mcd_emu_frame;
    unsigned fr = mcd_emu_frame;
    if (fr >= 1620 && fr <= 4506 && (fr - 1620) % 180 < 6) host_joystick.values[ODROID_INPUT_START] = 1;
  }
#endif
  button_state[0] = ~(host_joystick.values[ODROID_INPUT_UP] << PAD_UP |
                      host_joystick.values[ODROID_INPUT_DOWN] << PAD_DOWN |
                      host_joystick.values[ODROID_INPUT_LEFT] << PAD_LEFT |
                      host_joystick.values[ODROID_INPUT_RIGHT] << PAD_RIGHT |
                      host_joystick.values[ODROID_INPUT_B] << PAD_A |
                      host_joystick.values[ODROID_INPUT_A] << PAD_B |
                      host_joystick.values[c] << PAD_C |
                      host_joystick.values[ODROID_INPUT_START] << PAD_S);
}

static inline int16_t sat16(int32_t v)
{
  return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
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
  if (muted) {
    memset(mix, 0, n * sizeof *mix);
  } else {
    /* Mega Drive (x3 / 2 as mcd_host), then the PCM and CD audio on top */
    for (unsigned i = 0; i < n; i++)
      mix[i] = sat16((gwenesis_ym2612_buffer[i] + gwenesis_sn76489_buffer[i]) * 3 / 2);
    mcd_audio(mix, n);
  }
  unsigned room = SND_RING - 1 - snd_stock(), h = snd_head;
  if (n > room) n = room;   /* only with the speed-up option */
  for (unsigned i = 0; i < n; i++) {
    snd_ring[h] = mix[i];
    h = (h + 1) & (SND_RING - 1);
  }
  __DMB();
  snd_head = (uint16_t)h;
}

/* wait until the next frame fits with two in stock */
static void megacd_sound_wait(void)
{
  if (!snd_paced()) { common_emu_sound_sync(false); return; }
  uint32_t t0 = HAL_GetTick();
  while (snd_stock() > 2 * gwenesis_audio_buffer_lenght && HAL_GetTick() - t0 < 100)
    cpumon_sleep();
}

/* Draw this frame? A drawn frame takes up to 1.7 times 1/60 s here: yes with
 * two frames in stock. Below that, skip until the stock recovers, for at
 * most 7 frames. If the skipped ones alone take longer than real time the
 * machine cannot keep up (Batman Returns' car): then one in four. */
static bool megacd_sound_draw(bool firmware_says)
{
  static unsigned skipped, t0, skip_ms16;   /* mean time of a skipped frame, ms / 16 */
  static bool drew = true;
  uint32_t now = HAL_GetTick();
  if (!drew) skip_ms16 += (int)(((now - t0) * 16) - skip_ms16) / 8;
  t0 = now;
  bool draw;
  if (!snd_paced())
    draw = firmware_says;
  else
    draw = snd_stock() >= 2 * gwenesis_audio_buffer_lenght ||
           skipped >= (skip_ms16 > 16000u / gwenesis_refresh_rate + 16 ? 3 : 7);
  skipped = draw ? 0 : skipped + 1;
  return drew = draw;
}

/* ------------------------------------------------------------------ */
/* video                                                               */
/* ------------------------------------------------------------------ */

static unsigned int clut[256];

/* ------------------------------------------------------------------ */
/* profiler (pause menu: Profiler)                                     */
/* ------------------------------------------------------------------ */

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

/* normal and highlight colours (gwenesis_vdp_gfx.c): the firmware darkens
   them into the shadows. With 128 colours an upload is cheap (the darkening
   map is a table; with 256 it was a nearest-colour search, ~3 ms a frame). */
static void megacd_palette(void)
{
  gwenesis_vdp_lut8_clut(clut);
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
  uint32_t w = fnv(fnv(2166136261u, mem.wram[0], 0x20000), mem.wram[1], 0x20000);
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
  gwenesis_vdp_set_buffer8(&fb[320 * (240 - screen_height) / 2]);
}

static void megacd_repaint(void)
{
  megacd_set_buffer();
  for (int l = 0; l < (int)lines_per_frame; l++)
    gwenesis_vdp_render_line(l);
  common_ingame_overlay();
}

static void *megacd_screenshot(void)
{
  lcd_wait_for_vblank();
  lcd_clear_active_buffer();
  megacd_set_buffer();
  for (int l = 0; l < (int)lines_per_frame; l++)
    gwenesis_vdp_render_line(l);
  return lcd_get_active_buffer();
}

/* savestates: not yet */
static bool megacd_save(const char *path) { (void)path; return false; }
static bool megacd_load(const char *path) { (void)path; return false; }

static void megacd_sleep_wake_up(void)
{
  if (odroid_settings_cpu_oc_level_get() == 0) {
    SystemClock_Config(2);
    odroid_audio_init(odroid_audio_sample_rate_get());
    audio_start_playing_full_length(audio_get_buffer_full_length());
  }
}

static bool megacd_submenu_reset(odroid_dialog_choice_t *option, odroid_dialog_event_t event, uint32_t repeat)
{
  if (event == ODROID_DIALOG_ENTER) {
    reset_emulation();
    mcd_reset();
  }
  return event == ODROID_DIALOG_ENTER;
}

/* ------------------------------------------------------------------ */
/* the BIOS and the disc                                              */
/* ------------------------------------------------------------------ */

static bool megacd_load_bios(int region)
{
  static const char *const names[3] = { "bios_CD_U.bin", "bios_CD_E.bin", "bios_CD_J.bin" };
  int first = region == 'E' ? 1 : region == 'J' ? 2 : 0;
  char path[64];
  for (int k = 0; k < 3; k++) {
    snprintf(path, sizeof path, "/bios/megacd/%s", names[(first + k) % 3]);
    FILE *f = fopen(path, "rb");
    if (!f) continue;
    fclose(f);
    uint32_t size = 0;
    /* byte-swapped, as Gwenesis keeps the cartridge ROM */
    const unsigned char *data = odroid_overlay_cache_file_in_flash(path, &size, true);
    if (data && size >= 0x20000) {
      printf("MEGACD: BIOS %s\n", path);
      ROM_DATA = data;
      ROM_DATA_LENGTH = size;
      ROM_EXT = "bin";
      return true;
    }
  }
  printf("MEGACD: no BIOS in /bios/megacd/\n");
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
  extern int hint_pending;
  const unsigned vint = REG12_MODE_H40 ? VINT_H40_CYCLES : VINT_H32_CYCLES;

  hint_pending = 0;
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

  gwenesis_vdp_status = (unsigned short)((gwenesis_vdp_status & (unsigned short)~0x0112u) | STATUS_VBLANK);
  gwenesis_vdp_status ^= STATUS_ODDFRAME;

  /* first vblank line (VINT, after a delay): the main CPU alone up to the
     interrupt, as Genesis Plus GX */
  scan_line = screen_height;
  if (!skip_first_vint) {
    m68k_run((int)(system_clock + vint));
    z80_run((int)(system_clock + vint));
    gwenesis_vdp_status |= STATUS_VIRQPENDING;
    if (REG1_VBLANK_INTERRUPT) m68k_set_irq(6);
    z80_irq_line(1);
  }
  mcd_line(system_clock + VDP_CYCLES_PER_LINE);
  z80_run((int)(system_clock + VDP_CYCLES_PER_LINE));
  system_clock += VDP_CYCLES_PER_LINE;
  z80_irq_line(0);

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
    gwenesis_vdp_latch_line_scroll(line);
    if (hint_counter == 0) {
      hint_counter = (int)REG10_LINE_COUNTER;
      hint_pending = 1;
      if (REG0_LINE_INTERRUPT) m68k_update_irq(4);
    } else {
      hint_counter--;
    }
    mcd_line(system_clock + VDP_CYCLES_PER_LINE);
    if ((line & (Z80_BATCH - 1)) == Z80_BATCH - 1) z80_run((int)(system_clock + VDP_CYCLES_PER_LINE));
    if (drawFrame) { PROF_ENTER(PROF_VDP); gwenesis_vdp_render_line(line); PROF_LEAVE(); }
    system_clock += VDP_CYCLES_PER_LINE;
  }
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
  (void)load_state; (void)save_slot;
  printf("Mega-CD start\n");

  if (odroid_settings_cpu_oc_level_get() == 0)
    SystemClock_Config(2);

  odroid_system_init(APPID_CORE, GWENESIS_AUDIO_FREQ_NTSC);
  odroid_system_emu_init(&megacd_load, &megacd_save, &megacd_screenshot, NULL,
                         &megacd_sleep_wake_up, NULL, NULL);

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
  if (!megacd_load_bios(mcd_disc_region()))
    return 0;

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
  mcd_init(&mem, mode_pal, gwenesis_audio_freq);
  megacd_memory_report();
  {
    extern t_snd snd;
    if (!snd.blips[1] || !snd.blips[2]) {   /* without them the reset faults */
      printf("MEGACD: not enough memory for the sound buffers\n");
      return 0;
    }
  }
  reset_emulation();
  mcd_reset();
  hint_counter = 0xff;
  skip_first_vint = 1;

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
    odroid_dialog_choice_t options[] = {
      {300, gw_i18n(md_i18n_reset), NULL, 1, &megacd_submenu_reset},
      {301, "Profiler", prof_str, 1, &megacd_submenu_prof},
      ODROID_DIALOG_CHOICE_LAST};
    common_emu_input_loop(&joystick, options, &megacd_repaint);
    common_emu_input_loop_handle_turbo(&joystick);
    /* a frame is drawn or skipped (no VDP lines, no swap) to keep up with
       the sound */
    drawFrame = megacd_sound_draw(common_emu_frame_loop());
#ifdef MCD_NOSKIP
    drawFrame = 1;
#endif

    megacd_frame();
#ifdef MCD_HUD
    megacd_log_frame(++mcd_emu_frame);
#endif
    {
      PROF_ENTER(PROF_OUT);
      megacd_sound_submit();
      megacd_prof_frame();
      if (drawFrame) {
        megacd_palette();
#ifdef MCD_HUD
        megacd_hud();
#endif
        megacd_prof_draw();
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
