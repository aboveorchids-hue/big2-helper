// How well does what is remembered of the others (search.h Memory) foretell how they play the next hand? Sessions of hands
// against the same three players; before each hand is learned from, how likely it makes the plays the three made in it
// (their real hands known), as the search would take it: a mixture of the remembered ideas and new ones.
//   learn <sessions> <hands> net=<net> <settings> ...       settings: chains=8,burn=80,gap=25,near=0.08,recall=0.7,most=48,fit=0
// Prints the log of that likelihood per seat and hand (nearer 0: better), for the first hand, the second, ...; also for no
// memory at all and for someone who knows what kind of player each is.
//   (env WHO: what the three are: style, random habits (one in four a network), when left out; else a name as in match.cpp.
//   UNKNOWN=1: the search does not know of the kinds saver and bully)
#define B2_TEST
#define main match_main
#include "match.cpp"
#undef main

int main(int argc, char** argv) {
  if (argc < 5) { fprintf(stderr, "learn <sessions> <hands> net=<net> <settings> ...\n"); return 1; }
  const int ses = atoi(argv[1]), hands = atoi(argv[2]), T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(); const Hero me = parse("nn:" + std::string(argv[3]));
  std::vector<Hero> C; for (int i = 4; i < argc; i++) C.push_back(parse("x:" + std::string(argv[i]))); const int nc = (int)C.size(); const u32 seed0 = getenv("SEED") ? atoi(getenv("SEED")) : 1;
  std::vector<std::vector<double>> sum(nc + 2, std::vector<double>(hands, 0)), sq = sum; std::vector<double> ms(nc, 0); long n = 0; std::mutex mu; std::atomic<int> next{0}; std::vector<std::thread> th;
  for (int t = 0; t < T; t++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); const bool unknown = getenv("UNKNOWN") != 0; const std::string who = getenv("WHO") ? getenv("WHO") : "style"; int wk = O_STYLE; for (int i = 0; i < O_N; i++) if (who == ONAME[i]) wk = i; std::unique_ptr<Ctx> c(new Ctx); Search& S = *c->S; Net M; netBind(M, me.net.m.get(), me.net.nin, me.net.w1, me.net.w2, me.net.w3); std::vector<std::unique_ptr<Memory>> mem; for (int i = 0; i < nc; i++) mem.emplace_back(new Memory);
    for (int b; (b = next++) < ses; ) {
      Rng r(seed0 * 77 + b * 7919u); Style st[4]; bool net[4] = {true, false, false, false}; double temp[4] = {0, 0, 0, 0}; for (int q = 1; q < 4; q++) { st[q] = randomStyle(r); net[q] = wk == O_STYLE ? r.uni() < 0.25 : wk == O_NN; temp[q] = 0.5 + 1.5 * r.uni(); }
      Opp ref[4]; for (int q = 1; q < 4; q++) ref[q] = makeOpp(wk == O_NN ? O_S : wk, q, r.next());
      for (auto& m : mem) for (int q = 0; q < 4; q++) { m->n[q] = 0; m->fit[q].on = false; }
      std::vector<std::vector<double>> got(nc + 2, std::vector<double>(hands, 0));
      for (int d = 0; d < hands; d++) {
        u64 h[4]; dealHands(r.next(), h); int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q; Game g; newGame(g, h, cur, 0);
        Opp o[4]; for (int q = 1; q < 4; q++) { if (wk == O_STYLE) { o[q] = makeOpp(O_STYLE, q, r.next()); o[q].st = st[q]; } else { o[q] = ref[q]; o[q].r = Rng(r.next()); } } c->ev.clear();
        for (int k = 0; k < 400 && g.winner < 0; k++) { const int p = g.cur; const Combo m = net[p] ? netMove(M, g, p, S.w, r, temp[p]) : oppMove(g, p, o[p], c->L); c->ev.push_back({p, m.set, pc64(m.set)}); applyMove(g, m); }
        // the hand is over: S set to it, as playGame does
        int count[4]; for (int q = 0; q < 4; q++) count[q] = cnt(g, q); int won = g.winner;
        netBind(S.N, me.net.m.get(), me.net.nin, me.net.w1, me.net.w2, me.net.w3); S.me = 0; searchPrep(S, g.hand[0], count, c->ev.data(), (int)c->ev.size(), 0, PASS(), -1, 0, false, g.played); (void)won;
        g_known = unknown; const SearchOpt def; Rng pr(b * 131u + d);
        auto of = [&](int q, int w, const Habit* hb) { return explain(S, q, g.hand[q], w ? hb : 0); };
        auto mean = [](const std::vector<double>& v) { double m = -1e300, z = 0; for (double x : v) m = std::max(m, x); for (double x : v) z += std::exp(x - m); return m + std::log(z / v.size()); };
        S.o = def; S.o.habit = 0.5; S.mem = 0; S.r = Rng(b * 977u + d);
        for (int q = 1; q < 4; q++) {
          std::vector<double> fresh; for (int i = 0; i < 200; i++) { static thread_local Habit hb; const int w = drawType(S, q, hb); fresh.push_back(of(q, w, &hb)); }
          const double f = mean(fresh); got[0][d] += f / 3; got[1][d] += (net[q] ? of(q, 0, 0) : of(q, 1, wk == O_STYLE ? &st[q].h : &ref[q].st.h)) / 3;
          for (int i = 0; i < nc; i++) {
            const Memory& m = *mem[i]; double v = f;
            if (m.n[q] > 0) { std::vector<double> x; for (int j = 0; j < m.n[q]; j++) x.push_back(of(q, m.who[q][j], &m.hab[q][j])); const double rc = C[i].num("recall", 0.7); std::vector<double> two = {mean(x) + std::log(rc), f + std::log(1 - rc)}; v = mean(two) + std::log(2.0); }
            // (the part drawn from the learned weights, as drawType draws them)
            const double fs = C[i].num("fit", 0); if (fs > 0) {
              FitPost p; if (m.fit[q].on) p = m.fit[q]; else fitPrior(p); Habit hb; std::vector<double> x; for (int j = 0; j < 40; j++) { drawFit(S.r, p, hb); x.push_back(of(q, 1, &hb)); } const double ft = mean(x); const double rc = m.n[q] > 0 ? C[i].num("recall", 0.7) : 0;
              int nf = 0; std::vector<double> y; for (int j = 0; j < m.n[q]; j++) if (m.who[q][j] && m.hab[q][j].kind == H_FIT) nf++; else y.push_back(of(q, m.who[q][j], &m.hab[q][j]));
              const double a1 = rc * nf / std::max(1, m.n[q]) + (1 - rc) * fs, a2 = rc * (double)y.size() / std::max(1, m.n[q]), a3 = (1 - rc) * (1 - fs); std::vector<double> w3 = {ft + std::log(a1), f + std::log(std::max(1e-12, a3))}; if (!y.empty()) w3.push_back(mean(y) + std::log(a2)); v = mean(w3) + std::log((double)w3.size()); }
            got[2 + i][d] += v / 3;
          }
        }
        for (int i = 0; i < nc; i++) {
          const auto a = std::chrono::steady_clock::now(); searchInit(S, b * 1009u + d); S.o = def; S.o.habit = 0.5; S.o.chains = (int)C[i].num("chains", 8); S.nc = S.o.chains; S.o.burn = (int)C[i].num("burn", 80); S.o.gap = (int)C[i].num("gap", 25); S.o.near = C[i].num("near", 0.08); S.o.recall = C[i].num("recall", 0.7); S.o.fit = C[i].num("fit", 0); S.mem = mem[i].get();
          searchLearn(S, *mem[i], (int)C[i].num("most", 48)); if (i == nc - 1) g_known = false; std::lock_guard<std::mutex> l(mu); ms[i] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        }
      }
      std::lock_guard<std::mutex> l(mu); n++; for (int i = 0; i < nc + 2; i++) for (int d = 0; d < hands; d++) { sum[i][d] += got[i][d]; const double x = got[i][d] - got[i < 2 ? 0 : 2][d]; sq[i][d] += x * x; }
    }
  });
  for (auto& t : th) t.join();
  for (int i = 0; i < nc + 2; i++) { printf("%-42s", i == 0 ? "nothing remembered" : i == 1 ? "really known" : argv[2 + i]); double z = 0; for (int d = 0; d < hands; d++) { if (d < 6 || d == hands - 1) printf(" %6.2f", sum[i][d] / n); if (d) z += sum[i][d] / n / (hands - 1); } printf("   after the first %.3f", z); if (i > 1) printf("  %.0f ms a hand", ms[i - 2] / n / hands); if (i > 2) { double m = 0, v = 0; for (int d = 1; d < hands; d++) { const double x = (sum[i][d] - sum[2][d]) / n; m += x / (hands - 1); v += (sq[i][d] / n - x * x) / n; } printf("  vs first setting %+.3f ± %.3f", m, std::sqrt(v) / (hands - 1)); } printf("\n"); }
}
