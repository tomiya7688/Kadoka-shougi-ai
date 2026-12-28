/* League Dashboard の純粋なロジック（DOM に触れない）。Node のテストからも読み込めます。 */
/* 入力は LeagueBundle（doc/ui/LEAGUE_DASHBOARD_V1.md）。League 本体（#302）が無くても、この形の JSON を渡せば動きます。 */
"use strict";

/* 利用できる Rating 方式。glicko1（既定）・elo・glicko2 を実装する。TrueSkill 風と Bayesian paired は依存先の定義が無いため拒否する（#323）。 */
const RATING_METHODS = ["glicko1", "elo", "glicko2"];
/* ハードウェア比較の別 benchmark（混ぜない）。 */
const BENCHMARK_MODES = ["same_hardware", "native_hardware", "same_wallclock", "cost_normalized"];
/* 標本が少ない時の警告に使う対局数の下限。 */
const MIN_GAMES = 30;
/* 初期 Rating・RD・RD の下限（tools/ai_league の RatingStore と同じ値）。 */
const INITIAL_RATING = 1500;
const INITIAL_RD = 350;
const MIN_RD = 30;
/* Elo の K 値（1 局あたりの最大変動）。1500 同士の対局で勝敗ごとに ±16 となる一般的な既定値。repo に既存の Elo K は無いため、League での確定は #323 で行う。 */
const ELO_K = 32; /* K=32 は一般的な既定値。League での確定は #323 で行う。 */
/* Glicko-2 の尺度変換係数 173.7178・初期ボラティリティ 0.06・τ 0.5 は Glickman（2013）の例と標準値。League での τ の確定は #323 で行う。 */
const GLICKO2_SCALE = 173.7178;
const GLICKO2_INITIAL_SIGMA = 0.06;
const GLICKO2_TAU = 0.5;

/* 組み込みの League プリセット。 */
const BUILTIN_PRESETS = [
  { id: "all_official", name: "All Official", filter: { kinds: ["official"] }, version_select: "latest" },
  { id: "pure_reference", name: "Pure Reference", filter: { kinds: ["pure"] }, version_select: "latest" },
  { id: "current_best", name: "Current Best", filter: {}, version_select: "best" },
  { id: "latest_vs_previous", name: "Latest vs Previous", filter: {}, version_select: "latest_and_previous" },
  { id: "historical_champions", name: "Historical Champions", filter: { hall_of_fame: true }, version_select: "selected" },
  { id: "cpu_specialists", name: "CPU specialists", filter: { hardware: "cpu" }, version_select: "latest" },
  { id: "gpu_specialists", name: "GPU specialists", filter: { hardware: "gpu" }, version_select: "latest" },
  { id: "fast_time", name: "Fast time control", filter: {}, version_select: "latest", time_control: { main_ms: 60000, per_move_ms: 1000 } },
  { id: "long_time", name: "Long time control", filter: {}, version_select: "latest", time_control: { main_ms: 600000, per_move_ms: 10000 } },
];

/*
{
  "責務": { "participantKey": "participant の同一性を表す複合キーを作る" },
  "処理": ["ai_id・checkpoint・config hash・探索設定・持ち時間・ルール・ハードウェアを '|' で連結する"],
  "引数": { "p": "participant オブジェクト" },
  "戻り値": { "key": "表示名を含まない複合キー文字列" }
}
*/
function participantKey(p) {
  return [p.ai_id, p.checkpoint_id || "-", p.config_hash || "-", JSON.stringify(p.search || {}), JSON.stringify(p.time_control || {}), p.ruleset || "-", p.hardware || "-"].join("|");
}

/*
{
  "責務": { "validateBundle": "LeagueBundle の必須項目と参照整合を検査する" },
  "処理": ["participants の必須項目と id・複合キーの重複を調べる", "matches の参加者参照・結果値を調べる"],
  "引数": { "bundle": "LeagueBundle" },
  "戻り値": { "result": "ok と errors（文字列配列）" }
}
*/
function validateBundle(bundle) {
  const errors = [];
  if (!bundle || bundle.schema !== "kadoka.league_view.v1") errors.push("schema は kadoka.league_view.v1 である必要があります。");
  const ids = new Set();
  const keys = new Set();
  for (const p of (bundle && bundle.participants) || []) {
    if (!p.id || !p.ai_id) errors.push("participant に id と ai_id が必要です。");
    if (ids.has(p.id)) errors.push("participant id が重複しています: " + p.id);
    ids.add(p.id);
    const k = participantKey(p);
    if (keys.has(k)) errors.push("同一の複合キーの participant があります: " + p.id);
    keys.add(k);
  }
  const results = ["win_sente", "win_gote", "draw", "incomplete"];
  for (const m of (bundle && bundle.matches) || []) {
    if (!ids.has(m.sente) || !ids.has(m.gote)) errors.push("未知の参加者を参照する対局です: " + m.match_id);
    if (m.sente === m.gote) errors.push("自己対局です: " + m.match_id);
    if (!results.includes(m.result)) errors.push("結果が不正です: " + m.match_id);
  }
  return { ok: errors.length === 0, errors: errors };
}

/*
{
  "責務": { "parseMatchJsonl": "CLI/headless が出した対局結果 JSONL を matches 配列へ読む" },
  "処理": ["空行を飛ばし、1 行ずつ JSON として読む", "必須項目を検査する", "match_id の重複を拒否する"],
  "引数": { "text": "JSONL 本文" },
  "戻り値": { "matches": "対局配列" },
  "エラー": { "不正行": "行番号付きの Error を投げる" }
}
*/
function parseMatchJsonl(text) {
  const matches = [];
  const seen = new Set();
  text.split("\n").forEach((line, i) => {
    if (line.trim() === "") return;
    let m;
    try {
      m = JSON.parse(line);
    } catch (e) {
      throw new Error((i + 1) + " 行目が JSON ではありません。");
    }
    for (const f of ["match_id", "sente", "gote", "result"]) {
      if (!m[f]) throw new Error((i + 1) + " 行目に " + f + " がありません。");
    }
    if (seen.has(m.match_id)) throw new Error((i + 1) + " 行目の match_id が重複しています。");
    seen.add(m.match_id);
    matches.push(m);
  });
  return matches;
}

/*
{
  "責務": { "scoreOf": "対局結果から指定参加者の得点（1・0.5・0）を返す" },
  "引数": { "m": "対局", "id": "参加者 id" },
  "戻り値": { "score": "得点。incomplete や無関係なら null" }
}
*/
function scoreOf(m, id) {
  if (m.result === "incomplete") return null;
  if (m.sente !== id && m.gote !== id) return null;
  if (m.result === "draw") return 0.5;
  const senteWon = m.result === "win_sente";
  return (m.sente === id) === senteWon ? 1 : 0;
}

