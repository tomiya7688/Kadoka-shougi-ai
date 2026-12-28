// ui/preset_select/app.js の契約 JSON 生成と拒否を検査する。実行: node tests/ui_preset_select_js_test.js
"use strict";

const assert = require("assert");
const path = require("path");
const app = require(path.join(__dirname, "..", "ui", "preset_select", "app.js"));

let failures = 0;
// {
//   責務: [check: 1件の検査を実行し、失敗を数える],
//   引数: [name: 検査名, fn: 検査の関数],
//   戻り値: []
// }
function check(name, fn) {
  try {
    fn();
  } catch (e) {
    failures += 1;
    console.error("FAILED: " + name + ": " + e.message);
  }
}

check("契約 JSON を出す", () => {
  const json = app.buildSelectionJson("my-mix", [
    { presetId: "alpha-beta", config: "heavy" },
    { presetId: "mcts-puct", config: "lightweight" },
  ]);
  const obj = JSON.parse(json);
  assert.deepStrictEqual(obj, {
    schema: "kadoka.preset_selection",
    schema_version: 1,
    name: "my-mix",
    parts: [
      { preset_id: "alpha-beta", config: "heavy" },
      { preset_id: "mcts-puct", config: "lightweight" },
    ],
  });
});

const ok = [{ presetId: "alpha-beta", config: "lightweight" }];
check("official- 始まりの名前を拒否", () => assert.ok(app.validateSelection("official-x", ok).length > 0));
check("不正な名前を拒否", () => {
  for (const n of ["", "Bad", "a b", "あ"]) assert.ok(app.validateSelection(n, ok).length > 0, n);
});
check("部品なしを拒否", () => assert.ok(app.validateSelection("x", []).length > 0));
check("未知の Preset を拒否", () =>
  assert.ok(app.validateSelection("x", [{ presetId: "nope", config: "lightweight" }]).length > 0));
check("不正な設定名を拒否", () =>
  assert.ok(app.validateSelection("x", [{ presetId: "alpha-beta", config: "huge" }]).length > 0));
check("重複を拒否", () => assert.ok(app.validateSelection("x", ok.concat(ok)).length > 0));
check("拒否時は buildSelectionJson が例外", () => assert.throws(() => app.buildSelectionJson("Bad", ok)));
check("正常は errors が空", () => assert.deepStrictEqual(app.validateSelection("x", ok), []));

if (failures > 0) process.exit(1);
console.log("ok");
