// Trains the network (net.h) by playing itself: each game's result is what every play made in it is taught to expect.
// Tables: four seats of the network, or some seats taken by earlier versions of it and by hand-written players of random
// habits (players.h, O_STYLE), so it learns to do well against many ways of playing, not one. Half the games start with
// a swap. On every core; run for hours:
//   train out=<folder> hours=8 (of the processor) [w1=512 w2=64 w3=64] [init=net.bin] [lr=1e-3] [lr1=5e-5] [lambda=1] [temp=0.7] [self=0.45]
//     [branch=0.2: how often one of the network's choices is tried every way, for each of its seats]
// What the network is told of the others (net.h NINK): each thread keeps a crowd of players met for some hands, with what
// those hands say of them (search.h FitSeen, as on the page); its seats play with none, some or all of the others known.
//     [known=0.65: how often they are]
#define B2_TLS thread_local
#include "players.h"
#include "search.h"
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <thread>

static std::map<std::string, std::string> ARG;
static double argN(const char* k, double d) { auto it = ARG.find(k); return it == ARG.end() ? d : atof(it->second.c_str()); }

static bool saveNet(const char* path, const float* m, int w1, int w2, int w3) {
  std::string tmp = std::string(path) + ".tmp"; FILE* f = fopen(tmp.c_str(), "wb"); if (!f) return false;
  int h[6] = {0x32473243, NINK, w1, w2, w3, NOUT}; fwrite(h, 4, 6, f); size_t n = netSize(NINK, w1, w2, w3); fwrite(m, 4, n, f); fclose(f);
  return rename(tmp.c_str(), path) == 0;
}
static float* loadNet(const char* path, int* w) {
  FILE* f = fopen(path, "rb"); if (!f) { fprintf(stderr, "no %s\n", path); exit(1); }
  int h[6]; if (fread(h, 4, 6, f) != 6 || h[0] != 0x32473243 || h[1] != NINK) { fprintf(stderr, "bad %s\n", path); exit(1); }
  size_t n = netSize(NINK, h[2], h[3], h[4]); float* m = bigFloats(n + (NINK + 1 + h[3]) * (size_t)h[2]); if (fread(m, 4, n, f) != n) exit(1); fclose(f); m[n - 1] = 0;
  w[0] = h[2]; w[1] = h[3]; w[2] = h[4]; return m;
}

struct Sample { u16 n; u16 f[200]; float y, w; int z; };   // (z: which of ZS was known of the others, -1: nothing)
struct Zs { float z[3 * NKN]; };
static std::vector<std::vector<Sample>> SAMP; static std::vector<std::vector<Zs>> KNEW;   // the batch at hand, by the thread that played it
static thread_local std::vector<Zs>* ZS;      // (this thread's of KNEW)
static std::atomic<int> nextChunk{0};
static int W1, W2, W3; static size_t NW;
static float *P, *EMA, *AM, *AV;              // weights now, their running average, Adam's two moments
static std::vector<float*> POOL;              // earlier versions
static double TEMP, SELF, LAMBDA, SWAPP, KNOWN;

// ---- one seat of the network picking a play; the chosen play's features kept when `s` is given ----
struct Work { List L; Combo C[MAXC]; float out[2 * MAXC]; };
static int netPick(const Net& N, const Game& g, int p, Work& w, int n, Rng& r, double temp, float* q, const float* off = 0) {
  // (w.C holds fastCands' n plays)
  if (g.last.type != T_PASS) w.C[n++] = PASS();
  if (n == 1) return 0;
  netPlays(N, g, p, w.C, n, w.out, off);
  int b = 0; for (int i = 1; i < n; i++) if (w.out[2 * i] > w.out[2 * b]) b = i;
  int pick = b;
  if (temp > 0) {
    if (r.uni() < 0.004) pick = r.below(n);
    else { double t = 0; static thread_local double e[MAXC]; for (int i = 0; i < n; i++) t += e[i] = std::exp((w.out[2 * i] - w.out[2 * b]) / temp); double x = r.uni() * t; for (int i = 0; i < n; i++) { x -= e[i]; if (x <= 0) { pick = i; break; } } }
  }
  if (q) *q = w.out[2 * b] / PT;
  return pick;
}
// play m in the suits the network likes best (or, some of the time, one of those it likes nearly as much)
static double SUITS;
static Combo withSuits(const Net& N, const Game& g, int p, const Combo& m, Rng& r, double temp, const float* off = 0) {
  if (SUITS <= 0) return m;
  Combo V[MAXV]; float o[2 * MAXV]; const int n = suitChoices(g, p, m, V); if (n < 2) return m;
  netPlays(N, g, p, V, n, o, off); int b = 0; for (int i = 1; i < n; i++) if (o[2 * i] > o[2 * b]) b = i;
  if (temp <= 0) return V[b];
  double t = 0, e[MAXV]; for (int i = 0; i < n; i++) t += e[i] = std::exp((o[2 * i] - o[2 * b]) / temp);
  double x = r.uni() * t; for (int i = 0; i < n; i++) { x -= e[i]; if (x <= 0) return V[i]; }
  return V[b];
}
static void fillFeats(const Game& g, int p, const Combo& m, Sample& s) {
  int n = stateFeats(g, p, s.f); n += handFeats(g.hand[p] & ~m.set, s.f + n); n += playFeats(g, p, m, s.f + n); s.n = (u16)n;
}
static void randomSwap(u64* h, Rng& r) { u64 gave[4]; for (int q = 0; q < 4; q++) gave[q] = othersSwap(h[q], r); swapCards(h, gave, r); }

