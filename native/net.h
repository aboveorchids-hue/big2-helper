// The network: how good is it to have just made this play? Input: everything one seat knows after its play (its cards
// left, the table, the cards not seen, what each other seat has played and passed on), as a list of which of NIN yes/no
// features hold; output: the points it wins or loses on average from there (as scored by the game, the house's share
// taken off) and how often it goes out first. The best play is the one whose result is best.
// Shared by training (native) and the page (WebAssembly).
#pragma once
#include "big2.h"

// ---- features ----
enum {
  F_HC = 0,                 // your cards left (52)
  F_HR = F_HC + 52,         // how many of each rank left (13 x 1..4)
  F_HWIN = F_HR + 52,       // straights your cards left can still make (10)
  F_HSF = F_HWIN + 10,      // straight flushes (10 x 4)
  F_STEPS = F_HSF + 40,     // fewest plays to empty the hand left (0..13)
  F_NCTRL = F_STEPS + 14,   // how many of those plays someone could beat (0..13)
  F_WEAK = F_NCTRL + 14,    // how low those plays are (16 steps)
  F_TOPC = F_WEAK + 16,     // your 5 highest cards: unseen cards above each (8 steps)
  F_TOPP = F_TOPC + 40,     // your 3 highest pairs: unseen ranks with a pair above each (6 steps)
  F_LOWC = F_TOPP + 18,     // your 4 lowest cards: unseen cards below each (10 steps)
  F_MYN = F_LOWC + 40,      // cards left (0..13)
  F_PEN = F_MYN + 14,       // what losing now would cost (12 steps)
  F_TT = F_PEN + 12,        // the play on the table: its kind (0: none, someone leads)
  F_TK = F_TT + 8,          // which one: single 52, pair 52, straight 40, full house 13, quads 13, straight flush 40
  F_TB = F_TK + 210,        // how easily it is beaten: single 8 steps, pair 6 steps, five cards 2
  F_OWN = F_TB + 16,        // whose play it is, or who leads (seat after you: 0 you, 1 next, 2, 3)
  F_NEXT = F_OWN + 4,       // who plays next
  F_PASSED = F_NEXT + 4,    // which of the others are out of this round
  F_NEXTN = F_PASSED + 3,   // cards of the one who plays next (0..13)
  F_U = F_NEXTN + 14,       // the cards not seen (52)
  F_UR = F_U + 52,          // how many of each rank not seen (13 x 1..4)
  F_OC = F_UR + 52,         // cards each of the others played (3 x 52)
  F_ON = F_OC + 156,        // cards each of the others has left (3 x 0..13)
  F_OPS = F_ON + 42,        // the lowest play of each kind each of the others passed on (3 x (13 + 13 + 10 + 13) ranks)
  F_OSP = F_OPS + 147,      // ranks each of the others played as a single, as a pair (3 x 26)
  F_OF = F_OSP + 78,        // five-card plays each of the others made (3 x 0..2)
  F_SWAP = F_OF + 9,        // a swap game or not (2)
  F_FIRST = F_SWAP + 2,     // the opening play
  F_MINN = F_FIRST + 1,     // the fewest cards any of the others has (0..13)
  F_SPL = F_MINN + 14,      // your cards left as the fewest plays: its singles (13 ranks), pairs (13), straights (10), full houses (13), quads (13), straight flushes (10)
  F_LSN = F_SPL + 72,       // how many singles that split has (0..7+)
  F_LSB = F_LSN + 8,        // its 4 lowest singles: unseen cards above each (8 steps)
  F_UWIN = F_LSB + 32,      // straights the cards not seen can still make (10)
  F_UTRI = F_UWIN + 10,     // how many ranks have 3 or more not seen (0..5+)
  NIN1 = F_UTRI + 6,        // (networks trained before the next ones were added know only those above)
  F_SKIP = NIN1,            // ranks each of the others passed over when beating a single, a pair (3 x 26)
  F_LEAD = F_SKIP + 78,     // the last single, the last pair each of them led with (3 x 26)
  F_O5 = F_LEAD + 78,       // ranks in the five-card plays each of them made (3 x 13)
  NIN = F_O5 + 39,
  NKN = 21,                 // what is known of how each of the others plays, from the hands before: so many numbers each,
  NINK = NIN + 3 * NKN      // not yes or no but how much (0: nothing known; search.h knowOf); networks before knew no such thing
};
#define MAXF 256
static inline int bucketUp(int n) { return n <= 4 ? n : n <= 6 ? 5 : n <= 9 ? 6 : 7; }      // 0 1 2 3 4 5-6 7-9 10+
static inline int bucketLow(int n) { return n <= 5 ? n : n <= 8 ? 6 : n <= 12 ? 7 : n <= 20 ? 8 : 9; }
// ranks with two cards or more (bit 4r), as a mask of bit 4r
static inline u64 pairRanks(u64 U) {
  const u64 M = 0x1111111111111ull;
  const u64 a = U & M, b = (U >> 1) & M, c = (U >> 2) & M, d = (U >> 3) & M;
  return (a & b) | (c & d) | ((a | b) & (c | d));
}

