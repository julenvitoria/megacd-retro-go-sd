/*
 * Mega-CD on Gwenesis: the pieces of Genesis Plus GX's system.c / loadrom.c
 * / s68kcpu.c that the CD hardware needs, and the frame loop.
 *
 *   mcd_init(bios)    after Gwenesis' load_cartridge() + power_on(); the BIOS
 *                     must already be ROM_DATA (Gwenesis maps it like a cart)
 *   mcd_load_cd(cue)  insert a disc (.cue/.iso/.bin)
 *   mcd_reset()       after Gwenesis' reset_emulation()
 *   mcd_frame(cb)     one video frame (cb renders a line)
 *   mcd_audio(out,n)  mix PCM + CD-DA into n mono samples (adds to out)
 */
#include "shared.h"
#include "mcd.h"
#ifdef CPU68K
#include "cpu68k.h"
#endif

cd_hw_t scd_hw;
mcd_config_t config = { 1, 100, 100 };     /* cd_latency, cdda_volume, pcm_volume */
t_snd snd;
t_zbank_memory_map zbank_memory_map[256];
unsigned int mcd_master_clock = MCLOCK_NTSC;

#ifdef CPU68K
static uintptr_t s68k_maps[3][256];
#endif

/* ---- SUB-CPU /DTACK wait (GPGX s68kcpu.c) ----
 * GW_MCD: GPGX rolls the held instruction back and runs it again once
 * Word-RAM is given back; the Thumb-2 core does not keep the previous PC.
 * Here the access is lost and the CPU just waits. Only hit when a game
 * touches Word-RAM it does not own. */
#define STOP_LEVEL_WAIT 4
void s68k_pulse_wait(unsigned int address, unsigned int write_access)
{
  (void)address; (void)write_access;
  if (!(s68k.stopped & STOP_LEVEL_WAIT))
  {
    s68k.stopped |= STOP_LEVEL_WAIT;
    s68k.cycles = s68k.cycle_end;
  }
}

void s68k_clear_wait(void)
{
  s68k.stopped &= ~STOP_LEVEL_WAIT;
}

/* ---- setup ---- */
static int mcd_rate;

void mcd_init(const unsigned char *bios, int pal, int samplerate)
{
  mcd_master_clock = pal ? MCLOCK_PAL : MCLOCK_NTSC;
  mcd_rate = samplerate;

  /* BOOT ROM (stored byte-swapped, like the cartridge ROM) */
  memcpy(scd.bootrom, bios, sizeof(scd.bootrom));

  /* SUB-CPU: same code as the main CPU, its own context and maps */
#ifdef CPU68K
  s68k.asm_maps = s68k_maps;
#endif
  s68k_init();
  s68k_set_int_ack_callback(scd_68k_irq_ack);

  /* Mega-CD memory maps (MAIN-CPU $000000-$7FFFFF, all of the SUB-CPU's) */
  scd_init();

  /* PCM and CD-DA output, resampled to the YM2612's rate (GPGX system.c) */
  if (!snd.blips[1]) snd.blips[1] = blip_new(samplerate / 10);
  if (!snd.blips[2]) snd.blips[2] = blip_new(samplerate / 10);
  pcm_init((double)SCD_CLOCK, samplerate);
  cdd_init(samplerate);
  mcd_maps_changed();
}

int mcd_load_cd(const char *path)
{
  static char header[0x800];
  return cdd_load((char *)path, header);
}

void mcd_reset(void)
{
  scd_reset(1);
  mcd_maps_changed();
}

/* After any change to m68k/s68k.memory_map: the Thumb-2 core keeps its own
 * copy of which pages are plain memory. */
void mcd_maps_changed(void)
{
#ifdef CPU68K
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k;  cpu68k_map_update();
  m68k_cur = &s68k;  cpu68k_map_update();
  m68k_cur = prev;
#endif
}

/* ---- frame (GPGX system_frame_scd) ---- */
void mcd_frame_start(void)
{
  scd.cycles = 0;
}

void mcd_line(unsigned int cycles)
{
  scd_update(cycles);
}

void mcd_frame_end(void)
{
  scd_end_frame(scd.cycles);
}

/* ---- audio ---- */
void mcd_audio(int16_t *out, int samples)
{
  static int16_t buf[2 * 2048];
  if (samples > 2048) samples = 2048;

  pcm_update(samples);
  cdd_update_audio(samples);

  for (int b = 1; b <= 2; b++)
  {
    int n = blip_read_samples(snd.blips[b], buf, samples);
    for (int i = 0; i < n; i++)
    {
      int32_t s = out[i] + ((buf[2 * i] + buf[2 * i + 1]) >> 1);
      out[i] = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
    }
  }
}

unsigned char *mcd_prg_ram(void) { return scd.prg_ram; }   /* debugging */