/*
{
  "責務": { "glicko1Step": "Glicko-1 形式で 1 局分の更新値を求める" },
  "処理": ["相手の RD で勝率の重みを補正する", "期待値と精度から新しい Rating と RD を求める", "RD は MIN_RD 以上に保つ"],
  "引数": { "me": "自分の {rating, rd, games}", "opp": "相手の {rating, rd, games}（対局前の値）", "s": "自分の得点（1・0.5・0）" },
  "戻り値": { "state": "更新後の {rating, rd, games}" }
}
*/
function glicko1Step(me, opp, s) {
  const q = Math.LN10 / 400;
  const go = 1 / Math.sqrt(1 + (3 * q * q * opp.rd * opp.rd) / (Math.PI * Math.PI));
  const e = 1 / (1 + Math.pow(10, (-go * (me.rating - opp.rating)) / 400));
  const d2inv = q * q * go * go * e * (1 - e);
  const prec = 1 / (me.rd * me.rd) + d2inv;
  return { rating: me.rating + (q / prec) * go * (s - e), rd: Math.max(MIN_RD, Math.sqrt(1 / prec)), games: me.games + 1 };
}

/*
{
  "責務": { "eloStep": "Elo 方式で 1 局分の更新値を求める（RD は持たないので null）" },
  "処理": ["期待得点 E = 1/(1+10^((相手-自分)/400)) を求める", "rating += K × (s − E) で更新する", "K は ELO_K（確定は #323）"],
  "引数": { "me": "自分の {rating, games}", "opp": "相手の {rating, games}（対局前の値）", "s": "自分の得点（1・0.5・0）" },
  "戻り値": { "state": "更新後の {rating, rd: null, games}" }
}
*/
function eloStep(me, opp, s) {
  const e = 1 / (1 + Math.pow(10, (opp.rating - me.rating) / 400));
  return { rating: me.rating + ELO_K * (s - e), rd: null, games: me.games + 1 };
}

/*
{
  "責務": { "glicko2Update": "Glicko-2（Glickman 2013）の 1 回の評価期間の更新を行う" },
  "処理": ["1500 基準の μ と φ に変換する", "v と Δ を求め、Illinois 法で新しいボラティリティ σ' を求める", "φ・μ を更新して元の尺度へ戻す", "φ は MIN_RD/尺度 以上に保つ（RD 30 以上の契約）"],
  "引数": { "me": "自分の {rating, rd, sigma}", "opps": "[{rating, rd, s}]（対局前の相手の値と得点）", "tau": "τ（システム定数）" },
  "戻り値": { "state": "更新後の {rating, rd, sigma}" }
}
*/
function glicko2Update(me, opps, tau) {
  const g = (phi) => 1 / Math.sqrt(1 + (3 * phi * phi) / (Math.PI * Math.PI));
  const mu = (me.rating - INITIAL_RATING) / GLICKO2_SCALE;
  const phi = me.rd / GLICKO2_SCALE;
  let vInv = 0;
  let deltaSum = 0;
  for (const o of opps) {
    const gj = g(o.rd / GLICKO2_SCALE);
    const ej = 1 / (1 + Math.exp(-gj * (mu - (o.rating - INITIAL_RATING) / GLICKO2_SCALE)));
    vInv += gj * gj * ej * (1 - ej);
    deltaSum += gj * (o.s - ej);
  }
  const v = 1 / vInv;
  const delta = v * deltaSum;
  /* σ' を求める関数（Glickman の f(x)）。引数: x 対数化したσ²。 */
  const f = (x) => {
    const ex = Math.exp(x);
    const d2 = delta * delta;
    const p2 = phi * phi;
    return (ex * (d2 - p2 - v - ex)) / (2 * Math.pow(p2 + v + ex, 2)) - (x - Math.log(me.sigma * me.sigma)) / (tau * tau);
  };
  const a = Math.log(me.sigma * me.sigma);
  let A = a;
  let B;
  if (delta * delta > phi * phi + v) {
    B = Math.log(delta * delta - phi * phi - v);
  } else {
    let k = 1;
    while (f(a - k * tau) < 0) k++;
    B = a - k * tau;
  }
  let fA = f(A);
  let fB = f(B);
  while (Math.abs(B - A) > 1e-6) {
    const C = A + ((A - B) * fA) / (fB - fA);
    const fC = f(C);
    if (fC * fB <= 0) {
      A = B;
      fA = fB;
    } else {
      fA = fA / 2;
    }
    B = C;
    fB = fC;
  }
  const sigmaNew = Math.exp(A / 2);
  const phiStar = Math.sqrt(phi * phi + sigmaNew * sigmaNew);
  const phiNew = Math.max(MIN_RD / GLICKO2_SCALE, 1 / Math.sqrt(1 / (phiStar * phiStar) + 1 / v));
  const muNew = mu + phiNew * phiNew * deltaSum;
  return { rating: GLICKO2_SCALE * muNew + INITIAL_RATING, rd: GLICKO2_SCALE * phiNew, sigma: sigmaNew };
}

/*
{
  "責務": { "computeRatings": "対局を順に再生し、指定方式で Rating・RD・対局数を求める" },
  "処理": ["全員を初期値（1500。RD は glicko1/glicko2 で 350、elo は null）で開始する", "各局を対局前の値から同時に更新する（方式ごとの step を使う）", "glicko1 と glicko2 の RD は 30 以上に保つ"],
  "引数": { "participants": "参加者配列", "matches": "対局配列", "method": "Rating 方式（glicko1 既定・elo・glicko2。TrueSkill 風と Bayesian paired は #323 で拒否）" },
  "戻り値": { "ratings": "id から {rating, rd, games}（glicko2 は sigma も含む）への Map 風オブジェクト" },
  "エラー": { "未対応方式": "Error を投げる（#323）" }
}
*/
function computeRatings(participants, matches, method) {
  if (method && !RATING_METHODS.includes(method)) throw new Error("未対応の Rating 方式です: " + method + "（#323）");
  const m0 = method || "glicko1";
  const r = {};
  for (const p of participants) {
    if (m0 === "glicko2") r[p.id] = { rating: INITIAL_RATING, rd: INITIAL_RD, sigma: GLICKO2_INITIAL_SIGMA, games: 0 };
    else if (m0 === "elo") r[p.id] = { rating: INITIAL_RATING, rd: null, games: 0 };
    else r[p.id] = { rating: INITIAL_RATING, rd: INITIAL_RD, games: 0 };
  }
  for (const m of matches) {
    const a = r[m.sente];
    const b = r[m.gote];
    const sa = scoreOf(m, m.sente);
    if (!a || !b || sa === null) continue;
    if (m0 === "glicko2") {
      const na = glicko2Update(a, [{ rating: b.rating, rd: b.rd, s: sa }], GLICKO2_TAU);
      const nb = glicko2Update(b, [{ rating: a.rating, rd: a.rd, s: 1 - sa }], GLICKO2_TAU);
      r[m.sente] = Object.assign(na, { games: a.games + 1 });
      r[m.gote] = Object.assign(nb, { games: b.games + 1 });
    } else if (m0 === "elo") {
      const na = eloStep(a, b, sa);
      const nb = eloStep(b, a, 1 - sa);
      r[m.sente] = na;
      r[m.gote] = nb;
    } else {
      const na = glicko1Step(a, b, sa);
      const nb = glicko1Step(b, a, 1 - sa);
      r[m.sente] = na;
      r[m.gote] = nb;
    }
  }
  return r;
}

