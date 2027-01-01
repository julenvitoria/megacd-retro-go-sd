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
 *
 * Environment (debugging; compare with host/lr_host running Genesis Plus GX):
 *   PPM_EVERY=n            write a frame every n frames (default 30)
 *   PPM_FROM=n             and none before frame n
 *   MCD_FRAMES=1           "FRAME n" on stderr before each frame
 *   MCD_TRACE=1            CPU state and VDP registers every 30 frames
 *   MCD_PCF=1              main/sub PC after each frame
 *   MCD_FHASH=1            word RAM fingerprint after each frame
 *   MCD_WDUMP=f MCD_WDUMP_AT=n   word RAM + PRG-RAM + work RAM after frame n
 *   MCD_DUMP=n             OUTDIR/vram.bin after frame n (same layout as lr_host)
 *   MCD_INJECT=f MCD_INJECT_AT=n render an lr_host VDP dump with our renderer
 *   MCD_NOREFRESH=1        no 68000 bus refresh delay on the main CPU
 *   MCD_PCMLP=hz           a low-pass on the PCM chip alone (mcd_pcm_lowpass; -hz = 4th order)
 * Build flags: -DLOG_SCD (CD register writes, INT acks), -DMCD_WATCH=offset
 * (who changes a word RAM long), -DMCD_PCTRACE (last PCs of both CPUs).
 */
#include <stdio.h>
#include <unistd.h>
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
extern int screen_width, screen_height, hint_pending, mode_pal, gwenesis_vdp_vint_at;
extern unsigned char button_state[3];

static unsigned char host_pad = 0xff;
void gwenesis_io_get_buttons(void) { button_state[0] = mcd_hold_pad(host_pad); }

static int hint_counter = 0xff, skip_first_vint = 1;
#define VINT_H32_CYCLES 770u
#define VINT_H40_CYCLES 788u

static int mcd;     /* Mega-CD mode: MCD_BIOS set */

/* part of a line: the main CPU only (GPGX does the same for the VINT delay) */
static void run_cpus_to(unsigned target) {
    m68k_run((int)target);
    z80_run((int)target);
}
/* The Mega-CD's memories (mcd.h): on a PC, plain arrays */
static unsigned char mcd_prg[0x80000], mcd_wram[0x40000], mcd_pcm[0x10000];

/* to the end of a line: with the Mega-CD, both 68000s */
#ifdef MCD_WATCH
int mcd_watch_frame;
#endif
/* MCD_Z80_BATCH=8: the Z80 every 8 lines, as the console (main_megacd.c) */
static int z80_batch = 1;
static void run_line_to(unsigned target) {
    if (z80_batch > 1) {
        if (mcd) mcd_line(target); else m68k_run((int)target);
        if ((scan_line & (z80_batch - 1)) == (unsigned)(z80_batch - 1) || scan_line == lines_per_frame - 1 ||
            scan_line == (unsigned)screen_height) z80_run((int)target);
        return;
    }
#ifdef MCD_WATCH
    static uint32_t prev; uint32_t *w = (uint32_t *)&mcd_wram[(MCD_WATCH) & 0x3ffff];
    if (mcd) mcd_line(target); else m68k_run((int)target);
    if (*w != prev) {
        fprintf(stderr, "WATCH f%d line %d: %08x -> %08x main pc=%06x sub pc=%06x\n", mcd_watch_frame, scan_line, prev, *w,
                m68k_get_reg(M68K_REG_PC), s68k_get_reg(M68K_REG_PC));
        prev = *w;
    }
#else
    if (mcd) mcd_line(target); else m68k_run((int)target);
#endif
    z80_run((int)target);
}

static uint16_t screen[320 * 240];
/* MCD_LUT8=1: the 8-bit output the console uses (gwenesis_vdp_set_buffer8),
 * shown through the palette built at the end of the frame */
static uint8_t screen8[320 * 240];
static int use_lut8;

