/* League Dashboard の model.js を Node で検査するテスト（実行: node tests/ui_league_dashboard_js_test.js）。 */
"use strict";
const assert = require("assert");
const path = require("path");
const M = require(path.join(__dirname, "..", "ui", "league_dashboard", "model.js"));
const bundle = require(path.join(__dirname, "..", "ui", "league_dashboard", "sample_bundle.json"));

const tests = [];
/* テストを登録する。引数: name 名前, fn 本体。 */
function test(name, fn) { tests.push([name, fn]); }

test("バンドルの検査と複合キー", () => {
  assert.ok(M.validateBundle(bundle).ok);
  const bad = JSON.parse(JSON.stringify(bundle));
  bad.participants.push(Object.assign({}, bad.participants[0], { id: "dup" }));
  assert.ok(!M.validateBundle(bad).ok);
  assert.notStrictEqual(M.participantKey(bundle.participants[0]), M.participantKey(bundle.participants[1]));
});
test("Rating は C++ RatingStore の初回更新値と一致する", () => {
  const r = M.computeRatings([{ id: "a" }, { id: "b" }], [{ sente: "a", gote: "b", result: "win_sente" }]);
  assert.ok(Math.abs(r.a.rating - 1662.212) < 0.01 && Math.abs(r.a.rd - 290.231) < 0.01);
});
test("順位表: 並べ替え・絞り込み・標本警告", () => {
  const rows = M.buildRanking(bundle);
  assert.strictEqual(rows[0].rank, 1);
  assert.ok(rows[0].rating >= rows[1].rating);
  assert.ok(M.buildRanking(bundle, { sortBy: "games", desc: false })[0].games <= rows[0].games);
  assert.deepStrictEqual(M.buildRanking(bundle, { filter: { kind: "pure" } }).map((r) => r.id), ["pure-mc"]);
  assert.ok(rows.some((r) => r.warning !== ""));
  assert.ok(rows.every((r) => r.rd >= 30));
});
test("少数局の全勝は確定扱いにしない", () => {
  const iv = M.wilsonInterval(3, 3);
  assert.ok(iv.low < 0.6 && M.sampleWarning(3, iv) !== "");
  const bs = M.bootstrapInterval([1, 1, 1], 7);
  assert.deepStrictEqual(bs, M.bootstrapInterval([1, 1, 1], 7));
});
test("latest と best は別、版表と版行列", () => {
  const bl = M.bestAndLatest(bundle, "nn");
  assert.strictEqual(bl.latest.id, "nn-v24");
  assert.notStrictEqual(bl.best.id, "nn-v24");
  const t = M.versionTable(bundle, "nn");
  assert.deepStrictEqual(t.map((r) => r.version), ["v12", "v18", "v24"]);
  assert.strictEqual(t[2].isLatest, true);
  assert.ok(M.versionMatrix(bundle, "nn").regressions.length > 0);
});
test("対戦表は participant 単位と AI 単位の両方を作る", () => {
  assert.strictEqual(M.headToHead(bundle, "participant").labels.length, 5);
  const a = M.headToHead(bundle, "ai");
  assert.deepStrictEqual(a.labels, ["nn", "ab", "mc"]);
  assert.strictEqual(a.cells[0][0], null);
});
test("AI 詳細・Rating グラフ・来歴", () => {
  const d = M.aiDetail(bundle, "nn-v24");
  assert.strictEqual(d.failures.illegal, 1);
  assert.strictEqual(d.bySide.sente.w + d.bySide.sente.l + d.bySide.sente.d + d.bySide.gote.w + d.bySide.gote.l + d.bySide.gote.d, d.total.games);
  const g = M.ratingGraph(bundle, "nn");
  assert.strictEqual(g[1].marker, "promoted");
  assert.ok(g[0].low < g[0].rating && g[0].high > g[0].rating);
  const p = M.matchDetail(bundle, "g0").provenance;
  assert.strictEqual(p.sente.rating_at_match, 1500);
  assert.ok(p.sente.checkpoint && p.sente.config_hash && p.sente.league_id && p.sente.time_control);
});
test("退行検出と昇格ワークフロー", () => {
  const w = M.detectRegressions(bundle, "nn-v24", "nn-v18").map((x) => x.kind);
  assert.ok(w.includes("old_failure") && w.includes("opponent"));
  const pw = M.promotionWorkflow(bundle, "nn-v24");
  assert.strictEqual(pw.decision, "hold");
  assert.ok(pw.gates.some((g) => !g.pass) && !pw.autoPromote);
  assert.strictEqual(M.hallOfFame(bundle).best_ever[0].id, "nn-v18");
});
test("公平性: 先後均等・同一持ち時間・シード・鏡像", () => {
  const tc = { main_ms: 1 };
  const s = M.generatePairings(["a", "b", "c"], 2, 5, true, tc);
  assert.ok(M.checkFairness(s).ok);
  assert.deepStrictEqual(s, M.generatePairings(["a", "b", "c"], 2, 5, true, tc));
  assert.strictEqual(s[0].seed, s[1].seed);
  assert.ok(!M.checkFairness([{ sente: "a", gote: "b", time_control: tc }, { sente: "a", gote: "b", time_control: tc }, { sente: "a", gote: "b", time_control: { main_ms: 2 } }]).ok);
});
test("設定の検査・世代選択・プリセット往復・benchmark 混在拒否", () => {
  const cfg = M.buildLeagueConfig(bundle, { versionSelect: "best" });
  assert.ok(cfg.participants.includes("nn-v18") && !cfg.participants.includes("nn-v24"));
  assert.ok(M.buildLeagueConfig(bundle, { versionSelect: "latest_and_previous", filter: { kinds: ["checkpoint"] } }).participants.length === 2);
  assert.ok(!M.validateLeagueConfig(Object.assign({}, cfg, { participants: ["x"] })).ok);
  assert.ok(!M.validateLeagueConfig(Object.assign({}, cfg, { rating_method: "trueskill" })).ok);
  const ok2 = M.buildLeagueConfig(bundle, { versionSelect: "latest" });
  assert.deepStrictEqual(M.loadPreset(M.savePreset("p", ok2)).config, ok2);
  assert.throws(() => M.loadPreset('{"schema":"x"}'));
  const mixed = JSON.parse(JSON.stringify(bundle));
  mixed.matches[0].benchmark_mode = "same_wallclock";
  assert.throws(() => M.buildRanking(mixed));
  assert.ok(M.buildRanking(mixed, { benchmarkMode: "same_hardware" }).length === 5);
});
test("live・pause/resume・比較・Pareto", () => {
  const s = M.liveStatus(bundle);
  assert.ok(s.standings[0].provisional && s.etaSeconds > 0 && s.activeMatches.length === 1);
  assert.strictEqual(M.applyControl("running", "pause", "L").nextState, "paused");
  assert.ok(!M.applyControl("paused", "pause", "L").ok);
  const rows = [{ id: "a", rating: 1600, latency_ms: 100 }, { id: "b", rating: 1500, latency_ms: 200 }, { id: "c", rating: 1700, latency_ms: 300 }];
  assert.deepStrictEqual(M.paretoFrontier(rows).map((r) => r.id), ["a", "c"]);
});
test("headless の JSONL 取り込み", () => {
  const ps = JSON.stringify([{ id: "a", ai_id: "a" }, { id: "b", ai_id: "b" }]);
  const b = M.importHeadlessResult(ps, '{"match_id":"1","sente":"a","gote":"b","result":"win_sente"}\n', "L");
  assert.strictEqual(M.buildRanking(b)[0].id, "a");
  assert.throws(() => M.parseMatchJsonl('{"match_id":"1","sente":"a","gote":"b","result":"draw"}\n{"match_id":"1","sente":"a","gote":"b","result":"draw"}'));
  assert.throws(() => M.parseMatchJsonl("not json"));
});

