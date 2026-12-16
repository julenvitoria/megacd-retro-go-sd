/* LZMA for the hunks of a CHD: raw stream, lc 3, lp 0, pb 2, and the output
 * itself is the dictionary. After the LZMA specification (Igor Pavlov, public
 * domain). */
#include "chd_codecs.h"

typedef struct { const uint8_t *in, *end; uint32_t range, code; } rc_t;
#define TOP (1u << 24)
#define NORM() do { if (range < TOP) { range <<= 8; code = code << 8 | (in < end ? *in : 0); in++; } } while (0)
#define BIT_IF0(p) uint32_t pr_ = *(p), bound_ = (range >> 11) * pr_; if (code < bound_) { range = bound_; *(p) = pr_ + ((2048 - pr_) >> 5);
#define BIT_ELSE(p) } else { range -= bound_; code -= bound_; *(p) = pr_ - (pr_ >> 5);
/* a bit of a tree: m = m * 2 + bit */
#define TREE(p, m) do { NORM(); uint16_t *q_ = (p) + (m); BIT_IF0(q_) (m) <<= 1; BIT_ELSE(q_) (m) = (m) << 1 | 1; } } while (0)

enum { IS_MATCH = 0, IS_REP = 192, IS_REP_G0 = 204, IS_REP_G1 = 216, IS_REP_G2 = 228, IS_REP0_LONG = 240,
       POS_SLOT = 432, SPEC_POS = 688, ALIGN = 802, LEN = 818, REP_LEN = 1332, LITERAL = 1846 };
enum { L_CHOICE = 0, L_CHOICE2 = 1, L_LOW = 2, L_MID = 130, L_HIGH = 258 };

int chd_lzma(uint8_t *dst, int size, const uint8_t *src, int len, uint16_t *P)
{
  const uint8_t *in = src, *end = src + len;
  uint8_t *out = dst, *stop = dst + size;
  uint32_t range = 0xFFFFFFFF, code = 0, rep0 = 1, rep1 = 1, rep2 = 1, rep3 = 1;
  unsigned state = 0;

  if (len < 5) return -1;
  for (int i = 0; i < LITERAL + (0x300 << 3); i += 2) *(uint32_t *)(P + i) = 0x04000400;
  for (int i = 0; i < 5; i++) code = code << 8 | *in++;

  while (out < stop)
  {
    unsigned pos = (unsigned)(out - dst), ps = pos & 3;
    uint16_t *p = P + IS_MATCH + (state << 4) + ps;
    NORM();
    BIT_IF0(p)
      uint16_t *lit = P + LITERAL + 0x300 * (pos ? out[-1] >> 5 : 0);
      unsigned m = 1;
      if (state >= 7)
      {
        unsigned match = out[-(int)rep0], offs = 0x100;
        do
        {
          match <<= 1;
          unsigned b = match & offs;
          uint16_t *q = lit + offs + b + m;
          NORM();
          BIT_IF0(q) m <<= 1; offs &= ~b;
          BIT_ELSE(q) m = m << 1 | 1; offs &= b; }
        } while (m < 0x100);
      }
      else
        do { TREE(lit, m); TREE(lit, m); TREE(lit, m); TREE(lit, m); } while (m < 0x100);
      *out++ = m;
      state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
      continue;
    BIT_ELSE(p) }

    uint16_t *L;
    int rep;
    p = P + IS_REP + state;
    NORM();
    {
      BIT_IF0(p)
        rep3 = rep2; rep2 = rep1; rep1 = rep0;
        rep = 0;
        L = P + LEN;
      BIT_ELSE(p)
        rep = 1;
        L = P + REP_LEN;
        if (out == dst) return -1;
        uint16_t *q = P + IS_REP_G0 + state;
        NORM();
        BIT_IF0(q)
          q = P + IS_REP0_LONG + (state << 4) + ps;
          NORM();
          BIT_IF0(q)
            *out = out[-(int)rep0]; out++;
            state = state < 7 ? 9 : 11;
            continue;
          BIT_ELSE(q) }
        BIT_ELSE(q)
          uint32_t d;
          q = P + IS_REP_G1 + state;
          NORM();
          BIT_IF0(q) d = rep1;
          BIT_ELSE(q)
            q = P + IS_REP_G2 + state;
            NORM();
            BIT_IF0(q) d = rep2;
            BIT_ELSE(q) d = rep3; rep3 = rep2; }
            rep2 = rep1;
          }
          rep1 = rep0;
          rep0 = d;
        }
      }
    }

    unsigned n, m = 1;
    NORM();
    {
      uint16_t *q = L + L_CHOICE;
      BIT_IF0(q)
        uint16_t *t = L + L_LOW + (ps << 3);
        TREE(t, m); TREE(t, m); TREE(t, m);
        n = m - 8 + 2;
      BIT_ELSE(q)
        q = L + L_CHOICE2;
        NORM();
        BIT_IF0(q)
          uint16_t *t = L + L_MID + (ps << 3);
          TREE(t, m); TREE(t, m); TREE(t, m);
          n = m - 8 + 10;
        BIT_ELSE(q)
          uint16_t *t = L + L_HIGH;
          do TREE(t, m); while (m < 0x100);
          n = m - 0x100 + 18;
        }
      }
    }

    if (!rep)
    {
      uint16_t *t = P + POS_SLOT + ((n < 6 ? n - 2 : 3) << 6);
      unsigned slot = 1;
      do TREE(t, slot); while (slot < 64);
      slot -= 64;
      if (slot < 4) rep0 = slot;
      else
      {
        int bits = (slot >> 1) - 1;
        rep0 = (2 | (slot & 1)) << bits;
        if (slot < 14)
        {
          uint16_t *s = P + SPEC_POS + rep0 - slot - 1;
          unsigned k = 1;
          for (int i = 0; i < bits; i++)
          {
            uint16_t *q = s + k;
            NORM();
            BIT_IF0(q) k <<= 1; BIT_ELSE(q) k = k << 1 | 1; rep0 += 1u << i; }
          }
        }
        else
        {
          uint32_t d = 0;
          unsigned k = 1;
          for (bits -= 4; bits; bits--)
          {
            NORM();
            range >>= 1;
            uint32_t t1 = (uint32_t)0 - ((code -= range) >> 31);   /* 0: bit 1 */
            code += range & t1;
            d = (d << 1) + t1 + 1;
          }
          rep0 += d << 4;
          for (int i = 0; i < 4; i++)
          {
            uint16_t *q = P + ALIGN + k;
            NORM();
            BIT_IF0(q) k <<= 1; BIT_ELSE(q) k = k << 1 | 1; rep0 += 1u << i; }
          }
          if (rep0 == 0xFFFFFFFF) return -1;      /* (the end mark: too soon) */
        }
      }
      rep0++;
      state = state < 7 ? 7 : 10;
    }
    else
      state = state < 7 ? 8 : 11;

    if (rep0 > (uint32_t)(out - dst) || n > (unsigned)(stop - out)) return -1;
    {
      const uint8_t *from = out - rep0;
      do *out++ = *from++; while (--n);
    }
  }
  return in <= end ? (int)(in - src) : len;
}
