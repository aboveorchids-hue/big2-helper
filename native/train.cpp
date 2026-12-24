// Trains the network (net.h) by playing itself: each game's result is what every play made in it is taught to expect.
// Tables: four seats of the network, or some seats taken by earlier versions of it and by hand-written players of random
// habits (players.h, O_STYLE), so it learns to do well against many ways of playing, not one. Half the games start with
// a swap. On every core; run for hours:
//   train out=<folder> hours=8 (of the processor) [w1=512 w2=64 w3=64] [init=net.bin] [lr=1e-3] [lr1=5e-5] [lambda=1] [temp=0.7] [self=0.45]
//     [branch=0.2: how often one of the network's choices is tried every way, for each of its seats]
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
static float* newFloats(size_t n) { float* m = (float*)aligned_alloc(64, (n * 4 + 127) / 64 * 64); memset(m, 0, n * 4); return m; }

static bool saveNet(const char* path, const float* m, int w1, int w2, int w3) {
  std::string tmp = std::string(path) + ".tmp"; FILE* f = fopen(tmp.c_str(), "wb"); if (!f) return false;
  int h[6] = {0x32473243, NIN, w1, w2, w3, NOUT}; fwrite(h, 4, 6, f); size_t n = netSize(NIN, w1, w2, w3); fwrite(m, 4, n, f); fclose(f);
  return rename(tmp.c_str(), path) == 0;
}
static float* loadNet(const char* path, int* w) {
  FILE* f = fopen(path, "rb"); if (!f) { fprintf(stderr, "no %s\n", path); exit(1); }
  int h[6]; if (fread(h, 4, 6, f) != 6 || h[0] != 0x32473243 || h[1] != NIN) { fprintf(stderr, "bad %s\n", path); exit(1); }
  size_t n = netSize(NIN, h[2], h[3], h[4]); float* m = newFloats(n); if (fread(m, 4, n, f) != n) exit(1); fclose(f);
  w[0] = h[2]; w[1] = h[3]; w[2] = h[4]; return m;
}

struct Sample { u16 n; u16 f[200]; float y, w; };
static int W1, W2, W3; static size_t NW;
static float *P, *EMA, *AM, *AV;              // weights now, their running average, Adam's two moments
static std::vector<float*> POOL;              // earlier versions
static double TEMP, SELF, LAMBDA, SWAPP;

// ---- one seat of the network picking a play; the chosen play's features kept when `s` is given ----
struct Work { List L; Combo C[MAXC]; float out[2 * MAXC]; };
static int netPick(const Net& N, const Game& g, int p, Work& w, int n, Rng& r, double temp, float* q) {
  // (w.C holds fastCands' n plays)
  if (g.last.type != T_PASS) w.C[n++] = PASS();
  if (n == 1) return 0;
  netPlays(N, g, p, w.C, n, w.out);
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
static Combo withSuits(const Net& N, const Game& g, int p, const Combo& m, Rng& r, double temp) {
  if (SUITS <= 0) return m;
  Combo V[MAXV]; float o[2 * MAXV]; const int n = suitChoices(g, p, m, V); if (n < 2) return m;
  netPlays(N, g, p, V, n, o); int b = 0; for (int i = 1; i < n; i++) if (o[2 * i] > o[2 * b]) b = i;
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
struct Play { Game g; int seat[4]; Net old[4]; Opp opp[4]; std::vector<Sample> S[4]; std::vector<float> Q[4]; };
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
    float q = 0; const int i = netPick(N, g, p, w, n, r, TEMP, &q); const int all = n + (g.last.type != T_PASS ? 1 : 0);
    if (branch > 0 && all > 1 && r.uni() < branch) {
      static thread_local Play B; Combo alt[16]; int na = 0; const double best = q * PT;
      for (int j = 0; j < all && na < BMAX; j++) if (j != i && r.uni() < std::exp((w.out[2 * j] - best) / 6)) alt[na++] = w.C[j];
      const Combo mine = w.C[i];
      for (int j = 0; j < na; j++) {
        alt[j] = withSuits(N, g, p, alt[j], r, 0.3);
        B.g = g; for (int z = 0; z < 4; z++) { B.seat[z] = P.seat[z]; B.old[z] = P.old[z]; B.opp[z] = P.opp[z]; B.S[z].clear(); B.Q[z].clear(); }
        B.S[p].emplace_back(); fillFeats(g, p, alt[j], B.S[p].back()); B.Q[p].push_back(q);
        applyMove(B.g, alt[j]); playOn(N, B, r, w, out, 0); finish(B, out);
      }
      w.C[i] = mine;
    }
    const Combo m = withSuits(N, g, p, w.C[i], r, 0.3);
    P.S[p].emplace_back(); fillFeats(g, p, m, P.S[p].back()); P.Q[p].push_back(q);
    applyMove(g, m);
  }
}
static void trainGame(const Net& N, Rng& r, Work& w, std::vector<Sample>& out) {
  u64 h[4]; dealHands(r.next(), h);
  const bool sw = r.uni() < SWAPP; if (sw) randomSwap(h, r);
  int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
  static thread_local Play P; newGame(P.g, h, cur, sw);
  for (int q = 0; q < 4; q++) { P.seat[q] = 0; P.S[q].clear(); P.Q[q].clear(); }
  const double u = r.uni(); int own = 4;
  if (u >= SELF) {
    const int me = r.below(4);
    const bool bots = u >= SELF + (1 - SELF) * 0.35;
    for (int q = 0; q < 4; q++) {
      if (q == me || r.uni() < 0.2) continue;
      if (bots && r.uni() < 0.85) {
        P.seat[q] = 2; const double v = r.uni(); own--;
        P.opp[q] = makeOpp(v < 0.6 ? O_STYLE : v < 0.72 ? O_SMART : v < 0.84 ? O_S : v < 0.9 ? O_RULE : v < 0.95 ? O_GREEDY : O_AUTO, q, r.next());
      } else if (!POOL.empty()) { P.seat[q] = 1; own--; netBind(P.old[q], POOL[r.below((u32)POOL.size())], NIN, W1, W2, W3); }
    }
  }
  playOn(N, P, r, w, out, BRANCH / own); finish(P, out);
}

