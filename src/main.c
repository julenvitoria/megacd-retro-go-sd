/*
 * Mega-CD probe for the Game & Watch (Retro-Go SD homebrew).
 *
 * Not an emulator: it answers two questions before anyone writes one.
 *   1. Memory: how much RAM a core really gets in each pool (RAM_EMU, the
 *      LUT8 bonus, AHB, ITCM), against the ~1 MB the Mega-CD needs.
 *   2. Speed: how many 68000 MHz Musashi (Gwenesis's 68000) emulates here,
 *      with its two big tables in RAM and in the external flash.
 * The results go on the screen and to /data/mcdprobe.txt.
 */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#include "common.h"
#include "gw_lcd.h"
#include "gw_audio.h"
#include "odroid_system.h"
#include "appid.h"
#include "odroid_overlay.h"
#include "gw_malloc.h"
#include "gw_core_bridge.h"

#include "bench68k.h"
#include "asm68k.h"

extern uint32_t __CORE_BSS_END__, __RAM_EMU_START__;

static char s_out[1600];
static int s_len;

static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(s_out + s_len, sizeof(s_out) - s_len, fmt, ap);
    va_end(ap);
    if (n > 0 && s_len + n < (int)sizeof(s_out)) s_len += n;
}

static void show(void) {
    uint16_t *fb = lcd_get_active_buffer();
    memset(fb, 0, GW_LCD_WIDTH * GW_LCD_HEIGHT * 2);
    int y = 2;
    const char *p = s_out;
    while (*p && y < 236) {
        char line[64];
        int n = 0;
        while (*p && *p != '\n' && n < 63) line[n++] = *p++;
        line[n] = 0;
        if (*p == '\n') p++;
        odroid_overlay_draw_text(2, y, 316, line, 0xFFFF, 0x0000);
        y += 9;
    }
    lcd_swap();
}

/* Emulated 68000 MHz over `ms` milliseconds. */
static uint32_t bench_khz(uint32_t ms) {
    uint32_t t0 = HAL_GetTick(), cyc = 0;
    while (HAL_GetTick() - t0 < ms) {
        cyc += bench68k_run(20000);
        wdog_refresh();
    }
    uint32_t dt = HAL_GetTick() - t0;
    return (uint32_t)((uint64_t)cyc / dt);      /* cycles per ms = kHz */
}

/* A table to the external flash: written to the card, then cached in the
 * flash by the firmware (the same path the ScummVM core uses for code). */
static const uint8_t *to_flash(const char *path, const void *data, uint32_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) return NULL;
    bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    if (!ok) return NULL;
    uint32_t got = 0;
    uint8_t *p = odroid_overlay_cache_file_in_flash(path, &got, false);
    return (p && got == size) ? p : NULL;
}

static void Dummy(void) {}
static bool DummyLoad(const char *p) { (void)p; return false; }
static bool DummySave(const char *p) { (void)p; return false; }
static void *DummyShot(void) { return NULL; }
static void DummySleep(void) {}