// one game under way: who sits where (0 the network, 1 an earlier version, 2 a hand-written player) and what the
// network's seats have done in it
struct Play { Game g; int seat[4]; Net old[4]; Opp opp[4]; std::vector<Sample> S[4]; std::vector<float> Q[4]; int z[4]; const float* off[4]; };   // (z, off: what each of the network's seats knows of the others)
static double BRANCH; static int BMAX;
static void finish(Play& P, std::vector<Sample>& out) {
  for (int q = 0; q < 4; q++) if (!P.S[q].empty()) {
    double y = pointsFor(P.g, q) / PT; const float win = P.g.winner == q ? 1.f : 0.f;
    for (int i = (int)P.S[q].size() - 1; i >= 0; i--) { P.S[q][i].y = (float)y; P.S[q][i].w = win; y = LAMBDA * y + (1 - LAMBDA) * P.Q[q][i]; out.push_back(P.S[q][i]); }
  }
}
// plays P on to its end. branch: now and then, at one of the network's choices, the other plays it could make are tried
// too, each played to the end from the very same position (so what luck there was is the same for all of them)
static void playOn(const Net& N, Play& P, Rng& r, Work& w, std::vector<Sample>& out, double branch) {
  Game& g = P.g;
  for (int k = 0; k < 400 && g.winner < 0; k++) {
    const int p = g.cur;
    if (P.seat[p] == 2) { applyMove(g, oppMove(g, p, P.opp[p], w.L)); continue; }
    const int n = fastCands(g, p, w.C); Combo o;
    if (obviousC(g, p, w.C, n, o)) { applyMove(g, o); continue; }
    if (P.seat[p] == 1) { const int i = netPick(P.old[p], g, p, w, n, r, 0, nullptr); const Combo m = withSuits(P.old[p], g, p, w.C[i], r, 0); applyMove(g, m); continue; }
    if (!n) { applyMove(g, PASS()); continue; }
    float q = 0; const float* off = P.off[p]; const int i = netPick(N, g, p, w, n, r, TEMP, &q, off); const int all = n + (g.last.type != T_PASS ? 1 : 0);
    if (branch > 0 && all > 1 && r.uni() < branch) {
      static thread_local Play B; Combo alt[16]; int na = 0; const double best = q * PT;
      for (int j = 0; j < all && na < BMAX; j++) if (j != i && r.uni() < std::exp((w.out[2 * j] - best) / 6)) alt[na++] = w.C[j];
      const Combo mine = w.C[i];
      for (int j = 0; j < na; j++) {
        alt[j] = withSuits(N, g, p, alt[j], r, 0.3, off);
        B.g = g; for (int z = 0; z < 4; z++) { B.seat[z] = P.seat[z]; B.z[z] = P.z[z]; B.off[z] = P.off[z]; B.old[z] = P.old[z]; B.opp[z] = P.opp[z]; B.S[z].clear(); B.Q[z].clear(); }
        B.S[p].emplace_back(); fillFeats(g, p, alt[j], B.S[p].back()); B.S[p].back().z = P.z[p]; B.Q[p].push_back(q);
        applyMove(B.g, alt[j]); playOn(N, B, r, w, out, 0); finish(B, out);
      }
      w.C[i] = mine;
    }
    const Combo m = withSuits(N, g, p, w.C[i], r, 0.3, off);
    P.S[p].emplace_back(); fillFeats(g, p, m, P.S[p].back()); P.S[p].back().z = P.z[p]; P.Q[p].push_back(q);
    applyMove(g, m);
  }
}
// ---- players met: a table of four plays some hands; what those say of each, after a few of them and after more ----
struct Friend { bool net; Opp opp; float z[NKN]; };
static Opp someone(Rng& r) { const double v = r.uni(); return makeOpp(v < 0.6 ? O_STYLE : v < 0.72 ? O_SMART : v < 0.84 ? O_S : v < 0.9 ? O_RULE : v < 0.95 ? O_GREEDY : O_AUTO, 0, r.next()); }
struct Crowd { std::vector<Friend> f; std::vector<int> nets; Search* S; FitPost any; };
static void meet(const Net& N, Rng& r, Work& w, Search& S, const FitPost& any, int hands, const std::vector<int>& at, double nets, std::vector<Friend>& out) {
  Friend f[4]; double temp[4]; static thread_local FitSeen seen[4]; for (int q = 0; q < 4; q++) { f[q].net = r.uni() < nets; f[q].opp = someone(r); temp[q] = r.uni() < 0.3 ? 0 : 2 * r.uni(); seen[q].n = 0; }
  S.N = N; const bool sw = r.uni() < 0.5; size_t next = 0;
  for (int d = 1; d <= hands; d++) {
    u64 h[4]; dealHands(r.next(), h); if (sw) randomSwap(h, r); int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
    Game g; newGame(g, h, cur, sw); S.nh = 0;
    for (int k = 0; k < 400 && g.winner < 0; k++) {
      const int p = g.cur; Combo m; if (f[p].net) m = netMove(N, g, p, S.w, r, temp[p]); else m = oppMove(g, p, f[p].opp, w.L);
      if (S.nh < MAXH) { Seen& e = S.h[S.nh++]; e.g = g; e.m = m; e.later = m.set; }
      applyMove(g, m);
    }
    u64 later[4] = {0, 0, 0, 0}; for (int k = S.nh - 1; k >= 0; k--) { const int q = S.h[k].g.cur; later[q] |= S.h[k].later; S.h[k].later = later[q]; }
    for (int q = 0; q < 4; q++) { FitPost post; if (seen[q].n > 0) fitOf(any, seen[q], post); else post = any; FitSeen e; const u64 left = g.hand[q]; fitLearn(S, q, &left, 1, post, e); fitAdd(seen[q], e); }
    if (next < at.size() && d == at[next]) { next++; for (int q = 0; q < 4; q++) { if (seen[q].n > 0) { FitPost post; fitOf(any, seen[q], post); knowOf(post.t, f[q].z); } else memset(f[q].z, 0, sizeof f[q].z); out.push_back(f[q]); } }
  }
}
static void crowdAdd(const Net& N, Rng& r, Work& w, Crowd& C, size_t most) {
  static thread_local std::vector<Friend> got; got.clear(); meet(N, r, w, *C.S, C.any, 16, {1, 2, 4, 8, 16}, 0.25, got);
  for (auto& f : got) if (C.f.size() < most) C.f.push_back(f); else C.f[r.below((u32)C.f.size())] = f;
  C.nets.clear(); for (size_t i = 0; i < C.f.size(); i++) if (C.f[i].net) C.nets.push_back((int)i);
}
static void trainGame(const Net& N, Rng& r, Work& w, Crowd& C, std::vector<Sample>& out) {
  u64 h[4]; dealHands(r.next(), h);
  const bool sw = r.uni() < SWAPP; if (sw) randomSwap(h, r);
  int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
  static thread_local Play P; newGame(P.g, h, cur, sw); const float* about[4] = {0, 0, 0, 0};
  for (int q = 0; q < 4; q++) { P.seat[q] = 0; P.S[q].clear(); P.Q[q].clear(); P.z[q] = -1; P.off[q] = 0; }
  const double u = r.uni(); int own = 4;
  if (u >= SELF) {
    const int me = r.below(4);
    const bool bots = u >= SELF + (1 - SELF) * 0.35;
    for (int q = 0; q < 4; q++) {
      if (q == me || r.uni() < 0.2) continue;
      if (bots && r.uni() < 0.85) {
        P.seat[q] = 2; own--; const Friend* f = 0; if (KNOWN > 0 && !C.f.empty() && r.uni() < 0.9) { f = &C.f[r.below((u32)C.f.size())]; if (f->net) f = 0; }
        if (f) { P.opp[q] = f->opp; P.opp[q].r = Rng(r.next()); about[q] = f->z; } else P.opp[q] = someone(r);
      } else if (!POOL.empty()) { P.seat[q] = 1; own--; netBind(P.old[q], POOL[r.below((u32)POOL.size())], NINK, W1, W2, W3); }
    }
  }
  // what each of the network's seats knows of the others
  alignas(VB) static thread_local float off[4][MAXW];
  if (KNOWN > 0 && !C.nets.empty()) for (int q = 0; q < 4; q++) if (P.seat[q] == 0 && r.uni() < KNOWN) {
    Zs z; memset(&z, 0, sizeof z); bool any = false;
    for (int j = 0; j < 3; j++) { const int o = (q + 1 + j) & 3; if (r.uni() < 0.12) continue; const float* x = P.seat[o] == 2 ? about[o] : C.f[C.nets[r.below((u32)C.nets.size())]].z; if (x) { memcpy(z.z + j * NKN, x, sizeof(float) * NKN); any = true; } }
    if (any && netKnow(N, z.z, off[q])) P.off[q] = off[q];
    if (any) { P.z[q] = (int)ZS->size(); ZS->push_back(z); }
  }
  playOn(N, P, r, w, out, BRANCH / own); finish(P, out);
}

