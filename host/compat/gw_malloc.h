/* mcd_host: the firmware's allocators, on the PC (mcd_host.c). */
#pragma once
#include <stddef.h>
void *ahb_malloc(size_t n);
void *ahb_calloc(size_t c, size_t n);
void *itc_malloc(size_t n);
void *itc_calloc(size_t c, size_t n);
void *ram_malloc(size_t n);
void *ram_calloc(size_t c, size_t n);
void *dtc_malloc(size_t n);
void *dtc_calloc(size_t c, size_t n);