// what does not depend on the play: hand H still whole (nin: how many features the network knows)
static inline int stateFeats(const Game& g, int p, u16* f, int nin = NIN) {
  int n = 0; const u64 H = g.hand[p], U = ALL52 & ~H & ~g.played;
  for (u64 x = U; x; x &= x - 1) f[n++] = (u16)(F_U + lowBit(x));
  int mn = 99;
  for (u64 x = countsKey(U); x; ) { const int r = lowBit(x) >> 2, k = (int)(x >> (4 * r)) & 15; f[n++] = (u16)(F_UR + r * 4 + k - 1); x &= ~(15ull << (4 * r)); }
  for (int j = 0; j < 3; j++) {
    const int q = (p + 1 + j) & 3;
    for (u64 x = g.by[q]; x; x &= x - 1) f[n++] = (u16)(F_OC + j * 52 + lowBit(x));
    const int nq = cnt(g, q); if (nq < mn) mn = nq;
    f[n++] = (u16)(F_ON + j * 14 + nq);
    const int b = F_OPS + j * 49;
    if (g.pSingle[q] < 99) f[n++] = (u16)(b + (g.pSingle[q] >> 2));
    if (g.pPair[q] < 99) f[n++] = (u16)(b + 13 + (g.pPair[q] >> 2));
    if (g.pStraight[q] < 99) f[n++] = (u16)(b + 26 + (g.pStraight[q] >> 2));
    if (g.pFull[q] < 99) f[n++] = (u16)(b + 36 + g.pFull[q]);
    for (int x = g.singles[q]; x; x &= x - 1) f[n++] = (u16)(F_OSP + j * 26 + __builtin_ctz(x));
    for (int x = g.pairs[q]; x; x &= x - 1) f[n++] = (u16)(F_OSP + j * 26 + 13 + __builtin_ctz(x));
    f[n++] = (u16)(F_OF + j * 3 + (g.fives[q] > 2 ? 2 : g.fives[q]));
  }
  f[n++] = (u16)(F_SWAP + (g.swap ? 1 : 0));
  if (g.first) f[n++] = F_FIRST;
  f[n++] = (u16)(F_MINN + mn);
  u64 any = U | (U >> 1); any |= any >> 2; any &= 0x1111111111111ull;
  for (int o = 0; o < 10; o++) if ((any & WINBITS[o]) == WINBITS[o]) f[n++] = (u16)(F_UWIN + o);
  { const u64 k = countsKey(U), M = 0x1111111111111ull; const int t = pc64(((k >> 2) & M) | ((k >> 1) & k & M)); f[n++] = (u16)(F_UTRI + (t > 5 ? 5 : t)); }
  if (nin > NIN1) for (int j = 0; j < 3; j++) {
    const int q = (p + 1 + j) & 3;
    for (int x = g.skipS[q]; x; x &= x - 1) f[n++] = (u16)(F_SKIP + j * 26 + __builtin_ctz(x));
    for (int x = g.skipP[q]; x; x &= x - 1) f[n++] = (u16)(F_SKIP + j * 26 + 13 + __builtin_ctz(x));
    if (g.leadS[q] < 13) f[n++] = (u16)(F_LEAD + j * 26 + g.leadS[q]);
    if (g.leadP[q] < 13) f[n++] = (u16)(F_LEAD + j * 26 + 13 + g.leadP[q]);
    for (int x = g.fiveR[q]; x; x &= x - 1) f[n++] = (u16)(F_O5 + j * 13 + __builtin_ctz(x));
  }
  return n;
}
// your cards (left after play m)
static inline int handFeats(u64 H2, u16* f) {
  int n = 0;
  for (u64 x = H2; x; x &= x - 1) f[n++] = (u16)(F_HC + lowBit(x));
  for (u64 x = countsKey(H2); x; ) { const int r = lowBit(x) >> 2, k = (int)(x >> (4 * r)) & 15; f[n++] = (u16)(F_HR + r * 4 + k - 1); x &= ~(15ull << (4 * r)); }
  return n;
}
// the rest of what depends on play m by seat p (except handFeats)
static inline int playFeats(const Game& g, int p, const Combo& m, u16* f) {
  int n = 0;
  const u64 H = g.hand[p], H2 = H & ~m.set, U = ALL52 & ~H & ~g.played;
  const int n2 = pc64(H2);
  if (n2 >= 5) {
    u64 any = H2 | (H2 >> 1); any |= any >> 2; any &= 0x1111111111111ull;
    for (int o = 0; o < 10; o++) {
      const u64 w = WINBITS[o];
      if ((any & w) != w) continue;
      f[n++] = (u16)(F_HWIN + o);
      for (int s = 0; s < 4; s++) if (((H2 >> s) & w) == w) f[n++] = (u16)(F_HSF + o * 4 + s);
    }
  }
  const Split sp = splitHand(H2);
  f[n++] = (u16)(F_STEPS + sp.steps);
  // the split's plays, and how many of them someone could beat
  {
    int nc = 0, ns = 0; u64 rest = H2; const int hU = U ? highBit(U) : -1; int topPair = -1;
    for (int r = hU >> 2; r >= 0; r--) { const int k = nib(U, r); if (PC4[k] >= 2) { topPair = r * 4 + MSB4[k]; break; } }
    for (int i = 0; i < sp.nf; i++) {
      const Combo c = pieceFive(rest, sp.f[i]); rest &= ~c.set; if (beatableBy(c, U)) nc++;
      f[n++] = (u16)(F_SPL + (c.type == T_STRAIGHT ? 26 + (c.key >> 2) : c.type == T_FULL ? 36 + c.key : c.type == T_QUADS ? 49 + c.key : 62 + (c.key >> 2)));
    }
    while (rest) {
      const int r = lowBit(rest) >> 2; int k = nib(rest, r); rest &= ~(15ull << (4 * r));
      if (PC4[k] >= 2) f[n++] = (u16)(F_SPL + 13 + r);
      while (PC4[k] >= 2) { const int a = CTZ4[k], b = CTZ4[k & ~(1 << a)]; k &= ~((1 << a) | (1 << b)); if (topPair > r * 4 + b) nc++; }
      if (k) { const int c = r * 4 + CTZ4[k]; f[n++] = (u16)(F_SPL + r); if (hU > c) nc++; if (ns < 4) f[n++] = (u16)(F_LSB + ns * 8 + bucketUp(pc64(U >> c))); ns++; }
    }
    f[n++] = (u16)(F_NCTRL + nc); f[n++] = (u16)(F_LSN + (ns > 7 ? 7 : ns));
  }
  { int w = sp.weak / 12; f[n++] = (u16)(F_WEAK + (w > 15 ? 15 : w)); }
  u64 x = H2;
  for (int i = 0; i < 5 && x; i++) { const int c = highBit(x); x &= ~(1ull << c); f[n++] = (u16)(F_TOPC + i * 8 + bucketUp(pc64(U >> c))); }   // (U never holds c itself)
  const u64 up = pairRanks(U); u64 hp = pairRanks(H2);
  for (int i = 0; i < 3 && hp; i++) {
    const int r4 = highBit(hp); hp &= ~(1ull << r4);
    const int k = pc64(up >> r4 >> 1);
    f[n++] = (u16)(F_TOPP + i * 6 + (k > 5 ? 5 : k));
  }
  x = H2;
  for (int i = 0; i < 4 && x; i++) { const int c = lowBit(x); x &= x - 1; f[n++] = (u16)(F_LOWC + i * 10 + bucketLow(pc64(U & ((1ull << c) - 1)))); }
  f[n++] = (u16)(F_MYN + n2);
  { const int lp = loserPoints(H2); int b = 0; while (b < 11 && lp > (b < 8 ? b * 2 : b == 8 ? 20 : b == 9 ? 32 : 64)) b++; f[n++] = (u16)(F_PEN + b); }
  // the table after the play
  int passed = g.passed, owner; Combo t = g.last;
  if (m.type == T_PASS) { passed |= 1 << p; owner = g.lastP; } else { t = m; owner = p; }
  int next = -1;
  for (int k = 1; k <= 4; k++) { const int q = (p + k) & 3; if (q == owner) { t = PASS(); passed = 0; next = q; break; } if (!(passed >> q & 1)) { next = q; break; } }
  if (!n2) next = p;
  f[n++] = (u16)(F_TT + t.type);
  switch (t.type) {
    case T_SINGLE: f[n++] = (u16)(F_TK + t.key); f[n++] = (u16)(F_TB + bucketUp(pc64(U >> t.key >> 1))); break;
    case T_PAIR: { f[n++] = (u16)(F_TK + 52 + t.key); const int k = pc64(up >> (4 * (t.key >> 2)) >> 1); f[n++] = (u16)(F_TB + 8 + (k > 5 ? 5 : k)); break; }
    case T_STRAIGHT: f[n++] = (u16)(F_TK + 104 + t.key); f[n++] = (u16)(F_TB + 14 + (beatableBy(t, U) ? 1 : 0)); break;
    case T_FULL: f[n++] = (u16)(F_TK + 144 + t.key); f[n++] = (u16)(F_TB + 14 + (beatableBy(t, U) ? 1 : 0)); break;
    case T_QUADS: f[n++] = (u16)(F_TK + 157 + t.key); f[n++] = (u16)(F_TB + 14 + (beatableBy(t, U) ? 1 : 0)); break;
    case T_SF: f[n++] = (u16)(F_TK + 170 + t.key); break;
    default: break;
  }
  f[n++] = (u16)(F_OWN + ((owner - p) & 3));
  f[n++] = (u16)(F_NEXT + ((next - p) & 3));
  for (int j = 0; j < 3; j++) if (passed >> ((p + 1 + j) & 3) & 1) f[n++] = (u16)(F_PASSED + j);
  if (next != p) f[n++] = (u16)(F_NEXTN + cnt(g, next));
  return n;
}

