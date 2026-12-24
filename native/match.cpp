// Whole games with you (seat 0) played by one kind of advice against three opponents of a kind, every kind of advice on
// the same deals (each deal four times, you getting each hand once), as test/match.js but native:
//   match <deals> <opponents> <you> [<you> ...]        env: SEED, JOBS, SWAP=1, TIME=<seconds>, SESSION=<deals>
//   (SESSION: so many deals in a row, 4 games each, against the same three players; an advice with ,memory=1 remembers what
//   it learned of them)
//   (TIME: no new deals after that long; the results are then over the deals played by all)
//   opponents: smart s mix noisy greedy pimc rule auto style, or nn:<net file> (three seats of a network)
//   you: smart | s | b37[:max=600] | nn:net=<file> | search:net=<file>[,deals=200,cand=8,beta=1,temp=2,slip=.15,prior=60,...]
//   any of them with ,save=<file>: every game's result kept there; file:<file> is then compared without playing again (the
//   same SEED, opponents and at least as many deals)
// Prints points per game (± standard error over deals), how often you go out first, and the difference from the first.
#define B2_TLS thread_local
#include "players.h"
#include "search.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <atomic>

struct NetFile { std::shared_ptr<float> m; int nin, w1, w2, w3; };
static NetFile loadNet(const std::string& path) {
  static std::map<std::string, NetFile> seen; static std::mutex mu; std::lock_guard<std::mutex> l(mu);
  auto it = seen.find(path); if (it != seen.end()) return it->second;
  FILE* f = fopen(path.c_str(), "rb"); int h[6];
  if (!f || fread(h, 4, 6, f) != 6 || h[0] != 0x32473243 || (h[1] != NINK && h[1] != NIN && h[1] != NIN1)) { fprintf(stderr, "bad net %s\n", path.c_str()); exit(1); }
  const size_t n = netSize(h[1], h[2], h[3], h[4]); float* m = bigFloats(n + (h[1] + 1 + h[3]) * (size_t)h[2]);
  if (fread(m, 4, n, f) != n) { fprintf(stderr, "short net %s\n", path.c_str()); exit(1); } fclose(f);
  m[n - 1] = 0;
#ifdef B2_HALF
  if (!getenv("NOHALF")) netHalf(m, h[1], h[2], h[3], h[4]);
#endif
  NetFile r{std::shared_ptr<float>(m, free), h[1], h[2], h[3], h[4]}; seen[path] = r; return r;
}
struct Hero { std::string name, spec; std::map<std::string, std::string> o; double num(const char* k, double d) const { auto i = o.find(k); return i == o.end() ? d : atof(i->second.c_str()); } NetFile net, net2; };
static Hero parse(const std::string& s) {
  Hero h; h.spec = s; size_t c = s.find(':'); h.name = s.substr(0, c);
  if (c != std::string::npos) { std::string r = s.substr(c + 1); size_t a = 0; while (a < r.size()) { size_t e = r.find(',', a); if (e == std::string::npos) e = r.size(); std::string kv = r.substr(a, e - a); size_t q = kv.find('='); h.o[kv.substr(0, q)] = q == std::string::npos ? "1" : kv.substr(q + 1); a = e + 1; } }
  if (h.o.count("net")) h.net = loadNet(h.o["net"]);
  return h;
}
struct Info { long deals = 0, dec = 0; double ms = 0; };
struct Ctx { List L; std::unique_ptr<Search> S{new Search}; std::vector<PassRec> passes; std::vector<Seen> hist; std::vector<Ev> ev; const i8* fixWho = nullptr; const Habit* fixHab = nullptr; Memory* mem = nullptr; People* people = nullptr; };

