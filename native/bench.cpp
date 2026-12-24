// How good are the search's choices? Answered on a set of positions whose plays have been worked out beforehand, which
// takes a small part of the games that whole matches would need.
//   bench make <file> <positions> net=<your later plays> opp=<net of the network opponents> [deals=300]
//   (a third of them against "strangers": players of ways neither the training nor the search knows, see players.h)
//   bench test <file> <advice> [<advice> ...]          advice as in match.cpp: nn:net=... | search:net=...,deals=...
// make: positions where you had a choice (one in five of all there were, or three with hist), from games against opponents of many kinds
// (networks with some chance in their play, players of random habits). What every play is worth: the others' hands drawn from all that such opponents could
// hold after playing as they did (a chain that starts from the real hands, so each deal is as likely as it should be),
// the game played out with the real opponents' ways and the network for you.
// test: the average worth of what each advice picks, against the network's own first choice.
// hist=8 (make): each table's three have played so many hands with you before, and what the search learned from them (with
// fit=, recall=, lburn=, lgap= as in match.cpp) is kept with the positions, for an advice with memory=1. UNKNOWN=1 (both):
// the search does not know of the kinds saver and bully, so they stay strangers.
#define B2_TEST
#define main match_main
#include "match.cpp"
#undef main

struct Pos { Game g; int n, ne, kind, ses; Combo C[64]; float V[64]; Ev ev[MAXH]; i8 who[4]; Habit hab[4]; };
struct Table { Opp o[4]; bool net[4]; Net N; double temp; };   // the three others: a network with chance, or a habit player
static double probOf(const Game& g, int q, const Combo& m, Table& T, Scratch& w, List& L) {   // how likely seat q was to play m here
  const u64 mk1 = countsKey(m.set);
  auto is = [&](const Combo& c) { return c.type == m.type && countsKey(c.set) == mk1; };
  if (T.net[q]) {
    int n = fastCands(g, q, w.C); Combo ob; if (obviousC(g, q, w.C, n, ob)) return is(ob) ? 1 : 0;
    if (g.last.type != T_PASS) w.C[n++] = PASS(); if (n == 1) return is(w.C[0]) ? 1 : 0;
    netPlays(T.N, g, q, w.C, n, w.out); double b = -1e9, z = 0, p = 0; for (int i = 0; i < n; i++) b = std::max(b, (double)w.out[2 * i]);
    for (int i = 0; i < n; i++) { const double e = std::exp((w.out[2 * i] - b) / T.temp); z += e; if (is(w.C[i])) p += e; } return p / z;
  }
  if (T.o[q].kind == O_SAVER || T.o[q].kind == O_BULLY) { const Combo c = oppMove(g, q, T.o[q], L); return is(c) ? 0.97 : 0.03 / 6; }
  const Style& s = T.o[q].st; genLegal(g, q, L); if (!L.n) return m.type == T_PASS ? 1 : 0;
  const int nH = cnt(g, q); for (int i = 0; i < L.n; i++) if (sizeOf(L.a[i]) == nH) return is(L.a[i]) ? 1 : 0;
  const bool lead = g.last.type == T_PASS; if (lead && L.n == 1) return is(L.a[0]) ? 1 : 0;
  const Combo base = habitChoice(g, q, L, s.h);
  double p = (1 - s.slip) * (is(base) ? 1 : 0);
  if (s.slip > 0) p += s.slip * 0.5 * ((is(topS(g, q, L, s.w, 1)) ? 1 : 0) + (is(topS(g, q, L, s.w, 2)) ? 1 : 0));
  return lead ? p : (1 - s.lazy) * p + s.lazy * (m.type == T_PASS ? 1 : 0);
}
static Combo moveOf(const Game& g, int q, Table& T, Ctx& c, Rng& r) { return T.net[q] ? netMove(T.N, g, q, c.S->w, r, T.temp) : oppMove(g, q, T.o[q], c.L); }

