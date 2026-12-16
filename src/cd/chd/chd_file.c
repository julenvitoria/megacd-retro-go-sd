/* The .chd file: header, map and hunks. After MAME's chd.cpp and cdrom code
 * (BSD-3-Clause, Aaron Giles), written again for little memory.
 *
 * The map of a whole disc (12 bytes a hunk, 250000 sectors) does not fit: it
 * is left in the file as it comes, compressed, and walked. A mark every so
 * many hunks says where to begin; hunk after hunk, as a disc is read, it is
 * just the next bits. The map has two parts, how each hunk is kept and its
 * size, so there are two places to read at once: t and d.
 *
 * To go back is dear: up to a step of the map to walk, and the map is at the
 * end of the file, whose every cluster the card's file system goes through
 * from the first one. A game that stops the drive goes back two or three
 * hunks when it starts again (Silpheed's intro: 90 times in 100 seconds, 100
 * ms each), so the last ones are kept as they were found. */
#include <string.h>
#include "chd_codecs.h"
#include "chd_file.h"

#define MARKS 48
#define MAP_BUF 512
#define LAST 16                        /* (a power of two) */
#define EQUAL 8

typedef struct { uint32_t t, d, offset, self; uint16_t again; uint8_t last; } place_t;
typedef struct { place_t at; uint32_t hunk; } walk_t;
typedef struct { uint32_t hunk, where, size : 24; int32_t kind : 8; } found_t;
typedef struct
{
  uint32_t hunks, sectors, bytes, map, meta, step, music, loaded;
  uint32_t codec[4];
  uint8_t length_bits, self_bits;
  uint8_t sym[16], first[9], count[9], base[9];
  walk_t seq, side;                    /* the disc in order; a hunk equal to another one */
  struct { uint8_t *p; uint32_t pos; } buf[2];
  int buf_size;
  place_t marks[MARKS];
  found_t last[LAST], equal[EQUAL];    /* the last hunks in order; the last ones others were equal to */
  uint8_t equal_next;
  uint8_t own[2][MAP_BUF] __attribute__((aligned(4)));
} chd_t;
static chd_t *c;

#define NONE 0xFFFFFFFF
#define TAG(a, b, d, e) ((uint32_t)(a) << 24 | (b) << 16 | (d) << 8 | (e))

static int byte_at(int w, uint32_t pos)
{
  uint32_t block = pos & ~(uint32_t)(c->buf_size - 1);
  if (c->buf[w].pos != block)
  {
    int n = mcd_chd_io(1, block, c->buf[w].p, c->buf_size);
    if (n < 0) n = 0;
    memset(c->buf[w].p + n, 0, c->buf_size - n);
    c->buf[w].pos = block;
  }
  return c->buf[w].p[pos - block];
}

static uint32_t big(int w, uint32_t pos, int n)
{
  uint32_t v = 0;
  while (n--) v = v << 8 | byte_at(w, pos++);
  return v;
}

static uint32_t bits(int w, uint32_t *pos, int n)
{
  uint32_t v = 0;
  while (n)
  {
    int o = *pos & 7, k = 8 - o < n ? 8 - o : n;
    v = v << k | (byte_at(w, c->map + (*pos >> 3)) >> (8 - o - k) & ((1 << k) - 1));
    *pos += k;
    n -= k;
  }
  return v;
}

/* n bits, 24 at most: at once, but for those at the end of a piece */
static inline uint32_t quick(int w, uint32_t pos, int n)
{
  uint32_t o = c->map + (pos >> 3) - c->buf[w].pos;
  if (o > (uint32_t)c->buf_size - 4) return bits(w, &pos, n);
  const uint8_t *p = c->buf[w].p + o;
  return (((uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]) << (pos & 7)) >> (32 - n);
}

