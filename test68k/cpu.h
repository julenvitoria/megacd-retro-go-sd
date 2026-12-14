/* What the test harness needs from a 68000 core. */
#ifndef TEST68K_CPU_H
#define TEST68K_CPU_H
#include <stdint.h>

enum { R_D0 = 0, R_A0 = 8, R_USP = 15, R_SSP = 16, R_SR = 17, R_PC = 18, R_COUNT = 19 };

typedef struct {
    uint32_t r[R_COUNT];          /* d0-d7 a0-a6 usp ssp sr pc */
} cpu_state_t;

/* Memory is 256 banks of 64 KB; a bank holds 16-bit words in the host's
 * byte order (68000 byte A is at page[A ^ 1]), as Gwenesis keeps it. */
void cpu_init(void);
void cpu_map(int bank, uint8_t *page);
void cpu_load(const cpu_state_t *s);
int  cpu_step(void);              /* one instruction; returns 68000 cycles */
void cpu_store(cpu_state_t *s);
extern const char *cpu_name;
void cpu_report(void);          /* core-specific line at the end */

#endif
