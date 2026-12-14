/*
 * The assembly 68000 of the probe (m68k_asm.S): its context, its jump
 * table, and a check against Musashi.
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "asm68k.h"

typedef void *const handler_t;
extern handler_t mcd68k_handlers[], mcd68k_handlers_itcm[];

enum { H_ILLEGAL, H_LEA_ABSW, H_MOVEW_IMM_DN, H_MOVEL_DN_ANPI, H_ADDW_DN_DN,
       H_MOVEW_IND_DN, H_LSLW_IMM_DN, H_ADDQL_DN, H_DBF, H_BRAS };

/* Which handler runs opcode `op`: the families of the probe's loop, every
 * register combination of them, and illegal for the rest. */
static int family(unsigned op) {
    if ((op & 0xF1FF) == 0x41F8) return H_LEA_ABSW;            /* lea (xxx).w,An */
    if ((op & 0xF1FF) == 0x303C) return H_MOVEW_IMM_DN;        /* move.w #,Dn */
    if ((op & 0xF1F8) == 0x20C0) return H_MOVEL_DN_ANPI;       /* move.l Dm,(An)+ */
    if ((op & 0xF1F8) == 0xD040) return H_ADDW_DN_DN;          /* add.w Dm,Dn */
    if ((op & 0xF1F8) == 0x3010) return H_MOVEW_IND_DN;        /* move.w (Am),Dn */
    if ((op & 0xF1F8) == 0xE148) return H_LSLW_IMM_DN;         /* lsl.w #n,Dm */
    if ((op & 0xF1F8) == 0x5080) return H_ADDQL_DN;            /* addq.l #n,Dm */
    if ((op & 0xFFF8) == 0x51C8) return H_DBF;                 /* dbf Dm,disp */
    if ((op & 0xFF00) == 0x6000 && (op & 0xFF)) return H_BRAS; /* bra.s */
    return H_ILLEGAL;
}

/* The 64K-entry table to a file, 4 KB at a time (it does not fit in RAM). */
int asm68k_write_table(const char *path, int itcm) {
    handler_t *h = itcm ? mcd68k_handlers_itcm : mcd68k_handlers;
    static uint32_t chunk[1024];
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    for (unsigned base = 0; base < 0x10000; base += 1024) {
        for (unsigned i = 0; i < 1024; i++)
            chunk[i] = (uint32_t)(uintptr_t)h[family(base + i)];
        if (fwrite(chunk, 4, 1024, f) != 1024) { fclose(f); return 0; }
    }
    fclose(f);
    return 1;
}

static uint8_t *s_map[256];

void asm68k_setup(Ctx *c, uint8_t *ram64k) {
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < 256; i++) s_map[i] = ram64k;   /* 64 KB mirrored */
    c->map = s_map;
    c->a[7] = 0xF000;                                  /* as the reset vectors */
    c->pc = (uint16_t *)(ram64k + 0x100);
}