void app_main(uint8_t load_state, uint8_t start_paused, int8_t save_slot) {
    (void)load_state; (void)start_paused; (void)save_slot;
    gw_core_bridge_init();
    ram_start = (uint32_t)(uintptr_t)&__CORE_BSS_END__;
    odroid_system_init(APPID_HOMEBREW, 48000);
    odroid_system_emu_init(&DummyLoad, &DummySave, &DummyShot, &Dummy, &DummySleep, NULL, NULL);
    lcd_clear_buffers();

    /* ---- 1. memory ---- */
    size_t ram = ram_get_free_size(), itc = itc_get_free_size(), ahb = ahb_get_free_size();
    size_t dtc = (size_t)gw_firmware_abi()->mem_ctl(GW_MEM_OP_FREE_SIZE, GW_MEM_DTC, 0, 0);
    size_t image = (size_t)((uintptr_t)&__CORE_BSS_END__ - (uintptr_t)&__RAM_EMU_START__);
    uint8_t *bonus = NULL;
    size_t bonus_size = 0;
    lcd_setup_framebuffers(LCD_MODE_LUT8);
    lcd_get_bonus_pool(&bonus, &bonus_size);
    lcd_setup_framebuffers(LCD_MODE_RGB565);
    lcd_clear_buffers();

    /* The pools a core gets, with its own image given back to RAM_EMU (a
     * Mega-CD core would run its code from the external flash). */
    unsigned k_ram = (unsigned)((ram + image) >> 10), k_bon = (unsigned)(bonus_size >> 10);
    unsigned k_ahb = (unsigned)(ahb >> 10), k_dtc = (unsigned)(dtc >> 10), k_itc = (unsigned)(itc >> 10);
    unsigned total = k_ram + k_bon + k_ahb + k_dtc;
    out("MEGA-CD PROBE 3\n\n");
    out("Memory a core gets (KB)\n");
    out(" RAM_EMU %u (probe uses %u)\n", k_ram, (unsigned)(image >> 10));
    out(" LUT8 bonus %u  AHB %u  DTCM %u\n", k_bon, k_ahb, k_dtc);
    out(" ITCM %u (for hot code)\n", k_itc);
    out(" data total %u, Mega-CD RAM ~960\n", total);
    out(" left for the emulator: %d\n\n", (int)total - 960);
    show();

    /* ---- 2. speed ---- */
    uint8_t *ram64 = ram_malloc(0x10000);
    if (!ram64) {
        out("no 64 KB for the 68000\n");
        show();
    } else {
        bench68k_setup(ram64);
        uint32_t k_r = bench_khz(2000);
        uint32_t d0 = bench68k_check();
        out("68000 (Musashi), emulated MHz\n");
        out(" tables in RAM:   %lu.%02lu%s\n", (unsigned long)(k_r / 1000), (unsigned long)(k_r % 1000 / 10),
            d0 > 1000 ? "" : "  (LOOP FAILED)");
        show();

        const uint8_t *jt = to_flash("/data/mcdprobe_jt.bin", m68k_jt, m68k_jt_size);
        const uint8_t *cy = to_flash("/data/mcdprobe_cy.bin", m68k_cyc, m68k_cyc_size);
        if (jt && cy) {
            void (*const *jt_ram)(void) = m68k_jt;
            const unsigned char *cy_ram = m68k_cyc;
            m68k_jt = (void (*const *)(void))jt;
            m68k_cyc = cy;
            bench68k_setup(ram64);
            m68k_jt = (void (*const *)(void))jt;
            m68k_cyc = cy;
            uint32_t k_fl = bench_khz(2000);
            out(" tables in flash: %lu.%02lu\n", (unsigned long)(k_fl / 1000), (unsigned long)(k_fl % 1000 / 10));
            m68k_jt = jt_ram;
            m68k_cyc = cy_ram;
        } else {
            out(" tables in flash: could not store them\n");
        }
        out(" needed: MD 7.67, Mega-CD 7.67+12.5\n");
        out(" tables: %u KB jump + %u KB cycles\n", m68k_jt_size >> 10, m68k_cyc_size >> 10);
    }

    /* ---- 3. the assembly 68000 ---- */
    if (ram64) {
        out("68000 in assembly (probe's loop only)\n");
        show();
        static const char *const files[2] = { "/data/mcdprobe_t0.bin", "/data/mcdprobe_t1.bin" };
        for (int itcm = 0; itcm < 2; itcm++) {
            uint32_t (*run)(Ctx *, int32_t, void *const *) = itcm ? mcd68k_run_itcm : mcd68k_run;
            const uint8_t *jt = NULL;
            if (asm68k_write_table(files[itcm], itcm)) {
                uint32_t got = 0;
                jt = odroid_overlay_cache_file_in_flash(files[itcm], &got, false);
                if (got != 0x40000) jt = NULL;
            }
            if (!jt) {
                out(" %s: no table in flash\n", itcm ? "ITCM" : "RAM ");
                continue;
            }
            /* the same million cycles on both: same registers? */
            bench68k_setup(ram64);
            uint32_t m = bench68k_run(1000000);
            uint32_t mr[16];
            for (int r = 0; r < 16; r++) mr[r] = bench68k_reg(r);
            static Ctx c;
            bench68k_setup(ram64);
            asm68k_setup(&c, ram64);
            uint32_t n = run(&c, 1000000, (void *const *)jt);
            int same = (n == m) && c.stop == 0;
            for (int r = 0; r < 8; r++) same &= (c.d[r] == mr[r]) && (c.a[r] == mr[8 + r]);
            uint32_t ad0 = c.d[0], astop = c.stop;
            /* speed */
            bench68k_setup(ram64);
            asm68k_setup(&c, ram64);
            uint32_t t0 = HAL_GetTick(), cyc = 0;
            while (HAL_GetTick() - t0 < 2000) {
                cyc += run(&c, 20000, (void *const *)jt);
                wdog_refresh();
            }
            uint32_t k = (uint32_t)((uint64_t)cyc / (HAL_GetTick() - t0));
            out(" code in %s: %lu.%02lu MHz  %s\n", itcm ? "ITCM" : "RAM ",
                (unsigned long)(k / 1000), (unsigned long)(k % 1000 / 10),
                same ? "(= Musashi)" : "(DIFFERS)");
            if (!same)
                out("  cyc %lu/%lu d0 %lx/%lx stop %lu\n", (unsigned long)n, (unsigned long)m,
                    (unsigned long)ad0, (unsigned long)mr[0], (unsigned long)astop);
            show();
        }
    }

    FILE *f = fopen("/data/mcdprobe.txt", "w");
    if (f) {
        fwrite(s_out, 1, s_len, f);
        fclose(f);
        out("\nSaved: /data/mcdprobe.txt\n");
    }
    out("PAUSE/SET opens the menu (quit)\n");
    show();

    odroid_gamepad_state_t joystick;
    odroid_dialog_choice_t options[1] = { ODROID_DIALOG_CHOICE_LAST };
    while (1) {
        wdog_refresh();
        common_emu_frame_loop();
        odroid_input_read_gamepad(&joystick);
        common_emu_input_loop(&joystick, options, &show);
        lcd_wait_for_vblank();
    }
}
