// The play advice's simulation spread over several threads (worker.js), so it runs on more of the iPad's cores and the
// page keeps reading the screen meanwhile. Same work as Big2.choosePIMC: the same plays compared on the same random
// deals for each, the same dropping of plays clearly behind (pol.adapt: z, min, max, budget) and the same pick; the
// deals are only cut into rounds, each round shared among the threads. A round is sized to take about ROUND_MS, so
// plays are dropped and the time limit looked at about that often.
(function (root) {
  "use strict";
  const ROUND_MS = 150, EPS = 0.3, SWAP_KEEP = 62, SWAP_EPS = 0.1;

  // what kind of play: its type and how many of each rank
  const kindOf = (c) => c.type + ":" + c.set.map((m) => (m & 1) + (m >> 1 & 1) + (m >> 2 & 1) + (m >> 3)).join("");

  function create(n, url) {
    const workers = [];
    for (let i = 0; i < n; i++) workers.push(new Worker(url));
    let seq = 0, gen = 0;
    const waiting = new Map();
    for (const w of workers) {
      w.onmessage = (e) => { const f = waiting.get(e.data.id); if (f) { waiting.delete(e.data.id); f(e.data); } };
      w.onerror = (e) => { for (const [id, f] of waiting) { waiting.delete(id); f({ id, err: e.message || "worker error" }); } };
    }
    const ask = (w, msg) => new Promise((res, rej) => {
      const id = ++seq;
      waiting.set(id, (d) => (d.err ? rej(new Error(d.err)) : res(d.r)));
      w.postMessage(Object.assign({ id }, msg));
    });

    // the advice for plays C (from Big2.pimcSetup; pref its weighted player's pick), as Big2.choosePIMC returns it, or
    // null when cancelled (a newer piece of advice was asked for)
    async function run(g, p, C, pref, pol) {
      const my = ++gen;
      const A = pol.adapt, nMax = A ? A.max : pol.nDet;
      const vals = C.map(() => []), wins = C.map(() => 0), pts = C.map(() => 0), alive = C.map(() => true);
      const X = pol.ev ? pol.winBonus || 0 : 0;
      const n = (i) => vals[i].length;
      const mean = (i) => (pol.ev ? pts[i] + X * wins[i] : wins[i]) / Math.max(1, n(i));
      const t0 = Date.now();
      let done = 0, round = 0, size = workers.length * 4;
      const base = (pol.seed >>> 0) || 1;
      while (done < nMax) {
        if (my !== gen) return null;
        // this round's deals, shared among the threads (no more than are left, and at least `min` before dropping any)
        const want = Math.min(nMax - done, Math.max(size, A && done < A.min ? Math.min(A.min - done, size * 4) : 0));
        const share = workers.map((w, i) => Math.floor(want / workers.length) + (i < want % workers.length ? 1 : 0)).filter((k) => k > 0);
        const r0 = Date.now();
        const outs = await Promise.all(share.map((k, i) => ask(workers[i], { g, p, C, pol, seed: (base + round * 7919 + i * 104729) >>> 0, count: k, alive })));
        if (my !== gen) return null;
        for (const o of outs) for (let i = 0; i < C.length; i++) if (alive[i]) { for (const v of o.vals[i]) vals[i].push(v); wins[i] += o.wins[i]; pts[i] += o.pts[i]; }
        done += want; round++;
        const ms = Math.max(1, Date.now() - r0);
        size = Math.max(workers.length, Math.min(4000, Math.round(want * ROUND_MS / ms)));
        if (!A) continue;
        if (done >= A.min) {
          let b = -1;
          for (let i = 0; i < C.length; i++) if (alive[i] && (b < 0 || mean(i) > mean(b))) b = i;
          for (let i = 0; i < C.length; i++) {
            if (!alive[i] || i === b) continue;
            const m = n(i);   // (both still in: played on the same deals)
            let s1 = 0, s2 = 0;
            for (let j = 0; j < m; j++) { const dd = vals[b][j] - vals[i][j]; s1 += dd; s2 += dd * dd; }
            const md = s1 / m, se = Math.sqrt(Math.max(1e-12, s2 / m - md * md) / m);
            if (md > A.z * se) alive[i] = false;
          }
          if (alive.filter(Boolean).length === 1 || Date.now() - t0 > A.budget) break;
        }
      }
      const B = root.Big2;
      let bi = -1;
      for (let i = 0; i < C.length; i++) if (alive[i] && (bi < 0 || mean(i) > mean(bi))) bi = i;
      for (let i = 0; i < C.length; i++) if (alive[i] && mean(i) === mean(bi) && B.sameCombo(C[i], pref)) { bi = i; break; }
      return { card: C[bi], stats: C.map((c, i) => ({ card: c, wins: wins[i], pts: pts[i] / Math.max(1, n(i)), n: n(i), out: !alive[i] })), pref, ms: Date.now() - t0, deals: Math.max(...C.map((c, i) => n(i))), threads: workers.length };
    }
    // the swap advice (as B2Swap.advise returns it, null when cancelled): the short list worked out here, the games on
    // the threads; opts as for B2Swap.advise (adapt { z, min, max, batch }, budget, aim, W)
    async function runSwap(myIds, opts) {
      const my = ++gen, S = root.B2Swap;
      const t0 = Date.now(), sl = S.shortList(myIds, opts);
      if (!sl) return null;
      const A = Object.assign({ z: 2.5, min: 200, max: 3000, batch: 100 }, opts.adapt || {}), budget = opts.budget || 3000;
      const win = opts.aim === "win", G = sl.gaves;
      const vals = G.map(() => []), wins = G.map(() => 0), pts = G.map(() => 0), alive = G.map(() => true);
      const n = (i) => vals[i].length, val = (i) => (win ? wins[i] : pts[i]) / Math.max(1, n(i));
      const wopts = { aim: opts.aim, W: opts.W || (root.B2_MODELS && root.B2_MODELS.W) };
      let done = 0, round = 0, size = workers.length * 2;
      while (done < A.max) {
        if (my !== gen) return null;
        // (at least 60 tables before the time is looked at, as on one thread)
        const want = Math.min(A.max - done, Math.max(size, done < 60 ? 60 - done : 0));
        const share = workers.map((w, i) => Math.floor(want / workers.length) + (i < want % workers.length ? 1 : 0)).filter((k) => k > 0);
        const r0 = Date.now();
        const outs = await Promise.all(share.map((k, i) => ask(workers[i], { kind: "swap", my: sl.my, gaves: G, alive, seed: (sl.seed + round * 7919 + i * 104729) >>> 0, count: k, opts: wopts })));
        if (my !== gen) return null;
        for (const o of outs) for (let i = 0; i < G.length; i++) if (alive[i]) { for (const v of o.vals[i]) vals[i].push(v); wins[i] += o.wins[i]; pts[i] += o.pts[i]; }
        done += want; round++;
        size = Math.max(workers.length, Math.min(4000, Math.round(want * ROUND_MS / Math.max(1, Date.now() - r0))));
        if (done >= A.min) {
          let b = -1;
          for (let i = 0; i < G.length; i++) if (alive[i] && (b < 0 || val(i) > val(b))) b = i;
          // (not swapping is never dropped: it is what the others are compared with)
          for (let i = 0; i < G.length; i++) {
            if (!alive[i] || i === b || !G[i].length) continue;
            const m = n(i);
            let s1 = 0, s2 = 0;
            for (let j = 0; j < m; j++) { const dd = vals[b][j] - vals[i][j]; s1 += dd; s2 += dd * dd; }
            const md = s1 / m, se = Math.sqrt(Math.max(1e-12, s2 / m - md * md) / m);
            if (md > A.z * se) alive[i] = false;
          }
          if (G.filter((x, i) => alive[i] && (x.length || i === b)).length <= 1) break;
        }
        if (Date.now() - t0 > budget) break;
      }
      const res = G.map((gave, i) => ({ gave, pts: pts[i] / Math.max(1, n(i)), wins: wins[i], n: n(i), out: !alive[i] }));
      const valAvg = (x) => (win ? x.wins / Math.max(1, x.n) : x.pts);
      res.sort((a, b) => b.n - a.n || valAvg(b) - valAvg(a) || a.gave.length - b.gave.length);
      return { best: res[0], list: res, none: res.find((x) => !x.gave.length), ms: Date.now() - t0, threads: workers.length };
    }
    // ---- with the network (nn.js) ----
    // deals (or tables) in rounds, shared among the threads, for things to choose from (n of them, prior[i] what the
    // network thinks of each at once): one falls out once it is clearly behind; stops when one is left, at `max`, or when
    // the time is up. ask1(worker, i, count, alive, round): one thread's share. aim: { ev, bonus }. whole: the results are
    // games played to the end (points), not what the network says.
    async function race(my, n, prior, priorN, A, aim, hold, ask1, whole, eps) {
      const t0 = Date.now(), vals = Array.from({ length: n }, () => []), wins = new Array(n).fill(0), pts = new Array(n).fill(0), sum = new Array(n).fill(0), alive = new Array(n).fill(true);
      const val1 = whole ? (s) => (aim.ev ? s + (s > 0 ? aim.bonus : 0) : s > 0 ? 1 : 0) : (s) => s;
      let done = 0, round = 0, size = workers.length * 8, shift = 0;
      // (the network's own values count as priorN deals, moved by the same amount for all to where the simulated ones are)
      const val = (i) => (priorN && prior ? (sum[i] + priorN * (prior[i] + shift)) / (vals[i].length + priorN) : sum[i] / Math.max(1, vals[i].length));
      const best = () => { let b = -1; for (let i = 0; i < n; i++) if (alive[i] && (b < 0 || val(i) > val(b))) b = i; return b; };
      while (done < A.max) {
        if (my !== gen) return null;
        const want = Math.min(A.max - done, Math.max(size, done < A.min ? Math.min(A.min - done, size * 4) : 0));
        const share = workers.map((w, i) => Math.floor(want / workers.length) + (i < want % workers.length ? 1 : 0));
        const r0 = Date.now();
        const outs = await Promise.all(share.map((k, i) => (k > 0 ? ask1(workers[i], i, k, alive, round) : null)));
        if (my !== gen) return null;
        let got = 0;
        for (const o of outs) if (o) { got += o.n; for (let i = 0; i < n; i++) if (alive[i]) { wins[i] += o.wins[i]; if (o.pts) pts[i] += o.pts[i]; for (const s of o.vals[i]) { const v = val1(s); vals[i].push(v); sum[i] += v; if (!o.pts) pts[i] += s; } } }
        done += got; round++;
        size = Math.max(workers.length * 4, Math.min(workers.length * 4000, Math.round(got * ROUND_MS / Math.max(1, Date.now() - r0))));
        if (prior) { let k = 0; shift = 0; for (let i = 0; i < n; i++) if (alive[i]) { shift += sum[i] / vals[i].length - prior[i]; k++; } shift /= k; }
        if (done >= A.min) {
          const b = best(), m = vals[b].length;
          for (let i = 0; i < n; i++) {
            if (!alive[i] || i === b || hold(i)) continue;
            let s1 = 0, s2 = 0;
            for (let j = 0; j < m; j++) { const dd = vals[b][j] - vals[i][j]; s1 += dd; s2 += dd * dd; }
            const md = s1 / m, se = Math.sqrt(Math.max(1e-12, s2 / m - md * md) / m);
            // (or when it could be better by eps points at most: not worth more time)
            if (val(b) - val(i) > A.z * se * m / (m + (prior ? priorN : 0)) - (aim.ev ? eps : eps / 50)) alive[i] = false;
          }
          if (alive.filter((on, i) => on && (i === b || !hold(i))).length <= 1) break;
        }
        if (Date.now() - t0 > A.budget) break;
      }
      return { best: best(), alive, wins, n: vals.map((v) => v.length), pts: pts.map((x, i) => x / Math.max(1, vals[i].length)) };
    }
    // mem: what is known of the others from the hands before, and of the people met before them (nn.js remember)
    let nn = false, posNo = 0, mem = null, learning = Promise.resolve(null);
    const then = (f) => (learning = learning.catch(() => null).then(f).then((m) => (mem = m)));   // (one after the other)
    // a hand that is over: what it says about the others, worked out while nothing else is asked for; gives what is known now
    function learn(P, seed) {
      if (!nn || !P.events.length) return learning;
      const most = Math.max(6, Math.ceil(48 / workers.length));
      return then(async () => ask(workers[0], { kind: "nnMerge", mem, got: await Promise.all(workers.map((w, i) => ask(w, { kind: "nnLearn", P, seed: (seed + i * 104729) >>> 0, most, mem }))) }));
    }
    // the others have left the table: they go with the people met before
    const leave = () => (nn && mem ? then(() => ask(workers[0], { kind: "nnLeave", mem })) : learning);
    // (files: what nn.js files gives; every thread gets its own copy)
    const loadNN = (files) => files.then(([wasm, net]) => Promise.all(workers.map((w) => ask(w, { kind: "nnLoad", wasm, net })))).then((r) => { nn = r[0]; return nn; });
    const dropNN = () => { nn = false; };   // (something went wrong with it: the hand-written players from now on)
    // the play advice: P the position (nn.js), C every play there is, in every choice of suits (up to 500); pol: ev, winBonus, adapt { z, min, max, budget },
    // maxCand (plays simulated: the network's first choices), keep(c): the best of these is always among them
    async function runNN(P, C, pol) {
      const my = ++gen, t0 = Date.now(), seed = pol.seed >>> 0, aim = { ev: pol.ev !== false, bonus: pol.ev !== false ? pol.winBonus || 0 : 0 }, opt = Object.assign({ ev: aim.ev, bonus: aim.bonus }, pol.search);
      const Q = await ask(workers[0], { kind: "nnPlays", P, C, seed, opt, mem });
      if (my !== gen) return null;
      const worth = Q.map((q) => (aim.ev ? q.pts + aim.bonus * q.win : q.win)), kinds = new Set();
      // (of plays that differ only in suits, the one the network likes best)
      const order = C.map((c, i) => i).sort((a, b) => worth[b] - worth[a]).filter((i) => { const k = kindOf(C[i]); return !kinds.has(k) && kinds.add(k); });
      const K = order.slice(0, Math.max(2, pol.maxCand || 8));
      if (pol.keep && !K.some((i) => pol.keep(C[i]))) { const i = order.find((j) => pol.keep(C[j])); if (i != null) K.push(i); }
      const D = K.map((i) => C[i]), pos = `play${++posNo}`;
      const r = D.length > 1 ? await race(my, D.length, K.map((i) => worth[i]), pol.prior == null ? 30 : pol.prior, pol.adapt, aim, () => false,
        (w, i, count, alive) => ask(w, { kind: "nn", pos, P, mem, C: D, seed: (seed + i * 104729) >>> 0, opt, count, alive }), true, EPS) : { best: 0, alive: [true], wins: [Q[K[0]].win], n: [1], pts: [Q[K[0]].pts] };
      if (!r) return null;
      return { card: D[r.best], stats: D.map((c, i) => ({ card: c, wins: r.wins[i], pts: r.pts[i], n: r.n[i], out: !r.alive[i], net: Q[K[i]] })), pref: C[order[0]], ms: Date.now() - t0, deals: Math.max(...r.n), threads: workers.length, nn: true };
    }
    // the swap advice (as runSwap returns it): every one of the 378 ways of swapping on the same few tables first (more of
    // them while there is time), then the best SWAP_KEEP and not swapping raced to the end
    async function runSwapNN(myIds, opts) {
      const mine = ++gen, t0 = Date.now(), S = root.B2Swap, my = myIds.slice().sort((a, b) => a - b);
      if (my.length !== 13) return null;
      const aim = { ev: opts.aim !== "win", bonus: 0 }, budget = opts.budget || 6000, base = opts.seed != null ? opts.seed >>> 0 : S.hashIds(my);
      const all = S.choices(my, 3).map((gave) => ({ gave, sum: 0, n: 0 })), parts = [];
      for (let i = 0; i < all.length; i += 63) parts.push(all.slice(i, i + 63));
      for (let pass = 0; pass < 4; pass++) {
        const t1 = Date.now(), jobs = parts.slice(), id = ++posNo;
        await Promise.all(workers.map(async (w) => {
          for (let p; (p = jobs.pop()) && mine === gen; ) {
            // (the same seed for every part: the same tables for every way of swapping)
            const r = await ask(w, { kind: "nnSwap", mem, pos: `first${id}-${p[0].gave.join()}`, my, gaves: p.map((x) => x.gave), seed: (base + pass * 7919) >>> 0, opt: aim, count: 16, alive: p.map(() => true) });
            p.forEach((x, i) => { for (const v of r.vals[i]) x.sum += v; x.n += r.n; });
          }
        }));
        if (mine !== gen) return null;
        if (Date.now() - t0 + (Date.now() - t1) > budget * 0.25) break;
      }
      const none = all.find((x) => !x.gave.length), top = all.filter((x) => x !== none).sort((a, b) => b.sum / b.n - a.sum / a.n).slice(0, SWAP_KEEP), K = [none].concat(top);
      const G = K.map((x) => x.gave), pos = `swap${++posNo}`;
      const r = await race(mine, G.length, K.map((x) => x.sum / x.n), none.n, Object.assign({}, opts.adapt, { budget: Math.max(500, budget - (Date.now() - t0)) }), aim, (i) => !G[i].length,
        (w, i, count, alive) => ask(w, { kind: "nnSwap", mem, pos, my, gaves: G, seed: (base + 1000003 + i * 104729) >>> 0, opt: aim, count, alive }), false, SWAP_EPS);
      if (!r) return null;
      const res = G.map((gave, i) => ({ gave, pts: r.pts[i], wins: r.wins[i], n: r.n[i], out: !r.alive[i], best: i === r.best })), v = (x) => (aim.ev ? x.pts : x.wins / Math.max(1, x.n));
      res.sort((a, b) => b.best - a.best || b.n - a.n || v(b) - v(a) || a.gave.length - b.gave.length);
      return { best: res[0], list: res, none: res.find((x) => !x.gave.length), ms: Date.now() - t0, threads: workers.length, nn: true };
    }
    const remember = (m) => { mem = m; learning = Promise.resolve(m); };   // (null: nothing known)
    const cancel = () => { gen++; };
    const close = () => { for (const w of workers) w.terminate(); };
    return { run, runSwap, loadNN, dropNN, runNN, runSwapNN, learn, leave, remember, cancel, close, size: workers.length, get nn() { return nn; } };
  }

  // how many threads: one fewer than the cores the browser reports (the page needs one), 1 to 8
  const threads = () => Math.max(1, Math.min(8, ((root.navigator && root.navigator.hardwareConcurrency) || 4) - 1));
  root.B2Pool = { create, threads };
})(typeof self !== "undefined" ? self : this);