static int code(uint32_t *pos)
{
  unsigned v = 0, next = 0;
  int here = c->map + (*pos >> 3) - c->buf[0].pos <= (uint32_t)c->buf_size - 4;
  if (here) next = quick(0, *pos, 8);
  for (int n = 1; n < 9; n++)
  {
    if (here) { v = next >> (8 - n); (*pos)++; }
    else v = v << 1 | bits(0, pos, 1);
    if (v - c->first[n] < c->count[n]) return c->sym[c->base[n] + v - c->first[n]];
  }
  return 4;
}

/* the table of codes, in front of the map */
static int codes(uint32_t *pos)
{
  uint8_t len[16];
  int n = 0, at = 0, start = 0;
  while (n < 16)
  {
    int v = bits(0, pos, 4), times = 1;
    if (v == 1 && (v = bits(0, pos, 4)) != 1) times = bits(0, pos, 4) + 3;
    if (n + times > 16 || v > 8) return -1;
    while (times--) len[n++] = v;
  }
  memset(c->count, 0, sizeof c->count);
  for (int i = 0; i < 16; i++) if (len[i]) c->count[len[i]]++;
  for (int b = 8; b; b--)
  {
    c->first[b] = start;
    if (b > 1 && ((start + c->count[b]) & 1)) return -1;
    start = (start + c->count[b]) >> 1;
    c->base[b] = at;
    for (int i = 0; i < 16; i++) if (len[i] == b) c->sym[at++] = i;
  }
  return 0;
}

enum { RAW = 4, SELF = 5, SMALL = 7, LARGE = 8, SELF_SAME = 9, SELF_NEXT = 10 };

static int kind(place_t *p)
{
  if (p->again) { p->again--; return p->last; }
  int v = code(&p->t);
  if (v == SMALL) p->again = 2 + code(&p->t);
  else if (v == LARGE) { p->again = 2 + 16 + (code(&p->t) << 4); p->again += code(&p->t); }
  else return p->last = v;
  return p->last;
}

/* the next hunk of the map: how it is kept, where (or which hunk it equals), size */
static int next(walk_t *w, uint32_t *where, uint32_t *size)
{
  place_t *p = &w->at;
  int k = kind(p);
  w->hunk++;
  *where = p->offset;
  *size = 0;
  if (k < RAW)
  {
    p->offset += *size = c->length_bits ? quick(1, p->d, c->length_bits) : 0;
    p->d += c->length_bits + 16;       /* (its CRC) */
  }
  else if (k == RAW) { p->offset += *size = c->sectors * 2448; p->d += 16; }
  else if (k == SELF) *where = p->self = bits(1, &p->d, c->self_bits);
  else if (k == SELF_SAME) { k = SELF; *where = p->self; }
  else if (k == SELF_NEXT) { k = SELF; *where = ++p->self; }
  else k = -1;                         /* another file's */
  if (w == &c->seq) c->last[(w->hunk - 1) & (LAST - 1)] = (found_t){ w->hunk - 1, *where, *size, k };
  return k;
}

static void buffers(uint8_t *t, uint8_t *d, int size)
{
  c->buf[0].p = t; c->buf[1].p = d;
  c->buf[0].pos = c->buf[1].pos = NONE;
  c->buf_size = size;
}

static int find(walk_t *w, uint32_t hunk, uint32_t *where, uint32_t *size, uint8_t *work)
{
  uint32_t m = hunk / c->step;
  if (w->hunk > hunk || w->hunk < m * c->step) { w->at = c->marks[m]; w->hunk = m * c->step; }
  if (hunk - w->hunk > 8 * MAP_BUF / 32)
  {
    /* a long way: big pieces of the map, in the room of the hunk, and of them
       only the ones it ends in are kept */
    c->loaded = NONE;
    buffers(work, work + CHD_WORK / 2, CHD_WORK / 2);
    while (w->hunk < hunk) next(w, where, size);
    for (int i = 0; i < 2; i++)
    {
      uint32_t pos = (c->map + ((i ? w->at.d : w->at.t) >> 3)) & ~(uint32_t)(MAP_BUF - 1), o = pos - c->buf[i].pos;
      int here = c->buf[i].pos != NONE && o < CHD_WORK / 2;
      if (here) memcpy(c->own[i], c->buf[i].p + o, MAP_BUF);
      c->buf[i].p = c->own[i];
      c->buf[i].pos = here ? pos : NONE;
    }
    c->buf_size = MAP_BUF;
  }
  while (w->hunk < hunk) next(w, where, size);
  return next(w, where, size);
}