// ---- learning ----
static inline void axpy(float* y, const float* x, float a, int n) { vf* Y = (vf*)y; const vf* X = (const vf*)x; const vf t = a - (vf){}; for (int i = 0; i < n / VL; i++) Y[i] += t * X[i]; }
static inline void hsum4(const vf* s, float* o) {
#if defined(__AVX512F__)
  const __m512 a = (__m512)s[0], b = (__m512)s[1], c = (__m512)s[2], d = (__m512)s[3], x = _mm512_add_ps(_mm512_unpacklo_ps(a, b), _mm512_unpackhi_ps(a, b)), y = _mm512_add_ps(_mm512_unpacklo_ps(c, d), _mm512_unpackhi_ps(c, d));
  const __m512 u = _mm512_add_ps(_mm512_shuffle_ps(x, y, 0x44), _mm512_shuffle_ps(x, y, 0xee)); const __m256 v = _mm256_add_ps(_mm512_castps512_ps256(u), _mm512_extractf32x8_ps(u, 1));
  _mm_storeu_ps(o, _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1)));
#else
  for (int j = 0; j < 4; j++) o[j] = hsum(s[j]);
#endif
}
static void gradSample(const Net& N, const Sample& s, Net& G, float* d1, double* loss, const float* off) {
  alignas(VB) float x[MAXW], h2[MAXW], h3[MAXW], d2[MAXW], d3[MAXW]; float out[NOUT];
#ifdef B2_HALF
  if (N.H) { alignas(64) hf y[MAXW]; netFirst(N, y); if (off) netMore(N, y, off); netSum(N, y, s.f, s.n); fromHalf(y, x, W1); } else
#endif
  { netFirst(N, x); if (off) netMore(N, x, off); netSum(N, x, s.f, s.n); }
  layer(N.B, N.b, x, W1, W2, h2);
  layer(N.C, N.c, h2, W2, W3, h3);
  for (int i = 0; i < NOUT; i++) out[i] = vdot(N.D + (size_t)i * W3, h3, W3) + N.d[i];
  const float e0 = out[0] - s.y, pr = 1.f / (1.f + std::exp(-out[1])), e1 = pr - s.w;
  loss[0] += e0 * e0; loss[1] += s.w > 0 ? -std::log(std::max(1e-7f, pr)) : -std::log(std::max(1e-7f, 1 - pr)); loss[2] += 1;
  const float g0 = std::max(-4.f, std::min(4.f, e0)), g1 = 0.7f * e1;
  const float go[NOUT] = {g0, g1};
  memset(d3, 0, 4 * W3);
  for (int i = 0; i < NOUT; i++) { G.d[i] += go[i]; const float* D = N.D + (size_t)i * W3; float* GD = G.D + (size_t)i * W3; for (int j = 0; j < W3; j++) { d3[j] += go[i] * D[j]; GD[j] += go[i] * h3[j]; } }
  // back down: what each layer's inputs should have been, and the change to its weights
  for (int j = 0; j < W3; j++) if (!(h3[j] > 0)) d3[j] = 0;
  vadd(G.c, d3, W3);
  for (int i = 0; i < W2; i++) { if (!(h2[i] > 0)) { d2[i] = 0; continue; } d2[i] = vdot(N.C + (size_t)i * W3, d3, W3); axpy(G.C + (size_t)i * W3, d3, h2[i], W3); }
  vadd(G.b, d2, W2);
  u16 ix[MAXW + 16]; const int c = above0(x, W1, ix), k = W2 / VL; const vf* E = (const vf*)d2; memset(d1, 0, 4 * W1); int i = 0;
  for (; i + 3 < c; i += 4) {
    const vf *B[4]; vf *Y[4], t[4], s[4] = {}; for (int j = 0; j < 4; j++) { const int u = ix[i + j]; B[j] = (const vf*)(N.B + (size_t)u * W2); Y[j] = (vf*)(G.B + (size_t)u * W2); t[j] = x[u] - (vf){}; }
    for (int z = 0; z < k; z++) { const vf e = E[z]; s[0] += B[0][z] * e; s[1] += B[1][z] * e; s[2] += B[2][z] * e; s[3] += B[3][z] * e; Y[0][z] += t[0] * e; Y[1][z] += t[1] * e; Y[2][z] += t[2] * e; Y[3][z] += t[3] * e; }
    float o[4]; hsum4(s, o); for (int j = 0; j < 4; j++) d1[ix[i + j]] = o[j];
  }
  for (; i < c; i++) { const int u = ix[i]; d1[u] = vdot(N.B + (size_t)u * W2, d2, W2); axpy(G.B + (size_t)u * W2, d2, x[u], W2); }
  vadd(G.a, d1, W1);
}
// all threads' samples a chunk at a time, whoever is free taking the next: the first layer's weights get each feature's
// changes from the whole chunk in one go (d1, kept in half precision where there is such a thing, times DS)
#define CHUNK 256
#ifdef B2_HALF
typedef hf dt; static const float DS = 16;
static inline void keepD(const float* d, dt* y) { for (int i = 0; i < W1; i += 16) _mm256_store_ph(y + i, _mm512_cvtxps_ph(_mm512_mul_ps(_mm512_max_ps(_mm512_set1_ps(-14), _mm512_min_ps(_mm512_set1_ps(14), _mm512_load_ps(d + i))), _mm512_set1_ps(DS)))); }   // (so that no sum of CHUNK is too much for a half)
static inline void addD(float* acc, const dt* D, const u16* at, int n) {
  alignas(64) hf t[MAXW]; memcpy(t, D + (size_t)at[0] * W1, sizeof(hf) * W1); Net x{}; x.w1 = W1; x.H = D; netSum(x, t, at + 1, n - 1);
  const __m512 k = _mm512_set1_ps(1 / DS); for (int c = 0; c < W1; c += 16) _mm512_store_ps(acc + c, _mm512_fmadd_ps(_mm512_cvtxph_ps(_mm256_load_ph(t + c)), k, _mm512_load_ps(acc + c)));
}
#else
typedef float dt;
static inline void keepD(const float* d, dt* y) { memcpy(y, d, 4 * W1); }
static inline void addD(float* acc, const dt* D, const u16* at, int n) { Net x{}; x.w1 = W1; x.A = (float*)D; netSum(x, acc, at, n); }
#endif
static void gradAll(const Net& N, Net& G, double* loss) {
  alignas(VB) static thread_local dt dh[CHUNK * MAXW]; static thread_local std::vector<u16> at; static thread_local u32 start[NIN + 1];
  static thread_local std::vector<int> zi, zat; alignas(VB) static thread_local float zoff[CHUNK * MAXW], zsum[CHUNK * MAXW];   // (what is known of the others: as many different ones as a chunk has)
  for (;;) {
    int c = nextChunk++; size_t t = 0; for (; t < SAMP.size(); t++) { const int n = (int)((SAMP[t].size() + CHUNK - 1) / CHUNK); if (c < n) break; c -= n; }
    if (t == SAMP.size()) return;
    const std::vector<Sample>& S = SAMP[t]; const std::vector<Zs>& Z = KNEW[t]; const size_t a = (size_t)c * CHUNK; const int k = (int)std::min<size_t>(CHUNK, S.size() - a);
    memset(start, 0, sizeof start); zat.assign(Z.size(), -1);
    zi.clear(); for (int i = 0; i < k; i++) { const int z = S[a + i].z; if (z >= 0 && zat[z] < 0) { zat[z] = (int)zi.size(); netKnow(N, Z[z].z, zoff + zi.size() * W1); memset(zsum + zi.size() * W1, 0, 4 * W1); zi.push_back(z); } }
    for (int i = 0; i < k; i++) {
      const Sample& s = S[a + i]; alignas(VB) float d1[MAXW]; const size_t z = s.z >= 0 ? (size_t)zat[s.z] * W1 : 0;
      gradSample(N, s, G, d1, loss, s.z >= 0 ? zoff + z : 0); if (s.z >= 0) vadd(zsum + z, d1, W1); keepD(d1, dh + (size_t)i * W1); for (int j = 0; j < s.n; j++) start[s.f[j] + 1]++;
    }
    for (int f = 0; f < NIN; f++) start[f + 1] += start[f];
    at.resize(start[NIN]); { static thread_local u32 w[NIN]; memcpy(w, start, sizeof w); for (int i = 0; i < k; i++) { const Sample& s = S[a + i]; for (int j = 0; j < s.n; j++) at[w[s.f[j]]++] = (u16)i; } }
    for (size_t j = 0; j < zi.size(); j++) { const float* z = Z[zi[j]].z; for (int x = 0; x < 3 * NKN; x++) if (z[x] != 0) axpy(G.A + (size_t)(NIN + x) * W1, zsum + j * W1, z[x], W1); }
    for (int f = 0; f < NIN; f++) if (start[f + 1] > start[f]) addD(G.A + (size_t)f * W1, dh, at.data() + start[f], (int)(start[f + 1] - start[f]));
  }
}
// a network's first layer kept in half precision too (where there is such a thing)
static void half(float* m) {
#ifdef B2_HALF
  if (W1 % 512 == 0 && W2 % 32 == 0) netHalf(m, NINK, W1, W2, W3);
#endif
}

