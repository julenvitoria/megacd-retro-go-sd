/* mcd_m7: what start.S calls on a fault */
#include <stdio.h>
#include <stdlib.h>
void harness_fault(unsigned ipsr)
{
    unsigned *cfsr = (unsigned *)0xE000ED28;
    fprintf(stderr, "FAULT ipsr=%u cfsr=%08x bfar=%08x\n", ipsr, *cfsr, *(unsigned *)0xE000ED38);
    exit(3);
}
