// Ecosystem Viewer の読み込みと導出の試験。
"use strict";

const assert = require("node:assert");
const { parseDataset, speciesShare, timelineEvents, genomeSummary } = require("../ui/ecosystem_viewer/app.js");

const organism = (id, species) => ({ id, species });
const header = { schema: "kadoka.kizuna.dataset", version: 1, type: "header", organisms: [organism(1, "ATTACKER")] };
const turn = {
  type: "turn",
  turn: 1,
  organisms: [organism(1, "DEFENDER")],
  events: [{ kind: "BIRTH", organism_id: 2, species: "DEFENDER" }],
  eco_vote: [0.5],
  metrics: {},
  symbiosis_pairs: 2,
};
const text = [header, turn, { type: "result", result: "win" }].map((row) => JSON.stringify(row)).join("\n") + "\n";

const dataset = parseDataset(text);
assert.strictEqual(dataset.turns.length, 1);
assert.strictEqual(dataset.result.result, "win");
assert.strictEqual(speciesShare(turn.organisms)[1], 1);
assert.strictEqual(speciesShare([])[0], 0);
assert.deepStrictEqual(
  timelineEvents(dataset.turns).map((e) => e.kind),
  ["BIRTH", "DOMINANCE", "SYMBIOSIS"],
);
assert.ok(genomeSummary([0.1, 0.9, 0.2, 0.3, 0.4, 0.5, 0.6, 0, 0, 0]).startsWith("玉の安全 0.90"));
assert.throws(() => parseDataset("x"), /JSON/);
assert.throws(() => parseDataset('{"type":"header"}'), /version 1/);
assert.throws(() => parseDataset(JSON.stringify(header) + '\n{"type":"turn","organisms":[]}'), /欠けて/);
