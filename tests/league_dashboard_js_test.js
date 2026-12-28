// League 画面の計算（ui/league_dashboard/league_logic.js）の検査。Node の標準 assert だけを使う。
// 実行: node tests/league_dashboard_js_test.js（終了コードが 0 なら合格）
"use strict";

const assert = require("assert");
const path = require("path");

const L = require(path.join(__dirname, "..", "ui", "league_dashboard", "league_logic.js"));

// 表示データ（league_view.py の出力と同じ形）。
// a と b は 4 局（a 2 勝、b 1 勝、1 分、a が先手 2 局）。a と c は 2 局（持ち時間は別）。
const VIEW = {
  schema: "kadoka.league_dashboard",
  schema_version: 1,
  game_count: 6,
  incomplete_count: 0,
  participants: ["a", "b", "c"],
  time_controls: ["main_ms=1000,per_move_ms=500", "byoyomi_ms=5000,main_ms=60000"],
  pairs: [
    { a: "a", b: "b", time: "byoyomi_ms=5000,main_ms=60000", games: 4, a_wins: 2, b_wins: 1, draws: 1, a_sente_games: 2 },
    { a: "a", b: "c", time: "main_ms=1000,per_move_ms=500", games: 2, a_wins: 0, b_wins: 2, draws: 0, a_sente_games: 1 },
  ],
};

const tests = [];
// {
//   "責務": {"test": "検査の1件を登録する"},
//   "引数": {"name": "検査名", "fn": "検査の関数"},
//   "副作用": ["登録一覧に追加する"]
// }
function test(name, fn) {
  tests.push({ name, fn });
}

test("wilsonInterval は対局数 0 で null、区間は 0 から 1 に収まる", () => {
  assert.strictEqual(L.wilsonInterval(0, 0), null);
  const [lo, hi] = L.wilsonInterval(4, 4);
  assert.ok(lo >= 0 && hi <= 1 && lo < hi);
  // 少数局（1 局）の 100% 勝率は、区間の下限が 1 にならない（確定扱いしない）
  const [lo1] = L.wilsonInterval(1, 1);
  assert.ok(lo1 < 0.5);
});

test("buildStandings は選択内の組だけで集計し、勝率順に並べる", () => {
  const { rows } = L.buildStandings(VIEW, ["a", "b"], "");
  assert.strictEqual(rows[0].id, "a");
  assert.strictEqual(rows[0].wins, 2);
  assert.strictEqual(rows[0].losses, 1);
  assert.strictEqual(rows[0].draws, 1);
  assert.strictEqual(rows[0].games, 4);
  assert.strictEqual(rows[0].winRate, (2 + 0.5) / 4);
  assert.strictEqual(rows[0].firstGames, 2);
  assert.strictEqual(rows[0].secondGames, 2);
  assert.strictEqual(rows[0].lowSample, true);
});

test("持ち時間の指定で対局が絞られる", () => {
  const { rows } = L.buildStandings(VIEW, ["a", "c"], "main_ms=1000,per_move_ms=500");
  assert.strictEqual(rows[0].id, "c");
  assert.strictEqual(rows[0].games, 2);
  const none = L.buildStandings(VIEW, ["a", "c"], "byoyomi_ms=5000,main_ms=60000").rows;
  assert.strictEqual(none.find((r) => r.id === "a").games, 0);
  assert.strictEqual(none[none.length - 1].games, 0, "対局数 0 は末尾");
});

test("選択から外れた参加者との組は集計に入らない", () => {
  const { rows } = L.buildStandings(VIEW, ["a"], "");
  assert.strictEqual(rows[0].games, 0);
  assert.strictEqual(rows[0].winRate, null);
});

test("buildMatrix は対角を null にし、行から見た成績を入れる", () => {
  const m = L.buildMatrix(VIEW, ["a", "b", "c"], "");
  assert.strictEqual(m.cells[0][0], null);
  assert.strictEqual(m.cells[0][1].wins, 2);
  assert.strictEqual(m.cells[1][0].wins, 1, "b から見た a 相手の勝ち");
  assert.strictEqual(m.cells[0][2].games, 2);
  assert.strictEqual(m.cells[0][2].wins, 0);
  assert.strictEqual(m.cells[2][0].wins, 2);
});

test("buildDetail は相手ごとと持ち時間ごとに分けて集計する", () => {
  const d = L.buildDetail(VIEW, "a", "");
  assert.strictEqual(d.total.games, 6);
  assert.strictEqual(d.opponents[0].opp, "b");
  assert.strictEqual(d.opponents[1].opp, "c");
  assert.strictEqual(d.timeSplit.length, 2);
  const scoped = L.buildDetail(VIEW, "a", "byoyomi_ms=5000,main_ms=60000");
  assert.strictEqual(scoped.total.games, 4);
});

test("orientPair は b 側の先手数を games - a_sente_games で出す", () => {
  const side = L.orientPair(VIEW.pairs[1], "c");
  assert.strictEqual(side.firstGames, 1, "c は 2 局中 1 局で先手");
  assert.strictEqual(side.wins, 2);
  assert.strictEqual(side.losses, 0);
});

let failed = 0;
for (const t of tests) {
  try {
    t.fn();
    console.log("ok - " + t.name);
  } catch (err) {
    failed += 1;
    console.log("NG - " + t.name + ": " + err.message);
  }
}
console.log(failed === 0 ? "all " + tests.length + " passed" : failed + " failed");
process.exit(failed === 0 ? 0 : 1);