static std::atomic<long> games{0}, choices{0};
static void makePart(int id, int T, int want, const Hero& me, const Hero& on, int deals, u32 seed, std::vector<Pos>& out, const Hero& how, std::vector<std::unique_ptr<Memory>>& mems) {
  const int hist0 = (int)how.num("hist", 0); g_known = getenv("UNKNOWN") != 0;
  g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); Search& S = *c->S; Rng r(seed * 7919u + id * 104729u);
  Net M; netBind(M, me.net.m.get(), me.net.nin, me.net.w1, me.net.w2, me.net.w3); Table tb; netBind(tb.N, on.net.m.get(), on.net.nin, on.net.w1, on.net.w2, on.net.w3);
  while ((int)out.size() < want / T) {
    const int kind = r.below(3); tb.temp = kind == 2 ? 3 + 4 * r.uni() : 0.5 + 1.5 * r.uni();
    for (int q = 1; q < 4; q++) { const int z = r.below(3); tb.net[q] = kind == 0 || (kind == 2 && !z); tb.o[q] = makeOpp(kind == 2 ? (z == 1 ? O_SAVER : O_BULLY) : O_STYLE, q, r.next()); }
    if (hist0) {
      mems.emplace_back(new Memory); Memory& mem = *mems.back(); memoryClear(mem);
      for (int d = 0; d < hist0; d++) {
        u64 h[4]; dealHands(r.next(), h); int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q; Game g; newGame(g, h, cur, 0); std::vector<Ev> ev;
        for (int k = 0; k < 400 && g.winner < 0; k++) { const int p = g.cur; const Combo m = p ? moveOf(g, p, tb, *c, r) : netMove(M, g, 0, S.w, r, 0.7); ev.push_back({p, m.set, pc64(m.set)}); applyMove(g, m); }
        int count[4]; for (int q = 0; q < 4; q++) count[q] = cnt(g, q);
        S.N = M; S.me = 0; searchPrep(S, g.hand[0], count, ev.data(), (int)ev.size(), 0, PASS(), -1, 0, false, g.played); S.o = SearchOpt(); S.o.habit = 0.5; S.o.fit = how.num("fit", 0); S.o.recall = how.num("recall", 0.9); S.o.burn = (int)how.num("lburn", 400); S.o.gap = (int)how.num("lgap", 100); searchInit(S, r.next()); S.mem = &mem; static thread_local Learned got; searchLearn(S, got, 48); memoryAdd(mem, nullptr, got, S.o.turn);
      }
    }
    for (int hand = 0; hand < (hist0 ? 4 : 1) && (int)out.size() < want / T; hand++) {
    u64 h[4]; dealHands(r.next(), h); const bool sw = r.below(2); if (sw) swapHands(h, r.next(), 0, false);
    int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
    Game g; newGame(g, h, cur, sw); std::vector<Seen> hist; std::vector<Ev> ev; std::vector<Game> mine; std::vector<int> nh, nev;
    for (int k = 0; k < 400 && g.winner < 0; k++) {
      const int p = g.cur; Combo m;
      if (p) { m = moveOf(g, p, tb, *c, r); hist.push_back({g, m, 0}); }
      else {
        int n = fastCands(g, 0, S.w.C); Combo ob;
        if (!obviousC(g, 0, S.w.C, n, ob) && n + (g.last.type != T_PASS) > 1) { mine.push_back(g); nh.push_back((int)hist.size()); nev.push_back((int)ev.size()); }
        m = netMove(M, g, 0, S.w, r, 0.7);
      }
      ev.push_back({p, m.set, pc64(m.set)}); applyMove(g, m);
    }
    games++; choices += (long)mine.size();
    // (each choice taken with the same chance, whatever the rest of the game was like: one in five, or three with hist)
    for (int at = 0; at < (int)mine.size() && (int)out.size() < want / T; at++) { if (r.uni() > (hist0 ? 0.6 : 0.2)) continue; Pos P; P.g = mine[at]; P.kind = kind; P.ses = (int)mems.size() - 1; for (int q = 0; q < 4; q++) { P.who[q] = q && !tb.net[q]; P.hab[q] = q ? tb.o[q].st.h : Habit(); } P.ne = nev[at]; if (P.ne > MAXH) continue; for (int i = 0; i < P.ne; i++) P.ev[i] = ev[i];
    int n = fastCands(P.g, 0, S.w.C); if (P.g.last.type != T_PASS) S.w.C[n++] = PASS(); if (n > 64) continue;
    P.n = n; for (int i = 0; i < n; i++) { P.C[i] = S.w.C[i]; P.V[i] = 0; }
    const int nk = nh[at]; { u64 later[4] = {0, 0, 0, 0}; for (int k = nk - 1; k >= 0; k--) { const int q = hist[k].g.cur; later[q] |= hist[k].m.set; hist[k].later = later[q]; } }
    // the chain over the others' hands, from the real ones
    auto lik = [&](int q, u64 H) { double s = 0; for (int k = 0; k < nk; k++) if (hist[k].g.cur == q) { Game t = hist[k].g; t.hand[q] = H | hist[k].later; const double p = probOf(t, q, hist[k].m, tb, S.w, c->L); if (p <= 0) return -1e18; s += std::log(p); } return s; };
    u64 H[4]; double lw[4]; for (int q = 1; q < 4; q++) { H[q] = P.g.hand[q]; lw[q] = lik(q, H[q]); }
    for (int d = 0; d < deals; d++) {
      for (int t = 0; t < 12; t++) {
        const int a = 1 + r.below(3), b = 1 + (a - 1 + 1 + r.below(2)) % 3; if (!H[a] || !H[b]) continue;
        const int u = r.below(10); int k = std::min({u < 6 ? 1 : u < 9 ? 2 : 3, pc64(H[a]), pc64(H[b])}); u64 xa = 0, xb = 0;
        for (int i = 0; i < k; i++) { u64 z = H[a] & ~xa; for (int j = r.below(pc64(z)); j > 0; j--) z &= z - 1; xa |= z & -z; z = H[b] & ~xb; for (int j = r.below(pc64(z)); j > 0; j--) z &= z - 1; xb |= z & -z; }
        const u64 na = (H[a] & ~xa) | xb, nb = (H[b] & ~xb) | xa; const double lu = std::log((r.next() + 1.0) / 4294967297.0), la = lik(a, na);
        if (la + 0 - lw[a] - lw[b] < lu) continue; const double lb = lik(b, nb); if (la + lb - lw[a] - lw[b] < lu) continue;
        H[a] = na; H[b] = nb; lw[a] = la; lw[b] = lb;
      }
      Game base = P.g; for (int q = 1; q < 4; q++) base.hand[q] = H[q];
      const u32 rs = r.next();
      for (int i = 0; i < n; i++) { Game x = base; applyMove(x, P.C[i]); Rng rr(rs); for (int q = 1; q < 4; q++) tb.o[q].r = Rng(rs + q); for (int k = 0; k < 400 && x.winner < 0; k++) applyMove(x, x.cur ? moveOf(x, x.cur, tb, *c, rr) : netMove(M, x, 0, S.w, rr, 0)); P.V[i] += (float)(pointsFor(x, 0) / deals); }
    }
    out.push_back(P);
    }
    }
  }
}
int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "bench make <file> <positions> net= opp= | bench test <file> <advice> ...\n"); return 1; }
  const int T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(); std::vector<std::thread> th;
  if (!strcmp(argv[1], "make")) {
    std::map<std::string, std::string> a; for (int i = 4; i < argc; i++) { std::string s = argv[i]; size_t e = s.find('='); a[s.substr(0, e)] = s.substr(e + 1); }
    std::string all = "x:"; for (int i = 4; i < argc; i++) all += std::string(i > 4 ? "," : "") + argv[i]; all.replace(all.find("net="), 4, "nt="); const Hero me = parse("nn:net=" + a["net"]), on = parse("nn:net=" + a["opp"]), how = parse(all); const int want = atoi(argv[3]), deals = a.count("deals") ? atoi(a["deals"].c_str()) : 300; const u32 seed = getenv("SEED") ? atoi(getenv("SEED")) : 1;
    std::vector<std::vector<Pos>> out(T); std::vector<std::vector<std::unique_ptr<Memory>>> mems(T); for (int t = 0; t < T; t++) th.emplace_back([&, t] { makePart(t, T, want, me, on, deals, seed, out[t], how, mems[t]); }); for (auto& t : th) t.join();
    FILE* f = fopen(argv[2], "wb"); int n = 0, sz = sizeof(Pos); int nm = 0; for (int t = 0; t < T; t++) { n += (int)out[t].size(); for (auto& p : out[t]) p.ses += nm; nm += (int)mems[t].size(); } fwrite(&n, 4, 1, f); fwrite(&sz, 4, 1, f); for (auto& o : out) for (auto& p : o) fwrite(&p, sizeof(Pos), 1, f); fwrite(&nm, 4, 1, f); for (auto& m : mems) for (auto& x : m) fwrite(x.get(), sizeof(Memory), 1, f); fclose(f); printf("%d positions; you have %.2f choices a game\n", n, (double)choices / games); return 0;
  }
  FILE* f = fopen(argv[2], "rb"); int n, sz; if (!f || fread(&n, 4, 1, f) != 1 || fread(&sz, 4, 1, f) != 1 || sz != (int)sizeof(Pos)) { fprintf(stderr, "bad set\n"); return 1; }
  std::vector<Pos> P(n); if (fread(P.data(), sizeof(Pos), n, f) != (size_t)n) return 1; int nm = 0; std::vector<Memory> mems; if (fread(&nm, 4, 1, f) == 1 && nm > 0) { mems.resize(nm); if (fread(mems.data(), sizeof(Memory), nm, f) != (size_t)nm) return 1; } fclose(f);
  std::vector<Hero> H; H.push_back(parse(argv[3])); { Hero b = H[0]; b.name = "nn"; b.spec = "nn"; b.o.erase("suits"); H.insert(H.begin(), b); } for (int i = 4; i < argc; i++) H.push_back(parse(argv[i]));
  if (getenv("N")) n = std::min(n, atoi(getenv("N"))); std::vector<std::vector<float>> R(H.size(), std::vector<float>(n)); std::vector<Info> I(H.size()); std::mutex mu; std::atomic<int> next{0};
  // KEEP=<folder>: what each advice picked is kept there, and taken from there when asked for again
  const char* keep = getenv("KEEP"); std::vector<char> had(H.size(), 0);
  auto keepName = [&](size_t h) { std::string k = std::string(argv[2]) + " " + H[h].spec; if (H[h].spec == "nn") k += H[1].spec.substr(H[1].spec.find("net=")).substr(0, H[1].spec.substr(H[1].spec.find("net=")).find(',')); for (auto& x : k) if (!isalnum((unsigned char)x) && x != '=' && x != '.' && x != ',') x = '_'; return std::string(keep) + "/" + (k.size() > 200 ? k.substr(k.size() - 200) : k); };
  if (keep) for (size_t h = 0; h < H.size(); h++) { FILE* f = fopen(keepName(h).c_str(), "rb"); if (!f) continue; double ms; if (fread(&ms, 8, 1, f) == 1 && fread(R[h].data(), 4, n, f) == (size_t)n) { had[h] = 1; I[h].ms = ms * n; } fclose(f); }
  for (int t = 0; t < T; t++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); std::vector<Info> in(H.size());
    g_known = getenv("UNKNOWN") != 0;
    for (int i; (i = next++) < n; ) for (size_t h = 0; h < H.size(); h++) if (!had[h]) {
      c->mem = H[h].num("memory", 0) > 0 && !mems.empty() ? &mems[P[i].ses] : nullptr;
      c->ev.assign(P[i].ev, P[i].ev + P[i].ne);
      { c->passes.clear(); Combo last = PASS(); for (const Ev& e : c->ev) if (e.n) classify(e.set, last); else if (e.seat) c->passes.push_back({e.seat, last}); }   /* for b37 */ c->fixWho = P[i].who; c->fixHab = P[i].hab; const auto a = std::chrono::steady_clock::now(); const Combo m = heroMove(H[h], P[i].g, *c, 1000u + i, in[h]); in[h].ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
      int k = -1; for (int j = 0; j < P[i].n; j++) if (same(P[i].C[j], m)) k = j; if (k < 0) for (int j = 0; j < P[i].n; j++) if (P[i].C[j].type == m.type && countsKey(P[i].C[j].set) == countsKey(m.set)) k = j; R[h][i] = k < 0 ? -99 : P[i].V[k];
    }
    std::lock_guard<std::mutex> l(mu); for (size_t h = 0; h < H.size(); h++) { I[h].deals += in[h].deals; I[h].dec += in[h].dec; I[h].ms += in[h].ms; }
  });
  for (auto& t : th) t.join();
  if (keep) for (size_t h = 0; h < H.size(); h++) if (!had[h]) { FILE* f = fopen(keepName(h).c_str(), "wb"); const double ms = I[h].ms / n; if (f) { fwrite(&ms, 8, 1, f); fwrite(R[h].data(), 4, n, f); fclose(f); } }
  double best = 0; for (int i = 0; i < n; i++) best += *std::max_element(P[i].V, P[i].V + P[i].n) / n;
  double b0 = 0; for (int i = 0; i < n; i++) b0 += R[0][i] / n; printf("%d positions; the best play each time would gain %+.3f a decision over the network's first choice (part of it luck in working them out)\n", n, best - b0);
  for (size_t h = 1; h < H.size(); h++) {
    double m[4] = {0, 0, 0, 0}, s = 0, k[4] = {0, 0, 0, 0}, sq[4] = {0, 0, 0, 0}; int diff = 0; for (int i = 0; i < n; i++) { const double d = R[h][i] - R[0][i]; m[3] += d; s += d * d; k[3]++; m[P[i].kind] += d; sq[P[i].kind] += d * d; k[P[i].kind]++; if (d) diff++; }
    const double a = m[3] / n, se = std::sqrt((s / n - a * a) / n); std::string nm = H[h].spec; const size_t q = nm.find("net="); if (q != std::string::npos) { const size_t e = nm.find(',', q); nm = nm.substr(0, q) + (e == std::string::npos ? "" : nm.substr(e + 1)); }
    auto e = [&](int j) { const double x = m[j] / std::max(1.0, k[j]); return std::sqrt((sq[j] / std::max(1.0, k[j]) - x * x) / std::max(1.0, k[j])); };
    printf("%-52s %+.3f ± %.3f a decision (networks %+.2f±%.2f, habits %+.2f±%.2f, strangers %+.2f±%.2f)  other %.0f%%  %.0f ms", nm.c_str(), a, se, m[0] / k[0], e(0), m[1] / k[1], e(1), m[2] / std::max(1.0, k[2]), e(2), 100.0 * diff / n, I[h].ms / n);
    if (h > 1) {   // against the first advice, on the same positions
      double v[4] = {0, 0, 0, 0}, v2[4] = {0, 0, 0, 0}; for (int i = 0; i < n; i++) { const double d = R[h][i] - R[1][i]; v[3] += d; v2[3] += d * d; v[P[i].kind] += d; v2[P[i].kind] += d * d; }
      printf("   vs first"); const char* nm3[4] = {" n", " h", " s", ""}; for (int j : {3, 0, 1, 2}) { const double c = std::max(1.0, k[j]), x = v[j] / c; printf("%s %+.3f±%.3f", nm3[j], x, std::sqrt((v2[j] / c - x * x) / c)); }
    }
    printf("\n"); fflush(stdout);
  }
}