// ---- learning ----
static inline void axpy(float* y, const float* x, float a, int n) { vf* Y = (vf*)y; const vf* X = (const vf*)x; const vf t = a - (vf){}; for (int i = 0; i < n / VL; i++) Y[i] += t * X[i]; }
static void gradSample(const Net& N, const Sample& s, Net& G, float* d1, double* loss) {
  alignas(VB) float x[MAXW], h2[MAXW], h3[MAXW], d2[MAXW], d3[MAXW]; float out[NOUT];
  memcpy(x, N.a, 4 * W1); netSum(N, x, s.f, s.n);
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
  for (int i = 0; i < W1; i++) { if (!(x[i] > 0)) { d1[i] = 0; continue; } d1[i] = vdot(N.B + (size_t)i * W2, d2, W2); axpy(G.B + (size_t)i * W2, d2, x[i], W2); }
  vadd(G.a, d1, W1);
}
// samples a chunk at a time: the first layer's weights get each feature's changes from the whole chunk in one go
#define CHUNK 128
static void gradAll(const Net& N, const std::vector<Sample>& S, Net& G, double* loss) {
  alignas(VB) static thread_local float d1[CHUNK * MAXW]; static thread_local std::vector<u16> at; static thread_local u32 start[NIN + 1];
  for (size_t a = 0; a < S.size(); a += CHUNK) {
    const int k = (int)std::min<size_t>(CHUNK, S.size() - a);
    memset(start, 0, sizeof start);
    for (int i = 0; i < k; i++) { const Sample& s = S[a + i]; gradSample(N, s, G, d1 + (size_t)i * W1, loss); for (int j = 0; j < s.n; j++) start[s.f[j] + 1]++; }
    for (int f = 0; f < NIN; f++) start[f + 1] += start[f];
    at.resize(start[NIN]); { static thread_local u32 w[NIN]; memcpy(w, start, sizeof w); for (int i = 0; i < k; i++) { const Sample& s = S[a + i]; for (int j = 0; j < s.n; j++) at[w[s.f[j]]++] = (u16)i; } }
    Net D = N; D.A = d1;
    for (int f = 0; f < NIN; f++) if (start[f + 1] > start[f]) netSum(D, G.A + (size_t)f * W1, at.data() + start[f], (int)(start[f + 1] - start[f]));
  }
}

