/*
 * lr_host: a libretro core (Genesis Plus GX, as the reference for the Mega-CD port) run
 * headless, the way mcd_host runs ours: same input script, PPM frames every 30 frames,
 * audio.wav (mono, the core's rate).
 *
 *   LR_SYSTEM=<dir with bios_CD_*.bin> host/lr_host CORE.so GAME.cue OUTDIR [FRAMES] [INPUT]
 *
 * INPUT: "frame button ..." pairs, each pressed for 6 frames (up down left right a b c start).
 * Built for debugging only (host/Makefile.mcd: make -f Makefile.mcd lr_host).
 *
 * Environment (debugging):
 *   PPM_EVERY=n        write a frame every n frames (default 30)
 *   PPM_FROM=n         and none before frame n
 *   LR_PORT1/LR_PORT2  libretro device for a pad port (0x101 3-button, 0x201 6-button)
 *   LR_FRAMES=1        "FRAME n" on stderr before each frame (to line up core logs)
 *   LR_PCF=1           main/sub PC after each frame
 *   LR_TRACE=1         VDP registers every 30 frames
 *   LR_DUMP=n          OUTDIR/vram.bin after frame n (VRAM big-endian, CRAM, VSRAM, regs)
 * The internals are only visible in a core linked without its version script.
 */
#include <dlfcn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY 9
#define RETRO_ENVIRONMENT_SET_PIXEL_FORMAT 10
#define RETRO_ENVIRONMENT_GET_VARIABLE 15
#define RETRO_ENVIRONMENT_GET_LOG_INTERFACE 27
#define RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY 31
#define RETRO_DEVICE_ID_JOYPAD_B 0
#define RETRO_DEVICE_ID_JOYPAD_Y 1
#define RETRO_DEVICE_ID_JOYPAD_START 3
#define RETRO_DEVICE_ID_JOYPAD_UP 4
#define RETRO_DEVICE_ID_JOYPAD_DOWN 5
#define RETRO_DEVICE_ID_JOYPAD_LEFT 6
#define RETRO_DEVICE_ID_JOYPAD_RIGHT 7
#define RETRO_DEVICE_ID_JOYPAD_A 8

struct retro_game_info { const char *path; const void *data; size_t size; const char *meta; };
struct retro_log_callback { void (*log)(int level, const char *fmt, ...); };
struct retro_variable { const char *key; const char *value; };
struct retro_system_av_info { struct { unsigned bw, bh, mw, mh; float aspect; } geometry; struct { double fps, sample_rate; } timing; };

static int pixfmt = 0;  /* 0 = 0RGB1555, 1 = XRGB8888, 2 = RGB565 */
static const char *sysdir;
static unsigned char frame_rgb[640 * 480 * 3];
static unsigned fw, fh, frame_no, press_mask;
static FILE *wav;
static unsigned wav_samples;

static void log_cb(int level, const char *fmt, ...) {
    if (level < 2) return;
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}

static int env_cb(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = sysdir; return 1;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: pixfmt = *(int *)data; return 1;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = log_cb; return 1;
    case RETRO_ENVIRONMENT_GET_VARIABLE: ((struct retro_variable *)data)->value = NULL; return 0;
    default: return 0;
    }
}

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data) return;
    fw = w > 640 ? 640 : w; fh = h > 480 ? 480 : h;
    for (unsigned y = 0; y < fh; y++)
        for (unsigned x = 0; x < fw; x++) {
            unsigned char *o = frame_rgb + (y * fw + x) * 3;
            if (pixfmt == 1) {
                uint32_t p = ((const uint32_t *)((const char *)data + y * pitch))[x];
                o[0] = p >> 16; o[1] = p >> 8; o[2] = p;
            } else {
                uint16_t p = ((const uint16_t *)((const char *)data + y * pitch))[x];
                if (pixfmt == 2) { o[0] = (p >> 11) << 3; o[1] = ((p >> 5) & 63) << 2; o[2] = (p & 31) << 3; }
                else { o[0] = ((p >> 10) & 31) << 3; o[1] = ((p >> 5) & 31) << 3; o[2] = (p & 31) << 3; }
            }
        }
}

static size_t audio_batch_cb(const int16_t *data, size_t frames) {
    for (size_t i = 0; i < frames && wav; i++) {
        int16_t m = (data[2 * i] + data[2 * i + 1]) / 2;
        fwrite(&m, 2, 1, wav);
        wav_samples++;
    }
    return frames;
}
static void audio_cb(int16_t l, int16_t r) { int16_t d[2] = { l, r }; audio_batch_cb(d, 1); }
static void poll_cb(void) {}
static int16_t input_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    return port == 0 && id < 16 && (press_mask >> id) & 1;
}

static int button(const char *n) {
    static const char *names[] = { "up", "down", "left", "right", "a", "b", "c", "start" };
    /* GPGX's default 3-button pad: A = Y, B = B, C = A (libretro ids) */
    static const int ids[] = { RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT,
                               RETRO_DEVICE_ID_JOYPAD_RIGHT, RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_B,
                               RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_START };
    for (int i = 0; i < 8; i++) if (!strcmp(n, names[i])) return ids[i];
    return -1;
}