/*
{
  "責務": { "wilsonInterval": "勝率の Wilson 95% 区間を返す" },
  "引数": { "wins": "勝ち点（引分は 0.5）", "n": "対局数" },
  "戻り値": { "interval": "low・high（n が 0 なら 0 と 1）" }
}
*/
function wilsonInterval(wins, n) {
  if (n === 0) return { low: 0, high: 1 };
  const z = 1.96;
  const p = wins / n;
  const denom = 1 + (z * z) / n;
  const center = (p + (z * z) / (2 * n)) / denom;
  const half = (z * Math.sqrt((p * (1 - p)) / n + (z * z) / (4 * n * n))) / denom;
  return { low: Math.max(0, center - half), high: Math.min(1, center + half) };
}

/*
{
  "責務": { "bootstrapInterval": "得点列から再標本化で勝率の 95% 区間を求める（シード固定で再現可能）" },
  "引数": { "scores": "各局の得点配列", "seed": "整数シード", "iterations": "反復回数（既定 1000）" },
  "戻り値": { "interval": "low・high" }
}
*/
function bootstrapInterval(scores, seed, iterations) {
  const n = scores.length;
  if (n === 0) return { low: 0, high: 1 };
  let s = (seed >>> 0) || 1;
  const rnd = () => {
    s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
    return s / 4294967296;
  };
  const means = [];
  for (let i = 0; i < (iterations || 1000); i++) {
    let sum = 0;
    for (let j = 0; j < n; j++) sum += scores[Math.floor(rnd() * n)];
    means.push(sum / n);
  }
  means.sort((x, y) => x - y);
  return { low: means[Math.floor(means.length * 0.025)], high: means[Math.min(means.length - 1, Math.floor(means.length * 0.975))] };
}

/*
{
  "責務": { "sampleWarning": "標本数と区間から、統計上の警告文を返す" },
  "引数": { "games": "対局数", "interval": "勝率区間" },
  "戻り値": { "warning": "警告文。問題が無ければ空文字" }
}
*/
function sampleWarning(games, interval) {
  if (games < MIN_GAMES) return "標本不足（" + games + " 局 < " + MIN_GAMES + " 局）。順位は確定ではありません。";
  if (interval && interval.low < 0.5 && interval.high > 0.5) return "勝率区間が 50% をまたぎ、有意差がありません。";
  return "";
}

/*
{
  "責務": { "recordOf": "対局配列から W/L/D と先後別の成績を数える" },
  "引数": { "matches": "対局配列", "id": "参加者 id", "vs": "相手 id（省略可）" },
  "戻り値": { "record": "w・l・d・games・score・asSente・asGote" }
}
*/
function recordOf(matches, id, vs) {
  const rec = { w: 0, l: 0, d: 0, games: 0, score: 0, asSente: { w: 0, l: 0, d: 0 }, asGote: { w: 0, l: 0, d: 0 } };
  for (const m of matches) {
    if (vs && !((m.sente === id && m.gote === vs) || (m.gote === id && m.sente === vs))) continue;
    const s = scoreOf(m, id);
    if (s === null) continue;
    const side = m.sente === id ? rec.asSente : rec.asGote;
    const key = s === 1 ? "w" : s === 0 ? "l" : "d";
    rec[key]++;
    side[key]++;
    rec.games++;
    rec.score += s;
  }
  return rec;
}

/*
{
  "責務": { "buildRanking": "順位表の行を作る（並べ替え・絞り込み付き）" },
  "処理": ["benchmark_mode が混在していれば拒否する", "Rating・RD・成績・直近・失敗率を計算する", "絞り込みと並べ替えを行う"],
  "引数": { "bundle": "LeagueBundle", "opts": "sortBy・desc・filter（kind・family・text）・benchmarkMode" },
  "戻り値": { "rows": "rank・participant・rating・rd・w・l・d・winPct・games・form・failRate・warning など" },
  "エラー": { "混在": "別 benchmark の対局が混ざる時は Error" }
}
*/
function buildRanking(bundle, opts) {
  const o = opts || {};
  const modes = new Set(bundle.matches.map((m) => m.benchmark_mode || "same_hardware"));
  let matches = bundle.matches;
  if (o.benchmarkMode) matches = matches.filter((m) => (m.benchmark_mode || "same_hardware") === o.benchmarkMode);
  else if (modes.size > 1) throw new Error("異なる benchmark_mode が混在しています。benchmarkMode を指定してください。");
  const ratings = computeRatings(bundle.participants, matches, o.method);
  const prevOf = previousVersionMap(bundle);
  let rows = bundle.participants.map((p) => {
    const rec = recordOf(matches, p.id);
    const mine = matches.filter((m) => m.sente === p.id || m.gote === p.id);
    const iv = wilsonInterval(rec.score, rec.games);
    const recent = mine.slice(-5).map((m) => scoreOf(m, p.id)).filter((s) => s !== null).map((s) => (s === 1 ? "W" : s === 0 ? "L" : "D")).join("");
    const bad = mine.filter((m) => m.failure && (m.failure.who === p.id || m.failure.who === undefined)).length;
    const times = mine.map((m) => (m.time_ms ? m.time_ms[m.sente === p.id ? "sente" : "gote"] : null)).filter((t) => typeof t === "number");
    const prev = prevOf[p.id];
    const rr = ratings[p.id];
    return {
      id: p.id, rank: 0, ai_id: p.ai_id, version: p.version, kind: p.kind, family: p.family,
      rating: rr.rating, rd: rr.rd, w: rec.w, l: rec.l, d: rec.d, games: rec.games,
      winPct: rec.games ? rec.score / rec.games : 0, winInterval: iv, form: recent,
      vsPrev: prev ? recordOf(matches, p.id, prev) : null,
      avgMoveMs: times.length ? times.reduce((a, b) => a + b, 0) / times.length : null,
      failRate: mine.length ? bad / mine.length : 0, hardware: p.hardware, config_hash: p.config_hash,
      last_updated: p.last_updated, warning: sampleWarning(rec.games, iv), role: p.role || "",
    };
  });
  const f = o.filter || {};
  if (f.kind) rows = rows.filter((r) => r.kind === f.kind);
  if (f.family) rows = rows.filter((r) => r.family === f.family);
  if (f.text) rows = rows.filter((r) => (r.ai_id + " " + r.version).includes(f.text));
  const key = o.sortBy || "rating";
  const dir = o.desc === false ? 1 : -1;
  rows.sort((a, b) => (a[key] < b[key] ? -dir : a[key] > b[key] ? dir : a.id < b.id ? -1 : 1));
  rows.forEach((r, i) => (r.rank = i + 1));
  return rows;
}

