/* FLAC for the hunks of a CHD: bare frames, 16-bit stereo, as libFLAC writes
 * them there (no escaped partitions are refused, no wasted bits are either).
 * A frame is decoded in the output itself: no other memory. */
#include <string.h>
#include "chd_codecs.h"

typedef struct { const uint8_t *in, *end; uint64_t bits; int have; } br_t;

static inline __attribute__((always_inline)) void fill(br_t *b)
{
  while (b->have <= 32)
  {
    uint32_t v;
    if (b->end - b->in >= 4) { v = (uint32_t)b->in[0] << 24 | b->in[1] << 16 | b->in[2] << 8 | b->in[3]; }
    else { v = 0; for (int i = 0; i < 4; i++) v = v << 8 | (b->in + i < b->end ? b->in[i] : 0); }
    b->in += 4;
    b->bits |= (uint64_t)v << (32 - b->have);
    b->have += 32;
  }
}
static inline __attribute__((always_inline)) uint32_t get(br_t *b, int n)      /* up to 32 */
{
  if (!n) return 0;
  fill(b);
  uint32_t v = (uint32_t)(b->bits >> 32) >> (32 - n);
  b->bits <<= n;
  b->have -= n;
  return v;
}
static inline int32_t get_signed(br_t *b, int n)
{
  return n ? (int32_t)(get(b, n) << (32 - n)) >> (32 - n) : 0;
}
static inline __attribute__((always_inline)) uint32_t unary(br_t *b)           /* zeros before a one */
{
  uint32_t n = 0;
  for (;;)
  {
    fill(b);
    uint32_t top = (uint32_t)(b->bits >> 32);
    if (top) { int z = __builtin_clz(top); b->bits <<= z; b->bits <<= 1; b->have -= z + 1; return n + z; }
    b->bits <<= 32; b->have -= 32; n += 32;
    if (b->in > b->end + 16) return n;
  }
}

/* the 32-bit samples of the two channels do not fit in the output: the side
 * channel has 17 bits. Its samples keep 16 here, and its 17th is found again
 * from left or right (both have 16), or, with mid, from the parity... which
 * mid lost: so the two are put together as they come, the second channel over
 * the first. history: the last 32 of the second one. */
static int subframe(br_t *b, int depth, int n, int32_t *restrict hist, int second, int16_t *restrict out, int how);

static inline __attribute__((always_inline)) void put(int16_t *out, int32_t v, int second, int how)
{
  if (!second) { out[0] = v; if (how == 10) out[1] = 0; return; }
  switch (how)
  {
    case 8: out[1] = out[0] - v; break;                       /* left, side */
    case 10: { int32_t m = ((int32_t)out[0] << 1) | (v & 1);  /* mid, side */
               out[0] = (m + v) >> 1; out[1] = (m - v) >> 1; break; }
    default: out[1] = v;
  }
}

/* run samples of a partition, k its Rice parameter (up to 31). The sums fit in 32
 * bits: this is nearly all of the music's cost. */
static __attribute__((noinline)) int16_t *samples(br_t *b, int k, int run, int32_t *restrict h, const int32_t *restrict coef,
    int order, int shift, int second, int16_t *restrict out, int how)
{
  br_t r = *b;                         /* (in registers) */
  for (; run; run--, out += 2, h++)
  {
    fill(&r);
    uint32_t top = (uint32_t)(r.bits >> 32), u;
    int z = top ? __builtin_clz(top) : 32, used = z + 1 + k;
    if (used <= 32 && z < 31)
    {
      u = z << k | (k ? (top << (z + 1)) >> (32 - k) : 0);
      r.bits <<= used;
      r.have -= used;
    }
    else { u = unary(&r); u = u << k | get(&r, k); }
    int32_t e = (int32_t)(u >> 1) ^ -(int32_t)(u & 1), v;
    int32_t sum = 0;
    switch (order)
    {
      default: for (int j = order; j > 12; j--) sum += coef[j - 1] * h[-j]; /* fall through */
      case 12: sum += coef[11] * h[-12]; /* fall through */
      case 11: sum += coef[10] * h[-11]; /* fall through */
      case 10: sum += coef[9] * h[-10]; /* fall through */
      case 9: sum += coef[8] * h[-9]; /* fall through */
      case 8: sum += coef[7] * h[-8]; /* fall through */
      case 7: sum += coef[6] * h[-7]; /* fall through */
      case 6: sum += coef[5] * h[-6]; /* fall through */
      case 5: sum += coef[4] * h[-5]; /* fall through */
      case 4: sum += coef[3] * h[-4]; /* fall through */
      case 3: sum += coef[2] * h[-3]; /* fall through */
      case 2: sum += coef[1] * h[-2]; /* fall through */
      case 1: sum += coef[0] * h[-1]; /* fall through */
      case 0: ;
    }
    v = e + (sum >> shift);
    *h = v;
    put(out, v, second, how);
  }
  *b = r;
  return out;
}

