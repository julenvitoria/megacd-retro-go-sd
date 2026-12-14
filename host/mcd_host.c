/*
 * mcd_host: the Mega Drive / Mega-CD core on a PC, without a window.
 *
 *   host/mcd_host ROM.md OUTDIR [FRAMES] [INPUT]
 *   MCD_BIOS=bios.bin host/mcd_host DISC.cue|- OUTDIR [FRAMES] [INPUT]   (Mega-CD)
 *
 * Runs FRAMES frames (default 600) and writes OUTDIR/fNNNNN.ppm every 30
 * frames plus OUTDIR/audio.wav. INPUT is a list of "frame button" pairs that
 * press a pad button for 6 frames ("120 start 300 a"). Uses Musashi (the
 * same C 68000 the console falls back to), built with CPU68K_MULTI so the
 * sub 68000 can share it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>

#include "m68k.h"
#include "z80inst.h"
#include "ym2612.h"
#include "gwenesis_sn76489.h"
#include "gwenesis_bus.h"
#include "gwenesis_io.h"
#include "gwenesis_vdp.h"
#include "mcd.h"

/* ---- what the firmware provides on the console ---- */
const unsigned char *ROM_DATA;
unsigned int ROM_DATA_LENGTH;
void *ahb_malloc(size_t n) { return malloc(n); }
void *ahb_calloc(size_t c, size_t n) { return calloc(c, n); }
void *itc_malloc(size_t n) { return malloc(n); }
void *itc_calloc(size_t c, size_t n) { return calloc(c, n); }
void *ram_malloc(size_t n) { return malloc(n); }
void *ram_calloc(size_t c, size_t n) { return calloc(c, n); }
void wdog_refresh(void) {}
void *dtc_calloc(size_t c, size_t n) { return calloc(c, n); }
void *dtc_malloc(size_t n) { return malloc(n); }

/* ---- Gwenesis globals that main_gwenesis.c defines on the console ---- */
int system_clock;
unsigned int lines_per_frame = LINES_PER_FRAME_NTSC;
unsigned int scan_line;
extern int zclk;
int16_t gwenesis_sn76489_buffer[GWENESIS_AUDIO_BUFFER_CAPACITY];
int sn76489_index, sn76489_clock;
int16_t gwenesis_ym2612_buffer[GWENESIS_AUDIO_BUFFER_CAPACITY];
int ym2612_index, ym2612_clock;
extern unsigned char gwenesis_vdp_regs[0x20];
extern unsigned short gwenesis_vdp_status;
extern int screen_width, screen_height, hint_pending, mode_pal;
extern unsigned char button_state[3];

static unsigned char host_pad = 0xff;
void gwenesis_io_get_buttons(void) { button_state[0] = host_pad; }

static int hint_counter = 0xff, skip_first_vint = 1;
#define VINT_H32_CYCLES 770u
#define VINT_H40_CYCLES 788u

static int mcd;     /* Mega-CD mode: MCD_BIOS set */

/* part of a line: the main CPU only (GPGX does the same for the VINT delay) */
static void run_cpus_to(unsigned target) {
    m68k_run((int)target);
    z80_run((int)target);
}
/* to the end of a line: with the Mega-CD, both 68000s */
static void run_line_to(unsigned target) {
    if (mcd) mcd_line(target); else m68k_run((int)target);
    z80_run((int)target);
}

static uint16_t screen[320 * 240];