// ---- how it does against each kind of player (the network's best play every time, on the same deals each time) ----
static void evalPart(const float* m, int kind, int from, int to, bool swap, double* res) {
  Net N; netBind(N, (float*)m, NINK, W1, W2, W3); static thread_local Work w;
  for (int d = from; d < to; d++) {
    Rng r(77000001u + d * 7919u); u64 h0[4]; dealHands(r.next(), h0); if (swap) randomSwap(h0, r);
    for (int rot = 0; rot < 4; rot++) {
      u64 h[4]; for (int q = 0; q < 4; q++) h[q] = h0[(q + rot) & 3];
      int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
      Game g; newGame(g, h, cur, swap); Opp o[4]; for (int q = 1; q < 4; q++) o[q] = makeOpp(kind, q, (u64)d * 4 + rot + 123456789u);
      for (int k = 0; k < 400 && g.winner < 0; k++) {
        const int p = g.cur;
        if (p) { applyMove(g, oppMove(g, p, o[p], w.L)); continue; }
        const int n = fastCands(g, 0, w.C); Combo c; if (!obviousC(g, 0, w.C, n, c)) { const int i = netPick(N, g, 0, w, n, r, 0, nullptr); c = withSuits(N, g, 0, w.C[i], r, 0); }
        applyMove(g, c);
      }
      const double s = pointsFor(g, 0); res[0] += s; res[1] += s * s; res[2] += g.winner == 0; res[3] += 1;
    }
  }
}

