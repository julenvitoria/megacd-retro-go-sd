/* Inflate (RFC 1951) for the hunks of a CHD: raw deflate, the output is the
 * window. Codes of up to 9 bits (6 for distances) take one look in a table,
 * the others the canonical way. */
#include <string.h>
#include "chd_codecs.h"

typedef struct { uint16_t count[16], symbol[288], fast[512]; } big_t;
typedef struct { uint16_t count[16], symbol[32], fast[64]; } small_t;   /* (same order) */
typedef struct { big_t lit; small_t dist; uint8_t lens[320]; } work_t;
typedef char work_fits[sizeof(work_t) <= CHD_INFLATE_WORK ? 1 : -1];

static int build(uint16_t *count, uint16_t *symbol, uint16_t *fast, int fast_bits, const uint8_t *lens, int n)
{
  uint16_t offs[16];
  int left = 1, code = 0, at = 0;
  memset(count, 0, 32);
  for (int i = 0; i < n; i++) count[lens[i]]++;
  count[0] = 0;
  for (int b = 1; b < 16; b++) { left = (left << 1) - count[b]; if (left < 0) return -1; }
  offs[1] = 0;
  for (int b = 1; b < 15; b++) offs[b + 1] = offs[b] + count[b];
  for (int i = 0; i < n; i++) if (lens[i]) symbol[offs[lens[i]]++] = i;
  memset(fast, 0, 2 << fast_bits);
  for (int b = 1; b <= fast_bits; b++, code <<= 1)
    for (int k = 0; k < count[b]; k++, code++, at++)
    {
      unsigned r = 0;
      for (int j = 0; j < b; j++) r |= ((code >> j) & 1) << (b - 1 - j);
      for (; r < (1u << fast_bits); r += 1u << b) fast[r] = symbol[at] << 4 | b;
    }
  return 0;
}

#define NEED(n) while (have < (n)) { bits |= (uint32_t)(in < end ? *in : 0) << have; in++; have += 8; }
#define DROP(n) do { bits >>= (n); have -= (n); } while (0)
/* a code; the 24 bits at least in the buffer are enough for it */
#define CODE(sym, h, fb) do { \
    unsigned e_ = (h).fast[bits & ((1 << (fb)) - 1)]; \
    if (e_) { DROP(e_ & 15); (sym) = e_ >> 4; } \
    else { int c_ = 0, f_ = 0, i_ = 0, b_ = 1; (sym) = -1; \
      for (; b_ < 16; b_++) { c_ |= bits & 1; DROP(1); int n_ = (h).count[b_]; \
        if (c_ - n_ < f_) { (sym) = (h).symbol[i_ + (c_ - f_)]; break; } \
        i_ += n_; f_ = (f_ + n_) << 1; c_ <<= 1; } \
      if ((sym) < 0) return -1; } } while (0)

static const uint16_t len_base[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const uint8_t len_more[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const uint16_t dist_base[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const uint8_t dist_more[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

int chd_inflate(uint8_t *dst, int size, const uint8_t *src, int len, void *work)
{
  work_t *w = work;
  const uint8_t *in = src, *end = src + len;
  uint8_t *out = dst, *stop = dst + size;
  uint32_t bits = 0;
  int have = 0, last, type;

  do
  {
    NEED(3);
    last = bits & 1;
    type = (bits >> 1) & 3;
    DROP(3);
    if (type == 0)
    {
      DROP(have & 7);
      NEED(32 - 8);                               /* (what is in the buffer goes back) */
      in -= have / 8;
      bits = 0; have = 0;
      int n = in[0] | in[1] << 8;
      in += 4;
      if (n > stop - out || n > end - in) return -1;
      memcpy(out, in, n);
      out += n; in += n;
      continue;
    }
    if (type == 3) return -1;
    if (type == 1)
    {
      memset(w->lens, 8, 144); memset(w->lens + 144, 9, 112); memset(w->lens + 256, 7, 24); memset(w->lens + 280, 8, 8);
      build(w->lit.count, w->lit.symbol, w->lit.fast, 9, w->lens, 288);
      memset(w->lens, 5, 30);
      build(w->dist.count, w->dist.symbol, w->dist.fast, 6, w->lens, 30);
    }
    else
    {
      static const uint8_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
      int nlen, ndist, ncode, i;
      NEED(14);
      nlen = (bits & 31) + 257; ndist = ((bits >> 5) & 31) + 1; ncode = ((bits >> 10) & 15) + 4;
      DROP(14);
      if (nlen > 286 || ndist > 30) return -1;
      memset(w->lens, 0, 19);
      for (i = 0; i < ncode; i++) { NEED(3); w->lens[order[i]] = bits & 7; DROP(3); }
      if (build(w->dist.count, w->dist.symbol, w->dist.fast, 6, w->lens, 19)) return -1;
      for (i = 0; i < nlen + ndist;)
      {
        int s, prev = 0, n;
        NEED(24);
        CODE(s, w->dist, 6);
        if (s < 16) { w->lens[i++] = s; continue; }
        if (s == 16) { if (!i) return -1; prev = w->lens[i - 1]; n = 3 + (bits & 3); DROP(2); }
        else if (s == 17) { n = 3 + (bits & 7); DROP(3); }
        else { n = 11 + (bits & 127); DROP(7); }
        if (i + n > nlen + ndist) return -1;
        while (n--) w->lens[i++] = prev;
      }
      if (build(w->lit.count, w->lit.symbol, w->lit.fast, 9, w->lens, nlen)) return -1;
      if (build(w->dist.count, w->dist.symbol, w->dist.fast, 6, w->lens + nlen, ndist)) return -1;
    }
    for (;;)
    {
      int s, n, d;
      NEED(24);
      CODE(s, w->lit, 9);
      if (s < 256)
      {
        if (out == stop) return -1;
        *out++ = s;
        continue;
      }
      if (s == 256) break;
      if ((s -= 257) >= 29) return -1;
      NEED(5);
      n = len_base[s] + (bits & ((1 << len_more[s]) - 1));
      DROP(len_more[s]);
      NEED(24);
      CODE(s, w->dist, 6);
      if (s >= 30) return -1;
      NEED(13);
      d = dist_base[s] + (bits & ((1 << dist_more[s]) - 1));
      DROP(dist_more[s]);
      if (d > out - dst || n > stop - out) return -1;
      const uint8_t *from = out - d;
      do *out++ = *from++; while (--n);
    }
  } while (!last);
  if (out != stop) return -1;
  in -= have / 8;
  return in <= end ? (int)(in - src) : len;
}
