// The network and its search as WebAssembly for the page (see nn.js for the JavaScript side). One instance per thread.
// Numbers go in and out through io(); cards as two 32-bit halves of the 52-bit set (♣3 is bit 0).
#define B2_TLS
#include "search.h"

extern "C" u8 __heap_base;
static u8* g_top = 0;
static u8* take(size_t n) {   // memory, never given back
  if (!g_top) g_top = (u8*)(((size_t)&__heap_base + 63) & ~(size_t)63);
  u8* p = g_top; g_top = (u8*)(((size_t)g_top + n + 63) & ~(size_t)63);
  const size_t have = __builtin_wasm_memory_size(0) << 16;
  if ((size_t)g_top > have) __builtin_wasm_memory_grow(0, ((size_t)g_top - have + 65535) >> 16);
  return p;
}
extern "C" {
void* memcpy(void* d, const void* s, size_t n) { __builtin_memcpy(d, s, n); return d; }   // (bulk memory: one instruction)
void* memset(void* d, int c, size_t n) { __builtin_memset(d, c, n); return d; }
void* memmove(void* d, const void* s, size_t n) { __builtin_memmove(d, s, n); return d; }
}
#define EXPORT(name) extern "C" __attribute__((export_name(#name)))

#define NIO 16384
static int g_io[NIO];
static Search* S = 0;
static Combo g_play[MAXC]; static int g_n = 0;
static float* g_val = 0;            // results: per play, deal by deal
#define MAXDEALS 4096
#define MAXPLAY 64

EXPORT(io) int* io() { return g_io; }
EXPORT(nin) int nin() { return NIN; }
// memory for a network of these widths (netSize numbers, as in the file); to be filled in before anything else
EXPORT(net) float* net(int w1, int w2, int w3) {
  if (!S) { S = (Search*)take(sizeof(Search)); g_split = (SplitCache*)take(sizeof(SplitCache)); g_val = (float*)take(sizeof(float) * MAXDEALS * MAXPLAY); S->o = SearchOpt(); S->r = Rng(1); S->me = 0; S->nh = 0; }
  float* m = (float*)take(netSize(w1, w2, w3) * 4); netBind(S->N, m, w1, w2, w3); return m;
}
EXPORT(netFloats) int netFloats(int w1, int w2, int w3) { return (int)netSize(w1, w2, w3); }
EXPORT(vals) float* vals() { return g_val; }
EXPORT(maxDeals) int maxDeals() { return MAXDEALS; }
static inline u64 setAt(int i) { return (u64)(u32)g_io[i] | (u64)(u32)g_io[i + 1] << 32; }
static inline void putSet(int i, u64 s) { g_io[i] = (int)(u32)s; g_io[i + 1] = (int)(u32)(s >> 32); }

// the position: io = [your cards (2), cards each seat has (4), swap game, table: type, key, cards (2), whose, who passed,
// opening play, cards known to be gone (2), how many events, then each: seat, cards (2), how many (0: PASS)]
EXPORT(position) int position(int seed, double temp, double slip, double beta, int chains, int burn, int thin, int stop) {
  S->o.temp = temp; S->o.slip = slip; S->o.beta = beta; S->o.chains = chains; S->o.burn = burn; S->o.thin = thin; S->o.stop = stop; S->o.oppTemp = 0;
  static Ev ev[MAXH]; int ne = g_io[16]; if (ne > MAXH) ne = MAXH;
  for (int i = 0; i < ne; i++) { const int a = 17 + 4 * i; ev[i].seat = g_io[a]; ev[i].set = setAt(a + 1); ev[i].n = g_io[a + 3]; }
  Combo t = mk(setAt(9), g_io[7], g_io[8]);
  searchPrep(*S, setAt(0), g_io + 2, ev, ne, g_io[6], t, g_io[11], g_io[12], g_io[13] != 0, setAt(14));
  searchInit(*S, (u32)seed);
  return S->nh;
}
// the plays to compare: io = n, then each: type, key, cards (2). Out: io = each one's value to the network (points x 1000,
// chance of going out first x 1e6)
EXPORT(plays) int plays() {
  g_n = g_io[0]; if (g_n > MAXC - 1) g_n = MAXC - 1;
  for (int i = 0; i < g_n; i++) { const int a = 1 + 4 * i; g_play[i] = mk(setAt(a + 2), g_io[a], g_io[a + 1]); }
  static float out[2 * MAXC]; netPlays(S->N, S->g, S->me, g_play, g_n, out);
  for (int i = 0; i < g_n; i++) { g_io[2 * i] = (int)(out[2 * i] * 1000); g_io[2 * i + 1] = (int)(1e6 / (1 + B2_EXP(-(double)out[2 * i + 1]))); }
  return g_n;
}
// `count` deals for the plays whose bit is set in alive (the first MAXPLAY plays; two halves): vals[play * MAXDEALS + deal]
// = points; io[play] = times you went out first
EXPORT(run) int run(int count, int aliveLo, int aliveHi) {
  if (count > MAXDEALS) count = MAXDEALS;
  const u64 alive = (u64)(u32)aliveLo | (u64)(u32)aliveHi << 32; const int n = g_n < MAXPLAY ? g_n : MAXPLAY;
  for (int i = 0; i < n; i++) g_io[i] = 0;
  for (int d = 0; d < count; d++) {
    Game base; nextDeal(*S, base);
    for (int i = 0; i < n; i++) if (alive >> i & 1) { Game x = base; applyMove(x, g_play[i]); g_val[i * MAXDEALS + d] = (float)playOutNet(*S, x); if (x.winner == S->me) g_io[i]++; }
  }
  return count;
}
