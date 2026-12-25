/*
 * Resident boot of the Mega-CD core (RAM image, never in external flash),
 * after scummvm-retro-go-sd's src/boot.c.
 *
 * The firmware loads the RAM image and the ITCM segment and jumps to
 * gnw_core_entry (sdk gw_core_entry.S), which branches to core_start.S
 * (GNW_CORE_ENTRY_TARGET): it moves the RAM image to its place and comes here. Before anything in the XIP image may run:
 *
 *  1. find our own .bin in /cores (the footer tools/xip_pack.py appended
 *     carries a build id),
 *  2. have the firmware cache the whole .bin in external flash; while it
 *     programs, the relocate callback adds (where the image landed - where
 *     it was linked) to every word of the XIP image that points into it
 *     (bitmap XIP_RELOCS),
 *  3. do the same for the RAM image's and the ITCM segment's words that
 *     point into XIP (two more bitmaps),
 *  4. run the core (mcd_main, src/main_megacd.c, in XIP).
 *
 * On a later launch the firmware finds the .bin already cached (same path,
 * size and date): the callback does not run, the image is already
 * relocated for that same address. The RAM image and ITCM are loaded fresh
 * every time, so steps 3 always run.
 *
 * While the firmware programs the flash, the flash is not mapped: nothing
 * here may call into the XIP image.
 */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include "ff.h"
#include "gw_core_bridge.h"
#include "xip.h"

extern uint8_t __RAM_EMU_START__[], __CORE_HI_START__[], __CORE_HI_END__[];   /* ld/megacd_core.ld */

/* firmware, via the bridge */
uint8_t *odroid_overlay_cache_file_in_flash_relocate_cancellable(const char *file_path, uint32_t *file_size_p,
                                                                 bool byte_swap,
                                                                 void (*cb)(uint8_t *, uint32_t, uint32_t, uint8_t *, uint32_t));
bool odroid_overlay_progress_poll_cancel(void);
void odroid_system_switch_app(int app);

char mcd_core_path[96];
static mcd_xip_footer_t g_foot;
static uint8_t *g_xip_bits;              /* XIP_RELOCS bitmap, read before caching */
uint32_t mcd_xip_delta;                  /* XIP address = linked address + this (for addr2line) */
int mcd_boot_error;                      /* 0 ok, else why the XIP image is not there */

/* ---- 1. which .bin is ours ---- */

static bool read_range(const char *path, void *dst, long off, uint32_t n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	bool ok = fseek(f, off, off < 0 ? SEEK_END : SEEK_SET) == 0 && fread(dst, 1, n, f) == n;
	fclose(f);
	return ok;
}

static bool find_core(void)
{
	DIR d;
	FILINFO fi;
	bool found = false;
	if (f_opendir(&d, "/cores") != FR_OK) return false;
	while (!found && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
		if (fi.fattrib & AM_DIR) continue;
		size_t n = strlen(fi.fname);
		if (n < 5 || (strcmp(fi.fname + n - 4, ".bin") && strcmp(fi.fname + n - 4, ".BIN"))) continue;
		if (n + 8 > sizeof mcd_core_path) continue;
		strcpy(mcd_core_path, "/cores/");   /* no snprintf: it lives in the XIP image */
		strcat(mcd_core_path, fi.fname);
		found = read_range(mcd_core_path, &g_foot, -(long)sizeof g_foot, sizeof g_foot) &&
		        g_foot.magic == MCD_XIP_MAGIC && g_foot.build_id == MCD_BUILD_ID;
	}
	f_closedir(&d);
	return found;
}

/* ---- 2. relocate the XIP image while it is programmed ---- */

static void relocate_cb(uint8_t *buf, uint32_t len, uint32_t offset_in_file, uint8_t *file_address, uint32_t file_size)
{
	(void)file_size;
	uint32_t img0 = g_foot.xip_offset, img1 = g_foot.xip_offset + g_foot.xip_size;
	uint32_t delta = (uint32_t)file_address + g_foot.xip_offset - g_foot.xip_vma;
	/* words are 4-aligned in the file (the image starts on a 4 KB boundary) */
	uint32_t from = offset_in_file > img0 ? offset_in_file : img0;
	uint32_t to = offset_in_file + len < img1 ? offset_in_file + len : img1;
	for (uint32_t off = (from + 3) & ~3u; off + 4 <= to; off += 4) {
		uint32_t w = (off - img0) >> 2;
		if (g_xip_bits[w >> 3] & (1u << (w & 7))) {
			uint8_t *p = buf + (off - offset_in_file);
			uint32_t v;
			memcpy(&v, p, 4);
			v += delta;
			memcpy(p, &v, 4);
		}
	}
}