/* One frame, the shape of main_gwenesis.c (Genesis Plus GX's order). */
static void run_frame(void) {
    screen_height = REG1_PAL ? 240 : 224;
    screen_width = REG12_MODE_H40 ? 320 : 256;
    lines_per_frame = mode_pal ? LINES_PER_FRAME_PAL : LINES_PER_FRAME_NTSC;
    gwenesis_vdp_set_buffer(&screen[320 * (240 - screen_height) / 2]);
    gwenesis_vdp_set_buffer8(use_lut8 ? &screen8[320 * (240 - screen_height) / 2] : NULL);
    gwenesis_vdp_render_config();
    Z80_IDLE_FLUSH();
    system_clock = 0; zclk = 0;
    if (mcd) mcd_frame_start();
    ym2612_clock = 0; ym2612_index = 0;
    sn76489_clock = 0; sn76489_index = 0;

    const unsigned vint = REG12_MODE_H40 ? VINT_H40_CYCLES : VINT_H32_CYCLES;
    const unsigned field = gwenesis_vdp_regs[12] & 2 ? ~gwenesis_vdp_status & STATUS_ODDFRAME : 0;
    gwenesis_vdp_status = (gwenesis_vdp_status & ~0x0112u) | STATUS_VBLANK | field;
    scan_line = screen_height;
    if (hint_counter == 0) {
        hint_pending = 1;
        if (REG0_LINE_INTERRUPT) m68k_update_irq(4);
    }
    if (!skip_first_vint) {
        gwenesis_vdp_vint_at = (int)(system_clock + vint);
        run_cpus_to(system_clock + vint);
        gwenesis_vdp_vint_at = 0x7FFFFFFF;
        gwenesis_vdp_status |= STATUS_VIRQPENDING;
        if (REG1_VBLANK_INTERRUPT) m68k_set_irq(6);
        z80_irq_pulse((int)(system_clock + vint));
    }
    run_line_to(system_clock + VDP_CYCLES_PER_LINE);
    system_clock += VDP_CYCLES_PER_LINE;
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
        gwenesis_vdp_line_start(line);
        if (hint_counter == 0) {
            hint_counter = REG10_LINE_COUNTER;
            hint_pending = 1;
            if (REG0_LINE_INTERRUPT) m68k_update_irq(4);
        } else hint_counter--;
        run_line_to(system_clock + VDP_CYCLES_PER_LINE);
        gwenesis_vdp_line_end(line);
        system_clock += VDP_CYCLES_PER_LINE;
    }
    gwenesis_vdp_lines_end(screen_height);
    skip_first_vint = 0;
    z80_run((int)system_clock);
    gwenesis_SN76489_run(system_clock);
    ym2612_run(system_clock);
    m68k.cycles -= system_clock;
#if defined(GWENESIS_MCD) && !defined(CPU68K)   /* (cpu68k: a count, not a time) */
    m68k.refresh_cycles -= system_clock;
#endif
    if (mcd) mcd_frame_end();
}

/* ---- output ---- */
static void write_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fprintf(f, "P6\n320 240\n255\n");
    if (use_lut8) {
        unsigned clut[256];
        gwenesis_vdp_lut8_clut(clut, 256);
        for (int i = 0; i < 320 * 240; i++) {
            unsigned c = clut[screen8[i]];
            unsigned char rgb[3] = { c >> 16, c >> 8, c };
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
        return;
    }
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

unsigned mcd_hfetch[2];
int mcd_wlog;
#ifdef MCD_OPHIST
unsigned mcd_ophist[0x10000];
#endif
#ifdef MCD_M7
/* semihosting passes no environment: leading NAME=VALUE arguments stand in for it */
static char *m7_env[16];
static char *m7_getenv(const char *name)
{
    size_t n = strlen(name);
    for (int i = 0; i < 16 && m7_env[i]; i++)
        if (!strncmp(m7_env[i], name, n) && m7_env[i][n] == '=') return m7_env[i] + n + 1;
    return NULL;
}
#define getenv m7_getenv
#define mkdir(p, m) 0
#endif
/* MCD_SAVES=DIR: the backup RAM in DIR/game.sram, and with MCD_EBIOS the E-BIOS' own one in
 * DIR/ebios.sram until the game starts (main_megacd.c, megacd_bram_turn) */
static void bram_file(int bios, const char *mode, int fr)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.sram", getenv("MCD_SAVES"), bios ? "ebios" : "game");
    FILE *f = fopen(path, mode);
    int w = mode[0] == 'w';
    if (!w) memset(mcd_bram(), 0, 0x2000);
    if (f) { if (w) fwrite(mcd_bram(), 1, 0x2000, f); else fread(mcd_bram(), 1, 0x2000, f); fclose(f); }
    if (!w) mcd_bram_check();
    mcd_bram_written = mcd_bram_drive = 0;
    fprintf(stderr, "SAVES f%d %s %s%s\n", fr, w ? "to" : "from", path, f ? "" : ": not there");
}