/*
{
  "責務": { "previousVersionMap": "同一 AI の 1 つ前の世代の participant id を引く表を作る" },
  "引数": { "bundle": "LeagueBundle" },
  "戻り値": { "map": "id から直前世代 id" }
}
*/
function previousVersionMap(bundle) {
  const byAi = {};
  for (const p of bundle.participants) (byAi[p.ai_id] = byAi[p.ai_id] || []).push(p);
  const map = {};
  for (const list of Object.values(byAi)) {
    list.sort((a, b) => (a.generation || 0) - (b.generation || 0));
    for (let i = 1; i < list.length; i++) map[list[i].id] = list[i - 1].id;
  }
  return map;
}

/*
{
  "責務": { "bestAndLatest": "ある AI の latest と best を別々に返す（最新を最強扱いしない）" },
  "引数": { "bundle": "LeagueBundle", "aiId": "AI 識別子", "method": "Rating 方式（省略時は glicko1。順位表で選んだ方式を渡す）" },
  "戻り値": { "result": "latest（最大世代）と best（promoted のうち Rating 最大。無ければ null）" }
}
*/
function bestAndLatest(bundle, aiId, method) {
  const list = bundle.participants.filter((p) => p.ai_id === aiId);
  const ratings = computeRatings(bundle.participants, bundle.matches, method);
  const latest = list.slice().sort((a, b) => (b.generation || 0) - (a.generation || 0))[0] || null;
  const promoted = list.filter((p) => p.promoted).sort((a, b) => ratings[b.id].rating - ratings[a.id].rating);
  return { latest: latest, best: promoted[0] || null };
}

/*
{
  "責務": { "versionTable": "同一 AI の世代表（Rating・勝率・対局数・vs Prev・vs Best・promoted）を作る" },
  "引数": { "bundle": "LeagueBundle", "aiId": "AI 識別子", "method": "Rating 方式（省略時は glicko1）" },
  "戻り値": { "rows": "世代順の行配列。elo では rd が null" }
}
*/
function versionTable(bundle, aiId, method) {
  const ratings = computeRatings(bundle.participants, bundle.matches, method);
  const prevOf = previousVersionMap(bundle);
  const bl = bestAndLatest(bundle, aiId, method);
  return bundle.participants.filter((p) => p.ai_id === aiId).sort((a, b) => (a.generation || 0) - (b.generation || 0)).map((p) => {
    const rec = recordOf(bundle.matches, p.id);
    return {
      id: p.id, version: p.version, generation: p.generation, rating: ratings[p.id].rating, rd: ratings[p.id].rd,
      winPct: rec.games ? rec.score / rec.games : 0, games: rec.games,
      vsPrev: prevOf[p.id] ? recordOf(bundle.matches, p.id, prevOf[p.id]) : null,
      vsBest: bl.best && bl.best.id !== p.id ? recordOf(bundle.matches, p.id, bl.best.id) : null,
      promoted: !!p.promoted, isLatest: !!bl.latest && bl.latest.id === p.id, isBest: !!bl.best && bl.best.id === p.id,
    };
  });
}

/*
{
  "責務": { "headToHead": "縦横に参加者（または AI 名単位）を並べた対戦表を作る" },
  "引数": { "bundle": "LeagueBundle", "mode": "'participant' か 'ai'", "ids": "対象 id 配列（省略で全員）" },
  "戻り値": { "matrix": "labels と cells[i][j]（w・l・d・games・winRate・interval・warning。自分自身は null）" }
}
*/
function headToHead(bundle, mode, ids) {
  const groupOf = (id) => (mode === "ai" ? bundle.participants.find((p) => p.id === id).ai_id : id);
  const pool = ids || bundle.participants.map((p) => p.id);
  const labels = Array.from(new Set(pool.map(groupOf)));
  const cells = labels.map((a) => labels.map((b) => {
    if (a === b) return null;
    let w = 0, l = 0, d = 0;
    for (const m of bundle.matches) {
      if (m.result === "incomplete" || !pool.includes(m.sente) || !pool.includes(m.gote)) continue;
      const gs = groupOf(m.sente), gg = groupOf(m.gote);
      if (!((gs === a && gg === b) || (gs === b && gg === a))) continue;
      const s = scoreOf(m, gs === a ? m.sente : m.gote);
      if (s === 1) w++; else if (s === 0) l++; else d++;
    }
    const games = w + l + d;
    const iv = wilsonInterval(w + d / 2, games);
    return { w: w, l: l, d: d, games: games, winRate: games ? (w + d / 2) / games : null, interval: iv, warning: sampleWarning(games, iv) };
  }));
  return { labels: labels, cells: cells };
}

/*
{
  "責務": { "versionMatrix": "同一 AI の世代だけの対戦表を作り、循環的な退行を検出する" },
  "処理": ["世代順に並べた headToHead を作る", "新世代が旧世代に勝ち越せていない組を列挙する", "A>B>C>A の 3 すくみを探す"],
  "引数": { "bundle": "LeagueBundle", "aiId": "AI 識別子" },
  "戻り値": { "result": "labels・cells・regressions（新が旧に負け越す組）・cycles（3 すくみ）" }
}
*/
function versionMatrix(bundle, aiId) {
  const ids = bundle.participants.filter((p) => p.ai_id === aiId).sort((a, b) => (a.generation || 0) - (b.generation || 0)).map((p) => p.id);
  const hm = headToHead(bundle, "participant", ids);
  const regressions = [];
  const beats = (i, j) => hm.cells[i][j] && hm.cells[i][j].games > 0 && hm.cells[i][j].winRate > 0.5;
  for (let j = 0; j < ids.length; j++) for (let i = j + 1; i < ids.length; i++) {
    const c = hm.cells[i][j];
    if (c && c.games > 0 && c.winRate < 0.5) regressions.push({ newer: ids[i], older: ids[j], winRate: c.winRate });
  }
  const cycles = [];
  for (let a = 0; a < ids.length; a++) for (let b = a + 1; b < ids.length; b++) for (let c = a + 1; c < ids.length; c++) {
    if (b === c) continue;
    if (beats(a, b) && beats(b, c) && beats(c, a)) cycles.push([ids[a], ids[b], ids[c]]);
  }
  return { labels: hm.labels, cells: hm.cells, regressions: regressions, cycles: cycles };
}