// ---- the network: features -> w1 -> w2 -> w3 -> 2 (points / PT, win as log-odds), max(0, x) in between ----
#define PT 16.0f
#define NOUT 2
#if defined(__AVX512F__)
#define VB 64
#elif defined(__AVX2__)
#define VB 32
#else
#define VB 16
#endif
#if defined(__AVX512F__)
#include <immintrin.h>
#endif
typedef float vf __attribute__((vector_size(VB), aligned(VB)));
enum { VL = VB / 4 };
// (native, on a processor that adds half-precision numbers: the first two layers, nearly all of the work, kept in those too,
// right after the network's own numbers: half as much to read, twice as many added at once. netHalf puts them there and
// marks it)
#if defined(__AVX512FP16__) && !defined(B2_NOHALF)
#define B2_HALF 1
typedef _Float16 hf;
#define NETMARK 12345.f
#endif
// (the page, WebAssembly: those two layers in whole numbers of 16 bits instead, in place of the ordinary ones: again half as
// much to read and twice as many added at once. A, a and the sums in units of 1/SHA, B in units of 1/SHB. B2_SHORT natively:
// the same numbers and the same results, for tests)
#if defined(__wasm_simd128__) && !defined(B2_SHORT)
#define B2_SHORT 1
#endif
#ifdef B2_SHORT
typedef i16 sh;
#define SHA 1024
#define SHB 32768
#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
typedef v128_t vs;
static inline vs sAll(int x) { return wasm_i16x8_splat((i16)x); }
static inline vs sAdd(vs a, vs b) { return wasm_i16x8_add(a, b); }
static inline vs sSub(vs a, vs b) { return wasm_i16x8_sub(a, b); }
static inline vs sAddCut(vs a, vs b) { return wasm_i16x8_add_sat(a, b); }     // (32767 at most, -32768 at least)
static inline vs sMul(vs a, vs b) { return wasm_i16x8_q15mulr_sat(a, b); }    // a b / 32768, to the nearest
static inline int sAbove0(vs a) { return (int)wasm_i16x8_bitmask(wasm_i16x8_gt(a, wasm_i16x8_splat(0))); }
static inline vs sWideLo(vs a) { return wasm_i32x4_extend_low_i16x8(a); }     // the first four, the last four in 32 bits
static inline vs sWideHi(vs a) { return wasm_i32x4_extend_high_i16x8(a); }
static inline vs sAdd32(vs a, vs b) { return wasm_i32x4_add(a, b); }
#else
#include <immintrin.h>
typedef __m128i vs;
static inline vs sAll(int x) { return _mm_set1_epi16((i16)x); }
static inline vs sAdd(vs a, vs b) { return _mm_add_epi16(a, b); }
static inline vs sSub(vs a, vs b) { return _mm_sub_epi16(a, b); }
static inline vs sAddCut(vs a, vs b) { return _mm_adds_epi16(a, b); }
static inline vs sMul(vs a, vs b) { return _mm_mulhrs_epi16(a, b); }
static inline int sAbove0(vs a) { return _mm_movemask_epi8(_mm_packs_epi16(_mm_cmpgt_epi16(a, _mm_setzero_si128()), _mm_setzero_si128())); }
static inline vs sWideLo(vs a) { return _mm_cvtepi16_epi32(a); }
static inline vs sWideHi(vs a) { return _mm_cvtepi16_epi32(_mm_srli_si128(a, 8)); }
static inline vs sAdd32(vs a, vs b) { return _mm_add_epi32(a, b); }
#endif
enum { SL = 8 };
#endif
struct Net {
  int nin, w1, w2, w3; float *A, *a, *B, *b, *C, *c, *D, *d;   // A: NIN x w1, B: w1 x w2, C: w2 x w3, D: NOUT x w3
#ifdef B2_HALF
  const hf* H;                                                 // A, a, B and b in half precision, or 0
#endif
#ifdef B2_SHORT
  const sh* Q;                                                 // A, a, B in whole numbers, or 0
#endif
};
static inline size_t netSize(int nin, int w1, int w2, int w3) { return (size_t)nin * w1 + w1 + (size_t)w2 * w1 + w2 + (size_t)w3 * w2 + w3 + (size_t)NOUT * w3 + 16; }
static inline void netBind(Net& n, float* m, int nin, int w1, int w2, int w3) {   // (m aligned to VB; w1, w2, w3 multiples of 16)
  n.nin = nin; n.w1 = w1; n.w2 = w2; n.w3 = w3;
  n.A = m; m += (size_t)nin * w1; n.a = m; m += w1; n.B = m; m += (size_t)w2 * w1; n.b = m; m += w2;
  n.C = m; m += (size_t)w3 * w2; n.c = m; m += w3; n.D = m; m += (size_t)NOUT * w3; n.d = m;
#ifdef B2_HALF
  n.H = w1 % 512 == 0 && w2 % 32 == 0 && m[15] == NETMARK ? (const hf*)(m + 16) : 0;
#endif
#ifdef B2_SHORT
  n.Q = 0;
#endif
}
#ifdef B2_SHORT
static inline float ofHalf(u16 h) {   // a half-precision number (net.bin's are) as an ordinary one
  const int e = h >> 10 & 31, m = h & 1023; union { u32 i; float f; } x; if (e) x.i = (u32)(e + 112) << 23 | (u32)m << 13; else x.f = m / 16777216.f;
  return h & 0x8000 ? -x.f : x.f;
}
static inline size_t restSize(int w2, int w3) { return w2 + (size_t)w3 * w2 + w3 + (size_t)NOUT * w3 + 16; }
// the network as net.bin has it (h: netSize numbers, aligned to VB; w1, w2 multiples of 64) made ready to run: the first two
// layers become whole numbers right there, the rest ordinary ones in m (restSize)
static inline void netShort(Net& n, u16* h, float* m, int nin, int w1, int w2, int w3) {
  n.nin = nin; n.w1 = w1; n.w2 = w2; n.w3 = w3; n.A = n.a = n.B = 0; sh* q = (sh*)h; n.Q = q; const size_t k = ((size_t)nin + 1) * w1, e = k + (size_t)w1 * w2;
  for (size_t i = 0; i < e; i++) { const float x = ofHalf(h[i]) * (i < k ? SHA : SHB); q[i] = (sh)(x > 32767 ? 32767 : x < -32767 ? -32767 : x < 0 ? (int)(x - 0.5f) : (int)(x + 0.5f)); }
  for (size_t i = 0; i < restSize(w2, w3); i++) m[i] = ofHalf(h[e + i]);
  n.b = m; m += w2; n.C = m; m += (size_t)w3 * w2; n.c = m; m += w3; n.D = m; m += (size_t)NOUT * w3; n.d = m;
}
#endif
#ifdef B2_HALF
static inline size_t halfSize(int nin, int w1, int w2) { return ((size_t)nin + 1) * w1 + (size_t)w2 * w1 + w2; }   // (so many: half as many floats' room to be kept after the netSize)
static inline void toHalf(const float* x, hf* y, size_t n) { for (size_t i = 0; i < n; i += 16) _mm256_store_ph(y + i, _mm512_cvtxps_ph(_mm512_load_ps(x + i))); }
static inline void fromHalf(const hf* x, float* y, int n) { for (int i = 0; i < n; i += 16) _mm512_store_ps(y + i, _mm512_cvtxph_ps(_mm256_load_ph(x + i))); }
// (from, to: only these of the numbers, multiples of 16)
static inline void netHalf(float* m, int nin, int w1, int w2, int w3, size_t from = 0, size_t to = ~(size_t)0) {
  const size_t n = halfSize(nin, w1, w2), k = netSize(nin, w1, w2, w3); if (to > n) to = n;
  if (from < to) toHalf(m + from, (hf*)(m + k) + from, to - from);
  if (!from) m[k - 1] = NETMARK;
}
#endif
static inline void vadd(float* x, const float* y, int n) { vf* X = (vf*)x; const vf* Y = (const vf*)y; for (int i = 0; i < n / VL; i++) X[i] += Y[i]; }
static inline void vsub(float* x, const float* y, int n) { vf* X = (vf*)x; const vf* Y = (const vf*)y; for (int i = 0; i < n / VL; i++) X[i] -= Y[i]; }
#if defined(__AVX512F__)
static inline float hsum(vf v) { return _mm512_reduce_add_ps((__m512)v); }
#else
static inline float hsum(vf v) { float s = 0; for (int i = 0; i < VL; i++) s += v[i]; return s; }
#endif
static inline float vdot(const float* x, const float* y, int n) {
  const vf* X = (const vf*)x; const vf* Y = (const vf*)y; vf s0 = {}, s1 = {}; int i = 0, k = n / VL;
  for (; i + 1 < k; i += 2) { s0 += X[i] * Y[i]; s1 += X[i + 1] * Y[i + 1]; }
  if (i < k) s0 += X[i] * Y[i];
  return hsum(s0 + s1);
}
static inline void vrelu(float* x, int n) { vf* X = (vf*)x; const vf z = {}; for (int i = 0; i < n / VL; i++) X[i] = X[i] > z ? X[i] : z; }
#define MAXW 2048
// which of x[0..n) are more than 0, found without a branch each (ix: room for 16 more); how many
static inline int above0(const float* x, int n, u16* ix) {
  int c = 0;
#if defined(__AVX512F__) && defined(__AVX512VBMI2__) && defined(__AVX512BW__)
  for (int i = 0; i < n; i += 16) {
    const __mmask16 mk = _mm512_cmp_ps_mask(_mm512_load_ps(x + i), _mm512_setzero_ps(), _CMP_GT_OQ);
    _mm256_storeu_epi16(ix + c, _mm256_maskz_compress_epi16(mk, _mm256_add_epi16(_mm256_set1_epi16((short)i), _mm256_setr_epi16(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)))); c += __builtin_popcount(mk);
  }
#else
  for (int i = 0; i < n; i++) { ix[c] = (u16)i; c += x[i] > 0; }
#endif
  return c;
}
// out = bias + the rows of M (n x m) times x, leaving out the rows where x is 0 or less, then max(0, out)
static inline void layer(const float* M, const float* bias, const float* x, int n, int m, float* out) {
  vf h[MAXW / VL]; const vf* b = (const vf*)bias; const int k = m / VL;
  for (int j = 0; j < k; j++) h[j] = b[j];
  u16 ix[MAXW + 16]; const int c = above0(x, n, ix);   // (then four rows at a time)
  int i = 0;
  for (; i + 3 < c; i += 4) {
    const vf *R0 = (const vf*)(M + (size_t)ix[i] * m), *R1 = (const vf*)(M + (size_t)ix[i + 1] * m), *R2 = (const vf*)(M + (size_t)ix[i + 2] * m), *R3 = (const vf*)(M + (size_t)ix[i + 3] * m);
    const vf t0 = x[ix[i]] - (vf){}, t1 = x[ix[i + 1]] - (vf){}, t2 = x[ix[i + 2]] - (vf){}, t3 = x[ix[i + 3]] - (vf){};
    for (int j = 0; j < k; j++) h[j] += (t0 * R0[j] + t1 * R1[j]) + (t2 * R2[j] + t3 * R3[j]);
  }
  for (; i < c; i++) { const vf* R = (const vf*)(M + (size_t)ix[i] * m); const vf t = x[ix[i]] - (vf){}; for (int j = 0; j < k; j++) h[j] += t * R[j]; }
  const vf z = {}; vf* o = (vf*)out; for (int j = 0; j < k; j++) o[j] = h[j] > z ? h[j] : z;
}
// from the first layer's sums (x: w1 numbers) to the two results
static inline void netTop(const Net& N, const float* x, float* out) {
  alignas(VB) float h2[MAXW], h3[MAXW];
  layer(N.B, N.b, x, N.w1, N.w2, h2);
  layer(N.C, N.c, h2, N.w2, N.w3, h3);
  for (int i = 0; i < NOUT; i++) out[i] = vdot(N.D + (size_t)i * N.w3, h3, N.w3) + N.d[i];
}
// acc += the rows of A named in f (and -= those in g), a few registers' worth of columns at a time
static inline void netSum(const Net& N, float* acc, const u16* f, int n, const u16* g = 0, int m = 0) {
  const int w = N.w1, BL = 8 * VL;
  for (int at = 0; at < w; at += BL) {
    vf* X = (vf*)(acc + at); vf a = X[0], b = X[1], c = X[2], d = X[3];
    if (w - at >= BL) {
      vf e = X[4], h = X[5], j = X[6], k = X[7];
      for (int i = 0; i < n; i++) {
        const vf* Y = (const vf*)(N.A + (size_t)f[i] * w + at);
        if (i + 6 < n) { const char* q = (const char*)(N.A + (size_t)f[i + 6] * w + at); for (int z = 0; z < BL * 4; z += 64) __builtin_prefetch(q + z); }
        a += Y[0]; b += Y[1]; c += Y[2]; d += Y[3]; e += Y[4]; h += Y[5]; j += Y[6]; k += Y[7];
      }
      for (int i = 0; i < m; i++) { const vf* Y = (const vf*)(N.A + (size_t)g[i] * w + at); a -= Y[0]; b -= Y[1]; c -= Y[2]; d -= Y[3]; e -= Y[4]; h -= Y[5]; j -= Y[6]; k -= Y[7]; }
      X[4] = e; X[5] = h; X[6] = j; X[7] = k;
    } else {   // (w a multiple of 4 vectors)
      for (int i = 0; i < n; i++) { const vf* Y = (const vf*)(N.A + (size_t)f[i] * w + at); a += Y[0]; b += Y[1]; c += Y[2]; d += Y[3]; }
      for (int i = 0; i < m; i++) { const vf* Y = (const vf*)(N.A + (size_t)g[i] * w + at); a -= Y[0]; b -= Y[1]; c -= Y[2]; d -= Y[3]; }
    }
    X[0] = a; X[1] = b; X[2] = c; X[3] = d;
  }
}