static int subframe(br_t *b, int depth, int n, int32_t *restrict hist, int second, int16_t *restrict out, int how)
{
  int type, wasted = 0, order, shift = 0, i;
  int32_t coef[32];
  if (get(b, 1)) return -1;
  type = get(b, 6);
  if (get(b, 1)) { wasted = unary(b) + 1; depth -= wasted; }
  if (type == 0)
  {
    int32_t v = get_signed(b, depth) << wasted;
    for (i = 0; i < n; i++, out += 2) put(out, v, second, how);
    return 0;
  }
  if (type == 1)
  {
    for (i = 0; i < n; i++, out += 2) put(out, get_signed(b, depth) << wasted, second, how);
    return 0;
  }
  if (type >= 8 && type <= 12)
  {
    static const int8_t fixed[5][4] = { {0}, {1}, {2,-1}, {3,-3,1}, {4,-6,4,-1} };
    order = type - 8;
    for (i = 0; i < order; i++) coef[i] = fixed[order][i];
  }
  else if (type >= 32) order = type - 31;
  else return -1;
  if (order > n) return -1;

  /* hist[32..] is the window: it goes back to the start when it is full */
  int32_t *h = hist + 32;
  for (i = 0; i < order; i++, out += 2) { *h = get_signed(b, depth); put(out, *h << wasted, second, how); h++; }
  if (type >= 32)
  {
    int prec = get(b, 4) + 1;
    shift = get_signed(b, 5);
    if (prec == 16 || shift < 0) return -1;
    for (i = 0; i < order; i++) coef[i] = get_signed(b, prec);
  }

  /* do the sums fit in 32 bits? */
  uint32_t most = 0;
  for (i = 0; i < order; i++) most += coef[i] < 0 ? -coef[i] : coef[i];
  int wide = wasted || ((uint64_t)most << (depth - 1)) > 0x7FFFFFFF;

  int method = get(b, 2), parts = get(b, 4), bits = method ? 5 : 4, esc = method ? 31 : 15;
  if (method > 1) return -1;
  for (int p = 0; p < 1 << parts; p++)
  {
    int k = get(b, bits), count = (n >> parts) - (p ? 0 : order), raw = 0;
    if (k == esc) { raw = get(b, 5); k = -1; }
    while (count > 0)
    {
      int32_t *limit = hist + 32 + 256;
      if (h >= limit) { memcpy(hist, h - 32, 128); h = hist + 32; }
      int run = limit - h < count ? (int)(limit - h) : count;
      count -= run;
      if (k >= 0 && !wide)
      {
        out = samples(b, k, run, h, coef, order, shift, second, out, how);
        h += run;
        continue;
      }
      for (; run; run--, out += 2, h++)
      {
        int32_t r;
        if (k < 0) r = get_signed(b, raw);
        else
        {
          uint32_t u = unary(b);
          u = u << k | get(b, k);
          r = (int32_t)(u >> 1) ^ -(int32_t)(u & 1);
        }
        int64_t sum = 0;
        for (int j = 0; j < order; j++) sum += (int64_t)coef[j] * h[-1 - j];
        *h = r + (int32_t)(sum >> shift);
        put(out, *h << wasted, second, how);
      }
    }
  }
  return 0;
}

int chd_flac(uint8_t *dst, int size, const uint8_t *src, int len, int big_endian)
{
  br_t b = { src, src + len, 0, 0 };
  int16_t *out = (int16_t *)dst;
  int left = size / 4;
  int32_t hist[32 + 256];
  while (left > 0)
  {
    int n, how, bs, sr;
    if (get(&b, 15) != 0x7FFC) return -1;                     /* sync, reserved */
    get(&b, 1);
    bs = get(&b, 4); sr = get(&b, 4); how = get(&b, 4);
    get(&b, 4);                                               /* sample size */
    for (uint32_t c = get(&b, 8), m = 0x40; (c & 0x80) && (c & m); m >>= 1) get(&b, 8);   /* frame number */
    if (bs == 1) n = 192; else if (bs < 6) n = 576 << (bs - 2);
    else if (bs == 6) n = get(&b, 8) + 1; else if (bs == 7) n = get(&b, 16) + 1; else n = 256 << (bs - 8);
    if (sr == 12) get(&b, 8); else if (sr > 12) get(&b, 16);
    get(&b, 8);                                               /* crc 8 */
    if (n > left || (how != 1 && (how < 8 || how > 10))) return -1;
    if (how == 9)
    {                                                         /* side, then right */
      /* (right + side = left: the first channel waits in the 16 bits of the
       *  left, which is right + side mod 65536) */
      if (subframe(&b, 17, n, hist, 0, out, 0) || subframe(&b, 16, n, hist, 1, out, 0)) return -1;
      for (int i = 0; i < n; i++) out[2 * i] += out[2 * i + 1];
    }
    else if (subframe(&b, 16, n, hist, 0, out, how) || subframe(&b, how == 1 ? 16 : 17, n, hist, 1, out, how)) return -1;
    int odd = b.have & 7;
    if (odd) get(&b, odd);
    get(&b, 16);                                              /* crc 16 */
    out += 2 * n;
    left -= n;
  }
  if (big_endian)
    for (uint32_t *p = (uint32_t *)dst, *e = (uint32_t *)(dst + size); p < e; p++)
      *p = (*p >> 8 & 0x00FF00FF) | (*p & 0x00FF00FF) << 8;
  return (int)(b.in - src) - b.have / 8;
}