/*
{
  "責務": { "aiDetail": "participant の詳細（成績・先後・持ち時間別・相手別・失敗・履歴・来歴）をまとめる" },
  "引数": { "bundle": "LeagueBundle", "id": "participant id", "method": "Rating 方式（省略時は glicko1。versions の Rating に使う）" },
  "戻り値": { "detail": "total・opponents・bySide・byTimeControl・failures・avgMoveMs・history・versions・checkpoint・config・generation・dataset_provenance" }
}
*/
function aiDetail(bundle, id, method) {
  const p = bundle.participants.find((x) => x.id === id);
  if (!p) throw new Error("participant が見つかりません: " + id);
  const mine = bundle.matches.filter((m) => m.sente === id || m.gote === id);
  const opponents = {};
  const byTc = {};
  const failures = { timeout: 0, illegal: 0, error: 0 };
  for (const m of mine) {
    const opp = m.sente === id ? m.gote : m.sente;
    opponents[opp] = recordOf(bundle.matches, id, opp);
    const tc = JSON.stringify(m.time_control || p.time_control || {});
    byTc[tc] = recordOf(mine.filter((x) => JSON.stringify(x.time_control || p.time_control || {}) === tc), id);
    if (m.failure && failures[m.failure.kind] !== undefined) failures[m.failure.kind]++;
  }
  const times = mine.map((m) => (m.time_ms ? m.time_ms[m.sente === id ? "sente" : "gote"] : null)).filter((t) => typeof t === "number");
  const total = recordOf(mine, id);
  return {
    participant: p, total: total, opponents: opponents, byTimeControl: byTc,
    bySide: { sente: total.asSente, gote: total.asGote }, failures: failures,
    failRates: { timeout: mine.length ? failures.timeout / mine.length : 0, illegal: mine.length ? failures.illegal / mine.length : 0, error: mine.length ? failures.error / mine.length : 0 },
    avgMoveMs: times.length ? times.reduce((a, b) => a + b, 0) / times.length : null,
    history: p.rating_history || [], versions: versionTable(bundle, p.ai_id, method),
    checkpoint: p.checkpoint_meta || { checkpoint_id: p.checkpoint_id }, config: { config_hash: p.config_hash, search: p.search },
    generation: p.generation, dataset_provenance: p.dataset_provenance || null,
  };
}

/*
{
  "責務": { "ratingGraph": "世代と Rating の系列を、信頼区間・損失・昇格/ロールバック印付きで作る" },
  "引数": { "bundle": "LeagueBundle", "aiId": "AI 識別子", "method": "Rating 方式（省略時は glicko1）" },
  "戻り値": { "points": "generation・rating・low・high・winRate・step・loss・marker（promoted/rollback/null）の配列。elo は RD を持たないため low・high は null" }
}
*/
function ratingGraph(bundle, aiId, method) {
  const ratings = computeRatings(bundle.participants, bundle.matches, method);
  const events = bundle.promotions || [];
  return bundle.participants.filter((p) => p.ai_id === aiId).sort((a, b) => (a.generation || 0) - (b.generation || 0)).map((p) => {
    const r = ratings[p.id];
    const ev = events.filter((e) => e.checkpoint === p.id).pop();
    const rec = recordOf(bundle.matches, p.id);
    return {
      id: p.id, generation: p.generation, rating: r.rating,
      low: r.rd === null ? null : r.rating - 1.96 * r.rd, high: r.rd === null ? null : r.rating + 1.96 * r.rd,
      winRate: rec.games ? rec.score / rec.games : null, step: p.training_step === undefined ? null : p.training_step,
      loss: p.training_loss === undefined ? null : p.training_loss,
      marker: ev ? (ev.decision === "promoted" ? "promoted" : ev.decision === "rollback" ? "rollback" : null) : null,
    };
  });
}

/*
{
  "責務": { "detectRegressions": "新 checkpoint の退行（全体・相手別・持ち時間別・旧失敗スイート）を検出する" },
  "処理": ["全体勝率を基準側と比べる", "相手ごとの勝率低下を調べる", "持ち時間ごとの低下を調べる", "failure_suite 対局での再発を調べる"],
  "引数": { "bundle": "LeagueBundle", "candidateId": "新 participant id", "baselineId": "基準 participant id", "tolerance": "許容する勝率低下（既定 0.05）" },
  "戻り値": { "warnings": "kind・detail・delta を持つ警告の配列" }
}
*/
function detectRegressions(bundle, candidateId, baselineId, tolerance) {
  const tol = tolerance === undefined ? 0.05 : tolerance;
  const warnings = [];
  const rate = (matches, id) => {
    const r = recordOf(matches, id);
    return r.games ? { v: r.score / r.games, n: r.games } : null;
  };
  const all = rate(bundle.matches, candidateId), base = rate(bundle.matches, baselineId);
  if (all && base && base.v - all.v > tol) warnings.push({ kind: "overall", detail: "全体勝率が低下", delta: all.v - base.v });
  const opps = new Set();
  for (const m of bundle.matches) for (const id of [m.sente, m.gote]) if (id !== candidateId && id !== baselineId) opps.add(id);
  for (const o of opps) {
    const c = recordOf(bundle.matches, candidateId, o), b = recordOf(bundle.matches, baselineId, o);
    if (c.games && b.games && b.score / b.games - c.score / c.games > tol) warnings.push({ kind: "opponent", detail: o + " への勝率が低下", delta: c.score / c.games - b.score / b.games });
  }
  const tcs = new Set(bundle.matches.map((m) => JSON.stringify(m.time_control || {})));
  for (const tc of tcs) {
    const sub = bundle.matches.filter((m) => JSON.stringify(m.time_control || {}) === tc);
    const c = rate(sub, candidateId), b = rate(sub, baselineId);
    if (c && b && b.v - c.v > tol) warnings.push({ kind: "time_control", detail: tc + " で勝率が低下", delta: c.v - b.v });
  }
  const suite = bundle.matches.filter((m) => m.suite === "old_failure" && (m.sente === candidateId || m.gote === candidateId));
  const lost = suite.filter((m) => scoreOf(m, candidateId) === 0).length;
  if (lost > 0) warnings.push({ kind: "old_failure", detail: "旧失敗スイートで " + lost + " 局再発", delta: -lost });
  return warnings;
}

