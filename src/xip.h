/* Footer tools/xip_pack.py appends to the core .bin (its last bytes). */
#pragma once
#include <stdint.h>

#define MCD_XIP_MAGIC 0x50495843u        /* "CXIP" */
#ifndef MCD_BUILD_ID
#error "MCD_BUILD_ID must be defined (the Makefile passes one)"
#endif

typedef struct {
	uint32_t itcm_vma;            /* where the ITCM segment runs */
	uint32_t itcm_relocs_offset;  /* bitmap, one bit per word of the ITCM segment */
	uint32_t itcm_relocs_size;    /* bytes */
	uint32_t magic;
	uint32_t build_id;            /* this build's id: tells our .bin from another core's */
	uint32_t xip_vma;             /* where the XIP image was linked */
	uint32_t xip_offset;          /* file offset of the image (4 KB aligned) */
	uint32_t xip_size;
	uint32_t xip_relocs_offset;   /* bitmap, one bit per word of the image */
	uint32_t ram_relocs_offset;   /* bitmap, one bit per word of the RAM image */
	uint32_t ram_relocs_size;     /* bytes */
} mcd_xip_footer_t;

/* Write back and drop the whole data cache of the Cortex-M7 (STM32H7B0: 16 KB,
 * 4 ways of 128 sets of 32 bytes), line by line through DCCISW. A precaution
 * after a file is copied to the external flash: what is read next is the
 * copy, never what the cache might hold of that part of the flash from before.
 * (DTCM, where the stack is, does not go through the cache.) */
static inline void mcd_dcache_flush(void)
{
	__asm volatile("dsb");
	for (uint32_t way = 0; way < 4; way++)
		for (uint32_t set = 0; set < 128; set++)
			*(volatile uint32_t *)0xE000EF74 = way << 30 | set << 5;
	__asm volatile("dsb\n isb");
}