static void bram_turn(int fr)
{
    static int now = -1;
    int bios = mcd_in_bios() != 0;
    if (now >= 0 && (mcd_bram_written == 1 || now != bios) && mcd_bram_written) bram_file(now, "wb", fr);
    if (mcd_bram_written > 1) mcd_bram_written--;
    if (now != bios) bram_file(now = bios, "rb", fr);
}

int main(int argc, char **argv) {
#ifdef MCD_M7
    {   int k = 0;
        while (argc > 1 && strchr(argv[1], '=') && argv[1][0] != '/' && k < 15) { m7_env[k++] = argv[1]; argv[1] = argv[0]; argv++; argc--; }
    }
#endif
    if (argc < 3) {
        fprintf(stderr, "usage: %s ROM OUTDIR [FRAMES] [\"frame button ...\"]\n", argv[0]);
        return 1;
    }
    int frames = argc > 3 ? atoi(argv[3]) : 600;
    static int press_at[8192], press_bit[8192];
    int npress = 0;
    if (argc > 4) {
#ifdef MCD_M7
        /* semihosting splits the command line on spaces: put the presses back together */
        static char joined[1024]; joined[0] = 0;
        for (int i = 4; i < argc; i++) { strcat(joined, argv[i]); strcat(joined, " "); }
        char *s = joined, *tok = strtok(s, " ");
#else
        char *s = strdup(argv[4]), *tok = strtok(s, " ");
#endif
        while (tok && npress < 8192) {
            char *b = strtok(NULL, " ");
            if (!b) break;
            press_at[npress] = atoi(tok); press_bit[npress] = pad_bit(b);
            if (press_bit[npress] >= 0) npress++;
            tok = strtok(NULL, " ");
        }
    }
    if (getenv("MCD_REPEAT")) {   /* button:first:step:last, for short command lines (M7) */
        char b[16]; int a0, st, a1;
        if (sscanf(getenv("MCD_REPEAT"), "%15[^:]:%d:%d:%d", b, &a0, &st, &a1) == 4)
            for (int t = a0; t <= a1 && npress < 8192; t += st) { press_at[npress] = t; press_bit[npress] = pad_bit(b); npress++; }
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

    {   /* what the console's platform layer provides (main_megacd.c) */
        extern unsigned char *VRAM;
        static unsigned char vram[0x10000];
        VRAM = vram;
        {   /* the core gives it what AHB has left */
            static unsigned int queue[4096];
            int n = getenv("MCD_QUEUE") ? atoi(getenv("MCD_QUEUE")) : 640;
            if (n > 2 && n <= 4096) gwenesis_vdp_set_queue(queue, n);
        }
    }
    load_cartridge();
    power_on();
    if (mcd) {
        mcd_mem_t mem = { ROM_DATA, mcd_prg, mcd_wram };
        for (int b = 0; b < 16; b++) mem.pcm_ram[b] = &mcd_pcm[b << 12];
        if (getenv("MCD_CART")) {   /* the backup RAM cartridge: a file, made if it is not there */
            const char *cart = getenv("MCD_CART");
            if (access(cart, 0)) fprintf(stderr, "new cartridge: %d\n", cd_cart_make(cart));
            fprintf(stderr, "cartridge: %d\n", cd_cart_plug(cart));
        }
        mcd_init(&mem, mode_pal, mode_pal ? GWENESIS_AUDIO_FREQ_PAL : GWENESIS_AUDIO_FREQ_NTSC);
        if (getenv("MCD_PCMLP")) mcd_pcm_lowpass(atoi(getenv("MCD_PCMLP")));   /* the PCM chip's low-pass, in Hz */
        if (strcmp(argv[1], "-")) {
            int r = mcd_load_cd(argv[1]);
            fprintf(stderr, "disc %s: %d\n", argv[1], r);
        }
    }
    reset_emulation();
    if (mcd) { mcd_bios_memory(getenv("MCD_EBIOS") != NULL); mcd_intro_mute(getenv("MCD_MUTE") != NULL); mcd_hold_intro(getenv("MCD_INTRO") != NULL); mcd_reset(); }   /* MCD_INTRO: the BIOS' until a button */
#ifndef MCD_M7
    if (getenv("MCD_DUMP_YM")) {
        /* the YM2612 tables for the console build (src/ym2612_tables.h) */
        extern void ym2612_dump_tables(FILE *f);
        FILE *o = fopen(getenv("MCD_DUMP_YM"), "w");
        ym2612_dump_tables(o);
        fclose(o);
        return 0;
    }
#endif

    char path[1024];
    snprintf(path, sizeof path, "%s/audio.wav", argv[2]);
    wav_open(path, mode_pal ? GWENESIS_AUDIO_FREQ_PAL : GWENESIS_AUDIO_FREQ_NTSC);
    int ppm_every = getenv("PPM_EVERY") ? atoi(getenv("PPM_EVERY")) : 30;
    int ppm_from = getenv("PPM_FROM") ? atoi(getenv("PPM_FROM")) : 0;
#ifdef GWENESIS_MCD
    { extern int mcd_refresh_on; if (getenv("MCD_NOREFRESH")) mcd_refresh_on = 0; }
#endif
    use_lut8 = getenv("MCD_LUT8") != NULL;
    mcd_wlog = getenv("MCD_WLOG") != NULL;
    if (getenv("MCD_Z80_BATCH")) z80_batch = atoi(getenv("MCD_Z80_BATCH"));
    memset(screen8, GWENESIS_LUT8_BLACK, sizeof screen8);
    int load_at = getenv("MCD_LOAD_AT") ? atoi(getenv("MCD_LOAD_AT")) : -1;
    for (int fr = 0; fr < frames || load_at >= 0; fr++) {
        if (getenv("MCD_FRAMES")) fprintf(stderr, "FRAME %d\n", fr);
#ifdef MCD_WATCH
        mcd_watch_frame = fr;
#endif
        unsigned char pad = 0xff;
        for (int i = 0; i < npress; i++)
            if (fr >= press_at[i] && fr < press_at[i] + 6) pad &= ~(1 << press_bit[i]);
        host_pad = pad;
        if (mcd) mcd_hold_frame(host_pad, 0);
        if (mcd && getenv("MCD_STATE")) {   /* MCD_STATE=FILE, with MCD_SAVE_AT=FRAME or MCD_LOAD_AT=FRAME */
            int extra[2] = { hint_counter, skip_first_vint };
            unsigned disc;
            if (getenv("MCD_SAVE_AT") && fr == atoi(getenv("MCD_SAVE_AT"))) {
                FILE *o = fopen(getenv("MCD_STATE"), "wb");
                fprintf(stderr, "STATE saved: %d\n", mcd_state_save(o, 0, extra, sizeof extra));
                fseek(o, 0, SEEK_END);
                fwrite(mcd_bram(), 1, 0x2000, o);   /* (the console keeps it in its own file) */
                fclose(o);
            }
            if (load_at >= 0 && fr == load_at) {
                load_at = -1;
                FILE *o = fopen(getenv("MCD_STATE"), "rb");
                fseek(o, -0x2000, SEEK_END);
                if (fread(mcd_bram(), 1, 0x2000, o) != 0x2000) fprintf(stderr, "no backup RAM\n");
                char made_with[15];
                int ok = mcd_state_check(o, &disc, made_with);
                if (ok < 0) fprintf(stderr, "STATE of another BIOS: %s\n", made_with);
                if (ok > 0) ok = mcd_state_load(o, extra, sizeof extra);
                fprintf(stderr, "STATE loaded: %d\n", ok);
                fclose(o);
                hint_counter = extra[0]; skip_first_vint = extra[1];
                if (getenv("MCD_FRAME0")) { fr = atoi(getenv("MCD_FRAME0")); }   /* the frame it was saved at */
            }
        }
        if (getenv("MCD_SWAP") && fr == atoi(getenv("MCD_SWAP_AT"))) mcd_swap_cd(getenv("MCD_SWAP"));
        static int booted;
        if (mcd && getenv("MCD_RESET") && fr == atoi(getenv("MCD_RESET"))) { reset_emulation(); mcd_reset(); booted = 0; }   /* the menu's */
        if (mcd && getenv("MCD_BOOT")) {   /* the frame when the game starts, and MCD_BOOT more */
            if (!booted && (m68k_get_reg(M68K_REG_PC) & 0xffffff) >= 0x20000) { booted = 1; printf("BOOT %d\n", fr); if (atoi(getenv("MCD_BOOT"))) frames = fr + atoi(getenv("MCD_BOOT")); }
        }
        /* the menu's with an E-BIOS: MCD_PLAYER=FRAME, MCD_OPTIONS=FRAME MCD_OPTIONS_TO=HEX */
        if (mcd && getenv("MCD_PLAYER") && fr == atoi(getenv("MCD_PLAYER"))) { reset_emulation(); mcd_reset_player(); booted = 0; }
        if (mcd && getenv("MCD_OPTIONS") && fr == atoi(getenv("MCD_OPTIONS"))) { mcd_bios_options_set(mcd_bram() + 0x40, mcd_bram() + 0x1f80, strtol(getenv("MCD_OPTIONS_TO"), NULL, 16)); mcd_bram_written = 1; }
        if (mcd && getenv("MCD_SAVES")) bram_turn(fr);
        run_frame();
        if (mcd) cd_cart_frame();
        unsigned len = lines_per_frame * VDP_CYCLES_PER_LINE / AUDIO_FREQ_DIVISOR;
        int16_t *mix = gwenesis_ym2612_buffer;
        if (mcd) mcd_audio(mix, gwenesis_sn76489_buffer, len);
        else for (unsigned i = 0; i < len; i++) {   /* a cartridge: Genesis Plus GX's levels */
            int32_t s = mix[i] - 768 + gwenesis_sn76489_buffer[i] * 2 / 3;
            mix[i] = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
        }
        if (mcd && getenv("MCD_SH")) {   /* per-frame state hashes, to diff two builds */
            extern unsigned char *mcd_prg_ram(void);
            const unsigned char *w = mcd_wram, *p = mcd_prg_ram();
            uint32_t hw = 2166136261u, hp = 2166136261u, hr = 2166136261u;
            for (int i = 0; i < 0x40000; i++) hw = (hw ^ w[i]) * 16777619u;
            for (int i = 0; i < 0x80000; i++) hp = (hp ^ p[i]) * 16777619u;
            for (int i = 0; i < 0x10000; i++) hr = (hr ^ M68K_RAM[i]) * 16777619u;
            { unsigned pc = m68k_get_reg(M68K_REG_PC) & 0xfffffe; unsigned char *b = m68k.memory_map[(pc >> 16) & 0xff].base;
              if (getenv("MCD_PCAT")) { pc = strtoul(getenv("MCD_PCAT"), 0, 16); b = m68k.memory_map[(pc >> 16) & 0xff].base; }
              if (b && getenv("MCD_PCW")) { fprintf(stderr, "PCW f%d %06x base=%p:", fr + 1, pc, (void *)b); for (int k = -8; k < 24; k += 2) fprintf(stderr, " %04x", *(uint16_t *)(b + ((pc + k) & 0xffff))); fprintf(stderr, "\n"); } }
            { extern unsigned z80_dbg_state(void); fprintf(stderr, "Z f%d %05x\n", fr + 1, z80_dbg_state());
              extern unsigned char *Z80_RAM[8]; if (getenv("MCD_ZDUMP") && fr + 1 == atoi(getenv("MCD_ZDUMP"))) { FILE *o = fopen("/tmp/z80ram.bin", "wb"); fwrite(Z80_RAM[0], 1, 0x2000, o); fclose(o); } }
            fprintf(stderr, "RG f%d %06x %x %x %x %x\n", fr + 1, m68k_get_reg(M68K_REG_PC), (unsigned)m68k.cycles, (unsigned)m68k.cycle_end, (unsigned)m68k.refresh_cycles, (unsigned)m68k.stopped);
            fprintf(stderr, "SH f%d wr=%08x prg=%08x ram=%08x mpc=%06x spc=%06x md0=%08x sd0=%08x msr=%04x ssr=%04x\n", fr + 1, hw, hp, hr,
                    m68k_get_reg(M68K_REG_PC), s68k_get_reg(M68K_REG_PC), m68k_get_reg(M68K_REG_D0), s68k_get_reg(M68K_REG_D0),
                    m68k_get_reg(M68K_REG_SR), s68k_get_reg(M68K_REG_SR));
        }
#ifdef MCD_OPHIST   /* opcode counts, without the first 5 seconds (the BIOS): tools/hot68k.py */
        if (fr == 300) memset(mcd_ophist, 0, sizeof mcd_ophist);
        if (fr == frames - 1 && getenv("MCD_OPHIST")) {
            FILE *o = fopen(getenv("MCD_OPHIST"), "w");
            for (int i = 0; o && i < 0x10000; i++) if (mcd_ophist[i]) fprintf(o, "%04x %u\n", i, mcd_ophist[i]);
            if (o) fclose(o);
        }
#endif
        if (getenv("MCD_RAMALL") && fr + 1 >= atoi(getenv("MCD_RAMALL"))) {   /* the main RAM after each frame from this one on */
            snprintf(path, sizeof path, "%s/ramall.bin", argv[2]);
            FILE *o = fopen(path, "ab"); fwrite(M68K_RAM, 1, 0x10000, o); fclose(o);
        }
        if (mcd && getenv("MCD_PCF"))
            fprintf(stderr, "PCF main=%06x sub=%06x a0=%x d0=%x\n", m68k_get_reg(M68K_REG_PC), s68k_get_reg(M68K_REG_PC),
                    s68k_get_reg(M68K_REG_A0), s68k_get_reg(M68K_REG_D0));
        if (mcd && getenv("MCD_FHASH")) {
            const unsigned char *w = mcd_wram; uint32_t h = 2166136261u;
            for (int i = 0; i < 0x40000; i++) h = (h ^ w[i]) * 16777619u;
            fprintf(stderr, "FHASH wr=%08x\n", h);
            if (getenv("MCD_WDUMP") && fr + 1 == atoi(getenv("MCD_WDUMP_AT"))) {
                extern unsigned char *mcd_prg_ram(void);
                FILE *o = fopen(getenv("MCD_WDUMP"), "wb");
                fwrite(w, 1, 0x40000, o); fwrite(mcd_prg_ram(), 1, 0x80000, o); fwrite(M68K_RAM, 1, 0x10000, o); fclose(o);
            }
        }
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
            fprintf(stderr, "   vdp:");
            for (int i = 0; i < 24; i++) fprintf(stderr, " %02x", gwenesis_vdp_regs[i]);
            fprintf(stderr, "\n");
        }
        if (getenv("MCD_DUMP") && fr + 1 == atoi(getenv("MCD_DUMP"))) {
            extern unsigned char *VRAM;
            extern unsigned short CRAM[], VSRAM[];
            snprintf(path, sizeof path, "%s/vram.bin", argv[2]);
            FILE *o = fopen(path, "wb"); fwrite(VRAM, 1, 0x10000, o); fwrite(CRAM, 2, 64, o); fwrite(VSRAM, 2, 40, o); fclose(o);
        }
        if (getenv("MCD_INJECT") && fr + 1 == atoi(getenv("MCD_INJECT_AT"))) {
            /* Debug: render another emulator's VDP state (lr_host LR_DUMP file)
             * with our renderer, to separate rendering from emulation. */
            extern unsigned short CRAM[], VSRAM[], CRAM565[];
            extern unsigned char *VRAM, SAT_CACHE[];
            FILE *in = fopen(getenv("MCD_INJECT"), "rb");
            static unsigned char d[0x10000 + 128 + 80 + 32];
            fread(d, 1, sizeof d, in); fclose(in);
            for (int i = 0; i < 64; i++) {
                unsigned v = d[0x10000 + 2 * i] | d[0x10000 + 2 * i + 1] << 8;
                CRAM[i] = v;
                unsigned px = ((v & 0xe00) >> 7) | ((v & 0x0e0) << 3) | ((v & 0x00e) << 12);
                CRAM565[i] = CRAM565[0x40 + i] = CRAM565[0x80 + i] = CRAM565[0xC0 + i] = px;
            }
            for (int i = 0; i < 40; i++) VSRAM[i] = d[0x10080 + 2 * i] | d[0x10080 + 2 * i + 1] << 8;
            for (int i = 0; i < 24; i++) gwenesis_vdp_regs[i] = d[0x100d0 + i];
            memcpy(VRAM, d, 0x10000);
            for (unsigned i = 0; i < REG5_SAT_SIZE; i++) SAT_CACHE[i] = VRAM[(REG5_SAT_ADDRESS + i) & 0xffff];
            screen_width = REG12_MODE_H40 ? 320 : 256;
            gwenesis_vdp_render_config();
            for (int line = 0; line < screen_height; line++) {
                gwenesis_vdp_latch_line_scroll(line);
                gwenesis_vdp_render_line(line);
            }
            snprintf(path, sizeof path, "%s/inject.ppm", argv[2]);
            write_ppm(path);
        }
        if (fr + 1 >= ppm_from && (fr + 1) % ppm_every == 0) {
            snprintf(path, sizeof path, "%s/f%05d.ppm", argv[2], fr + 1);
            write_ppm(path);
        }
    }
    wav_close();
#ifdef Z80_IDLE_SKIP
    { extern unsigned z80_dbg_ymreads, z80_dbg_skips; fprintf(stderr, "Z80 ymreads %u skips %u\n", z80_dbg_ymreads, z80_dbg_skips); }
#endif
#ifdef YM2612_SILENT_FAST
    { extern unsigned ym2612_silent_runs; fprintf(stderr, "YMSILENT %u\n", ym2612_silent_runs); }
#endif
    fprintf(stderr, "HFETCH main=%u sub=%u\n", mcd_hfetch[0], mcd_hfetch[1]);
    return 0;
}