/*
{
  "責務": { "promotionWorkflow": "候補 checkpoint の昇格ゲート結果と最終判定を返す" },
  "処理": ["保存済みの promotions から gate 結果を取り出す", "必須 gate が全て pass かつ退行警告が無ければ promote 可とする"],
  "引数": { "bundle": "LeagueBundle", "candidateId": "候補 id", "config": "required_gates と auto_promote の設定" },
  "戻り値": { "result": "gates・decision（promote/hold）・autoPromote・regressions" }
}
*/
function promotionWorkflow(bundle, candidateId, config) {
  const cfg = config || bundle.promotion_config || {};
  const required = cfg.required_gates || ["benchmark", "previous_best", "historical_champions", "heterogeneous_league", "held_out", "regression_suite"];
  const ev = (bundle.promotions || []).filter((e) => e.checkpoint === candidateId).pop();
  const gates = required.map((name) => {
    const g = ev && ev.gates ? ev.gates.find((x) => x.name === name) : null;
    return { name: name, pass: g ? !!g.pass : false, detail: g ? g.detail || "" : "未実行" };
  });
  const prev = previousVersionMap(bundle)[candidateId];
  const best = bestAndLatest(bundle, (bundle.participants.find((p) => p.id === candidateId) || {}).ai_id).best;
  const regressions = prev || best ? detectRegressions(bundle, candidateId, best ? best.id : prev) : [];
  const allPass = gates.every((g) => g.pass);
  const decision = allPass && regressions.length === 0 ? "promote" : "hold";
  return { gates: gates, decision: decision, autoPromote: !!cfg.auto_promote && decision === "promote", regressions: regressions };
}

/*
{
  "責務": { "hallOfFame": "Hall of Fame を分類ごとにまとめる" },
  "引数": { "bundle": "LeagueBundle" },
  "戻り値": { "groups": "best_ever・generation_champion・style_specialist・known_exploiter・regression_sentinel ごとの participant 配列" }
}
*/
function hallOfFame(bundle) {
  const groups = { best_ever: [], generation_champion: [], style_specialist: [], known_exploiter: [], regression_sentinel: [] };
  for (const e of bundle.hall_of_fame || []) {
    const p = bundle.participants.find((x) => x.id === e.participant_id);
    if (p && groups[e.category]) groups[e.category].push(p);
  }
  return groups;
}

/*
{
  "責務": { "generatePairings": "公平性（先後均等・同一持ち時間・シード・鏡像）を満たす総当たり予定を作る" },
  "処理": ["全組を列挙する", "rounds 回、先後を交互に入れ替えて割り当てる", "match ごとに seed を決定的に振る", "mirrored なら同じ初期局面で先後入替の 2 局組にする"],
  "引数": { "ids": "参加者 id 配列", "rounds": "ラウンド数", "seed": "整数", "mirrored": "鏡像対局にするか", "timeControl": "共通の持ち時間", "openings": "初期局面 id の配列（省略可）" },
  "戻り値": { "schedule": "match_id・sente・gote・seed・opening・time_control の配列" }
}
*/
function generatePairings(ids, rounds, seed, mirrored, timeControl, openings) {
  const out = [];
  let n = 0;
  for (let r = 0; r < rounds; r++) for (let i = 0; i < ids.length; i++) for (let j = i + 1; j < ids.length; j++) {
    const flip = (r + i + j) % 2 === 1;
    const [a, b] = flip ? [ids[j], ids[i]] : [ids[i], ids[j]];
    const opening = openings && openings.length ? openings[n % openings.length] : "startpos";
    const base = { seed: (seed + n) >>> 0, opening: opening, time_control: timeControl };
    out.push(Object.assign({ match_id: "m" + (n++), sente: a, gote: b }, base));
    if (mirrored) out.push(Object.assign({ match_id: "m" + (n++), sente: b, gote: a }, base, { seed: base.seed }));
  }
  return out;
}

/*
{
  "責務": { "checkFairness": "予定または実績の対局列が公平性の条件を満たすか検査する" },
  "引数": { "schedule": "対局配列" },
  "戻り値": { "result": "ok と issues（先後偏り・持ち時間不一致・同一組の seed 不均衡）" }
}
*/
function checkFairness(schedule) {
  const issues = [];
  const pairs = {};
  for (const m of schedule) {
    const key = [m.sente, m.gote].sort().join("~");
    const e = (pairs[key] = pairs[key] || { first: 0, second: 0, tcs: new Set(), a: [m.sente, m.gote].sort()[0] });
    if (m.sente === e.a) e.first++; else e.second++;
    e.tcs.add(JSON.stringify(m.time_control || {}));
  }
  for (const [k, e] of Object.entries(pairs)) {
    if (Math.abs(e.first - e.second) > 1) issues.push(k + ": 先後の差が 1 局を超えています。");
    if (e.tcs.size > 1) issues.push(k + ": 持ち時間が一致しません。");
  }
  return { ok: issues.length === 0, issues: issues };
}

/*
{
  "責務": { "validateLeagueConfig": "League Builder の設定を検査する" },
  "処理": ["参加者 2 以上・rounds 1 以上・pairing 方式・benchmark_mode・Rating 方式・ハードウェア別 benchmark の混在を検査する"],
  "引数": { "cfg": "League 設定" },
  "戻り値": { "result": "ok と errors" }
}
*/
function validateLeagueConfig(cfg) {
  const errors = [];
  if (!cfg.participants || cfg.participants.length < 2) errors.push("参加者を 2 つ以上選んでください。");
  if (!Number.isInteger(cfg.rounds) || cfg.rounds < 1) errors.push("rounds は 1 以上の整数です。");
  if (!["round_robin", "swiss"].includes(cfg.pairing)) errors.push("pairing は round_robin か swiss です。");
  if (!Number.isInteger(cfg.seed)) errors.push("seed は整数です。");
  if (!BENCHMARK_MODES.includes(cfg.benchmark_mode || "same_hardware")) errors.push("benchmark_mode が不正です。");
  if (!cfg.time_control || !(cfg.time_control.main_ms >= 0)) errors.push("time_control.main_ms は 0 以上です。");
  if (!cfg.ruleset) errors.push("ruleset が必要です。");
  if (cfg.rating_method && !RATING_METHODS.includes(cfg.rating_method)) errors.push("Rating 方式 " + cfg.rating_method + " は未対応です（#323）。");
  return { ok: errors.length === 0, errors: errors };
}