// the first layer's sums, in ordinary numbers and in half precision: where they start, more added, the rest of the way
static inline void netFirst(const Net& N, float* x) { __builtin_memcpy(x, N.a, sizeof(float) * N.w1); }
static inline void netMore(const Net& N, float* x, const float* off) { vadd(x, off, N.w1); }
#ifdef B2_HALF
static inline void netFirst(const Net& N, hf* x) { __builtin_memcpy(x, N.H + (size_t)N.nin * N.w1, sizeof(hf) * N.w1); }
static inline void netMore(const Net& N, hf* x, const float* off) { for (int i = 0; i < N.w1; i += 16) _mm256_store_ph(x + i, _mm256_add_ph(_mm256_load_ph(x + i), _mm512_cvtxps_ph(_mm512_load_ps(off + i)))); }
static inline void netTop(const Net& N, const hf* x, float* out) {
  alignas(64) float h2[MAXW], h3[MAXW]; const hf *M = N.H + ((size_t)N.nin + 1) * N.w1, *b = M + (size_t)N.w2 * N.w1; const int k = N.w2 / 32;
  __m512h h[MAXW / 32]; for (int j = 0; j < k; j++) h[j] = _mm512_load_ph(b + 32 * j);
  u16 ix[MAXW + 32]; int c = 0;
  { __m512i at = _mm512_set_epi16(31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0); const __m512i up = _mm512_set1_epi16(32);
    for (int i = 0; i < N.w1; i += 32) { const __mmask32 mk = _mm512_cmp_ph_mask(_mm512_load_ph(x + i), _mm512_setzero_ph(), _CMP_GT_OQ); _mm512_storeu_si512(ix + c, _mm512_maskz_compress_epi16(mk, at)); c += __builtin_popcount(mk); at = _mm512_add_epi16(at, up); } }
  int i = 0;
  for (; i + 3 < c; i += 4) {
    const hf *R0 = M + (size_t)ix[i] * N.w2, *R1 = M + (size_t)ix[i + 1] * N.w2, *R2 = M + (size_t)ix[i + 2] * N.w2, *R3 = M + (size_t)ix[i + 3] * N.w2;
    const __m512h t0 = _mm512_set1_ph(x[ix[i]]), t1 = _mm512_set1_ph(x[ix[i + 1]]), t2 = _mm512_set1_ph(x[ix[i + 2]]), t3 = _mm512_set1_ph(x[ix[i + 3]]);
    for (int j = 0; j < k; j++) h[j] = _mm512_add_ph(h[j], _mm512_add_ph(_mm512_fmadd_ph(t0, _mm512_load_ph(R0 + 32 * j), _mm512_mul_ph(t1, _mm512_load_ph(R1 + 32 * j))), _mm512_fmadd_ph(t2, _mm512_load_ph(R2 + 32 * j), _mm512_mul_ph(t3, _mm512_load_ph(R3 + 32 * j)))));
  }
  for (; i < c; i++) for (int j = 0; j < k; j++) h[j] = _mm512_fmadd_ph(_mm512_set1_ph(x[ix[i]]), _mm512_load_ph(M + (size_t)ix[i] * N.w2 + 32 * j), h[j]);
  for (int j = 0; j < k; j++) { const __m512h y = _mm512_max_ph(h[j], _mm512_setzero_ph()); _mm512_store_ps(h2 + 32 * j, _mm512_cvtxph_ps(_mm512_castph512_ph256(y))); _mm512_store_ps(h2 + 32 * j + 16, _mm512_cvtxph_ps(_mm256_castpd_ph(_mm512_extractf64x4_pd(_mm512_castph_pd(y), 1)))); }
  layer(N.C, N.c, h2, N.w2, N.w3, h3);
  for (int z = 0; z < NOUT; z++) out[z] = vdot(N.D + (size_t)z * N.w3, h3, N.w3) + N.d[z];
}
static inline void netSum(const Net& N, hf* acc, const u16* f, int n, const u16* g = 0, int m = 0) {
  const int w = N.w1;
  for (int at = 0; at < w; at += 512) {
    __m512h v[16];
#pragma GCC unroll 16
    for (int k = 0; k < 16; k++) v[k] = _mm512_load_ph(acc + at + 32 * k);
    for (int i = 0; i < n; i++) {
      const hf* Y = N.H + (size_t)f[i] * w + at;
      if (i + 6 < n) { const char* q = (const char*)(N.H + (size_t)f[i + 6] * w + at); for (int z = 0; z < 1024; z += 64) __builtin_prefetch(q + z); }
#pragma GCC unroll 16
      for (int k = 0; k < 16; k++) v[k] = _mm512_add_ph(v[k], _mm512_load_ph(Y + 32 * k));
    }
    for (int i = 0; i < m; i++) {
      const hf* Y = N.H + (size_t)g[i] * w + at;
#pragma GCC unroll 16
      for (int k = 0; k < 16; k++) v[k] = _mm512_sub_ph(v[k], _mm512_load_ph(Y + 32 * k));
    }
#pragma GCC unroll 16
    for (int k = 0; k < 16; k++) _mm512_store_ph(acc + at + 32 * k, v[k]);
  }
}
#endif