// the search's advice: racing as pool.js does (deals in batches, a play dropped once clearly behind), the network's own
// values counted as `prior` deals
static Combo searchPick(const Hero& h, const Game& g, Ctx& c, u32 seed, Info& info) {
  Search& S = *c.S; netBind(S.N, h.net.m.get(), h.net.nin, h.net.w1, h.net.w2, h.net.w3);
  S.g = g; S.me = 0; S.nh = 0;
  S.o.temp = h.num("temp", 2); S.o.slip = h.num("slip", 0.15); S.o.beta = h.num("beta", 1); S.o.oppTemp = h.num("ot", 0); S.o.stop = (int)h.num("stop", 0); S.o.habit = h.num("habit", 0); S.o.hslip = h.num("hslip", 0.2); S.o.hplay = h.num("hplay", 0); S.o.fit = h.num("fit", 0); S.o.away = h.num("away", 0.05); S.o.ev = h.num("win", 0) > 0 ? 0 : 1; S.o.bonus = h.num("bonus", 0); S.o.chains = (int)h.num("chains", 8); S.o.burn = (int)h.num("burn", 60); S.o.thin = (int)h.num("thin", 8);
  int count[4]; for (int q = 0; q < 4; q++) count[q] = cnt(g, q);
  searchPrep(S, g.hand[0], count, c.ev.data(), (int)c.ev.size(), g.swap, g.last, g.lastP, g.passed, g.first, g.played);
  if (getenv("CHECK")) {   // what the search makes of the plays seen, against the game as it was
    auto same1 = [](const Game& a, const Game& b) { for (int q = 0; q < 4; q++) if (cnt(a, q) != cnt(b, q) || a.by[q] != b.by[q] || a.singles[q] != b.singles[q] || a.pairs[q] != b.pairs[q] || a.fives[q] != b.fives[q] || a.pSingle[q] != b.pSingle[q] || a.pPair[q] != b.pPair[q] || a.pStraight[q] != b.pStraight[q] || a.pFull[q] != b.pFull[q] || a.skipS[q] != b.skipS[q] || a.skipP[q] != b.skipP[q] || a.fiveR[q] != b.fiveR[q] || a.leadS[q] != b.leadS[q] || a.leadP[q] != b.leadP[q]) return false; return a.played == b.played && same(a.last, b.last) && (a.last.type == T_PASS || a.lastP == b.lastP) && a.passed == b.passed && a.cur == b.cur && a.first == b.first; };
    static std::atomic<long> okn{0}, bad{0}; bool good = S.nh == (int)c.hist.size() && same1(S.g, g); for (int k = 0; good && k < S.nh; k++) good = same1(S.h[k].g, c.hist[k].g) && same(S.h[k].m, c.hist[k].m);
    (good ? okn : bad)++; if ((okn + bad) % 1000 == 0) fprintf(stderr, "history: %ld the same, %ld not\n", (long)okn, (long)bad);
  }
  searchInit(S, seed); if (h.num("told", 0) > 0) { S.fixWho = c.fixWho; S.fixHab = c.fixHab; } S.o.recall = h.num("recall", 0.85); S.o.step = h.num("step", 0); S.o.know = (int)h.num("know", 1); S.mem = c.mem; S.people = c.people;
  Combo C[MAXC]; float out[2 * MAXC]; int n = fastCands(g, 0, C); Combo ob;
  if (obviousC(g, 0, C, n, ob)) return ob;
  if (g.last.type != T_PASS) C[n++] = PASS();
  if (n == 1) return C[0];
  netPlays(S.N, g, 0, C, n, out, about(S));
  // the most promising plays by the network
  std::vector<int> ord(n); for (int i = 0; i < n; i++) ord[i] = i;
  // (win=1: going out first counted as 20 points and nothing else; bonus=N: N points more for it)
  std::vector<double> qv(n); for (int i = 0; i < n; i++) qv[i] = S.o.ev ? worth(out + 2 * i, 1, S.o.bonus) : 20 / (1 + std::exp(-(double)out[2 * i + 1]));
  std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return qv[a] > qv[b]; });
  const int K = std::min(n, (int)h.num("cand", 8)); const double gap = h.num("gap", 1e9);
  std::vector<Combo> P; std::vector<double> Q; for (int i = 0; i < K; i++) if (!i || qv[ord[i]] > qv[ord[0]] - gap) { P.push_back(C[ord[i]]); Q.push_back(qv[ord[i]]); }
  if (h.o.count("suits")) for (size_t i = 0; i < P.size(); i++) if (P[i].type != T_PASS) { float v[2] = {0, 0}; const Combo b = bestSuits(S.N, g, 0, P[i], v, about(S)); if (!same(b, P[i])) { P[i] = b; if (S.o.ev && !S.o.bonus) Q[i] = v[0]; } }   // (each in the suits the network likes best, as on the page)
  const int m = (int)P.size(), mx = (int)h.num("deals", 200), mn = std::min(mx, (int)h.num("min", 100)), batch = (int)h.num("batch", 50); const double z = h.num("z", 2.5), prior = h.num("prior", 60);
  if (m == 1 || mx <= 0) return P[0];
  std::vector<std::vector<float>> V(m); std::vector<double> sum(m, 0); std::vector<char> alive(m, 1); int d = 0;
  while (d < mx) {
    for (int b = 0; b < batch && d < mx; b++, d++) {
      Game base; nextDeal(S, base);
      for (int i = 0; i < m; i++) if (alive[i]) { Game x = base; applyMove(x, P[i]); const double s0 = playOutNet(S, x), s = S.o.ev ? s0 + (s0 > 0 ? S.o.bonus : 0) : s0 > 0 ? 20 : 0; sum[i] += s; V[i].push_back((float)s); }
    }
    if (d < mn) continue;
    // (values with the prior: the network's, moved by the same amount for every play to where the simulated ones are)
    double sh = 0; int na = 0; for (int i = 0; i < m; i++) if (alive[i]) { sh += sum[i] / d - Q[i]; na++; } sh /= na;
    auto val = [&](int i) { return (sum[i] + prior * (Q[i] + sh)) / (d + prior); };
    int b = -1; for (int i = 0; i < m; i++) if (alive[i] && (b < 0 || val(i) > val(b))) b = i;
    for (int i = 0; i < m; i++) if (alive[i] && i != b) {
      double s1 = 0, s2 = 0; for (int j = 0; j < d; j++) { const double x = V[b][j] - V[i][j]; s1 += x; s2 += x * x; }
      const double md = s1 / d, se = std::sqrt(std::max(1e-9, s2 / d - md * md) / d); if (val(b) - val(i) > z * se * d / (d + prior)) alive[i] = 0;
    }
    na = 0; for (int i = 0; i < m; i++) na += alive[i]; if (na == 1) break;
  }
  double sh = 0; int na = 0; for (int i = 0; i < m; i++) if (alive[i]) { sh += sum[i] / d - Q[i]; na++; } sh /= na;
  int b = -1; double bv = 0; for (int i = 0; i < m; i++) if (alive[i]) { const double v = (sum[i] + prior * (Q[i] + sh)) / (d + prior); if (b < 0 || v > bv) { b = i; bv = v; } }
  info.deals += d; info.dec++;
  // close=N: a play that splits something up only when nothing that keeps the hand whole is within N points (the page's
  // 差幾分內選不拆組合的)
  const double close = h.num("close", 0);
  if (close > 0) { std::vector<Stat> st; for (int i = 0; i < m; i++) if (!V[i].empty()) st.push_back({P[i], 0, (int)V[i].size(), sum[i] / V[i].size(), !alive[i]}); return preferKeep(g.hand[0], st, P[b], close); }
  return P[b];
}
static Combo heroMove(const Hero& h, const Game& g, Ctx& c, u32 seed, Info& info) {
  if (h.name == "smart") return playSmart(g, 0, c.L);
  if (h.name == "s") return playS(g, 0, c.L);
  if (h.name == "nn" && h.o.count("close")) {
    Search& S = *c.S; netBind(S.N, h.net.m.get(), h.net.nin, h.net.w1, h.net.w2, h.net.w3); Combo C[MAXC]; float out[2 * MAXC]; int n = fastCands(g, 0, C); Combo ob;
    if (obviousC(g, 0, C, n, ob)) return ob; if (g.last.type != T_PASS) C[n++] = PASS(); if (n == 1) return C[0]; netPlays(S.N, g, 0, C, n, out);
    std::vector<Stat> st; int b = 0; for (int i = 0; i < n; i++) { st.push_back({C[i], 0, 1, out[2 * i], false}); if (out[2 * i] > out[2 * b]) b = i; }
    return preferKeep(g.hand[0], st, C[b], h.num("close", 0));
  }
  if (h.name == "nn" && h.o.count("ext")) {   // ext=1: every choice of suits, not only the one leaving the highest cards
    Search& S = *c.S; netBind(S.N, h.net.m.get(), h.net.nin, h.net.w1, h.net.w2, h.net.w3); static thread_local Combo C[MAXL + 1]; static thread_local float out[2 * MAXL + 2]; genLegal(g, 0, c.L); Combo ob;
    if (obvious(g, 0, c.L, ob)) return ob; int n = c.L.n; for (int i = 0; i < n; i++) C[i] = c.L.a[i]; if (g.last.type != T_PASS) C[n++] = PASS(); if (n == 1) return C[0]; netPlays(S.N, g, 0, C, n, out);
    int b = 0; for (int i = 1; i < n; i++) if (out[2 * i] > out[2 * b]) b = i; return C[b];
  }
  if (h.name == "nn") {
    Search& S = *c.S; netBind(S.N, h.net.m.get(), h.net.nin, h.net.w1, h.net.w2, h.net.w3); Rng r(1); const float* off = 0;
    if (c.mem) { S.me = 0; searchInit(S, seed); S.o.know = (int)h.num("know", 1); S.mem = c.mem; off = about(S); }   // (what is known of the others, for a network that asks)
    const Combo m = netMove(S.N, g, 0, S.w, r, 0, h.num("win", 0) > 0 ? 0 : 1, h.num("bonus", 0), off); return h.o.count("suits") ? bestSuits(S.N, g, 0, m, 0, off) : m;
  }
  if (h.name == "search") return searchPick(h, g, c, seed, info);
  // b37: the page's advice before the network (神幣優先, its settings; max: the most deals, 3000 there)
  genLegal(g, 0, c.L); List& L = c.L;
  if (!L.n) return PASS();
  int f = -1; for (int i = 0; i < L.n; i++) if (sizeOf(L.a[i]) == cnt(g, 0) && (f < 0 || winnerMult(L.a[i]) > winnerMult(L.a[f]))) f = i;
  if (f >= 0) return L.a[f];
  if (L.n == 1 && g.last.type == T_PASS) return L.a[0];
  PimcPol pol; pol.adapt = true; pol.mx = (int)h.num("max", 3000); pol.mn = std::min(300, pol.mx); pol.nest = (int)h.num("nest", 2); pol.passes = &c.passes; pol.passW = 0.3; pol.passMode = 2; pol.seed = seed;
  PimcOut r = choosePIMC(g, 0, L, pol); info.deals += r.deals; info.dec++;
  return preferKeep(g.hand[0], r.st, r.card, h.num("close", 2));
}
static void swapHands(u64* h, u32 seed, u64 mine, bool useMine) { Rng r(seed); u64 gave[4]; for (int q = 0; q < 4; q++) gave[q] = q == 0 && useMine ? mine : autoSwap(h[q]); swapCards(h, gave, r); }
// the hand is over: what it says about the three, into c.mem
static void learnHand(const Hero& h, const Game& g, Ctx& c, u32 seed) {
  Search& S = *c.S; int count[4]; for (int q = 0; q < 4; q++) count[q] = std::max(1, cnt(g, q)); const u64 mine = g.hand[0] ? g.hand[0] : 0;
  netBind(S.N, h.net.m.get(), h.net.nin, h.net.w1, h.net.w2, h.net.w3); S.me = 0; searchPrep(S, mine, count, c.ev.data(), (int)c.ev.size(), g.swap, PASS(), -1, 0, false, g.played);
  searchInit(S, seed); S.mem = c.mem; S.people = c.people; S.o.recall = h.num("recall", 0.85); S.o.step = h.num("step", 0); S.o.habit = h.num("habit", 0); S.o.fit = h.num("fit", 0); S.o.burn = (int)h.num("lburn", 400); S.o.gap = (int)h.num("lgap", 100);
  if (h.num("cards", 0) > 0) { searchKnow(S); FitSeen e; for (int q = 1; q < 4; q++) { fitLearn(S, q, &g.hand[q], 1, S.post[q], e); fitAdd(c.mem->fit[q], e); } }   // (cards=1: their weights only, told what they held: quick)
  else { static thread_local Learned got; searchLearn(S, got, 48); memoryAdd(*c.mem, c.people, got, S.o.turn); }
}
struct Res { double pts; int win; };
static Res playGame(u32 seed, int rot, const Hero& h, int kind, const Hero* oppNet, Ctx& c, Info& info, bool swap, const Opp* same3 = nullptr) {
  u64 h0[4], hd[4]; dealHands(seed, h0); for (int q = 0; q < 4; q++) hd[q] = h0[(q + rot) & 3];
  if (swap) swapHands(hd, seed ^ 0x5bd1e995u ^ rot, 0, false);
  int cur = 0; for (int q = 0; q < 4; q++) if (hd[q] & 1) cur = q;
  Game g; newGame(g, hd, cur, swap); Opp o[4]; for (int q = 1; q < 4; q++) o[q] = makeOpp(oppNet ? O_S : kind, q, (u64)seed * 4 + rot);
  if (same3) for (int q = 1; q < 4; q++) { const Rng r = o[q].r; o[q] = same3[q]; o[q].r = r; }
  i8 fw[4] = {0, 1, 1, 1}; Habit fh[4]; if (kind == O_STYLE) { for (int q = 1; q < 4; q++) fh[q] = o[q].st.h; c.fixWho = fw; c.fixHab = fh; }
  c.passes.clear(); c.hist.clear(); c.ev.clear(); Net ON; if (oppNet) netBind(ON, oppNet->net.m.get(), oppNet->net.nin, oppNet->net.w1, oppNet->net.w2, oppNet->net.w3); Rng nr(seed * 31 + rot);
  for (int k = 1; g.winner < 0 && k <= 400; k++) {
    const int p = g.cur; Combo m;
    if (!p) m = heroMove(h, g, c, (u32)((u64)seed * 131 + rot * 17 + k * 7), info);
    else {
      if (!oppNet) m = oppMove(g, p, o[p], c.L); else if (oppNet->name == "search") { Hero x; m = PASS(); } else m = netMove(ON, g, p, c.S->w, nr, oppNet->num("temp", 0));
      if (m.type == T_PASS && g.last.type != T_PASS) c.passes.push_back({p, g.last});
      Seen e; e.g = g; e.m = m; e.later = 0; c.hist.push_back(e);
    }
    c.ev.push_back({p, m.set, pc64(m.set)});
    applyMove(g, m);
  }
  if (c.mem) learnHand(h, g, c, seed + rot);
  return {pointsFor(g, 0), g.winner == 0};
}
int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "match <deals> <opponents> <you> ...\n"); return 1; }
  int deals = atoi(argv[1]); const double limit = getenv("TIME") ? atof(getenv("TIME")) : 1e18; std::string opp = argv[2]; std::vector<Hero> H; for (int i = 3; i < argc; i++) H.push_back(parse(argv[i]));
  const u32 seed0 = getenv("SEED") ? (u32)atoll(getenv("SEED")) : 1; const int T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(); const bool swap = getenv("SWAP") && *getenv("SWAP") == '1';
  int kind = -1; for (int i = 0; i < O_N; i++) if (opp == ONAME[i]) kind = i;
  Hero on; const bool useNet = opp.rfind("nn:", 0) == 0; if (useNet) on = parse(opp.find('=') == std::string::npos ? "nn:net=" + opp.substr(3) : opp); else if (kind < 0) { fprintf(stderr, "opponents? %s\n", opp.c_str()); return 1; }
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::vector<Res>> R(H.size(), std::vector<Res>(deals * 4)); std::vector<Info> I(H.size()); std::mutex mu; std::atomic<int> next{0};
  std::vector<std::thread> th;
  std::vector<char> done(H.size(), 0), full(deals, 0);
  for (size_t i = 0; i < H.size(); i++) if (H[i].name == "file") {
    const std::string path = H[i].spec.substr(5); FILE* f = fopen(path.c_str(), "rb"); double x[2]; int k = 0; char key[96] = {0}; std::string want = opp.substr(0, 60) + "|" + std::to_string(seed0) + "|" + (swap ? "swap" : "") + (getenv("SESSION") ? "|session " + std::string(getenv("SESSION")) : "");
    if (!f || fread(key, 1, 96, f) != 96 || want.substr(0, 95) != key) { fprintf(stderr, "%s: not there, or other games (%s)\n", path.c_str(), key); return 1; }
    while (k < deals * 4 && fread(x, 8, 2, f) == 2) R[i][k++] = {x[0], (int)x[1]}; fclose(f);
    if (k < deals * 4) { fprintf(stderr, "%s: only %d games\n", path.c_str(), k); return 1; } done[i] = 1;
  }
  for (int t = 0; t < T; t++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); std::vector<Info> in(H.size());
    const int ses = getenv("SESSION") ? atoi(getenv("SESSION")) : 0;
    if (ses > 0) {   // whole sessions against the same three
      std::unique_ptr<Memory> mem(new Memory);
      for (int b; (b = next++) < deals / ses; ) {
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > limit) break;
        Opp three[4]; for (int q = 1; q < 4; q++) three[q] = makeOpp(useNet ? O_S : kind, q, (u64)seed0 * 77 + b * 7919u);
        for (size_t i = 0; i < H.size(); i++) if (!done[i]) {
          memoryClear(*mem); c->mem = H[i].num("memory", 0) > 0 ? mem.get() : nullptr;
          for (int d = b * ses; d < (b + 1) * ses; d++) for (int rot = 0; rot < 4; rot++) { const auto a = std::chrono::steady_clock::now(); R[i][d * 4 + rot] = playGame((u32)(seed0 + (u64)d * 2654435761ull), rot, H[i], kind, useNet ? &on : nullptr, *c, in[i], swap, three); in[i].ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); }
        }
        for (int d = b * ses; d < (b + 1) * ses; d++) full[d] = 1;
      }
    }
    else for (int d; (d = next++) < deals; ) { if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > limit) break; const u32 seed = (u32)(seed0 + (u64)d * 2654435761ull); for (int rot = 0; rot < 4; rot++) for (size_t i = 0; i < H.size(); i++) { if (done[i]) continue; const auto a = std::chrono::steady_clock::now(); R[i][d * 4 + rot] = playGame(seed, rot, H[i], kind, useNet ? &on : nullptr, *c, in[i], swap); in[i].ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); } full[d] = 1; }
    std::lock_guard<std::mutex> l(mu); for (size_t i = 0; i < H.size(); i++) { I[i].deals += in[i].deals; I[i].dec += in[i].dec; I[i].ms += in[i].ms; }
  });
  for (auto& t : th) t.join();
  { int k = 0; for (int d = 0; d < deals; d++) if (full[d]) { if (k != d) for (auto& r : R) for (int q = 0; q < 4; q++) r[k * 4 + q] = r[d * 4 + q]; k++; } if (k < deals) { deals = k; for (auto& r : R) r.resize(k * 4); } if (!k) { printf("no deal finished in time\n"); return 0; } }
  for (size_t i = 0; i < H.size(); i++) if (H[i].o.count("save")) {
    FILE* f = fopen(H[i].o["save"].c_str(), "wb"); char key[96] = {0}; std::string want = opp.substr(0, 60) + "|" + std::to_string(seed0) + "|" + (swap ? "swap" : "") + (getenv("SESSION") ? "|session " + std::string(getenv("SESSION")) : ""); strncpy(key, want.c_str(), 95); fwrite(key, 1, 96, f);
    for (auto& r : R[i]) { double x[2] = {r.pts, (double)r.win}; fwrite(x, 8, 2, f); } fclose(f);
  }
  printf("%d deals x 4 seats = %d games, opponents %s%s, %.0f s\n", deals, deals * 4, opp.c_str(), swap ? ", swap games" : "", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
  auto stat = [&](const std::vector<double>& v, double& m, double& se) { m = 0; for (double x : v) m += x; m /= v.size(); double s = 0; for (double x : v) s += (x - m) * (x - m); se = std::sqrt(s / std::max<size_t>(1, v.size() - 1) / v.size()); };
  std::vector<double> base;
  for (size_t i = 0; i < H.size(); i++) {
    std::vector<double> v(deals), w(deals); int big = 0; for (int d = 0; d < deals; d++) { v[d] = w[d] = 0; for (int r = 0; r < 4; r++) { v[d] += R[i][d * 4 + r].pts / 4; w[d] += R[i][d * 4 + r].win / 4.0; if (R[i][d * 4 + r].pts <= -20) big++; } }
    double m, se, wm, wse; stat(v, m, se); stat(w, wm, wse);
    std::string nm = H[i].spec; if (nm.size() > 70) nm = nm.substr(0, 20) + ".." + nm.substr(nm.size() - 48);
    printf("%-60s %+7.2f ± %.2f  win %.1f%%  -20: %.1f%%", nm.c_str(), m, se, 100 * wm, 100.0 * big / (deals * 4));
    if (I[i].dec) printf("  deals %.0f, %.0f ms/decision", (double)I[i].deals / I[i].dec, I[i].ms / I[i].dec);
    if (!i) base = v; else { std::vector<double> x(deals); for (int d = 0; d < deals; d++) x[d] = v[d] - base[d]; double dm, ds; stat(x, dm, ds); printf("   vs first %+.2f ± %.2f", dm, ds); }
    printf("\n");
  }
  return 0;
}
