// ui/league_dashboard の計算（league_model.js）と表示の補助（app.js）を検査する（Issue #323）。
// 実行: node tests/ui_league_dashboard_js_test.js
"use strict";

const assert = require("assert");
const fs = require("fs");
const path = require("path");

const LeagueModel = require(path.join(__dirname, "..", "ui", "league_dashboard", "league_model.js"));
// app.js は LeagueModel を大域の名前として参照するため、読み込み前に用意する。
global.LeagueModel = LeagueModel;
const app = require(path.join(__dirname, "..", "ui", "league_dashboard", "app.js"));

const SAMPLE_PATH = path.join(__dirname, "..", "ui", "league_dashboard", "sample_league_view.json");

let failures = 0;
// {
//   "責務": { "check": "1件の検査を実行し、失敗を数える" },
//   "引数": { "name": "検査名", "fn": "検査の関数" },
//   "戻り値": {},
//   "副作用": ["失敗時に標準エラーへ出す"],
//   "エラー": {}
// }
function check(name, fn) {
  try {
    fn();
  } catch (e) {
    failures += 1;
    console.error("FAILED: " + name + ": " + e.message);
  }
}

// {
//   "責務": { "makeView": "参加者と対局から契約 JSON を作る（検査用）" },
//   "引数": { "participants": "参加者の配列", "games": "対局の配列" },
//   "戻り値": { "view": "kadoka.league_view v1 のオブジェクト" },
//   "副作用": [],
//   "エラー": {}
// }
function makeView(participants, games) {
  return { schema: "kadoka.league_view", schema_version: 1, league_id: "t", participants: participants, games: games };
}

// {
//   "責務": { "player": "検査用の参加者を1件作る" },
//   "引数": { "id": "participant_id", "aiId": "ai_id", "version": "版（null 可）", "extra": "上書きする項目" },
//   "戻り値": { "participant": "参加者オブジェクト" },
//   "副作用": [],
//   "エラー": {}
// }
function player(id, aiId, version, extra) {
  return Object.assign(
    { participant_id: id, ai_id: aiId, display_name: id, version: version, kind: "checkpoint", family: "f", rating: null, rd: null, is_latest: false, is_best: false, avg_move_ms: null, failures: null },
    extra || {}
  );
}

// {
//   "責務": { "game": "検査用の対局を1件作る" },
//   "引数": { "sente": "先手", "gote": "後手", "result": "結果" },
//   "戻り値": { "game": "対局オブジェクト" },
//   "副作用": [],
//   "エラー": {}
// }
let gameSeq = 0;
function game(sente, gote, result) {
  gameSeq += 1;
  return { match_id: "g" + gameSeq, sente: sente, gote: gote, result: result, time_control: "fast" };
}

check("契約 JSON のサンプルは検査を通る", () => {
  const view = JSON.parse(fs.readFileSync(SAMPLE_PATH, "utf8"));
  assert.deepStrictEqual(LeagueModel.validateLeagueView(view), []);
});

check("schema が違う入力は拒否する", () => {
  const errors = LeagueModel.validateLeagueView({ schema: "other", schema_version: 1, participants: [], games: [] });
  assert.ok(errors.length > 0);
});

check("participant_id の重複と未知の対局参加者を拒否する", () => {
  const view = makeView([player("a", "x", null), player("a", "y", null)], [game("a", "zz", "draw")]);
  const errors = LeagueModel.validateLeagueView(view);
  assert.ok(errors.some((e) => e.includes("重複")));
  assert.ok(errors.some((e) => e.includes("未知")));
});

check("自己対局と不正な result を拒否する", () => {
  const view = makeView([player("a", "x", null), player("b", "y", null)], [game("a", "a", "draw"), game("a", "b", "bad")]);
  const errors = LeagueModel.validateLeagueView(view);
  assert.ok(errors.some((e) => e.includes("自己対局")));
  assert.ok(errors.some((e) => e.includes("result")));
});

check("勝率は勝ち + 0.5 × 引き分けで、局数0は null", () => {
  const r = LeagueModel.recordFrom({ wins: 2, losses: 1, draws: 1 });
  assert.strictEqual(r.games, 4);
  assert.strictEqual(r.winRate, 0.625);
  assert.strictEqual(LeagueModel.recordFrom({ wins: 0, losses: 0, draws: 0 }).winRate, null);
});

check("incomplete は勝率と局数に入れず、件数だけ数える", () => {
  const view = makeView([player("a", "x", null), player("b", "y", null)], [game("a", "b", "win_sente"), game("a", "b", "incomplete")]);
  const t = LeagueModel.tallyParticipants(view).get("a");
  assert.strictEqual(t.wins, 1);
  assert.strictEqual(t.senteGames, 1);
  assert.strictEqual(t.incomplete, 1);
});

check("Wilson 区間は 0〜1 に収まり、局数が多いほど狭くなる", () => {
  const small = LeagueModel.wilsonInterval(1, 2);
  const large = LeagueModel.wilsonInterval(0.5, 200);
  assert.ok(small[0] >= 0 && small[1] <= 1);
  assert.ok(large[1] - large[0] < small[1] - small[0]);
  assert.strictEqual(LeagueModel.wilsonInterval(null, 0), null);
});

check("少数局の行に警告を付け、100%勝率でも確定扱いしない", () => {
  const view = makeView([player("a", "x", null), player("b", "y", null)], [game("a", "b", "win_sente")]);
  const row = LeagueModel.buildRankingRows(view).find((r) => r.participantId === "a");
  assert.strictEqual(row.winRate, 1);
  assert.strictEqual(row.smallSample, true);
});