#ifdef B2_SHORT
static inline void netFirst(const Net& N, sh* x) { __builtin_memcpy(x, N.Q + (size_t)N.nin * N.w1, sizeof(sh) * N.w1); }
static inline void netMore(const Net& N, sh* x, const float* off) { for (int i = 0; i < N.w1; i++) x[i] = (sh)(x[i] + (int)(off[i] * SHA + (off[i] < 0 ? -0.5f : 0.5f))); }
static inline void netSum(const Net& N, sh* acc, const u16* f, int n, const u16* g = 0, int m = 0) {
  const int w = N.w1;
  for (int at = 0; at < w; at += 8 * SL) {
    vs* X = (vs*)(acc + at); vs a = X[0], b = X[1], c = X[2], d = X[3], e = X[4], h = X[5], j = X[6], k = X[7];
    for (int i = 0; i < n; i++) { const vs* Y = (const vs*)(N.Q + (size_t)f[i] * w + at); a = sAdd(a, Y[0]); b = sAdd(b, Y[1]); c = sAdd(c, Y[2]); d = sAdd(d, Y[3]); e = sAdd(e, Y[4]); h = sAdd(h, Y[5]); j = sAdd(j, Y[6]); k = sAdd(k, Y[7]); }
    for (int i = 0; i < m; i++) { const vs* Y = (const vs*)(N.Q + (size_t)g[i] * w + at); a = sSub(a, Y[0]); b = sSub(b, Y[1]); c = sSub(c, Y[2]); d = sSub(d, Y[3]); e = sSub(e, Y[4]); h = sSub(h, Y[5]); j = sSub(j, Y[6]); k = sSub(k, Y[7]); }
    X[0] = a; X[1] = b; X[2] = c; X[3] = d; X[4] = e; X[5] = h; X[6] = j; X[7] = k;
  }
}
// for each set of eight: which of them, how many
struct Picks { u16 at[256][8]; u8 n[256]; constexpr Picks() : at(), n() { for (int m = 0; m < 256; m++) for (int b = 0; b < 8; b++) if (m >> b & 1) at[m][n[m]++] = (u16)b; } };
alignas(16) static constexpr Picks PICKS;
static inline void netTop(const Net& N, const sh* x, float* out) {
  alignas(VB) float h2[MAXW], h3[MAXW]; alignas(16) int t[MAXW]; alignas(16) u16 ix[MAXW + 8]; const sh* M = N.Q + ((size_t)N.nin + 1) * N.w1; const int w2 = N.w2; int c = 0;
  for (int i = 0; i < N.w1; i += SL) { const int k = sAbove0(*(const vs*)(x + i)); __builtin_memcpy(ix + c, PICKS.at[k], 16); vs y; __builtin_memcpy(&y, ix + c, 16); y = sAdd(y, sAll(i)); __builtin_memcpy(ix + c, &y, 16); c += PICKS.n[k]; }
  __builtin_memset(t, 0, sizeof(int) * w2);
  // (units of 1/2048, a few rows at a time so that no sum is too much for 16 bits, then added up in 32)
  for (int from = 0; from < c; from += 32) {
    const int to = c < from + 32 ? c : from + 32;
    for (int at = 0; at < w2; at += 8 * SL) {
      vs h[8]; for (int j = 0; j < 8; j++) h[j] = sAll(0);
      for (int i = from; i < to; i++) {
        const vs* R = (const vs*)(M + (size_t)ix[i] * w2 + at); const int y = 2 * x[ix[i]]; const vs s = sAll(y > 32767 ? 32767 : y);
#pragma GCC unroll 8
        for (int j = 0; j < 8; j++) h[j] = sAddCut(h[j], sMul(s, R[j]));
      }
      vs* T = (vs*)(t + at); for (int j = 0; j < 8; j++) { T[2 * j] = sAdd32(T[2 * j], sWideLo(h[j])); T[2 * j + 1] = sAdd32(T[2 * j + 1], sWideHi(h[j])); }
    }
  }
  for (int j = 0; j < w2; j++) { const float y = N.b[j] + t[j] * (1 / (2.f * SHA)); h2[j] = y > 0 ? y : 0; }
  layer(N.C, N.c, h2, w2, N.w3, h3);
  for (int i = 0; i < NOUT; i++) out[i] = vdot(N.D + (size_t)i * N.w3, h3, N.w3) + N.d[i];
}
#endif

