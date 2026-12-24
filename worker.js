// A helper thread for the advice: runs a share of the simulated deals and sends the results back. With the network (nn.js):
// what it thinks of each play, deals played out for plays or for ways of swapping. Without it (the files could not be
// loaded, or no WebAssembly): Big2.pimcRun and B2Swap.runTables, the hand-written players.
// Loaded as worker.js?v=<version>, so it takes the other files of the same version.
"use strict";
importScripts("engine.js" + self.location.search, "swap.js" + self.location.search, "nn.js" + self.location.search);
const NN = self.B2NN;
let at = null;   // the position (or hand to swap from) the network is set to: its number
const did = {
  nnLoad: (d) => NN.make(d.wasm, d.net),
  // d.P the position, d.C the plays; d.pos its number: the next requests about it need not say it again
  nnPlays: (d) => { NN.remember(d.mem); NN.position(d.P, d.seed, d.opt); at = null; return NN.plays(d.C); },
  nn: (d) => { if (at !== d.pos) { NN.remember(d.mem); NN.position(d.P, d.seed, d.opt); NN.plays(d.C); at = d.pos; } return NN.run(Math.min(d.count, NN.maxDeals), d.alive); },
  nnSwap: (d) => { if (at !== d.pos) { NN.remember(d.mem); NN.swapSet(d.my, d.gaves, d.seed, d.opt); at = d.pos; } return NN.swaps(Math.min(d.count, NN.maxDeals), d.alive); },
  // a hand that is over (d.P its whole record): what it says about each of the others
  nnLearn: (d) => { NN.remember(d.mem); NN.position(d.P, d.seed, Object.assign({ burn: 400, gap: 100 }, d.opt)); at = null; return NN.learn(d.most); },
  // what the threads learned (d.got), taken into what was known; the others have left the table: what is known then
  nnMerge: (d) => { NN.remember(d.mem); at = null; return NN.merge(NN.add(d.got)); },
  nnLeave: (d) => { NN.remember(d.mem); at = null; return NN.leave(); },
  swap: (d) => self.B2Swap.runTables(d.my, d.gaves, d.alive, d.seed, d.count, d.opts),
  play: (d) => self.Big2.pimcRun(d.g, d.p, d.C, d.pol, d.seed, d.count, d.alive),
};
self.onmessage = async (e) => {
  const d = e.data;
  try {
    const r = await did[d.kind || "play"](d);
    self.postMessage({ id: d.id, r }, r && r.vals && r.vals.some((v) => v && v.buffer) ? r.vals.filter((v) => v && v.buffer).map((v) => v.buffer) : []);
  } catch (err) {
    self.postMessage({ id: d.id, err: String((err && err.message) || err) });
  }
};