/* One frame, the shape of main_gwenesis.c (Genesis Plus GX's order). */
static void run_frame(void) {
    hint_pending = 0;
    screen_height = REG1_PAL ? 240 : 224;
    screen_width = REG12_MODE_H40 ? 320 : 256;
    lines_per_frame = mode_pal ? LINES_PER_FRAME_PAL : LINES_PER_FRAME_NTSC;
    gwenesis_vdp_set_buffer(&screen[320 * (240 - screen_height) / 2]);
    gwenesis_vdp_render_config();
    system_clock = 0; zclk = 0;
    if (mcd) mcd_frame_start();
    ym2612_clock = 0; ym2612_index = 0;
    sn76489_clock = 0; sn76489_index = 0;

    const unsigned vint = REG12_MODE_H40 ? VINT_H40_CYCLES : VINT_H32_CYCLES;
    gwenesis_vdp_status = (gwenesis_vdp_status & ~0x0112u) | STATUS_VBLANK;
    gwenesis_vdp_status ^= STATUS_ODDFRAME;
    scan_line = screen_height;
    if (!skip_first_vint) {
        run_cpus_to(system_clock + vint);
        gwenesis_vdp_status |= STATUS_VIRQPENDING;
        if (REG1_VBLANK_INTERRUPT) m68k_set_irq(6);
        z80_irq_line(1);
    }
    run_line_to(system_clock + VDP_CYCLES_PER_LINE);
    system_clock += VDP_CYCLES_PER_LINE;
    z80_irq_line(0);
    for (int line = screen_height + 1; line < (int)lines_per_frame - 1; line++) {
        scan_line = line;
        run_line_to(system_clock + VDP_CYCLES_PER_LINE);
        system_clock += VDP_CYCLES_PER_LINE;
    }
    scan_line = lines_per_frame - 1;
    hint_counter = REG10_LINE_COUNTER;
    gwenesis_vdp_status &= ~STATUS_VBLANK;
    run_line_to(system_clock + VDP_CYCLES_PER_LINE);
    system_clock += VDP_CYCLES_PER_LINE;
    for (int line = 0; line < screen_height; line++) {
        scan_line = line;
        gwenesis_vdp_latch_line_scroll(line);
        if (hint_counter == 0) {
            hint_counter = REG10_LINE_COUNTER;
            hint_pending = 1;
            if (REG0_LINE_INTERRUPT) m68k_update_irq(4);
        } else hint_counter--;
        run_line_to(system_clock + VDP_CYCLES_PER_LINE);
        gwenesis_vdp_render_line(line);
        system_clock += VDP_CYCLES_PER_LINE;
    }
    skip_first_vint = 0;
    gwenesis_SN76489_run(system_clock);
    ym2612_run(system_clock);
    m68k.cycles -= system_clock;
    if (mcd) mcd_frame_end();
}