test("Elo: 初回更新は K=32 の値と一致し、合計 Rating は保存される", () => {
  const r = M.computeRatings([{ id: "a" }, { id: "b" }], [{ sente: "a", gote: "b", result: "win_sente" }], "elo");
  assert.strictEqual(r.a.rating, 1516);
  assert.strictEqual(r.b.rating, 1484);
  assert.strictEqual(r.a.rd, null);
  const s = M.computeRatings(bundle.participants, bundle.matches, "elo");
  const total = Object.values(s).reduce((acc, x) => acc + x.rating, 0);
  assert.ok(Math.abs(total - 1500 * bundle.participants.length) < 1e-6);
});
test("Glicko-2: Glickman の例題（1500/200/0.06、τ=0.5）と一致する", () => {
  /* 出典: Glickman (2013) Glicko-2 の worked example。期待値は 1464.06・RD 151.52・σ 0.05999。 */
  const u = M.glicko2Update({ rating: 1500, rd: 200, sigma: 0.06 }, [{ rating: 1400, rd: 30, s: 1 }, { rating: 1550, rd: 100, s: 0 }, { rating: 1700, rd: 300, s: 0 }], M.GLICKO2_TAU);
  assert.ok(Math.abs(u.rating - 1464.06) < 0.01 && Math.abs(u.rd - 151.52) < 0.01 && Math.abs(u.sigma - 0.05999) < 0.00001);
  const r = M.computeRatings([{ id: "a" }, { id: "b" }], [{ sente: "a", gote: "b", result: "win_sente" }], "glicko2");
  assert.ok(Math.abs(r.a.rating - 1662.311) < 0.01 && Math.abs(r.a.rd - 290.319) < 0.01 && r.a.games === 1);
});
test("同梱サンプルで Elo・Glicko-2 を計算し、RD の下限と対局数を検査する", () => {
  const expected = bundle.matches.filter((m) => M.scoreOf(m, m.sente) !== null).length;
  for (const method of ["glicko1", "elo", "glicko2"]) {
    const r = M.computeRatings(bundle.participants, bundle.matches, method);
    const games = Object.values(r).reduce((acc, x) => acc + x.games, 0);
    assert.strictEqual(games, expected * 2, method);
    for (const x of Object.values(r)) {
      assert.ok(Number.isFinite(x.rating), method);
      if (method === "elo") assert.strictEqual(x.rd, null);
      else assert.ok(x.rd >= 30, method);
    }
  }
  const rows = M.buildRanking(bundle, { method: "elo" });
  assert.strictEqual(rows[0].rank, 1);
  assert.ok(rows.every((r, i) => i === 0 || rows[i - 1].rating >= r.rating));
});
test("TrueSkill 風と Bayesian paired は依存先が無いため拒否する（#323）", () => {
  assert.throws(() => M.computeRatings(bundle.participants, bundle.matches, "trueskill"), /#323/);
  assert.throws(() => M.computeRatings(bundle.participants, bundle.matches, "bayes_paired"), /#323/);
  assert.ok(M.validateLeagueConfig(Object.assign({}, M.buildLeagueConfig(bundle, { versionSelect: "latest" }), { rating_method: "elo" })).ok);
  assert.ok(M.validateLeagueConfig(Object.assign({}, M.buildLeagueConfig(bundle, { versionSelect: "latest" }), { rating_method: "glicko2" })).ok);
  assert.ok(!M.validateLeagueConfig(Object.assign({}, M.buildLeagueConfig(bundle, { versionSelect: "latest" }), { rating_method: "bayes_paired" })).ok);
});

test("直接対戦（2 participant の版比較）の設定", () => {
  const d = M.buildDirectMatchConfig(bundle, "nn-v18", "nn-v24", { rounds: 4, filter: { kinds: ["pure"] } });
  assert.deepStrictEqual(d.participants, ["nn-v18", "nn-v24"]);
  assert.strictEqual(d.rounds, 4);
  assert.ok(M.validateLeagueConfig(d).ok);
  assert.throws(() => M.buildDirectMatchConfig(bundle, "nn-v18", "no-such"), /bundle にありません/);
  assert.throws(() => M.buildDirectMatchConfig(bundle, "nn-v18", "nn-v18"), /異なる 2 つ/);
});

test("Rating 方式は版表・Rating グラフ・AI 詳細・比較に伝わる（既定は glicko1）", () => {
  const nn = bundle.participants.filter((p) => p.ai_id === "nn");
  const eloR = M.computeRatings(bundle.participants, bundle.matches, "elo");
  const glR = M.computeRatings(bundle.participants, bundle.matches);
  // 省略時は glicko1 と同じ値になる（既存の挙動を変えない）
  assert.deepStrictEqual(M.versionTable(bundle, "nn").map((r) => r.rating), M.versionTable(bundle, "nn", "glicko1").map((r) => r.rating));
  assert.strictEqual(M.versionTable(bundle, "nn", "elo")[0].rating, eloR[nn[0].id].rating);
  assert.strictEqual(M.versionTable(bundle, "nn", "elo")[0].rd, null);
  assert.strictEqual(M.versionTable(bundle, "nn")[0].rating, glR[nn[0].id].rating);
  // Elo は RD を持たないので、グラフの 95% 区間は null（NaN にしない）
  const pts = M.ratingGraph(bundle, "nn", "elo");
  assert.ok(pts.every((p) => p.low === null && p.high === null && typeof p.rating === "number"));
  assert.ok(M.ratingGraph(bundle, "nn").every((p) => typeof p.low === "number" && p.low < p.high));
  assert.strictEqual(M.bestAndLatest(bundle, "nn", "elo").latest.id, nn.slice().sort((a, b) => (b.generation || 0) - (a.generation || 0))[0].id);
  assert.strictEqual(M.aiDetail(bundle, nn[0].id, "elo").versions[0].rd, null);
  assert.strictEqual(M.compareParticipants(bundle, [nn[0].id], "elo")[0].rating, eloR[nn[0].id].rating);
  assert.throws(() => M.versionTable(bundle, "nn", "trueskill"), /#323/);
});

let failed = 0;
for (const [name, fn] of tests) {
  try { fn(); console.log("ok   " + name); } catch (e) { failed++; console.log("FAIL " + name + "\n" + e.stack); }
}
process.exit(failed ? 1 : 0);