/*
{
  "責務": { "buildLeagueConfig": "選択した participant とフォーム値から League 設定を作る（latest/best/selected の世代選択を含む）" },
  "引数": { "bundle": "LeagueBundle", "form": "versionSelect・selectedIds・filter・rounds・pairing・seed・timeControl・ruleset・hardwareProfile・mirrored・benchmarkMode など" },
  "戻り値": { "config": "kadoka.league_config.v1 の設定" }
}
*/
function buildLeagueConfig(bundle, form) {
  const f = form;
  let pool = bundle.participants.filter((p) => !(f.filter && f.filter.kinds) || f.filter.kinds.includes(p.kind));
  if (f.filter && f.filter.family) pool = pool.filter((p) => p.family === f.filter.family);
  if (f.filter && f.filter.hardware) pool = pool.filter((p) => (p.hardware || "").toLowerCase().includes(f.filter.hardware));
  if (f.filter && f.filter.hall_of_fame) {
    const hof = new Set((bundle.hall_of_fame || []).map((e) => e.participant_id));
    pool = pool.filter((p) => hof.has(p.id));
  }
  let ids;
  const sel = f.versionSelect || "selected";
  if (sel === "selected") ids = (f.selectedIds || []).filter((id) => pool.some((p) => p.id === id));
  else {
    ids = [];
    for (const ai of new Set(pool.map((p) => p.ai_id))) {
      const bl = bestAndLatest(bundle, ai);
      const list = pool.filter((p) => p.ai_id === ai).sort((a, b) => (b.generation || 0) - (a.generation || 0));
      if (sel === "latest" && list[0]) ids.push(list[0].id);
      if (sel === "best" && bl.best) ids.push(bl.best.id);
      if (sel === "latest_and_previous") ids.push(...list.slice(0, 2).map((p) => p.id));
    }
  }
  return {
    schema: "kadoka.league_config.v1", participants: Array.from(new Set(ids)), rounds: f.rounds === undefined ? 2 : f.rounds,
    pairing: f.pairing || "round_robin", seed: f.seed === undefined ? 1 : f.seed, time_control: f.timeControl || { main_ms: 300000, per_move_ms: 10000 },
    ruleset: f.ruleset || "standard_shogi", hardware_profile: f.hardwareProfile || "same_hardware", benchmark_mode: f.benchmarkMode || "same_hardware",
    mirrored: !!f.mirrored, rating_method: f.ratingMethod || "glicko1", color_balance: true,
  };
}

/*
{
  "責務": { "buildDirectMatchConfig": "2 つの participant だけを対局させる直接対戦（例: v12 対 v18）の League 設定を作る" },
  "処理": ["両 id が bundle にあり、相違することを検査する", "buildLeagueConfig に selected の 2 件だけを渡し、絞り込みを外す", "pairing は round_robin に固定する"],
  "引数": { "bundle": "LeagueBundle", "idA": "participant id", "idB": "participant id", "form": "rounds・seed・timeControl など（buildLeagueConfig と同じ。任意）" },
  "戻り値": { "config": "kadoka.league_config.v1 の設定（participants は 2 件）" },
  "エラー": { "不正": "id が bundle に無い、または同じ id の時は Error" }
}
*/
function buildDirectMatchConfig(bundle, idA, idB, form) {
  const ids = bundle.participants.map((p) => p.id);
  if (!ids.includes(idA) || !ids.includes(idB)) throw new Error("直接対戦の participant が bundle にありません: " + idA + ", " + idB);
  if (idA === idB) throw new Error("直接対戦には異なる 2 つの participant が必要です。");
  return buildLeagueConfig(bundle, Object.assign({}, form || {}, { versionSelect: "selected", selectedIds: [idA, idB], filter: {}, pairing: "round_robin" }));
}

/*
{
  "責務": { "savePreset / loadPreset": "League 設定をプリセット JSON として保存・復元する" },
  "引数": { "name": "プリセット名", "config": "League 設定", "text": "保存済み JSON" },
  "戻り値": { "preset": "保存用の文字列、または復元した設定" },
  "エラー": { "不正": "schema が違う・検査に失敗した時は Error" }
}
*/
function savePreset(name, config) {
  return JSON.stringify({ schema: "kadoka.league_preset.v1", name: name, config: config });
}
/*
{
  "責務": { "loadPreset": "保存済みのプリセット文字列を検査し、設定を復元する" },
  "引数": { "text": "kadoka.league_preset.v1 の JSON 文字列" },
  "戻り値": { "preset": "検査済みの config" },
  "エラー": { "不正": "schema が違う・設定の検査に失敗した時は Error" }
}
*/
function loadPreset(text) {
  const p = JSON.parse(text);
  if (p.schema !== "kadoka.league_preset.v1") throw new Error("プリセットの schema が不正です。");
  const v = validateLeagueConfig(p.config);
  if (!v.ok) throw new Error(v.errors.join(" "));
  return p;
}

/*
{
  "責務": { "liveStatus": "実行中 League の進捗・途中経過の順位・ETA・worker 状態を返す" },
  "引数": { "bundle": "LeagueBundle（live 項目付き）" },
  "戻り値": { "status": "state・completed・scheduled・percent・etaSeconds・standings（provisional）・workers・errors・activeMatches" }
}
*/
function liveStatus(bundle) {
  const live = bundle.live || {};
  const done = bundle.matches.filter((m) => m.result !== "incomplete").length;
  const scheduled = live.scheduled || done;
  const rate = live.games_per_second || 0;
  return {
    state: live.state || "idle", completed: done, scheduled: scheduled, percent: scheduled ? (100 * done) / scheduled : 0,
    etaSeconds: rate > 0 ? Math.max(0, (scheduled - done) / rate) : null,
    standings: buildRanking(bundle, { benchmarkMode: undefined }).map((r) => Object.assign({ provisional: live.state === "running" }, r)),
    workers: live.workers || [], errors: live.errors || [], activeMatches: bundle.matches.filter((m) => m.result === "incomplete"),
  };
}

/*
{
  "責務": { "applyControl": "pause/resume の操作要求を作り、状態遷移を検査する" },
  "引数": { "state": "現在の state（running・paused・idle・finished）", "command": "pause か resume", "leagueId": "League id" },
  "戻り値": { "result": "ok・nextState・request（League Engine へ渡す制御要求。#302 が受け取る）" }
}
*/
function applyControl(state, command, leagueId) {
  const ok = (command === "pause" && state === "running") || (command === "resume" && state === "paused");
  return { ok: ok, nextState: ok ? (command === "pause" ? "paused" : "running") : state, request: ok ? { schema: "kadoka.league_control.v1", league_id: leagueId, command: command } : null };
}