/* ---- output ---- */
static void write_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320 * 240; i++) {
        uint16_t p = screen[i];
        unsigned char rgb[3] = { (p >> 11) << 3 | (p >> 13), ((p >> 5) & 63) << 2 | ((p >> 9) & 3), (p & 31) << 3 | ((p >> 2) & 7) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static FILE *wav;
static unsigned wav_samples;
static void wav_open(const char *path, unsigned rate) {
    wav = fopen(path, "wb");
    if (!wav) return;
    unsigned char h[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0";
    unsigned br = rate * 2;
    memcpy(h + 24, &rate, 4); memcpy(h + 28, &br, 4);
    h[32] = 2; h[34] = 16; memcpy(h + 36, "data", 4);
    fwrite(h, 1, 44, wav);
}
static void wav_close(void) {
    if (!wav) return;
    unsigned d = wav_samples * 2, r = d + 36;
    fseek(wav, 4, SEEK_SET); fwrite(&r, 4, 1, wav);
    fseek(wav, 40, SEEK_SET); fwrite(&d, 4, 1, wav);
    fclose(wav);
}

static int pad_bit(const char *name) {
    static const char *names[] = { "up", "down", "left", "right", "b", "c", "a", "start" };
    static const int bits[] = { PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_B, PAD_C, PAD_A, PAD_S };
    for (int i = 0; i < 8; i++) if (!strcmp(name, names[i])) return bits[i];
    return -1;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s ROM OUTDIR [FRAMES] [\"frame button ...\"]\n", argv[0]);
        return 1;
    }
    int frames = argc > 3 ? atoi(argv[3]) : 600;
    int press_at[64], press_bit[64], npress = 0;
    if (argc > 4) {
        char *s = strdup(argv[4]), *tok = strtok(s, " ");
        while (tok && npress < 64) {
            char *b = strtok(NULL, " ");
            if (!b) break;
            press_at[npress] = atoi(tok); press_bit[npress] = pad_bit(b);
            if (press_bit[npress] >= 0) npress++;
            tok = strtok(NULL, " ");
        }
    }
    const char *bios = getenv("MCD_BIOS");
    mcd = bios != NULL;
    const char *romfile = mcd ? bios : argv[1];
    FILE *f = fopen(romfile, "rb");
    if (!f) { perror(romfile); return 1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *rom = malloc(n + 2);
    if (fread(rom, 1, n, f) != (size_t)n) { perror("read"); return 1; }
    fclose(f);
    for (long i = 0; i + 1 < n; i += 2) { unsigned char t = rom[i]; rom[i] = rom[i + 1]; rom[i + 1] = t; }
    ROM_DATA = rom; ROM_DATA_LENGTH = n;
    mkdir(argv[2], 0755);

    load_cartridge();
    power_on();
    if (mcd) {
        mcd_init(ROM_DATA, mode_pal, mode_pal ? GWENESIS_AUDIO_FREQ_PAL : GWENESIS_AUDIO_FREQ_NTSC);
        if (strcmp(argv[1], "-")) {
            int r = mcd_load_cd(argv[1]);
            fprintf(stderr, "disc %s: %d\n", argv[1], r);
        }
    }
    reset_emulation();
    if (mcd) mcd_reset();

    char path[1024];
    snprintf(path, sizeof path, "%s/audio.wav", argv[2]);
    wav_open(path, mode_pal ? GWENESIS_AUDIO_FREQ_PAL : GWENESIS_AUDIO_FREQ_NTSC);
    for (int fr = 0; fr < frames; fr++) {
        unsigned char pad = 0xff;
        for (int i = 0; i < npress; i++)
            if (fr >= press_at[i] && fr < press_at[i] + 6) pad &= ~(1 << press_bit[i]);
        host_pad = pad;
        run_frame();
        unsigned len = lines_per_frame * VDP_CYCLES_PER_LINE / AUDIO_FREQ_DIVISOR;
        static int16_t mix[2048];
        for (unsigned i = 0; i < len; i++) {
            int32_t s = (gwenesis_ym2612_buffer[i] + gwenesis_sn76489_buffer[i]) * 3 / 2;
            mix[i] = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
        }
        if (mcd) mcd_audio(mix, len);
        if (wav) { fwrite(mix, 2, len, wav); wav_samples += len; }
        if (mcd && getenv("MCD_TRACE") && fr % 30 == 29)
            fprintf(stderr, "f%d main pc=%06x st=%x sr=%04x | sub pc=%06x st=%x cyc=%u\n", fr + 1,
                    m68k_get_reg(M68K_REG_PC), m68k.stopped, m68k_get_reg(M68K_REG_SR),
                    s68k_get_reg(M68K_REG_PC), s68k.stopped, s68k.cycles);
        if (mcd && getenv("MCD_TRACE") && fr % 30 == 29) {
            unsigned pc = s68k_get_reg(M68K_REG_PC) & 0x7fffe;
            extern unsigned char *mcd_prg_ram(void);
            unsigned char *p = mcd_prg_ram();
            fprintf(stderr, "   sub sr=%04x int_level=%x code:", s68k_get_reg(M68K_REG_SR), s68k.int_level);
            for (int i = -4; i < 12; i += 2) fprintf(stderr, " %04x", *(uint16_t *)(p + ((pc + i) & 0x7fffe)));
            fprintf(stderr, "\n");
        }
        if (fr % 30 == 29) {
            snprintf(path, sizeof path, "%s/f%05d.ppm", argv[2], fr + 1);
            write_ppm(path);
        }
    }
    wav_close();
    return 0;
}
