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