#define SYM(R, A, n) R (*n) A = (R (*) A)dlsym(core, #n); if (!n) { fprintf(stderr, "no %s\n", #n); return 1; }

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: LR_SYSTEM=dir %s CORE.so GAME OUTDIR [FRAMES] [INPUT]\n", argv[0]); return 1; }
    sysdir = getenv("LR_SYSTEM") ? getenv("LR_SYSTEM") : ".";
    int frames = argc > 4 ? atoi(argv[4]) : 600;
    static int at[8192], id[8192];
    int n = 0;
    if (argc > 5) {
        char *s = strdup(argv[5]), *t = strtok(s, " ");
        while (t && n < 8192) { char *b = strtok(NULL, " "); if (!b) break; at[n] = atoi(t); id[n] = button(b); if (id[n] >= 0) n++; t = strtok(NULL, " "); }
    }
    void *core = dlopen(argv[1], RTLD_NOW);
    if (!core) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    SYM(void, (int (*)(unsigned, void *)), retro_set_environment);
    SYM(void, (void (*)(const void *, unsigned, unsigned, size_t)), retro_set_video_refresh);
    SYM(void, (void (*)(int16_t, int16_t)), retro_set_audio_sample);
    SYM(void, (size_t (*)(const int16_t *, size_t)), retro_set_audio_sample_batch);
    SYM(void, (void (*)(void)), retro_set_input_poll);
    SYM(void, (int16_t (*)(unsigned, unsigned, unsigned, unsigned)), retro_set_input_state);
    SYM(void, (void), retro_init);
    SYM(int, (const struct retro_game_info *), retro_load_game);
    SYM(void, (void), retro_run);
    SYM(void, (struct retro_system_av_info *), retro_get_system_av_info);
    retro_set_environment(env_cb);
    retro_init();
    retro_set_video_refresh(video_cb);
    retro_set_audio_sample(audio_cb);
    retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(poll_cb);
    retro_set_input_state(input_cb);
    struct retro_game_info gi = { argv[2], NULL, 0, NULL };
    if (!retro_load_game(&gi)) { fprintf(stderr, "load failed\n"); return 1; }
    for (int port = 0; port < 2; port++) {
        /* LR_PORT1 / LR_PORT2: libretro device id (0x101 = 3-button pad, 0x201 = 6-button, 0 = none) */
        const char *e = getenv(port ? "LR_PORT2" : "LR_PORT1");
        if (e) {
            void (*setdev)(unsigned, unsigned) = (void (*)(unsigned, unsigned))dlsym(core, "retro_set_controller_port_device");
            setdev(port, strtoul(e, 0, 0));
        }
    }
    struct retro_system_av_info av;
    retro_get_system_av_info(&av);
    mkdir(argv[3], 0755);
    char path[1024];
    snprintf(path, sizeof path, "%s/audio.wav", argv[3]);
    wav = fopen(path, "wb");
    unsigned rate = (unsigned)av.timing.sample_rate;
    unsigned char h[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0";
    unsigned br = rate * 2; memcpy(h + 24, &rate, 4); memcpy(h + 28, &br, 4); h[32] = 2; h[34] = 16; memcpy(h + 36, "data", 4);
    fwrite(h, 1, 44, wav);
    int ppm_every = getenv("PPM_EVERY") ? atoi(getenv("PPM_EVERY")) : 30;
    int ppm_from = getenv("PPM_FROM") ? atoi(getenv("PPM_FROM")) : 0;
    for (int f = 0; f < frames; f++) {
        press_mask = 0;
        for (int i = 0; i < n; i++) if (f >= at[i] && f < at[i] + 6) press_mask |= 1u << id[i];
        frame_no = f;
        if (getenv("LR_FRAMES")) fprintf(stderr, "FRAME %d\n", f);
        retro_run();
        if (getenv("LR_PCF")) {
            static unsigned (*mg)(int), (*sg)(int);
            if (!mg) { mg = dlsym(core, "m68k_get_reg"); sg = dlsym(core, "s68k_get_reg"); }
            fprintf(stderr, "PCF main=%06x sub=%06x a0=%x d0=%x\n", mg(16), sg(16), sg(8), sg(0));
        }
        if (f % 30 == 29 && getenv("LR_TRACE")) {
            /* GPGX internals, visible in a build linked without the version script */
            unsigned char *reg = dlsym(core, "reg");
            if (reg) {
                fprintf(stderr, "f%d vdp:", f + 1);
                for (int i = 0; i < 24; i++) fprintf(stderr, " %02x", reg[i]);
                fprintf(stderr, "\n");
            }
        }
        if (getenv("LR_DUMP") && f + 1 == atoi(getenv("LR_DUMP"))) {
            /* vram is byte-swapped per word on little-endian hosts; write it big-endian */
            unsigned char *vram = dlsym(core, "vram");
            unsigned short *cram = dlsym(core, "cram"), *vsram = dlsym(core, "vsram");
            snprintf(path, sizeof path, "%s/vram.bin", argv[3]);
            FILE *o = fopen(path, "wb");
            for (int i = 0; i < 0x10000; i++) fputc(vram[i ^ 1], o);
            fwrite(cram, 2, 64, o); fwrite(vsram, 2, 40, o);
            fwrite(dlsym(core, "reg"), 1, 0x20, o); fclose(o);
        }
        if (f + 1 >= ppm_from && (f + 1) % ppm_every == 0 && fw) {
            snprintf(path, sizeof path, "%s/f%05d.ppm", argv[3], f + 1);
            FILE *o = fopen(path, "wb");
            fprintf(o, "P6\n%u %u\n255\n", fw, fh);
            fwrite(frame_rgb, 3, fw * fh, o);
            fclose(o);
        }
    }
    unsigned d = wav_samples * 2, r = d + 36;
    fseek(wav, 4, SEEK_SET); fwrite(&r, 4, 1, wav); fseek(wav, 40, SEEK_SET); fwrite(&d, 4, 1, wav); fclose(wav);
    return 0;
}