/* ---- 3. the words of a loaded image that point into XIP ---- */

static void relocate_loaded(uint32_t *img, uint32_t words, const uint8_t *bits, uint32_t delta)
{
	for (uint32_t w = 0; w < words; w++)
		if (bits[w >> 3] & (1u << (w & 7))) img[w] += delta;
}

int mcd_main(uint8_t load_state, uint8_t start_paused, int8_t save_slot);   /* main_megacd.c */

/* the XIP image could not be put in place: say why and go back */
static int mcd_main_no_xip(int error)
{
	static const char *const why[] = { "", "megacd.bin not found in /cores", "not enough RAM for the relocations",
	                                   "could not read megacd.bin", "could not copy megacd.bin to the flash" };
	mcd_boot_error = error;
	printf("MEGACD: %s\n", why[error]);
	return 0;
}

int app_main_megacd(uint8_t load_state, uint8_t start_paused, int8_t save_slot)
{
	if (!find_core()) return mcd_main_no_xip(1);

	/* the bitmaps go below the RAM image (nothing lives there yet) */
	uint32_t xip_bytes = (g_foot.xip_size / 4 + 7) / 8;
	uint8_t *tmp = __CORE_HI_START__ - ((xip_bytes + g_foot.ram_relocs_size + g_foot.itcm_relocs_size + 64) & ~7u);
	if (tmp < __RAM_EMU_START__) return mcd_main_no_xip(2);
	g_xip_bits = tmp;
	uint8_t *ram_bits = tmp + xip_bytes;
	uint8_t *itcm_bits = ram_bits + g_foot.ram_relocs_size;
	if (!read_range(mcd_core_path, g_xip_bits, g_foot.xip_relocs_offset, xip_bytes) ||
	    !read_range(mcd_core_path, ram_bits, g_foot.ram_relocs_offset, g_foot.ram_relocs_size) ||
	    (g_foot.itcm_relocs_size &&
	     !read_range(mcd_core_path, itcm_bits, g_foot.itcm_relocs_offset, g_foot.itcm_relocs_size)))
		return mcd_main_no_xip(3);

	uint32_t size = 0;
	uint8_t *file = odroid_overlay_cache_file_in_flash_relocate_cancellable(mcd_core_path, &size, false, relocate_cb);
	if (!file && odroid_overlay_progress_poll_cancel()) odroid_system_switch_app(0);   /* B: back to the menu */
	if (!file || size < g_foot.xip_offset + g_foot.xip_size) return mcd_main_no_xip(4);
	mcd_dcache_flush();                  /* (the instruction cache, below) */
	uint32_t delta = (uint32_t)file + g_foot.xip_offset - g_foot.xip_vma;
	mcd_xip_delta = delta;

	/* the RAM image and the ITCM segment */
	relocate_loaded((uint32_t *)__CORE_HI_START__, (uint32_t)(__CORE_HI_END__ - __CORE_HI_START__) / 4, ram_bits, delta);
	if (g_foot.itcm_relocs_size)
		relocate_loaded((uint32_t *)g_foot.itcm_vma, g_foot.itcm_relocs_size * 8, itcm_bits, delta);

	/* the RAM image is code too: drop what the caches hold of it */
	__asm volatile("dsb");
	for (uint32_t a = (uintptr_t)__CORE_HI_START__ & ~31u; a < (uintptr_t)__CORE_HI_END__; a += 32)
		*(volatile uint32_t *)0xE000EF68 = a;          /* DCCMVAC */
	__asm volatile("dsb");
	*(volatile uint32_t *)0xE000EF50 = 0;              /* ICIALLU */
	__asm volatile("dsb\n isb");

	return mcd_main(load_state, start_paused, save_slot);
}