check("前の版との対局で回帰の疑いを付ける（局数と勝率の閾値は仮の値 #323）", () => {
  const games = [];
  for (let i = 0; i < LeagueModel.MIN_GAMES_FOR_RANKING; i += 1) games.push(game("new", "old", "win_gote"));
  const view = makeView([player("old", "alpha", 12), player("new", "alpha", 18)], games);
  const rows = LeagueModel.buildRankingRows(view);
  const newRow = rows.find((r) => r.participantId === "new");
  assert.strictEqual(newRow.vsPrev.games, LeagueModel.MIN_GAMES_FOR_RANKING);
  assert.strictEqual(newRow.regressionSuspect, true);
  assert.strictEqual(rows.find((r) => r.participantId === "old").vsPrev, null);
});

check("最新版と最良版は別の印で、最良版を自動では決めない", () => {
  const view = makeView(
    [player("a12", "alpha", 12, { is_best: true }), player("a18", "alpha", 18, { is_latest: true })],
    [game("a18", "a12", "win_sente")]
  );
  const rows = LeagueModel.buildRankingRows(view);
  const a18 = rows.find((r) => r.participantId === "a18");
  assert.strictEqual(a18.isLatest, true);
  assert.strictEqual(a18.isBest, false);
  assert.strictEqual(a18.vsBest.games, 1);
  assert.strictEqual(rows.find((r) => r.participantId === "a12").vsBest, null);
});

check("順位は Rating の高い順、未評価は後ろ", () => {
  const view = makeView(
    [player("low", "x", null, { rating: 1400 }), player("none", "y", null), player("high", "z", null, { rating: 1600 })],
    []
  );
  const ids = LeagueModel.buildRankingRows(view).map((r) => r.participantId);
  assert.deepStrictEqual(ids, ["high", "low", "none"]);
});

check("並べ替えは null を向きに関係なく最後にする", () => {
  const rows = [
    { rank: 1, rating: null, wins: 0, aiId: "a", winRate: null, games: 0, senteWinRate: null, goteWinRate: null, version: null },
    { rank: 2, rating: 1500, wins: 2, aiId: "b", winRate: 0.5, games: 4, senteWinRate: 0.5, goteWinRate: 0.5, version: 1 },
    { rank: 3, rating: 1600, wins: 1, aiId: "c", winRate: 0.6, games: 5, senteWinRate: 0.6, goteWinRate: 0.6, version: 2 },
  ];
  const asc = LeagueModel.sortRows(rows, "rating", false).map((r) => r.rank);
  const desc = LeagueModel.sortRows(rows, "rating", true).map((r) => r.rank);
  assert.deepStrictEqual(asc, [2, 3, 1]);
  assert.deepStrictEqual(desc, [3, 2, 1]);
  assert.deepStrictEqual(LeagueModel.sortRows(rows, "unknown", true).map((r) => r.rank), [1, 2, 3]);
});

check("絞り込みは種別・AI の ID・最低局数で行う", () => {
  const view = makeView([player("a", "alpha", null), player("b", "beta", null, { kind: "pure" })], [game("a", "b", "draw")]);
  const rows = LeagueModel.buildRankingRows(view);
  assert.deepStrictEqual(LeagueModel.filterRows(rows, { kind: "pure" }).map((r) => r.participantId), ["b"]);
  assert.deepStrictEqual(LeagueModel.filterRows(rows, { aiId: "ALP" }).map((r) => r.participantId), ["a"]);
  assert.strictEqual(LeagueModel.filterRows(rows, { minGames: 2 }).length, 0);
});

check("AI 名単位の相性表は同じ AI の対局を数えない", () => {
  const view = makeView(
    [player("a12", "alpha", 12), player("a18", "alpha", 18), player("b", "beta", null)],
    [game("a18", "a12", "win_sente"), game("a12", "b", "win_sente")]
  );
  const m = LeagueModel.buildHeadToHead(view, "ai", "").matrix;
  assert.deepStrictEqual(m.labels, ["alpha", "beta"]);
  assert.strictEqual(m.cells[0][1].wins, 1);
  assert.strictEqual(m.cells[0][0], null);
  assert.strictEqual(m.cells[0][1].games, 1);
});

check("版の比較は指定の AI だけを版の番号順に並べる", () => {
  const view = makeView([player("a18", "alpha", 18), player("a12", "alpha", 12), player("b", "beta", null)], [game("a18", "a12", "draw")]);
  const m = LeagueModel.buildHeadToHead(view, "participant", "alpha").matrix;
  assert.deepStrictEqual(m.labels, ["a12", "a18"]);
  assert.strictEqual(m.cells[0][1].draws, 1);
});

check("表示の補助は勝率・Rating・成績の文字を作る", () => {
  assert.strictEqual(app.formatRate(null), "—");
  assert.strictEqual(app.formatRate(0.5), "50.0%");
  assert.strictEqual(app.formatRating(null, null), "未評価");
  assert.strictEqual(app.formatRating(1500.4, 90), "1500 ± 90");
  assert.strictEqual(app.formatRecord({ wins: 1, losses: 0, draws: 0, games: 1, winRate: 1 }), "1-0-0（100.0%、1局）");
});

check("app.js の readView は JSON の構文エラーを欄に出す", () => {
  const result = app.readView("{not json");
  assert.strictEqual(result.view, null);
  assert.ok(result.errors[0].includes("JSON"));
});

if (failures > 0) {
  console.error(failures + " 件の検査が失敗しました。");
  process.exit(1);
}
console.log("league_dashboard の検査はすべて通りました。");