#ifdef MCD_PCTRACE
unsigned mcd_pctrace[2][256], mcd_pctrace_n[2];
#endif

#ifdef LOG_SCD
#include <stdarg.h>
/* Same filter as the local GPGX debug build: CD register writes and INT acks. */
void error(char *fmt, ...)
{
  va_list ap;
  if (!strstr(fmt, "write") && !strstr(fmt, "INT ack")) return;
  char buffer[256];
  va_start(ap, fmt);
  vsnprintf(buffer, sizeof buffer, fmt, ap);
  va_end(ap);
  fputs(buffer, stderr);
  if (strstr(buffer, "register A12003") || strstr(buffer, "register FF8003")) {
    /* word RAM / PRG-RAM fingerprints at each swap (same as the GPGX debug build) */
    extern unsigned char *mcd_prg_ram(void);
    const unsigned char *w = mcd_wram, *p = mcd_prg_ram();
    uint32_t h = 2166136261u, g = 2166136261u;
    for (int i = 0; i < 0x40000; i++) h = (h ^ w[i]) * 16777619u;
    for (int i = 0; i < 0x80000; i++) g = (g ^ p[i]) * 16777619u;
    fprintf(stderr, "HASH wr=%08x prg=%08x\n", h, g);
  }
}
#endif


/* where Gwenesis' 68000 RAM and YM2612 tables go: on a PC, the heap */
void *gwenesis_mcd_calloc(size_t n, size_t size) { return calloc(n, size); }
void *mcd_alloc(size_t size) { return calloc(1, size); }   /* (the console: its pools) */