/* a hunk in the order of the disc, or one that another is equal to */
static int look(int equal, uint32_t hunk, uint32_t *where, uint32_t *size, uint8_t *work)
{
  const found_t *f = &c->last[hunk & (LAST - 1)];
  if (f->hunk != hunk)
  {
    if (!equal) return find(&c->seq, hunk, where, size, work);
    for (f = c->equal; f < c->equal + EQUAL && f->hunk != hunk; f++) {}
    if (f == c->equal + EQUAL)
    {
      int k = find(&c->side, hunk, where, size, work);
      c->equal[c->equal_next++ & (EQUAL - 1)] = (found_t){ hunk, *where, *size, k };
      return k;
    }
  }
  *where = f->where;
  *size = f->size;
  return f->kind;
}

int chd_load(uint8_t *work)
{
  uint32_t t = 0, where, size;
  if (!c && !(c = mcd_alloc(sizeof *c))) return CHD_NO_MEMORY;
  c->hunks = 0;
  c->loaded = NONE;
  c->map = 0;
  c->music = NONE;
  buffers(work, work + CHD_WORK / 2, CHD_WORK / 2);
  if (big(0, 0, 4) != TAG('M','C','o','m') || big(0, 4, 4) != TAG('p','r','H','D') || big(0, 12, 4) != 5) return CHD_BAD;
  for (int i = 0; i < 4; i++) c->codec[i] = big(0, 16 + 4 * i, 4);
  uint32_t logical_hi = big(0, 32, 4), logical = big(0, 36, 4), map_hi = big(0, 40, 4), map = big(0, 44, 4);
  uint32_t hunk = big(0, 56, 4);
  c->meta = big(0, 52, 4);
  if (logical_hi || map_hi || !c->codec[0] || big(0, 60, 4) != 2448 || !hunk || hunk % 2448) return CHD_BAD;
  if (hunk > 2 * 2448) return CHD_BIG_HUNKS;
  for (int i = 0; i < 4; i++)          /* (Zstandard, "cdzs", is not here) */
    if (c->codec[i] && c->codec[i] != TAG('c','d','l','z') && c->codec[i] != TAG('c','d','z','l') && c->codec[i] != TAG('c','d','f','l'))
      return CHD_CODEC;
  c->sectors = hunk / 2448;
  c->bytes = c->sectors * 2352;
  uint32_t hunks = (logical + hunk - 1) / hunk;
  if (!hunks) return CHD_BAD;

  uint32_t first = big(0, map + 6, 4);
  c->length_bits = byte_at(0, map + 12);
  c->self_bits = byte_at(0, map + 13);
  if (big(0, map + 4, 2) || c->length_bits > 24 || c->self_bits > 31) return CHD_BAD;
  c->map = map + 16;
  if (codes(&t)) return CHD_BAD;
  c->step = (hunks + MARKS - 1) / MARKS;

  walk_t w = { .at = { .t = t } };
  for (uint32_t h = 0; h < hunks; h++) kind(&w.at);
  w.at = (place_t){ .t = t, .d = w.at.t, .offset = first };
  for (uint32_t h = 0; h < hunks; h++)
  {
    if (h % c->step == 0) c->marks[h / c->step] = w.at;
    if (next(&w, &where, &size) < 0) return CHD_BAD;
  }
  buffers(c->own[0], c->own[1], MAP_BUF);
  c->seq.at = c->side.at = c->marks[0];
  c->seq.hunk = c->side.hunk = 0;
  for (int i = 0; i < LAST; i++) c->last[i].hunk = NONE;
  for (int i = 0; i < EQUAL; i++) c->equal[i].hunk = NONE;
  c->hunks = hunks;
  return CHD_OK;
}

