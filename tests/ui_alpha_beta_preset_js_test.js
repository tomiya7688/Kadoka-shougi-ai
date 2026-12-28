// app.js の buildEvalTermsSpec と validateSelection を Node で検査する小さなテスト。
// 実行: node tests/ui_alpha_beta_preset_js_test.js（Python のテストからも呼ばれます）
"use strict";

const assert = require("assert");
const path = require("path");

// app.js を読み込む（ブラウザ用の処理は document が無いので動かない）
const app = require(path.join(__dirname, "..", "ui", "alpha_beta_preset", "app.js"));

// {
//   責務: [sel: 項目の選択を1行で作る],
//   引数: [name: 項目ID, selected: 選ばれたか, weight: 重みの入力値],
//   戻り値: [item: {name, selected, weight}]
// }
function sel(name, selected, weight) {
  return { name: name, selected: selected, weight: weight };
}

// 既定の6項目（固定順）で、指定した項目だけを選んだ選択を作る。
function selectionWith(overrides) {
  return app.EVAL_TERMS.map((term) => {
    const o = overrides[term.id];
    if (o) return sel(term.id, true, o);
    return sel(term.id, false, "1");
  });
}

const tests = [];
// テストを登録する
function test(name, fn) {
  tests.push({ name: name, fn: fn });
}

test("既定の選択は material=1,king_safety=1 になる", () => {
  const spec = app.buildEvalTermsSpec(app.defaultSelection());
  assert.strictEqual(spec, "material=1,king_safety=1");
});

test("項目は固定順で連結され、空白を含まない", () => {
  // 入力の並びが逆でも、出力は固定順になる
  const selection = [
    sel("hanging_piece", true, "3"),
    sel("mobility", true, "2"),
    sel("material", true, "1"),
  ];
  const spec = app.buildEvalTermsSpec(selection);
  assert.strictEqual(spec, "material=1,mobility=2,hanging_piece=3");
  assert.ok(!/\s/.test(spec));
});

test("0 と負数の重みを受け付ける", () => {
  const spec = app.buildEvalTermsSpec(selectionWith({ material: "0", king_safety: "-5" }));
  assert.strictEqual(spec, "material=0,king_safety=-5");
  assert.deepStrictEqual(app.validateSelection(selectionWith({ material: "-1" })), {
    valid: true,
    errors: [],
  });
});

test("上限ちょうどの 100000 と -100000 は通る", () => {
  assert.strictEqual(
    app.buildEvalTermsSpec(selectionWith({ material: "100000", king_safety: "-100000" })),
    "material=100000,king_safety=-100000"
  );
});

test("上限を超えた重みは拒否し、spec は空になる", () => {
  const selection = selectionWith({ material: "100001" });
  const check = app.validateSelection(selection);
  assert.strictEqual(check.valid, false);
  assert.strictEqual(check.errors.length, 1);
  assert.strictEqual(app.buildEvalTermsSpec(selection), "");
});

test("整数でない重みは拒否する", () => {
  for (const bad of ["1.5", "abc", "", " ", "1e3", "0x10"]) {
    const check = app.validateSelection(selectionWith({ material: bad }));
    assert.strictEqual(check.valid, false, "拒否されるべき: " + JSON.stringify(bad));
    assert.strictEqual(app.buildEvalTermsSpec(selectionWith({ material: bad })), "");
  }
});

test("1つも選ばれていなければエラーになり、spec は空", () => {
  const selection = app.EVAL_TERMS.map((term) => sel(term.id, false, "1"));
  const check = app.validateSelection(selection);
  assert.strictEqual(check.valid, false);
  assert.ok(check.errors.length >= 1);
  assert.strictEqual(app.buildEvalTermsSpec(selection), "");
});

test("選ばれていない項目の重みは検査しない", () => {
  const selection = selectionWith({ material: "1" });
  selection[1] = sel("king_safety", false, "abc");
  assert.deepStrictEqual(app.validateSelection(selection), { valid: true, errors: [] });
  assert.strictEqual(app.buildEvalTermsSpec(selection), "material=1");
});

test("USI コマンドは setoption の1行になり、失敗時は空", () => {
  const spec = app.buildEvalTermsSpec(app.defaultSelection());
  assert.strictEqual(
    app.buildUsiCommand(spec),
    "setoption name EvalTerms value material=1,king_safety=1"
  );
  assert.strictEqual(app.buildUsiCommand(""), "");
});

test("parseWeight は前後の空白と符号を扱う", () => {
  assert.deepStrictEqual(app.parseWeight(" +7 "), { ok: true, value: 7, message: "" });
  assert.strictEqual(app.parseWeight("-0").value, 0);
});

let failed = 0;
for (const t of tests) {
  try {
    t.fn();
    console.log("ok - " + t.name);
  } catch (err) {
    failed += 1;
    console.log("not ok - " + t.name);
    console.log(err && err.message ? err.message : String(err));
  }
}
console.log(tests.length - failed + " passed, " + failed + " failed");
process.exitCode = failed === 0 ? 0 : 1;