// the same against three of random habits played with for 12 hands before: told what those said of them (res[0..3]), and
// not told (res[4..7]); res[8], [9]: the difference and its square, over 8 deals x 4 seats at each table
static void evalKnown(const float* m, int from, int to, Crowd& C, double* res) {
  Net N; netBind(N, (float*)m, NINK, W1, W2, W3); static thread_local Work w; alignas(VB) static thread_local float off[MAXW];
  for (int t = from; t < to; t++) {
    Rng r(55000001u + t * 7919u); std::vector<Friend> f; meet(N, r, w, *C.S, C.any, 12, {12}, 0.25, f); Zs z; for (int j = 0; j < 3; j++) memcpy(z.z + j * NKN, f[1 + j].z, sizeof f[0].z); netKnow(N, z.z, off); double sum[2] = {0, 0};
    for (int d = 0; d < 8; d++) { u64 h0[4]; dealHands(r.next(), h0); for (int rot = 0; rot < 4; rot++) for (int told = 0; told < 2; told++) {
      u64 h[4]; for (int q = 0; q < 4; q++) h[q] = h0[(q + rot) & 3]; int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
      Game g; newGame(g, h, cur, 0); Opp o[4]; Rng nr(d * 4 + rot + 1); for (int q = 1; q < 4; q++) { o[q] = f[q].opp; o[q].r = Rng((u32)(t * 64 + d * 4 + rot) * 3 + q); }
      for (int k = 0; k < 400 && g.winner < 0; k++) {
        const int p = g.cur; if (p) { applyMove(g, f[p].net ? netMove(N, g, p, C.S->w, nr, 1) : oppMove(g, p, o[p], w.L)); continue; }
        const int n = fastCands(g, 0, w.C); Combo c; if (!obviousC(g, 0, w.C, n, c)) { const int i = netPick(N, g, 0, w, n, nr, 0, nullptr, told ? off : 0); c = withSuits(N, g, 0, w.C[i], nr, 0, told ? off : 0); }
        applyMove(g, c);
      }
      const double s = pointsFor(g, 0); double* x = res + (told ? 0 : 4); x[0] += s; x[1] += s * s; x[2] += g.winner == 0; x[3] += 1; sum[told] += s / 32;
    } }
    res[8] += sum[1] - sum[0]; res[9] += (sum[1] - sum[0]) * (sum[1] - sum[0]);
  }
}

