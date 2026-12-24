// The page's thread pool (pool.js, worker.js, nn.js) for tests in node: its threads run one after the other right here.
// make(folder with big2.wasm and net.bin; the page's own when left out, n threads) -> the pool with the network loaded.
"use strict";
const fs = require("fs"), path = require("path"), vm = require("vm");
const ROOT = path.join(__dirname, "..");
const read = (dir, f) => { const b = fs.readFileSync(path.join(dir, f)); return b.buffer.slice(b.byteOffset, b.byteOffset + b.length); };
async function make(dir, n) {
  const NN = require("../nn.js"), B = require("../engine.js"), SW = require("../swap.js");
  await NN.make(read(dir || ROOT, "big2.wasm"), read(dir || ROOT, "net.bin"));
  // worker.js as it is, in a small world of its own that has the engine, the swaps and the loaded network
  class Here {
    constructor() {
      const me = this, self = { Big2: B, B2Swap: SW, B2NN: Object.create(NN, { make: { value: async () => ["ok"] } }), location: { search: "" }, postMessage: (m) => me.onmessage && me.onmessage({ data: m }) };
      vm.runInNewContext(fs.readFileSync(path.join(ROOT, "worker.js"), "utf8"), { self, importScripts: () => {}, String, Math });
      me.self = self;
    }
    postMessage(m) { return this.self.onmessage({ data: m }); }
    terminate() {}
  }
  const root = { Worker: Here, Big2: B, B2Swap: SW, Date, Promise, Math, Map, Object, Array, Error, Float32Array, setTimeout };
  root.self = root; vm.runInNewContext(fs.readFileSync(path.join(ROOT, "pool.js"), "utf8"), root);
  const pool = root.B2Pool.create(n || 1, "worker.js"); await pool.loadNN(Promise.resolve([null, null])); return pool;
}
module.exports = { make };