// what is known of the others (z: NKN numbers for the seat after you, the next, the next) as an addition to the first
// layer's sums, the same for the whole hand; false: nothing to add
static inline bool netKnow(const Net& N, const float* z, float* off) {
  bool any = false; if (N.nin < NINK) return false;
  __builtin_memset(off, 0, sizeof(float) * N.w1);
#ifdef B2_SHORT
  if (N.Q) { for (int k = 0; k < 3 * NKN; k++) if (z[k] != 0) { any = true; const sh* Y = N.Q + (size_t)(NIN + k) * N.w1; const float t = z[k] / SHA; for (int i = 0; i < N.w1; i++) off[i] += t * Y[i]; } return any; }
#endif
  for (int k = 0; k < 3 * NKN; k++) if (z[k] != 0) { any = true; vf* X = (vf*)off; const vf* Y = (const vf*)(N.A + (size_t)(NIN + k) * N.w1); const vf t = z[k] - (vf){}; for (int i = 0; i < N.w1 / VL; i++) X[i] += t * Y[i]; }
  return any;
}
// the numbers of the first layer in use: what a sum must not be mixed with another's
static inline const void* netWho(const Net& N, const float*) { return N.A; }
#ifdef B2_HALF
static inline const void* netWho(const Net& N, const hf*) { return N.H; }
#endif
#ifdef B2_SHORT
static inline const void* netWho(const Net& N, const sh*) { return N.Q; }
#endif
// The first layer's sums for a seat about to choose, kept from its last choice: most of what it knows then is still so, and
// only what has changed is added or taken off. Whole numbers give just what adding everything gives; the others are added up
// anew now and then, before the rounding shows. (Whoever changes a network's numbers after it was used must add 1 to
// g_netEra.)
static int g_netEra = 0;
template <class F> struct Kept { const void* who; int age, era; u64 on[(NINK + 63) / 64]; alignas(VB) F x[MAXW]; };
template <class F> static inline const F* keptSum(const Net& N, const Game& g, int p) {
  static B2_TLS Kept<F> kept[4]; Kept<F>& K = kept[p]; enum { NB = (NINK + 63) / 64 };
  u16 f[MAXF], a[MAXF], b[MAXF]; int k = stateFeats(g, p, f, N.nin), na = 0, nb = 0; k += handFeats(g.hand[p], f + k); u64 on[NB] = {}; for (int i = 0; i < k; i++) on[f[i] >> 6] |= 1ull << (f[i] & 63);
  int d = 0; for (int i = 0; i < NB; i++) d += pc64(on[i] ^ K.on[i]);
  if (K.who == netWho(N, (F*)0) && K.era == g_netEra && d < k && ((F)1.5f == (F)1 || (K.age += d) < 400)) {
    for (int i = 0; i < NB; i++) { for (u64 x = on[i] & ~K.on[i]; x; x &= x - 1) a[na++] = (u16)(64 * i + lowBit(x)); for (u64 x = K.on[i] & ~on[i]; x; x &= x - 1) b[nb++] = (u16)(64 * i + lowBit(x)); }
    netSum(N, K.x, a, na, b, nb);
  } else { K.who = netWho(N, (F*)0); K.age = 0; K.era = g_netEra; netFirst(N, K.x); netSum(N, K.x, f, k); }
  __builtin_memcpy(K.on, on, sizeof on); return K.x;
}
// the value of each play C[0..n) for seat p to move: out[2*i] points, out[2*i+1] log-odds of going out first (off: netKnow's)
template <class F> static inline void netPlaysIn(const Net& N, const Game& g, int p, const Combo* C, int n, float* out, const float* off) {
  enum { GR = 32, NC = 96 };   // (so many plays at a time; no play changes more than NC features)
  alignas(VB) F base[MAXW], acc[MAXW]; const F* from = keptSum<F>(N, g, p); const u64 H = g.hand[p];
  if (off) { __builtin_memcpy(base, from, sizeof(F) * N.w1); netMore(N, base, off); from = base; }
  // What each play adds, and (from NINK on) takes away: your hand less the cards played. What most of the plays have in
  // common is done once for all of them, and undone for those that have it not. (A play can have a feature twice: two
  // straights alike left in the hand. The second one counts too, by itself: twice[].)
  static B2_TLS u8 times[2 * NINK]; static B2_TLS u16 last[2 * NINK]; u16 f[GR][NC], all[GR * NC], twice[GR][4]; int nf[GR], nt[GR];
  for (int at = 0; at < n; at += GR) {
    const int m = n - at < GR ? n - at : GR; int na = 0;
    for (int i = 0; i < m; i++) {
      u16* c = f[i]; int k = 0; const Combo& M = C[at + i];
      for (u64 x = M.set; x; x &= x - 1) c[k++] = (u16)(NINK + F_HC + lowBit(x));
      for (u64 x = M.set; x; ) {
        const int r = lowBit(x) >> 2, k0 = cnt4(H, r), k1 = k0 - cnt4(M.set, r); x &= ~(15ull << (4 * r));
        c[k++] = (u16)(NINK + F_HR + r * 4 + k0 - 1);
        if (k1) c[k++] = (u16)(F_HR + r * 4 + k1 - 1);
      }
      k += playFeats(g, p, M, c + k); nf[i] = nt[i] = 0;
      for (int j = 0; j < k; j++) { const int x = c[j]; if (last[x] == i + 1) { twice[i][nt[i]++] = (u16)x; continue; } last[x] = (u16)(i + 1); c[nf[i]++] = (u16)x; if (!times[x]++) all[na++] = (u16)x; }
    }
    u16 plus[NC], less[NC], both[NC]; int np = 0, nl = 0, nb = 0;
    for (int j = 0; j < na; j++) { const int c = all[j]; if (2 * times[c] > m + 1) { both[nb++] = (u16)c; if (c < NINK) plus[np++] = (u16)c; else less[nl++] = (u16)(c - NINK); } else times[c] = 0; }   // (from here on: whether it is in common)
    if (nb) { if (from != base) { __builtin_memcpy(base, from, sizeof(F) * N.w1); from = base; } netSum(N, base, plus, np, less, nl); }
    for (int i = 0; i < m; i++) {
      np = nl = 0; for (int j = 0; j < nt[i]; j++) plus[np++] = twice[i][j];
      for (int j = 0; j < nf[i]; j++) { const int c = f[i][j]; last[c] = (u16)(i + 1); if (!times[c]) { if (c < NINK) plus[np++] = (u16)c; else less[nl++] = (u16)(c - NINK); } }
      for (int j = 0; j < nb; j++) { const int c = both[j]; if (last[c] != i + 1) { if (c < NINK) less[nl++] = (u16)c; else plus[np++] = (u16)(c - NINK); } }
      __builtin_memcpy(acc, from, sizeof(F) * N.w1); netSum(N, acc, plus, np, less, nl); netTop(N, acc, out + 2 * (at + i)); out[2 * (at + i)] *= PT;
    }
    if (nb && at + GR < n) { np = nl = 0; for (int j = 0; j < nb; j++) { const int c = both[j]; if (c < NINK) less[nl++] = (u16)c; else plus[np++] = (u16)(c - NINK); } netSum(N, base, plus, np, less, nl); }
    for (int j = 0; j < na; j++) { times[all[j]] = 0; last[all[j]] = 0; }
  }
}
static inline void netPlays(const Net& N, const Game& g, int p, const Combo* C, int n, float* out, const float* off = 0) {
#ifdef B2_HALF
  if (N.H) { netPlaysIn<hf>(N, g, p, C, n, out, off); return; }
#endif
#ifdef B2_SHORT
  if (N.Q) { netPlaysIn<sh>(N, g, p, C, n, out, off); return; }
#endif
  netPlaysIn<float>(N, g, p, C, n, out, off);
}
