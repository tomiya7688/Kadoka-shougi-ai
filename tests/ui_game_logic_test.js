// 対局画面の純粋な計算（ui/game/game_logic.js）の検査。
// 実行: node tests/ui_game_logic_test.js
// 失敗した検査があれば、終了コードを 1 にする。

"use strict";

const assert = require("assert");
const path = require("path");

const L = require(path.join(__dirname, "..", "ui", "game", "game_logic.js"));

let failures = 0;
const results = [];

// 1 件の検査を実行し、結果を記録する
function check(name, fn) {
  try {
    fn();
    results.push("ok   " + name);
  } catch (error) {
    failures += 1;
    results.push("FAIL " + name + ": " + error.message);
  }
}

check("indexToSquare: 添字 0 は 9a、80 は 1i", () => {
  assert.strictEqual(L.indexToSquare(0), "9a");
  assert.strictEqual(L.indexToSquare(80), "1i");
  // 7g は (rank 7, file 7) の添字
  assert.strictEqual(L.indexToSquare(L.squareToIndex("7g")), "7g");
});

check("squareToIndex: 全 81 升で往復できる", () => {
  for (let index = 0; index < 81; index += 1) {
    assert.strictEqual(L.squareToIndex(L.indexToSquare(index)), index);
  }
});

check("squareToIndex: 不正な升は -1", () => {
  assert.strictEqual(L.squareToIndex("0a"), -1);
  assert.strictEqual(L.squareToIndex("1z"), -1);
  assert.strictEqual(L.squareToIndex("7"), -1);
  assert.strictEqual(L.squareToIndex(null), -1);
});

check("parseCell: 大文字は先手、小文字は後手、空は null", () => {
  assert.deepStrictEqual(L.parseCell("P"), { color: "black", letter: "P" });
  assert.deepStrictEqual(L.parseCell("p"), { color: "white", letter: "P" });
  assert.deepStrictEqual(L.parseCell("+r"), { color: "white", letter: "+R" });
  assert.deepStrictEqual(L.parseCell(""), { color: null, letter: null });
});

check("pieceName: 成り駒と玉の名前", () => {
  assert.strictEqual(L.pieceName("+P"), "と");
  assert.strictEqual(L.pieceName("K"), "玉");
  assert.strictEqual(L.pieceName("X"), "");
});

check("parseMove: 通常手・成り・打ちを分ける", () => {
  assert.deepStrictEqual(L.parseMove("7g7f"), { drop: null, from: "7g", to: "7f", promote: false });
  assert.deepStrictEqual(L.parseMove("2c2b+"), { drop: null, from: "2c", to: "2b", promote: true });
  assert.deepStrictEqual(L.parseMove("P*5e"), { drop: "P", from: null, to: "5e", promote: false });
  assert.strictEqual(L.parseMove("7g7fx"), null);
  assert.strictEqual(L.parseMove(null), null);
});

check("destinationsFrom: 選んだ駒の行き先だけを重複なしで返す", () => {
  const legal = ["7g7f", "7g7f", "2g2f", "P*5e"];
  assert.deepStrictEqual(L.destinationsFrom(legal, "7g"), ["7f"]);
  assert.deepStrictEqual(L.destinationsFrom(legal, "5e"), []);
});

check("dropDestinations: 持ち駒の記号が一致する打ちだけを返す", () => {
  const legal = ["P*5e", "P*4e", "G*5e"];
  assert.deepStrictEqual(L.dropDestinations(legal, "P"), ["5e", "4e"]);
  assert.deepStrictEqual(L.dropDestinations(legal, "R"), []);
});

check("promotionChoice: 成りと不成りの両方があれば both", () => {
  const legal = ["5d5c", "5d5c+", "5d5b"];
  assert.strictEqual(L.promotionChoice(legal, "5d", "5c"), "both");
  assert.strictEqual(L.promotionChoice(legal, "5d", "5b"), "plain");
});

check("promotionChoice: 成りのみ・合法手に無い行き先", () => {
  assert.strictEqual(L.promotionChoice(["2c2b+"], "2c", "2b"), "promote");
  assert.strictEqual(L.promotionChoice(["2c2b+"], "2c", "2a"), "none");
});

check("reasonMessage: 違法手は盤面が変わらない旨を含む", () => {
  assert.ok(L.reasonMessage("illegal_move").indexOf("違法手") >= 0);
  assert.ok(L.reasonMessage("illegal_move").indexOf("盤面は変わりません") >= 0);
  assert.ok(L.reasonMessage("game_over").indexOf("終了") >= 0);
  assert.ok(L.reasonMessage("time_forfeit").indexOf("持ち時間") >= 0);
  assert.ok(L.reasonMessage("unknown_reason").length > 0);
});

check("resultMessage: 勝者と理由を表示する。対局中は空", () => {
  assert.strictEqual(L.resultMessage(null), "");
  assert.strictEqual(L.resultMessage({ reason: "checkmate", winner: "black" }), "先手の勝ち（詰み）");
  assert.strictEqual(L.resultMessage({ reason: "resignation", winner: "white" }), "後手の勝ち（投了）");
  assert.strictEqual(L.resultMessage({ reason: "time_forfeit", winner: "white" }), "後手の勝ち（時間切れ）");
});

check("formatClock: m:ss の表示。null は --:--、負は 0:00", () => {
  assert.strictEqual(L.formatClock(300000), "5:00");
  assert.strictEqual(L.formatClock(9999), "0:09");
  assert.strictEqual(L.formatClock(null), "--:--");
  assert.strictEqual(L.formatClock(-5), "0:00");
});

check("clockLabel: 持ち時間が 0 の時は秒読みと分かる", () => {
  assert.strictEqual(L.clockLabel(0), "0:00（秒読み）");
  assert.strictEqual(L.clockLabel(61000), "1:01");
  assert.strictEqual(L.clockLabel(null), "--:--");
});

for (const line of results) {
  console.log(line);
}
if (failures > 0) {
  console.log(failures + " 件の検査が失敗しました");
  process.exit(1);
}
console.log("全 " + results.length + " 件の検査が通りました");