int main(int argc, char** argv) {
  for (int i = 1; i < argc; i++) { std::string a = argv[i]; size_t e = a.find('='); if (e != std::string::npos) ARG[a.substr(0, e)] = a.substr(e + 1); }
  const std::string out = ARG.count("out") ? ARG["out"] : "."; const double hours = argN("hours", 1);
  const int T = (int)argN("threads", std::thread::hardware_concurrency()), BATCH = (int)argN("batch", 16384);
  const double lr0 = argN("lr", 1e-3), lr1 = argN("lr1", 5e-5); const u32 seed0 = (u32)argN("seed", 1);
  TEMP = argN("temp", 0.7); SELF = argN("self", 0.45); LAMBDA = argN("lambda", 1); SWAPP = argN("swap", 0.5); BRANCH = argN("branch", 0); SUITS = argN("suits", 1); KNOWN = argN("known", 0.65); BMAX = (int)argN("bmax", 5);
  W1 = (int)argN("w1", 512); W2 = (int)argN("w2", 64); W3 = (int)argN("w3", 64);
  if (ARG.count("init")) { int w[3]; P = loadNet(ARG["init"].c_str(), w); W1 = w[0]; W2 = w[1]; W3 = w[2]; NW = netSize(NINK, W1, W2, W3); }
  else {
    NW = netSize(NINK, W1, W2, W3); P = bigFloats(NW + (NINK + 1 + W2) * (size_t)W1); Net N; netBind(N, P, NINK, W1, W2, W3); Rng r(seed0 * 17 + 3);
    for (size_t i = 0; i < (size_t)NIN * W1; i++) N.A[i] = (float)(gauss(r) * 0.08);
    for (size_t i = 0; i < (size_t)W2 * W1; i++) N.B[i] = (float)(gauss(r) * std::sqrt(2.0 / W1));
    for (size_t i = 0; i < (size_t)W3 * W2; i++) N.C[i] = (float)(gauss(r) * std::sqrt(2.0 / W2));
    for (size_t i = 0; i < (size_t)NOUT * W3; i++) N.D[i] = (float)(gauss(r) * 0.01);
  }
  half(P); const size_t NH = (NINK + 1 + W2) * (size_t)W1; auto keepOld = [&](const float* m) { float* c = bigFloats(NW + NH); memcpy(c, m, NW * 4); half(c); return c; };
  if (ARG.count("init")) POOL.push_back(keepOld(P));
  EMA = keepOld(P); AM = bigFloats(NW); AV = bigFloats(NW);
  std::vector<float*> GR(T); for (auto& g : GR) g = bigFloats(NW);
  SAMP.resize(T); KNEW.resize(T); std::atomic<int> played{0}; std::vector<std::array<double, 3>> LS(T); std::vector<std::array<double, 10>> ER(T);
  std::barrier bar(T); std::atomic<bool> stop{false};
  const auto t0 = std::chrono::steady_clock::now();
  // (its own time: what it got of the processor, over its threads; so it can be paused, or run behind other work)
  auto secs = [&] { timespec c; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c); return (c.tv_sec + c.tv_nsec / 1e9) / T; }; (void)t0;
  double lr = lr0; long it = 0; double lsum[3] = {0, 0, 0}; double tEval = 0, tLog = 0; long games = 0; std::atomic<long> gcount{0};
  int phase = 0, evKind = 0; bool evSwap = false; static const int EK[6] = {O_SMART, O_S, O_NOISY, O_STYLE, O_RULE, O_GREEDY};
  const int evDeals = (int)argN("evdeals", 1200); const double evEvery = argN("every", 600);
  FILE* lf = fopen((out + "/log.txt").c_str(), "a");
  auto body = [&](int id) {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); Work* w = new Work; Rng r(seed0 * 1000003u + id * 7777777u + (u32)time(0));
    Net N, G; netBind(N, P, NINK, W1, W2, W3); netBind(G, GR[id], NINK, W1, W2, W3); std::vector<Sample>& S = SAMP[id]; ZS = &KNEW[id];
    Crowd C; C.S = new Search; C.S->o = SearchOpt(); fitAny(0, C.any); if (KNOWN > 0) for (int i = 0; i < 12; i++) crowdAdd(N, r, *w, C, 1024); long since = 0;
    while (true) {
      // play, until all threads together have enough
      S.clear(); ZS->clear(); long ng = 0;
      while (played < BATCH) { const int had = (int)S.size(); trainGame(N, r, *w, C, S); played += (int)S.size() - had; ng++; if (KNOWN > 0 && ++since >= 100) { since = 0; crowdAdd(N, r, *w, C, 1024); } }
      gcount += ng;
      // learn from what was played
      memset(GR[id], 0, NW * 4); LS[id] = {0, 0, 0};
      bar.arrive_and_wait();
      gradAll(N, G, LS[id].data());
      bar.arrive_and_wait();
      if (id == 0) { double t = secs() / (hours * 3600); if (t > 1) t = 1; lr = lr1 + (lr0 - lr1) * 0.5 * (1 + std::cos(3.14159265 * t)); it++; for (auto& l : LS) for (int k = 0; k < 3; k++) lsum[k] += l[k]; played = 0; nextChunk = 0; }
      bar.arrive_and_wait();
      {
        const size_t a = NW / 64 * id / T * 64, b = id == T - 1 ? NW : NW / 64 * (id + 1) / T * 64;
        double cntAll = 0; for (auto& l : LS) cntAll += l[2]; const float inv = (float)(1 / cntAll);
        const float b1 = 0.9f, b2 = 0.999f, c1 = (float)(1 / (1 - std::pow(0.9, (double)it))), c2 = (float)(1 / (1 - std::pow(0.999, (double)it))), L = (float)lr, ed = (float)std::min(0.9995, 1 - 1.0 / (10 + it));
        for (size_t i = a; i < b; i += 1024) {
          alignas(64) float g[1024]; const int n = (int)std::min<size_t>(1024, b - i); memcpy(g, GR[0] + i, n * 4); for (int k = 1; k < T; k++) vadd(g, GR[k] + i, n);
          float *m = AM + i, *v = AV + i, *p = P + i, *e = EMA + i;
          for (int j = 0; j < n; j++) {
            const float x = g[j] * inv; m[j] = b1 * m[j] + (1 - b1) * x; v[j] = b2 * v[j] + (1 - b2) * x * x;
            p[j] -= L * (m[j] * c1) / (std::sqrt(v[j] * c2) + 1e-8f); e[j] = ed * e[j] + (1 - ed) * p[j];
          }
        }
#ifdef B2_HALF
        if (N.H) netHalf(P, NINK, W1, W2, W3, a, b);
#endif
      }
      bar.arrive_and_wait();
      if (id == 0) {
        g_netEra++; const double t = secs(); phase = 0; games = gcount;
        if (t > hours * 3600) { stop = true; phase = 1; } else if (t - tEval > evEvery) { phase = 1; tEval = t; }
        if (it % 4000 == 0) { float* c = keepOld(EMA); if (POOL.size() < 24) POOL.push_back(c); else { const int k = rand() % 24; free(POOL[k]); POOL[k] = c; } }
        if (phase || t - tLog > 60) { fprintf(lf, "%.0fs it %ld games %ld (%.0f/s) lr %.2g  loss %.4f win %.4f\n", t, it, games, games / t, lr, lsum[0] / lsum[2], lsum[1] / lsum[2]); fflush(lf); lsum[0] = lsum[1] = lsum[2] = 0; tLog = t; }
      }
      bar.arrive_and_wait();
      if (phase) {
        std::string line; if (id == 0) half(EMA); bar.arrive_and_wait();
        for (int e = 0; e < 7; e++) {
          if (id == 0) { evKind = EK[e % 6]; evSwap = e == 6; if (evSwap) evKind = O_STYLE; }
          bar.arrive_and_wait();
          ER[id].fill(0); evalPart(EMA, evKind, evDeals * id / T, evDeals * (id + 1) / T, evSwap, ER[id].data());
          bar.arrive_and_wait();
          if (id == 0) { double a = 0, b = 0, c = 0, n = 0; for (auto& x : ER) { a += x[0]; b += x[1]; c += x[2]; n += x[3]; } const double m = a / n; char buf[120]; snprintf(buf, 120, "  %s%s %+.2f±%.2f (%.0f%%)", ONAME[evKind], evSwap ? "/swap" : "", m, std::sqrt((b / n - m * m) / n), 100 * c / n); line += buf; }
        }
        if (KNOWN > 0) {
          ER[id].fill(0); const int tables = evDeals / 4; evalKnown(EMA, tables * id / T, tables * (id + 1) / T, C, ER[id].data());
          bar.arrive_and_wait();
          if (id == 0) { double x[10] = {0}; for (auto& e : ER) for (int i = 0; i < 10; i++) x[i] += e[i]; const double d = x[8] / tables; char buf[160]; snprintf(buf, 160, "  12 hands before: told %+.2f, not told %+.2f (%+.2f±%.2f)", x[0] / x[3], x[4] / x[7], d, std::sqrt((x[9] / tables - d * d) / tables)); line += buf; }
          bar.arrive_and_wait();
        }
        if (id == 0) { fprintf(lf, "EVAL %.0fs it %ld:%s\n", secs(), it, line.c_str()); fflush(lf); saveNet((out + "/net.bin").c_str(), EMA, W1, W2, W3); }
        bar.arrive_and_wait();
      }
      if (stop) break;
    }
  };
  std::vector<std::thread> th; for (int i = 0; i < T; i++) th.emplace_back(body, i); for (auto& t : th) t.join();
  fclose(lf);
}
