// How well does what is remembered of the others (search.h Memory, People) foretell how they play the next hand? Sessions of
// hands against the same three players; before each hand is learned from, how likely it makes the plays the three made in
// it (their real hands known), as the search would take it: ideas drawn as it draws them.
//   learn <sessions> <hands> net=<net> <settings> ...       settings: chains=8,burn=400,gap=100,near=0.08,recall=0.85,
//                                                           habit=0.5,fit=0.2,most=48,memory=1,people=0,turn=0.5
// Prints the log of that likelihood per seat and hand (nearer 0: better), for the first hand, the second, ...; also for
// someone who knows what kind of player each is. people=1: what was learned of the people of the sessions before is kept
// (each thread has its own row of sessions).
//   env WHO: what the three are: style, random habits (one in four a network), when left out; else a name as in match.cpp.
//   CHANGE=<hand>: from that hand on, three others sit there. UNKNOWN=1: the search does not know of the kinds saver and bully
#define B2_TEST
#define main match_main
#include "match.cpp"
#undef main

int main(int argc, char** argv) {
  if (argc < 5) { fprintf(stderr, "learn <sessions> <hands> net=<net> <settings> ...\n"); return 1; }
  const int ses = atoi(argv[1]), hands = atoi(argv[2]), T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(), change = getenv("CHANGE") ? atoi(getenv("CHANGE")) : 0; const Hero me = parse("nn:" + std::string(argv[3]));
  std::vector<Hero> C; for (int i = 4; i < argc; i++) C.push_back(parse("x:" + std::string(argv[i]))); const int nc = (int)C.size(); const u32 seed0 = getenv("SEED") ? atoi(getenv("SEED")) : 1;
  std::vector<std::vector<double>> sum(nc + 1, std::vector<double>(hands, 0)), sq = sum; std::vector<double> ms(nc, 0); std::vector<std::vector<int>> turned(nc, std::vector<int>(hands, 0)); long n = 0; std::mutex mu; std::atomic<int> next{0}; std::vector<std::thread> th;
  const std::string who = getenv("WHO") ? getenv("WHO") : "style"; int wk = O_STYLE; for (int i = 0; i < O_N; i++) if (who == ONAME[i]) wk = i;
  for (int t = 0; t < T; t++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); Search& S = *c->S; Net M; netBind(M, me.net.m.get(), me.net.nin, me.net.w1, me.net.w2, me.net.w3);
    std::vector<std::unique_ptr<Memory>> mem; std::vector<std::unique_ptr<People>> pp; for (int i = 0; i < nc; i++) { mem.emplace_back(new Memory); pp.emplace_back(new People()); }
    std::unique_ptr<Learned> got1(new Learned);
    auto tune = [&](int i, u32 seed) { searchInit(S, seed); S.o = SearchOpt(); S.o.habit = C[i].num("habit", 0.5); S.o.fit = C[i].num("fit", 0.2); S.o.chains = S.nc = (int)C[i].num("chains", 8); S.o.burn = (int)C[i].num("burn", 400); S.o.gap = (int)C[i].num("gap", 100); S.o.near = C[i].num("near", 0.08); S.o.recall = C[i].num("recall", 0.85); S.o.turn = C[i].num("turn", 0.5); S.mem = C[i].num("memory", 1) > 0 ? mem[i].get() : nullptr; S.people = C[i].num("people", 0) > 0 ? pp[i].get() : nullptr; };
    for (int b; (b = next++) < ses; ) {
      Rng r(seed0 * 77 + b * 7919u); bool net[4]; double temp[4]; Opp ref[4];
      auto seat = [&] { for (int q = 0; q < 4; q++) { net[q] = !q || wk == O_NN || (wk == O_STYLE && r.uni() < 0.25); temp[q] = q ? 0.5 + 1.5 * r.uni() : 0; ref[q] = makeOpp(wk == O_NN ? O_S : wk, q, r.next()); } };
      seat(); for (auto& m : mem) memoryClear(*m);
      std::vector<std::vector<double>> got(nc + 1, std::vector<double>(hands, 0));
      for (int d = 0; d < hands; d++) {
        if (change && d == change) seat();
        u64 h[4]; dealHands(r.next(), h); int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q; Game g; newGame(g, h, cur, 0);
        for (int q = 1; q < 4; q++) ref[q].r = Rng(r.next()); c->ev.clear();
        for (int k = 0; k < 400 && g.winner < 0; k++) { const int p = g.cur; const Combo m = net[p] ? netMove(M, g, p, S.w, r, temp[p]) : oppMove(g, p, ref[p], c->L); c->ev.push_back({p, m.set, pc64(m.set)}); applyMove(g, m); }
        // the hand is over: S set to it, as playGame does
        int count[4]; for (int q = 0; q < 4; q++) count[q] = cnt(g, q);
        S.N = M; S.me = 0; searchPrep(S, g.hand[0], count, c->ev.data(), (int)c->ev.size(), 0, PASS(), -1, 0, false, g.played); g_known = getenv("UNKNOWN") != 0;
        auto of = [&](int q, int w, const Habit* hb) { return explain(S, q, g.hand[q], w ? hb : 0); };
        for (int q = 1; q < 4; q++) got[0][d] += (net[q] ? of(q, 0, 0) : of(q, 1, &ref[q].st.h)) / 3;
        for (int i = 0; i < nc; i++) {
          tune(i, b * 977u + d); static thread_local Habit hb; i8 old;
          for (int q = 1; q < 4; q++) { double x[300], m = -1e300, z = 0; for (double& y : x) { const int w = drawType(S, q, hb, old); y = of(q, w, &hb); m = std::max(m, y); } for (double y : x) z += std::exp(y - m); got[1 + i][d] += (m + std::log(z / 300)) / 3; }
        }
        for (int i = 0; i < nc; i++) if (C[i].num("memory", 1) > 0) {
          const auto a = std::chrono::steady_clock::now(); tune(i, b * 1009u + d); searchLearn(S, *got1, (int)C[i].num("most", 48)); for (int q = 1; q < 4; q++) if (mem[i]->n[q] && got1->fresh[q] > C[i].num("turn", 0.5)) { std::lock_guard<std::mutex> l(mu); turned[i][d]++; } memoryAdd(*mem[i], pp[i].get(), *got1, S.o.turn);
          std::lock_guard<std::mutex> l(mu); ms[i] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        }
        g_known = false;
      }
      for (int i = 0; i < nc; i++) for (int q = 1; q < 4; q++) peopleAdd(*pp[i], *mem[i], q);
      std::lock_guard<std::mutex> l(mu); n++; for (int i = 0; i < nc + 1; i++) for (int d = 0; d < hands; d++) { sum[i][d] += got[i][d]; const double x = got[i][d] - got[i ? 1 : 0][d]; sq[i][d] += x * x; }
    }
  });
  for (auto& t : th) t.join();
  for (int i = 0; i < nc + 1; i++) {
    printf("%-44s", i ? argv[3 + i] : "really known"); double z = 0; for (int d = 0; d < hands; d++) { printf(" %6.2f", sum[i][d] / n); z += sum[i][d] / n / hands; } printf("   average %.3f", z); if (i) printf("  %.0f ms a hand", ms[i - 1] / n / hands);
    if (i > 1) { double m = 0, v = 0; for (int d = 0; d < hands; d++) { const double x = (sum[i][d] - sum[1][d]) / n; m += x / hands; v += (sq[i][d] / n - x * x) / n; } printf("  vs first setting %+.3f ± %.3f", m, std::sqrt(v) / hands); } if (i) { printf("  new players seen:"); for (int d = 0; d < hands; d++) printf(" %.0f%%", 100.0 * turned[i - 1][d] / n / 3); } printf("\n");
  }
}