void chd_unload(void) { if (c) c->hunks = 0; }
void chd_music_from(uint32_t sector) { c->music = sector; }
uint32_t chd_hunk_bytes(void) { return c->bytes; }
uint32_t chd_size(void) { return c->hunks * c->bytes; }

int chd_track(int track, char text[256])
{
  uint32_t at = c->meta;
  for (int i = 0; at && i < 1000; i++)
  {
    uint32_t tag = big(0, at, 4), n = big(0, at + 5, 3);
    if ((tag == TAG('C','H','T','2') || tag == TAG('C','H','T','R')) && !track--)
    {
      if (n > 255) n = 255;
      for (uint32_t k = 0; k < n; k++) text[k] = byte_at(0, at + 16 + k);
      text[n] = 0;
      return 1;
    }
    at = big(0, at + 8, 4) ? 0 : big(0, at + 12, 4);
  }
  return 0;
}

/* (their memory, only while they work: on the stack) */
static __attribute__((noinline)) int lzma(uint8_t *out, int size, const uint8_t *in, int n)
{
  uint16_t work[CHD_LZMA_WORK / 2] __attribute__((aligned(4)));
  return chd_lzma(out, size, in, n, work);
}
static __attribute__((noinline)) int inflate(uint8_t *out, int size, const uint8_t *in, int n)
{
  uint32_t work[CHD_INFLATE_WORK / 4];
  return chd_inflate(out, size, in, n, work);
}

/* The hunk is read at the end of work and decoded at its start, over what has
 * been used already. It is always behind: with all of a hunk that did not
 * shrink, 4704 bytes of output, the input is 2900 bytes ahead at least. */
int chd_hunk(uint32_t hunk, uint8_t *work)
{
  uint32_t where, size;
  int k, r = 0, big_endian = 0, music = hunk * c->sectors >= c->music;
  if (hunk >= c->hunks) return -1;
  k = look(0, hunk, &where, &size, work);
  if (k == SELF)
  {
    hunk = where;
    if (hunk != c->loaded) k = look(1, hunk, &where, &size, work);
  }
  if (hunk == c->loaded) return 0;
  c->loaded = NONE;
  if (k < 0 || k > RAW || size > c->sectors * 2448) return -1;

  uint32_t head = where & 511;
  int n = (head + size + 511) & ~511;
  uint8_t *in = work + CHD_WORK - n;
  if (mcd_chd_io(0, where - head, in, n) < (int)(head + size)) return -1;
  in += head;
  if (k == RAW)
  {
    for (uint32_t i = 0; i < c->sectors; i++) memmove(work + 2352 * i, in + 2448 * i, 2352);
    big_endian = 1;
  }
  else if (c->codec[k] == TAG('c','d','f','l')) r = chd_flac(work, c->bytes, in, size, !music);
  else
  {
    /* a byte that says what sectors had a right ECC (not kept: nobody looks at it here), the size */
    int bytes = in[1] << 8 | in[2];
    if (bytes + 3 > (int)size) return -1;
    if (c->codec[k] == TAG('c','d','z','l')) r = inflate(work, c->bytes, in + 3, bytes);
    else if (c->codec[k] == TAG('c','d','l','z')) r = lzma(work, c->bytes, in + 3, bytes);
    else r = -1;
    big_endian = 1;
  }
  if (r < 0) return -1;
  if (music && big_endian)
    for (uint32_t *p = (uint32_t *)work, *e = (uint32_t *)(work + c->bytes); p < e; p++)
      *p = (*p >> 8 & 0x00FF00FF) | (*p & 0x00FF00FF) << 8;
  c->loaded = hunk;
  return 0;
}
