// 学習・評価画面（ui/training_eval/app.js）の関数テスト（Issue #99）。
// 実行: node tests/ui_training_eval_js_test.js
"use strict";

const assert = require("assert");
const path = require("path");

const app = require(path.join(__dirname, "..", "ui", "training_eval", "app.js"));

const tests = [];
// {
//   責務: [test: テストを登録する],
//   引数: [name: 名前, fn: 本体]
// }
function test(name, fn) {
  tests.push({ name: name, fn: fn });
}

// 既定設定を上書きした設定を作る。
function cfg(overrides) {
  return Object.assign({}, app.DEFAULT_CONFIG, overrides || {});
}

test("既定の設定は検査に通り、1手10秒・持ち時間5分になる", () => {
  const request = app.buildJobRequest(cfg());
  assert.strictEqual(request.clock.move_seconds, 10);
  assert.strictEqual(request.clock.total_seconds, 300);
  assert.strictEqual(request.schema, "kadoka.match_job");
  assert.deepStrictEqual(request.outputs, { board_state: true, game_aux: true });
});

test("対局数0・seed不正・時間逆転はエラーになる", () => {
  assert.strictEqual(app.validateConfig(cfg({ games: "0" })).valid, false);
  assert.strictEqual(app.validateConfig(cfg({ seed: "-1" })).valid, false);
  assert.strictEqual(app.validateConfig(cfg({ moveSeconds: "400" })).valid, false);
  assert.strictEqual(app.buildJobRequest(cfg({ games: "abc" })), null);
});

test("未知のモデルは拒否される", () => {
  assert.strictEqual(app.validateConfig(cfg({ modelA: "nope" })).valid, false);
});

test("イベントで状態が idle から running、completed へ進む", () => {
  // 画面は開始時に出力設定の写しを入れてから、バックエンドのイベントを受ける（Issue #99）
  let job = Object.assign(app.initialJobState(), { outputs: { board_state: true, game_aux: true } });
  job = app.reduceJobEvent(job, { event: "started", total: 4, output_dir: "runs/x/" });
  assert.strictEqual(job.state, "running");
  job = app.reduceJobEvent(job, { event: "progress", done: 2, wins_a: 1, wins_b: 1, draws: 0, aborted: 0, errors: 0 });
  assert.strictEqual(app.progressPercent(job), 50);
  job = app.reduceJobEvent(job, { event: "finished", output_dir: "runs/x/", files: ["runs/x/board_state.jsonl"] });
  assert.strictEqual(job.state, "completed");
  assert.strictEqual(app.canProceedToDataset(job), true);
  assert.ok(app.buildDatasetLink(job).includes(encodeURIComponent("runs/x/")));
});

test("エラーと中断では Dataset へ進めない", () => {
  let job = app.reduceJobEvent(app.initialJobState(), { event: "error", message: "失敗" });
  assert.strictEqual(job.state, "failed");
  assert.strictEqual(job.message, "失敗");
  assert.strictEqual(app.canProceedToDataset(job), false);
  job = app.reduceJobEvent(app.initialJobState(), { event: "stopped", files: [] });
  assert.strictEqual(job.state, "stopped");
  assert.strictEqual(app.canProceedToDataset(job), false);
});

test("疑似バックエンドは seed で決定的に全局を終え、出力先を返す", () => {
  const run = (seed) => {
    const events = [];
    const queue = [];
    app.createDemoBackend(app.buildJobRequest(cfg({ games: "5", seed: String(seed) })), (e) => events.push(e), (fn) => queue.push(fn));
    while (queue.length) queue.shift()();
    return events;
  };
  const a = run(7);
  assert.deepStrictEqual(a, run(7));
  assert.strictEqual(a[a.length - 1].event, "finished");
  assert.strictEqual(a.filter((e) => e.event === "progress").length, 5);
});

test("疑似バックエンドは停止すると stopped で止まる", () => {
  const events = [];
  const queue = [];
  const handle = app.createDemoBackend(app.buildJobRequest(cfg({ games: "5" })), (e) => events.push(e), (fn) => queue.push(fn));
  queue.shift()();
  handle.stop();
  while (queue.length) queue.shift()();
  assert.strictEqual(events[events.length - 1].event, "stopped");
  assert.strictEqual(events.filter((e) => e.event === "progress").length, 1);
});

test("仮対戦で出力を両方OFFにすると検査で止まる（評価対戦は許す）", () => {
  const off = { emitBoardState: false, emitGameAux: false };
  assert.strictEqual(app.validateConfig(cfg(off)).valid, false);
  assert.strictEqual(app.buildJobRequest(cfg(off)), null);
  assert.strictEqual(app.validateConfig(cfg(Object.assign({ mode: "evaluation" }, off))).valid, true);
});

test("評価対戦で出力をすべてOFFにすると、ファイルが空で完了する", () => {
  const events = [];
  const queue = [];
  const request = app.buildJobRequest(cfg({ mode: "evaluation", games: "1", emitBoardState: false, emitGameAux: false }));
  app.createDemoBackend(request, (e) => events.push(e), (fn) => queue.push(fn));
  while (queue.length) queue.shift()();
  assert.deepStrictEqual(events[events.length - 1].files, []);
  assert.strictEqual(app.canProceedToDataset(Object.assign(app.initialJobState(), { outputs: request.outputs, state: "completed" })), false);
});

test("started は開始時の出力設定を保ち、その値で Dataset への導線を決める", () => {
  // 開始時は BoardState のみ ON。ジョブ状態が持つ写しで判断するため、後から画面の設定を変えても影響しない（Issue #99）
  const request = app.buildJobRequest(cfg({ games: "1", emitBoardState: true, emitGameAux: false }));
  let job = Object.assign(app.initialJobState(), { outputs: { board_state: request.outputs.board_state, game_aux: request.outputs.game_aux } });
  job = app.reduceJobEvent(job, { event: "started", total: 1, output_dir: "runs/y/" });
  assert.deepStrictEqual(job.outputs, { board_state: true, game_aux: false });
  job = app.reduceJobEvent(job, { event: "finished", output_dir: "runs/y/", files: ["runs/y/board_state.jsonl"] });
  assert.strictEqual(app.canProceedToDataset(job), true);
});

let failed = 0;
for (const t of tests) {
  try {
    t.fn();
    console.log("ok - " + t.name);
  } catch (err) {
    failed += 1;
    console.log("NG - " + t.name + "\n" + err.stack);
  }
}
if (failed > 0) {
  process.exit(1);
}
console.log(tests.length + " 件すべて成功");
