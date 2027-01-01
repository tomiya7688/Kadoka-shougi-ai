// AI作成画面（Issue #98）の app.js の純粋な関数を Node で検査する小さなテスト。
// 実行: node tests/ui_ai_create_js_test.js（Python のテストからも呼ばれます）
"use strict";

const assert = require("assert");
const path = require("path");

const app = require(path.join(__dirname, "..", "ui", "ai_create", "app.js"));

const okScan = { usable: true, games: 2, trainable_positions: 2, warnings: [], errors: [] };
const base = { folder: "/data", scan: okScan, preset: "standard", template: "linear_move_scorer_v1", templateAvailable: true, modelId: "" };

const tests = [];
// テストを登録する
function test(name, fn) {
  tests.push({ name: name, fn: fn });
}

test("推奨の入力は検査に通る", () => {
  assert.deepStrictEqual(app.validateCreateInputs(base), { valid: true, errors: [] });
});

test("フォルダ未選択・未走査・使えないデータは理由つきで失敗する", () => {
  assert.ok(app.validateCreateInputs(Object.assign({}, base, { folder: "  " })).errors[0].includes("フォルダを選んで"));
  assert.ok(app.validateCreateInputs(Object.assign({}, base, { scan: null })).errors[0].includes("読み込み確認"));
  const unusable = app.validateCreateInputs(Object.assign({}, base, { scan: { usable: false } }));
  assert.ok(!unusable.valid && unusable.errors[0].includes("学習に使えるデータがありません"));
});

test("プリセット・テンプレート未選択と使えないテンプレートを拒否する", () => {
  assert.ok(!app.validateCreateInputs(Object.assign({}, base, { preset: "" })).valid);
  assert.ok(!app.validateCreateInputs(Object.assign({}, base, { template: "" })).valid);
  assert.ok(!app.validateCreateInputs(Object.assign({}, base, { templateAvailable: false })).valid);
});

test("モデルIDは許可文字だけ受け付ける", () => {
  assert.ok(app.validateCreateInputs(Object.assign({}, base, { modelId: "my.model-1" })).valid);
  assert.ok(!app.validateCreateInputs(Object.assign({}, base, { modelId: "../evil" })).valid);
  assert.ok(!app.validateCreateInputs(Object.assign({}, base, { modelId: "-x" })).valid);
});

test("ジョブ開始の本文を作る", () => {
  assert.deepStrictEqual(app.buildJobRequest(Object.assign({}, base, { folder: " /data ", modelId: " m " })), {
    folder: "/data", preset: "standard", template: "linear_move_scorer_v1", model_id: "m",
  });
});

test("走査の要約・段階名・失敗理由・対局URL", () => {
  assert.ok(app.describeScan(okScan).includes("2 局"));
  assert.strictEqual(app.describeScan({ usable: false }), "");
  assert.strictEqual(app.describeStage("train"), "学習中");
  assert.strictEqual(app.describeFailure({ result: { failed_stage: "scan", failure_reason: "フォルダが見つかりません" } }), "データを読み込み中で失敗しました。フォルダが見つかりません");
  assert.ok(app.describeFailure({ error: "異常終了" }).includes("異常終了"));
  assert.strictEqual(app.matchUrl("a.b", "1.0.0"), "../match/index.html?model=a.b%401.0.0");
});

let failed = 0;
for (const t of tests) {
  try {
    t.fn();
    console.log("ok   - " + t.name);
  } catch (err) {
    failed += 1;
    console.log("FAIL - " + t.name + "\n" + err.message);
  }
}
process.exit(failed === 0 ? 0 : 1);