/*
{
  "責務": { "listMatches / matchDetail": "Match Explorer の一覧と詳細（drill-down）を返す" },
  "引数": { "bundle": "LeagueBundle", "a": "参加者 id（省略可）", "b": "相手 id（省略可）", "matchId": "対局 id" },
  "戻り値": { "matches": "絞り込んだ対局", "detail": "対局・両 participant の設定・時間・評価トレース・決定的局面・失敗タグ・来歴" }
}
*/
function listMatches(bundle, a, b) {
  return bundle.matches.filter((m) => (!a || m.sente === a || m.gote === a) && (!b || m.sente === b || m.gote === b));
}
/*
{
  "責務": { "matchDetail": "対局 1 件の対局者・持ち時間・評価・失敗・来歴を一つにまとめる" },
  "引数": { "bundle": "LeagueBundle", "matchId": "対局 ID" },
  "戻り値": { "detail": "match・sente・gote・time_ms・eval_trace・decisive_position・failure・record_reference・provenance" },
  "エラー": { "未発見": "対局 ID が無い時は Error" }
}
*/
function matchDetail(bundle, matchId) {
  const m = bundle.matches.find((x) => x.match_id === matchId);
  if (!m) throw new Error("対局が見つかりません: " + matchId);
  const get = (id) => bundle.participants.find((p) => p.id === id);
  return {
    match: m, sente: get(m.sente), gote: get(m.gote), time_ms: m.time_ms || null, eval_trace: m.eval_trace || null,
    decisive_position: m.decisive_position || null, failure: m.failure || null, record_reference: m.record_reference || null,
    provenance: matchProvenance(bundle, m),
  };
}

/*
{
  "責務": { "matchProvenance": "対局 1 つを dataset へ使う時の来歴項目を作る" },
  "引数": { "bundle": "LeagueBundle", "m": "対局" },
  "戻り値": { "provenance": "participant id・checkpoint・config hash・開始時 Rating・相手 id・league id・持ち時間" }
}
*/
function matchProvenance(bundle, m) {
  const upto = bundle.matches.slice(0, bundle.matches.indexOf(m));
  const r = computeRatings(bundle.participants, upto);
  const one = (id, opp) => {
    const p = bundle.participants.find((x) => x.id === id);
    return { participant_id: id, checkpoint: p.checkpoint_id || null, config_hash: p.config_hash || null, rating_at_match: r[id].rating, opponent_id: opp, league_id: (bundle.league || {}).id || null, time_control: m.time_control || p.time_control || null };
  };
  return { sente: one(m.sente, m.gote), gote: one(m.gote, m.sente), match_id: m.match_id };
}

/*
{
  "責務": { "compareParticipants / paretoFrontier": "複数 participant を横比較し、強さとコストの Pareto 最適集合を求める" },
  "引数": { "bundle": "LeagueBundle", "ids": "比較対象 id", "rows": "paretoFrontier の入力（rating・cost を持つ行）", "method": "Rating 方式（省略時は glicko1）" },
  "戻り値": { "rows": "Rating・勝率・latency・nodes・memory・power・calibration の行", "frontier": "他に支配されない行" }
}
*/
function compareParticipants(bundle, ids, method) {
  const ratings = computeRatings(bundle.participants, bundle.matches, method);
  return ids.map((id) => {
    const p = bundle.participants.find((x) => x.id === id);
    const rec = recordOf(bundle.matches, id);
    const res = p.resources || {};
    return { id: id, rating: ratings[id].rating, winPct: rec.games ? rec.score / rec.games : 0, latency_ms: res.latency_ms, nodes: res.nodes, memory_mb: res.memory_mb, vram_mb: res.vram_mb, power_w: res.power_w, calibration: res.calibration };
  });
}
/*
{
  "責務": { "paretoFrontier": "強さとコストの Pareto 最適集合を求める" },
  "処理": ["costKey の値が数値の行だけを対象にする", "他の行に強さ・コストの両方で劣らず一方で勝る行を除く"],
  "引数": { "rows": "rating・cost を持つ行の配列", "costKey": "コストの項目名（既定 latency_ms）" },
  "戻り値": { "frontier": "他に支配されない行の配列" }
}
*/
function paretoFrontier(rows, costKey) {
  const key = costKey || "latency_ms";
  const usable = rows.filter((r) => typeof r[key] === "number");
  return usable.filter((r) => !usable.some((o) => o !== r && o.rating >= r.rating && o[key] <= r[key] && (o.rating > r.rating || o[key] < r[key])));
}

/*
{
  "責務": { "importHeadlessResult": "CLI/headless の participants JSON と対局 JSONL から LeagueBundle を作る" },
  "引数": { "participantsJson": "participant 配列の JSON 文字列", "matchesJsonl": "対局結果 JSONL", "leagueId": "League id" },
  "戻り値": { "bundle": "検査済みの LeagueBundle" },
  "エラー": { "不正": "検査に失敗した時は Error" }
}
*/
function importHeadlessResult(participantsJson, matchesJsonl, leagueId) {
  const bundle = { schema: "kadoka.league_view.v1", league: { id: leagueId }, participants: JSON.parse(participantsJson), matches: parseMatchJsonl(matchesJsonl), promotions: [], hall_of_fame: [] };
  const v = validateBundle(bundle);
  if (!v.ok) throw new Error(v.errors.join(" "));
  return bundle;
}

const api = {
  BUILTIN_PRESETS, BENCHMARK_MODES, RATING_METHODS, MIN_GAMES, participantKey, validateBundle, parseMatchJsonl, scoreOf, computeRatings,
  glicko1Step, eloStep, glicko2Update, GLICKO2_TAU,
  wilsonInterval, bootstrapInterval, sampleWarning, recordOf, buildRanking, previousVersionMap, bestAndLatest, versionTable, headToHead,
  versionMatrix, aiDetail, ratingGraph, detectRegressions, promotionWorkflow, hallOfFame, generatePairings, checkFairness,
  validateLeagueConfig, buildLeagueConfig, savePreset, loadPreset, liveStatus, applyControl, listMatches, matchDetail, matchProvenance,
  compareParticipants, paretoFrontier, importHeadlessResult, buildDirectMatchConfig,
};
if (typeof module !== "undefined" && module.exports) module.exports = api;
if (typeof window !== "undefined") window.LeagueModel = api;