// ---- how it does against each kind of player (the network's best play every time, on the same deals each time) ----
static void evalPart(const float* m, int kind, int from, int to, bool swap, double* res) {
  Net N; netBind(N, (float*)m, NIN, W1, W2, W3); static thread_local Work w;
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

int main(int argc, char** argv) {
  for (int i = 1; i < argc; i++) { std::string a = argv[i]; size_t e = a.find('='); if (e != std::string::npos) ARG[a.substr(0, e)] = a.substr(e + 1); }
  const std::string out = ARG.count("out") ? ARG["out"] : "."; const double hours = argN("hours", 1);
  const int T = (int)argN("threads", std::thread::hardware_concurrency()), PER = (int)argN("batch", 16384) / T;
  const double lr0 = argN("lr", 1e-3), lr1 = argN("lr1", 5e-5); const u32 seed0 = (u32)argN("seed", 1);
  TEMP = argN("temp", 0.7); SELF = argN("self", 0.45); LAMBDA = argN("lambda", 1); SWAPP = argN("swap", 0.5); BRANCH = argN("branch", 0); SUITS = argN("suits", 1); BMAX = (int)argN("bmax", 5);
  W1 = (int)argN("w1", 512); W2 = (int)argN("w2", 64); W3 = (int)argN("w3", 64);
  if (ARG.count("init")) { int w[3]; P = loadNet(ARG["init"].c_str(), w); W1 = w[0]; W2 = w[1]; W3 = w[2]; NW = netSize(NIN, W1, W2, W3); }
  else {
    NW = netSize(NIN, W1, W2, W3); P = newFloats(NW); Net N; netBind(N, P, NIN, W1, W2, W3); Rng r(seed0 * 17 + 3);
    for (size_t i = 0; i < (size_t)NIN * W1; i++) N.A[i] = (float)(gauss(r) * 0.08);
    for (size_t i = 0; i < (size_t)W2 * W1; i++) N.B[i] = (float)(gauss(r) * std::sqrt(2.0 / W1));
    for (size_t i = 0; i < (size_t)W3 * W2; i++) N.C[i] = (float)(gauss(r) * std::sqrt(2.0 / W2));
    for (size_t i = 0; i < (size_t)NOUT * W3; i++) N.D[i] = (float)(gauss(r) * 0.01);
  }
  if (ARG.count("init")) { float* c = newFloats(NW); memcpy(c, P, NW * 4); POOL.push_back(c); }
  EMA = newFloats(NW); memcpy(EMA, P, NW * 4); AM = newFloats(NW); AV = newFloats(NW);
  std::vector<float*> GR(T); for (auto& g : GR) g = newFloats(NW);
  std::vector<std::vector<Sample>> S(T); std::vector<std::array<double, 3>> LS(T); std::vector<std::array<double, 4>> ER(T);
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
    Net N, G; netBind(N, P, NIN, W1, W2, W3); netBind(G, GR[id], NIN, W1, W2, W3); std::vector<Sample> carry;
    while (true) {
      // play
      S[id].swap(carry); carry.clear(); long ng = 0;
      while ((int)S[id].size() < PER) { trainGame(N, r, *w, S[id]); ng++; }
      gcount += ng;
      // learn from what was played
      memset(GR[id], 0, NW * 4); LS[id] = {0, 0, 0};
      gradAll(N, S[id], G, LS[id].data());
      S[id].clear();
      bar.arrive_and_wait();
      if (id == 0) { double t = secs() / (hours * 3600); if (t > 1) t = 1; lr = lr1 + (lr0 - lr1) * 0.5 * (1 + std::cos(3.14159265 * t)); it++; for (auto& l : LS) for (int k = 0; k < 3; k++) lsum[k] += l[k]; }
      bar.arrive_and_wait();
      {
        const size_t a = NW / 64 * id / T * 64, b = id == T - 1 ? NW : NW / 64 * (id + 1) / T * 64;
        double cntAll = 0; for (auto& l : LS) cntAll += l[2]; const float inv = (float)(1 / cntAll);
        const float b1 = 0.9f, b2 = 0.999f, c1 = (float)(1 / (1 - std::pow(0.9, (double)it))), c2 = (float)(1 / (1 - std::pow(0.999, (double)it))), L = (float)lr, ed = (float)std::min(0.9995, 1 - 1.0 / (10 + it));
        for (size_t i = a; i < b; i++) {
          float g = 0; for (int k = 0; k < T; k++) g += GR[k][i]; g *= inv;
          AM[i] = b1 * AM[i] + (1 - b1) * g; AV[i] = b2 * AV[i] + (1 - b2) * g * g;
          P[i] -= L * (AM[i] * c1) / (std::sqrt(AV[i] * c2) + 1e-8f);
          EMA[i] = ed * EMA[i] + (1 - ed) * P[i];
        }
      }
      bar.arrive_and_wait();
      if (id == 0) {
        const double t = secs(); phase = 0; games = gcount;
        if (t > hours * 3600) { stop = true; phase = 1; } else if (t - tEval > evEvery) { phase = 1; tEval = t; }
        if (it % 4000 == 0) { float* c = newFloats(NW); memcpy(c, EMA, NW * 4); if (POOL.size() < 24) POOL.push_back(c); else { const int k = rand() % 24; free(POOL[k]); POOL[k] = c; } }
        if (phase || t - tLog > 60) { fprintf(lf, "%.0fs it %ld games %ld (%.0f/s) lr %.2g  loss %.4f win %.4f\n", t, it, games, games / t, lr, lsum[0] / lsum[2], lsum[1] / lsum[2]); fflush(lf); lsum[0] = lsum[1] = lsum[2] = 0; tLog = t; }
      }
      bar.arrive_and_wait();
      if (phase) {
        std::string line;
        for (int e = 0; e < 7; e++) {
          if (id == 0) { evKind = EK[e % 6]; evSwap = e == 6; if (evSwap) evKind = O_STYLE; }
          bar.arrive_and_wait();
          ER[id] = {0, 0, 0, 0}; evalPart(EMA, evKind, evDeals * id / T, evDeals * (id + 1) / T, evSwap, ER[id].data());
          bar.arrive_and_wait();
          if (id == 0) { double a = 0, b = 0, c = 0, n = 0; for (auto& x : ER) { a += x[0]; b += x[1]; c += x[2]; n += x[3]; } const double m = a / n; char buf[120]; snprintf(buf, 120, "  %s%s %+.2f±%.2f (%.0f%%)", ONAME[evKind], evSwap ? "/swap" : "", m, std::sqrt((b / n - m * m) / n), 100 * c / n); line += buf; }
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
