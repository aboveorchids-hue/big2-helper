// The network and its search (native/, compiled to big2.wasm; the network's numbers in net.bin): how many points each play
// is worth, worked out by playing it out to the end many times with everyone playing as the network would, on hands for
// the others that fit what they have played and passed on. Used by the helper threads (worker.js), and on the page itself
// when there are none.
(function (root) {
  "use strict";
  let E = null, A = null;   // the WebAssembly functions; where its numbers go in and out

  // half-precision numbers (net.bin) to ordinary ones
  function halves(u16, out) {
    const T = new Float32Array(65536);
    for (let h = 0; h < 65536; h++) {
      const s = h & 0x8000 ? -1 : 1, e = h >> 10 & 31, m = h & 1023;
      T[h] = e === 0 ? s * m * Math.pow(2, -24) : s * (1 + m / 1024) * Math.pow(2, e - 15);
    }
    for (let i = 0; i < u16.length; i++) out[i] = T[u16[i]];
  }
  async function make(wasm, net) {
    const { instance } = await WebAssembly.instantiate(wasm, { env: { js_exp: Math.exp, js_log: Math.log } });
    const e = instance.exports, head = new Int32Array(net, 0, 6);
    if (head[0] !== 0x314e3242 || !e.knows(head[1])) throw new Error("net.bin 和 big2.wasm 對不起來");
    const [, nin, w1, w2, w3] = head, n = e.netFloats(nin, w1, w2, w3), at = e.net(nin, w1, w2, w3);
    halves(new Uint16Array(net, 24, n), new Float32Array(e.memory.buffer, at, n));
    E = e; A = { io: e.io(), vals: e.vals(), max: e.maxDeals(), size: [w1, w2, w3], mem: [0, 1, 2].map((i) => e.memSize(i)) };
    return A.size;
  }
  // both files (q: the ?v=... they are asked for with), for make here or on other threads
  function files(q) {
    const get = (f) => fetch(f + (q || "")).then((r) => { if (!r.ok) throw new Error(`${f}：${r.status}`); return r.arrayBuffer(); });
    return Promise.all([get("big2.wasm"), get("net.bin")]);
  }

  const io = () => new Int32Array(E.memory.buffer, A.io, 16384);
  // cards as the two halves of a 52-bit set: a set of engine.js (13 numbers of 4 bits), or card ids
  const lo = (s) => { let x = 0; for (let r = 0; r < 8; r++) x |= s[r] << (4 * r); return x; };
  const hi = (s) => { let x = 0; for (let r = 8; r < 13; r++) x |= s[r] << (4 * (r - 8)); return x; };
  const setOf = (ids) => { const s = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]; for (const c of ids || []) s[c >> 2] |= 1 << (c & 3); return s; };

  const SEARCH = { temp: 2, slip: 0.15, beta: 1, habit: 0.5, hslip: 0.2, fit: 0.2, recall: 0.85, near: 0.08, chains: 8, burn: 60, thin: 8, gap: 25, stop: 0, ev: true, bonus: 0 };
  // the position the following calls are about: { my: your cards (ids), counts: cards each seat has (0 you, 1 next to play,
  // 2, 3), swap: a swap game, last: the play to beat { type, key, set } or null when you lead, lastP: whose, passed: seats out
  // of this round, first: the opening play, played: cards known to be gone (ids), events: [{ s: seat, c: cards (ids; none:
  // not read), n: how many (0: PASS) }] in order }
  function position(P, seed, opt) {
    const o = Object.assign({}, SEARCH, opt || {}), x = io();
    const my = setOf(P.my), gone = setOf(P.played), t = P.last || { type: 0, key: 0, set: null };
    const ev = P.events.slice(-119);
    x[0] = lo(my); x[1] = hi(my); for (let q = 0; q < 4; q++) x[2 + q] = q ? P.counts[q] : P.my.length;
    x[6] = P.swap ? 1 : 0; x[7] = t.type; x[8] = t.key; x[9] = t.set ? lo(t.set) : 0; x[10] = t.set ? hi(t.set) : 0;
    x[11] = P.last ? P.lastP : -1; x[12] = (P.last ? P.passed : []).reduce((a, q) => a | 1 << q, 0); x[13] = P.first ? 1 : 0;
    x[14] = lo(gone); x[15] = hi(gone); x[16] = ev.length;
    ev.forEach((e, i) => { const s = setOf(e.c), a = 17 + 4 * i; x[a] = e.s; x[a + 1] = lo(s); x[a + 2] = hi(s); x[a + 3] = e.n; });
    E.aim(o.ev ? 1 : 0, o.bonus); E.tune(o.fit, o.recall, o.near, o.gap);
    return E.position(seed | 0, o.temp, o.slip, o.beta, o.habit, o.hslip, o.chains, o.burn, o.thin, o.stop);
  }
  // what is known of the others: { 1: [idea, ...], 2: [...], 3: [...], fit: { 1: [...], ... }, people: [...] }, each idea 26
  // numbers (0 the AI's equal or 1 a player of habits, which kind, its thresholds and weights), fit what the plays of each
  // say about its weights, people the same of everyone met before (native/wasm.cpp, search.h Memory and People). Kept
  // until told otherwise; null: nothing.
  const seatAt = (q) => { const [most, rec, fit] = A.mem, n = 1 + most * rec + fit, x = new Float64Array(E.memory.buffer, E.mem() + 8 * (q - 1) * n, n); return { x, most, rec, fit: 1 + most * rec, nFit: fit }; };
  const peopleAt = () => { const [most, rec, fit] = A.mem, n = 1 + most * rec + fit, x = new Float64Array(E.memory.buffer, E.mem() + 8 * 3 * n, 4 + fit + 3); return { x, fresh: 4 + fit }; };
  // (kept in the browser between visits: whatever is not as it should be is left out)
  const whole = (a, n) => !!a && a.length === n && Array.from(a).every((x) => Number.isFinite(x));
  function put(m) {
    for (let q = 1; q <= 3; q++) {
      const s = seatAt(q), L = ((m && m[q]) || []).filter((r) => whole(r, s.rec)).slice(0, s.most), f = m && m.fit && m.fit[q];
      s.x[0] = L.length; L.forEach((r, i) => s.x.set(r, 1 + i * s.rec)); s.x[s.fit] = 0; if (whole(f, s.nFit)) s.x.set(f, s.fit);
    }
  }
  function take() {
    const out = { fit: {} };
    for (let q = 1; q <= 3; q++) { const s = seatAt(q); out[q] = Array.from({ length: s.x[0] }, (_, i) => [...s.x.slice(1 + i * s.rec, 1 + (i + 1) * s.rec)]); if (s.x[s.fit]) out.fit[q] = [...s.x.slice(s.fit)]; }
    return out;
  }
  function remember(mem) { put(mem); const p = peopleAt(); p.x.fill(0); if (mem && whole(mem.people, p.fresh)) p.x.set(mem.people); E.remember(); }
  const known = () => { const p = peopleAt(), m = take(); if (p.x[0]) m.people = [...p.x.slice(0, p.fresh)]; return m; };
  // after a hand (position() given its whole record): what it says about each of the others, `most` ideas each, and how new
  // each looks ({ 1, 2, 3, fit, fresh }); several threads' put together: add
  function learn(most) { E.learn(most); const p = peopleAt(); return Object.assign(take(), { fresh: [...p.x.slice(p.fresh)] }); }
  function add(all) {
    const out = { fit: {}, fresh: [0, 1, 2].map((i) => all.reduce((a, x) => a + x.fresh[i], 0) / all.length) };
    for (let q = 1; q <= 3; q++) { out[q] = all.flatMap((x) => x[q]).slice(0, A.mem[0]); const f = all.map((x) => x.fit[q]).filter(Boolean); if (f.length) out.fit[q] = f[0].map((_, i) => f.reduce((a, x) => a + x[i], 0) / f.length); }
    return out;
  }
  // ... taken into what is known (as remember was given it): what is known now. leave: the others have left the table
  function merge(got) { put(got); const p = peopleAt(); p.x.set(got.fresh, p.fresh); E.merge(); return known(); }
  function leave() { E.leave(); return known(); }
  // (for tests) what it made of the record: { nh, seats: [{ by: [lo, hi], singles, pairs, fives, pass: [single, pair, straight, full] }] }
  function seen() { E.seen(); const y = io(); return { nh: y[0], seats: [0, 1, 2, 3].map((q) => { const a = 1 + 9 * q; return { by: [y[a], y[a + 1]], singles: y[a + 2], pairs: y[a + 3], fives: y[a + 4], pass: [...y.slice(a + 5, a + 9)] }; }) }; }
  // the plays to compare (as engine.js makes them); returns what the network thinks of each at once: { pts, win }
  function plays(C) {
    const x = io(); x[0] = C.length;
    C.forEach((c, i) => { const a = 1 + 4 * i; x[a] = c.type; x[a + 1] = c.key; x[a + 2] = lo(c.set); x[a + 3] = hi(c.set); });
    E.plays();
    const y = io(); return C.map((c, i) => ({ pts: y[2 * i] / 1000, win: y[2 * i + 1] / 1e6 }));
  }
  // `count` more deals for the plays still in (alive[i]); returns per play its points deal by deal and how often you went
  // out first
  function go(f, count, alive) {
    let a = 0, b = 0; alive.forEach((on, i) => { if (on) { if (i < 32) a |= 1 << i; else b |= 1 << (i - 32); } });
    const n = f(count, a, b), y = io(), v = new Float32Array(E.memory.buffer, A.vals, A.max * alive.length);
    return { n, wins: alive.map((on, i) => (on ? y[i] : 0)), vals: alive.map((on, i) => (on ? v.slice(i * A.max, i * A.max + n) : null)) };
  }

  const run = (count, alive) => go(E.run, count, alive);
  // a swap game before the first play: your 13 cards (ids) and the ways of swapping to compare (ids given, each); swaps
  // deals `count` more tables for those still in, as run does for plays: what the hand is worth to the network when your
  // first choice comes (points; with ev false the chance of going out first)
  function swapSet(my, gaves, seed, opt) {
    const o = Object.assign({}, SEARCH, opt || {}), x = io(), m = setOf(my);
    x[0] = lo(m); x[1] = hi(m); x[2] = gaves.length;
    gaves.forEach((g, i) => { const s = setOf(g); x[3 + 2 * i] = lo(s); x[4 + 2 * i] = hi(s); });
    E.aim(o.ev ? 1 : 0, o.bonus); E.tune(o.fit, o.recall, o.near, o.gap);
    return E.swapSet(seed | 0, o.habit);
  }
  const swaps = (count, alive) => { const r = go(E.swaps, count, alive), y = io(); r.wins = r.wins.map((x) => x / 1000); r.pts = alive.map((on, i) => (on ? y[64 + i] / 1000 : 0)); return r; };

  const api = { files, make, position, plays, run, swapSet, swaps, remember, learn, add, merge, leave, seen, setOf, get ready() { return !!E; }, get maxDeals() { return A ? A.max : 0; } };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.B2NN = api;
})(typeof self !== "undefined" ? self : this);
