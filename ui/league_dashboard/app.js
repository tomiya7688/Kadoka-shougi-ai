/* League Dashboard の画面。ロジックは model.js（window.LeagueModel）に任せ、表示と操作だけを担当します。 */
"use strict";

/* 画面の状態。bundle は読み込んだ LeagueBundle。 */
const state = { bundle: null, tab: "builder", sortBy: "rating", desc: true, method: "glicko1", rankFilter: { kind: "", family: "", text: "" }, builderFilter: { kind: "", family: "", hardware: "", hof: false }, selectedId: null, aiId: null, matchId: null, hmMode: "participant", config: null, presets: {}, directA: null, directB: null, direct: null };
/* タブの定義（id と表示名）。 */
const TABS = [["builder", "League Builder"], ["ranking", "Ranking"], ["detail", "AI Detail"], ["versions", "Versions"], ["graph", "Rating Graph"], ["h2h", "Head-to-head"], ["matches", "Match Explorer"], ["live", "Live"], ["promotion", "Promotion"], ["hof", "Hall of Fame"], ["compare", "Comparison"]];

/*
{
  "責務": { "esc": "HTML に差し込む文字列をエスケープする" },
  "引数": { "s": "任意の値" },
  "戻り値": { "html": "エスケープ済み文字列" }
}
*/
function esc(s) {
  return String(s === null || s === undefined ? "" : s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
}

/*
{
  "責務": { "pct / num": "割合・数値を表示用の文字列にする" },
  "引数": { "v": "数値", "d": "小数桁" },
  "戻り値": { "text": "表示文字列。null は -" }
}
*/
function pct(v) { return v === null || v === undefined ? "-" : (v * 100).toFixed(1) + "%"; }
function num(v, d) { return v === null || v === undefined ? "-" : Number(v).toFixed(d === undefined ? 0 : d); }

/*
{
  "責務": { "table": "見出しと行から表の HTML を作る" },
  "引数": { "heads": "見出し配列（{t, sort} または文字列）", "rows": "セル HTML 配列の配列" },
  "戻り値": { "html": "table の HTML" }
}
*/
function table(heads, rows) {
  const h = heads.map((x) => (typeof x === "string" ? "<th>" + esc(x) + "</th>" : '<th data-sort="' + esc(x.sort) + '">' + esc(x.t) + "</th>")).join("");
  return "<table><thead><tr>" + h + "</tr></thead><tbody>" + rows.map((r) => "<tr>" + r.map((c) => "<td>" + c + "</td>").join("") + "</tr>").join("") + "</tbody></table>";
}

/*
{
  "責務": { "filterSelect": "種別・family の絞り込み欄（全て＋候補）を作る" },
  "引数": { "label": "欄の表示名", "id": "select の id", "values": "候補の値配列", "cur": "選択中の値" },
  "戻り値": { "html": "label で囲んだ select の HTML" }
}
*/
function filterSelect(label, id, values, cur) {
  const opts = ["<option value=''>全て</option>"].concat(Array.from(new Set(values)).sort().map((v) => "<option" + (v === cur ? " selected" : "") + ">" + esc(v) + "</option>"));
  return "<label>" + esc(label) + " <select id='" + id + "'>" + opts.join("") + "</select></label>";
}

/*
{
  "責務": { "renderBuilder": "League Builder（選択・設定・公平性・プリセット）の HTML を作る" },
  "引数": { "b": "LeagueBundle" },
  "戻り値": { "html": "HTML 文字列" }
}
*/
function renderBuilder(b) {
  const M = window.LeagueModel;
  const bf = state.builderFilter;
  const hofIds = new Set((b.hall_of_fame || []).map((e) => e.participant_id));
  const shown = b.participants.filter((p) => (!bf.kind || p.kind === bf.kind) && (!bf.family || p.family === bf.family) && (!bf.hardware || String(p.hardware || "").toLowerCase().includes(bf.hardware.toLowerCase())) && (!bf.hof || hofIds.has(p.id)));
  const filterBar = "<div class='row'>" + filterSelect("種別", "bf-kind", b.participants.map((p) => p.kind), bf.kind) + filterSelect("family", "bf-family", b.participants.map((p) => p.family), bf.family) +
    "<label>hardware <input id='bf-hardware' value='" + esc(bf.hardware) + "'></label>" +
    "<label><input type='checkbox' id='bf-hof'" + (bf.hof ? " checked" : "") + "> Historical Champions（Hall of Fame のみ）</label></div>";
  const boxes = shown.map((p) => '<label><input type="checkbox" class="pick" value="' + esc(p.id) + '"' + (state.selected && state.selected.includes(p.id) ? " checked" : "") + "> " + esc(p.ai_id) + " " + esc(p.version) + " [" + esc(p.kind) + "/" + esc(p.family) + "]</label>").join("<br>");
  const presets = M.BUILTIN_PRESETS.map((p) => '<option value="' + esc(p.id) + '">' + esc(p.name) + "</option>").join("");
  const saved = Object.keys(state.presets).map((n) => '<option value="saved:' + esc(n) + '">' + esc(n) + "（保存）</option>").join("");
  const cfg = state.config;
  let out = "<h2>League Builder</h2><div class='row'><select id='preset'>" + presets + saved + "</select><button class='button' id='apply-preset'>プリセット適用</button><button class='button' id='save-preset'>現在の設定を保存</button><button class='button' id='export-preset'>プリセットを書き出す</button><label class='button'>プリセットを読込 <input type='file' id='import-preset' accept='.json' hidden></label></div>";
  out += "<div class='row'><label>世代選択 <select id='vsel'><option value='selected'>selected</option><option value='latest'>latest</option><option value='best'>best</option><option value='latest_and_previous'>latest+previous</option></select></label>";
  out += "<label>rounds <input id='rounds' type='number' value='2' min='1'></label><label>seed <input id='seed' type='number' value='1'></label>";
  out += "<label>pairing <select id='pairing'><option>round_robin</option><option>swiss</option></select></label>";
  out += "<label>benchmark <select id='bmode'>" + M.BENCHMARK_MODES.map((m) => "<option>" + m + "</option>").join("") + "</select></label>";
  out += "<label>持ち時間(ms) <input id='main' type='number' value='300000'></label><label><input id='mirrored' type='checkbox' checked> 鏡像対局（先後入替）</label></div>";
  out += filterBar + "<div>" + boxes + "</div><div class='row'><button class='button' id='build'>設定を検査して予定を作る</button></div>";
  if (cfg) out += "<pre>" + esc(JSON.stringify(cfg.config, null, 1)) + "</pre><p class='" + (cfg.errors.length || cfg.fair.issues.length ? "warn" : "muted") + "'>" + esc(cfg.errors.concat(cfg.fair.issues).join(" ") || "検査 OK（公平性 OK・予定 " + cfg.schedule.length + " 局）") + "</p>";
  return out;
}

/*
{
  "責務": { "renderTab": "現在のタブの HTML を作る" },
  "引数": { "b": "LeagueBundle" },
  "戻り値": { "html": "HTML 文字列" }
}
*/
function renderTab(b) {
  const M = window.LeagueModel;
  const ai = state.aiId || b.participants[0].ai_id;
  if (state.tab === "builder") return renderBuilder(b);
  if (state.tab === "ranking") {
    const rf = state.rankFilter;
    const rows = M.buildRanking(b, { sortBy: state.sortBy, desc: state.desc, method: state.method, filter: { kind: rf.kind, family: rf.family, text: rf.text } });
    const methodSel = "<label>Rating 方式 <select id='rating-method'>" + M.RATING_METHODS.map((m) => "<option" + (m === state.method ? " selected" : "") + ">" + m + "</option>").join("") + "</select></label>";
    const rankFilterBar = "<div class='row'>" + filterSelect("種別", "rank-kind", b.participants.map((p) => p.kind), rf.kind) + filterSelect("family", "rank-family", b.participants.map((p) => p.family), rf.family) +
      "<label>AI・版で絞り込み <input id='rank-text' value='" + esc(rf.text) + "'></label></div>";
    return "<h2>Ranking</h2><div class='row'>" + methodSel + "</div>" + rankFilterBar + table([{ t: "Rank", sort: "rank" }, "AI", "Version", { t: "Rating", sort: "rating" }, "±RD", { t: "W", sort: "w" }, { t: "L", sort: "l" }, { t: "D", sort: "d" }, { t: "Win%", sort: "winPct" }, { t: "Games", sort: "games" }, "直近", "vs Prev", "平均手時間ms", "失敗率", "HW", "config", "更新", "注意"],
      rows.map((r) => [r.rank, '<a href="#" class="pl" data-id="' + esc(r.id) + '">' + esc(r.ai_id) + "</a>", esc(r.version), num(r.rating), num(r.rd), r.w, r.l, r.d, pct(r.winPct), r.games, esc(r.form), r.vsPrev ? r.vsPrev.w + "-" + r.vsPrev.l + "-" + r.vsPrev.d : "-", num(r.avgMoveMs), pct(r.failRate), esc(r.hardware), esc(r.config_hash), esc(r.last_updated), esc(r.warning)]));
  }
  if (state.tab === "detail") {
    const d = M.aiDetail(b, state.selectedId || b.participants[0].id, state.method);
    const opp = Object.entries(d.opponents).map(([k, r]) => [esc(k), r.w + "-" + r.l + "-" + r.d]);
    const tcs = Object.entries(d.byTimeControl).map(([k, r]) => [esc(k), r.w + "-" + r.l + "-" + r.d]);
    return "<h2>AI Detail: " + esc(d.participant.id) + "</h2><p>通算 " + d.total.w + "-" + d.total.l + "-" + d.total.d + " / 先手 " + d.bySide.sente.w + "-" + d.bySide.sente.l + "-" + d.bySide.sente.d + " / 後手 " + d.bySide.gote.w + "-" + d.bySide.gote.l + "-" + d.bySide.gote.d + " / 平均手時間 " + num(d.avgMoveMs) + "ms / 世代 " + esc(d.generation) + "</p><p>失敗: timeout " + d.failures.timeout + " illegal " + d.failures.illegal + " error " + d.failures.error + "</p>" +
      "<h3>相手別</h3>" + table(["相手", "W-L-D"], opp) + "<h3>持ち時間別</h3>" + table(["持ち時間", "W-L-D"], tcs) +
      "<h3>checkpoint / config / 来歴</h3><pre>" + esc(JSON.stringify({ checkpoint: d.checkpoint, config: d.config, dataset_provenance: d.dataset_provenance, rating_history: d.history }, null, 1)) + "</pre>";
  }
  if (state.tab === "versions") {
    const rows = M.versionTable(b, ai, state.method);
    const vm = M.versionMatrix(b, ai);
    const rec = (r) => (r ? r.w + "-" + r.l + "-" + r.d : "-");
    return "<h2>Versions: " + esc(ai) + "</h2>" + aiSelect(b, ai) + table(["Version", "Rating", "Win%", "Games", "vs Prev", "vs Best", "promoted?", "latest/best"], rows.map((r) => [esc(r.version), num(r.rating), pct(r.winPct), r.games, rec(r.vsPrev), rec(r.vsBest), r.promoted ? "yes" : "no", (r.isLatest ? "latest " : "") + (r.isBest ? "best" : "")])) +
      "<h3>Version matrix</h3>" + matrixHtml(vm) + "<p class='warn'>" + esc(vm.regressions.map((x) => x.newer + " は " + x.older + " に負け越し").concat(vm.cycles.map((c) => "循環: " + c.join(">"))).join(" / ")) + "</p>";
  }
  if (state.tab === "graph") {
    const pts = M.ratingGraph(b, ai, state.method);
    return "<h2>Rating Graph: " + esc(ai) + "</h2>" + aiSelect(b, ai) + graphSvg(pts) + table(["gen", "Rating", "95%下", "95%上", "勝率", "step", "loss", "印"], pts.map((p) => [p.generation, num(p.rating), num(p.low), num(p.high), pct(p.winRate), num(p.step), num(p.loss, 2), esc(p.marker || "")]));
  }
  if (state.tab === "h2h") {
    return "<h2>Head-to-head</h2><div class='row'><button class='button' id='hm-p'>checkpoint 単位</button><button class='button' id='hm-a'>AI 名単位</button></div>" + matrixHtml(M.headToHead(b, state.hmMode));
  }
  if (state.tab === "matches") {
    const list = M.listMatches(b);
    const sel = state.matchId ? M.matchDetail(b, state.matchId) : null;
    return "<h2>Match Explorer</h2>" + table(["ID", "先手", "後手", "結果", "失敗"], list.map((m) => ['<a href="#" class="ml" data-id="' + esc(m.match_id) + '">' + esc(m.match_id) + "</a>", esc(m.sente), esc(m.gote), esc(m.result), esc(m.failure ? m.failure.kind : "")])) + (sel ? "<h3>" + esc(sel.match.match_id) + "</h3><pre>" + esc(JSON.stringify(sel, null, 1)) + "</pre>" : "");
  }
  if (state.tab === "live") {
    const s = M.liveStatus(b);
    return "<h2>Live League</h2><p>状態 " + esc(s.state) + " / " + s.completed + " / " + s.scheduled + " 局（" + num(s.percent, 1) + "%） / ETA " + num(s.etaSeconds) + " 秒</p><div class='row'><button class='button' id='pause'>pause</button><button class='button' id='resume'>resume</button></div><pre id='ctl'></pre>" +
      table(["Worker", "種別", "使用率"], s.workers.map((w) => [esc(w.name), esc(w.kind), pct(w.util)])) + "<h3>途中経過の順位</h3>" + table(["Rank", "AI", "Rating", "±RD"], s.standings.map((r) => [r.rank, esc(r.id), num(r.rating), num(r.rd)])) + "<p class='warn'>" + esc(s.errors.join(" ")) + "</p>" + regressionHtml(b, ai) + directHtml(b);
  }
  if (state.tab === "promotion") {
    return "<h2>Promotion workflow</h2>" + b.participants.filter((p) => !p.promoted).map((p) => {
      const w = M.promotionWorkflow(b, p.id);
      return "<h3>" + esc(p.id) + ": " + esc(w.decision) + (w.autoPromote ? "（自動昇格）" : "") + "</h3>" + table(["Gate", "結果", "詳細"], w.gates.map((g) => [esc(g.name), g.pass ? "pass" : "fail", esc(g.detail)])) + "<p class='warn'>" + esc(w.regressions.map((r) => r.detail).join(" / ")) + "</p>";
    }).join("") + "<h3>履歴</h3>" + table(["checkpoint", "判定"], (b.promotions || []).map((e) => [esc(e.checkpoint), esc(e.decision)]));
  }
  if (state.tab === "hof") {
    const g = M.hallOfFame(b);
    return "<h2>Hall of Fame</h2>" + Object.entries(g).map(([k, v]) => "<h3>" + esc(k) + "</h3><p>" + (v.map((p) => esc(p.id)).join(", ") || "なし") + "</p>").join("");
  }
  const rows = M.compareParticipants(b, b.participants.map((p) => p.id), state.method);
  const front = new Set(M.paretoFrontier(rows).map((r) => r.id));
  return "<h2>Comparison</h2>" + table(["id", "Rating", "Win%", "latency ms", "nodes", "memory MB", "VRAM MB", "power W", "Pareto"], rows.map((r) => [esc(r.id), num(r.rating), pct(r.winPct), num(r.latency_ms), num(r.nodes), num(r.memory_mb), num(r.vram_mb), num(r.power_w), front.has(r.id) ? "frontier" : ""]));
}

/*
{
  "責務": { "aiSelect / matrixHtml / graphSvg": "AI 選択欄・対戦表・Rating 系列の SVG を作る" },
  "引数": { "b": "LeagueBundle", "ai": "選択中の AI", "m": "対戦表", "pts": "ratingGraph の点" },
  "戻り値": { "html": "HTML 文字列" }
}
*/
/*
{
  "責務": { "regressionHtml": "同一 AI の latest と best を比べ、退行の警告を表にする" },
  "処理": ["bestAndLatest で latest と best を得る", "両者が揃って異なる時だけ detectRegressions を呼ぶ", "警告を種類・詳細・差の表にする"],
  "引数": { "b": "LeagueBundle", "ai": "AI 識別子" },
  "戻り値": { "html": "退行検出の HTML 文字列" }
}
*/
function regressionHtml(b, ai) {
  const M = window.LeagueModel;
  const bl = M.bestAndLatest(b, ai, state.method);
  if (!bl.latest || !bl.best || bl.latest.id === bl.best.id) return "<h3>退行検出</h3><p class='muted'>latest と best が揃わない、または同じ版のため比べません。</p>";
  const w = M.detectRegressions(b, bl.latest.id, bl.best.id);
  return "<h3>退行検出（latest 対 best）</h3>" + (w.length ? table(["種類", "詳細", "差"], w.map((x) => [esc(x.kind), esc(x.detail), num(x.delta, 3)])) : "<p class='muted'>退行の警告はありません。</p>");
}

/*
{
  "責務": { "directHtml": "2 つの participant を選ぶ直接対戦（版対版）の設定欄と、作った設定の結果を表示する" },
  "処理": ["participant の選択欄を作る（既定は先頭の 2 件）", "state.direct があれば設定・検査結果を表示する", "対局の実行は #302 の League 本体に依存する旨を書く"],
  "引数": { "b": "LeagueBundle" },
  "戻り値": { "html": "直接対戦欄の HTML 文字列" }
}
*/
function directHtml(b) {
  const a = state.directA || b.participants[0].id;
  const c = state.directB || (b.participants[1] || b.participants[0]).id;
  const opts = (cur) => b.participants.map((p) => "<option value='" + esc(p.id) + "'" + (p.id === cur ? " selected" : "") + ">" + esc(p.id) + "</option>").join("");
  let out = "<h3>直接対戦（2 版）</h3><div class='row'><label>A <select id='direct-a'>" + opts(a) + "</select></label><label>B <select id='direct-b'>" + opts(c) + "</select></label><button class='button' id='direct-build'>直接対戦の設定を作る</button></div>";
  if (state.direct) {
    if (state.direct.config) out += "<pre>" + esc(JSON.stringify(state.direct.config, null, 1)) + "</pre>";
    out += "<p class='" + (state.direct.errors.length ? "warn" : "muted") + "'>" + esc(state.direct.errors.join(" ") || "設定を作りました（検査 OK）。対局の実行は #302 の League 本体に依存します。") + "</p>";
  }
  return out;
}

function aiSelect(b, ai) {
  const ais = Array.from(new Set(b.participants.map((p) => p.ai_id)));
  return "<select id='ai-select'>" + ais.map((a) => "<option" + (a === ai ? " selected" : "") + ">" + esc(a) + "</option>").join("") + "</select>";
}
/*
{
  "責務": { "matrixHtml": "版行列・対戦表を HTML の表にする" },
  "引数": { "m": "labels と cells（行ごとのセル）を持つ行列" },
  "戻り値": { "html": "表の HTML 文字列" }
}
*/
function matrixHtml(m) {
  return table([""].concat(m.labels), m.labels.map((l, i) => [esc(l)].concat(m.cells[i].map((c) => (c ? pct(c.winRate) + "<br>" + c.w + "-" + c.l + "-" + c.d + " (" + c.games + "局)<br>[" + pct(c.interval.low) + "," + pct(c.interval.high) + "]" + (c.warning ? " *" : "") : "-")))));
}
/*
{
  "責務": { "graphSvg": "Rating グラフの点列を SVG 文字列にする" },
  "引数": { "pts": "low・high（信頼区間）を持つ点の配列。low・high が null の点（elo）は区間を描かず、点だけを描く" },
  "戻り値": { "svg": "SVG の HTML 文字列。点が無い時は空文字列" }
}
*/
function graphSvg(pts) {
  if (!pts.length) return "";
  const lo = Math.min.apply(null, pts.map((p) => (p.low === null ? p.rating : p.low)));
  const hi = Math.max.apply(null, pts.map((p) => (p.high === null ? p.rating : p.high)));
  const x = (i) => 40 + (pts.length === 1 ? 0 : (i * 500) / (pts.length - 1));
  const y = (v) => 10 + (180 * (hi - v)) / Math.max(1, hi - lo);
  const line = pts.map((p, i) => x(i) + "," + y(p.rating)).join(" ");
  const bars = pts.map((p, i) => (p.low === null ? "" : '<line x1="' + x(i) + '" x2="' + x(i) + '" y1="' + y(p.high) + '" y2="' + y(p.low) + '" stroke="#57606a"/>') + '<circle cx="' + x(i) + '" cy="' + y(p.rating) + '" r="4" fill="' + (p.marker === "rollback" ? "#b3261e" : p.marker === "promoted" ? "#1a7f37" : "#0b5cad") + '"/>').join("");
  return '<svg width="600" height="200" role="img" aria-label="世代ごとの Rating と 95% 区間"><polyline points="' + line + '" fill="none" stroke="#0b5cad"/>' + bars + "</svg>";
}

/*
{
  "責務": { "render": "状態に応じてタブ列と本文を描き直し、操作を結び付ける" },
  "引数": {},
  "戻り値": {},
  "副作用": ["DOM を書き換える", "イベントリスナーを登録する"]
}
*/
function render() {
  const tabs = document.getElementById("tabs");
  tabs.innerHTML = TABS.map((t) => '<button class="tab" role="tab" data-tab="' + t[0] + '" aria-selected="' + (state.tab === t[0]) + '">' + t[1] + "</button>").join("");
  const view = document.getElementById("view");
  if (!state.bundle) { view.innerHTML = "<p class='muted'>データを読み込んでください。</p>"; return; }
  try { view.innerHTML = renderTab(state.bundle); } catch (e) { view.innerHTML = "<p class='warn'>" + esc(e.message) + "</p>"; return; }
  wire(view);
}

/*
{
  "責務": { "wire": "本文内の操作（ソート・選択・ビルダー・pause/resume）を結び付ける" },
  "引数": { "view": "本文要素" },
  "副作用": ["イベントリスナーを登録する", "state を更新して再描画する"]
}
*/
function wire(view) {
  const M = window.LeagueModel;
  const on = (sel, fn) => view.querySelectorAll(sel).forEach((el) => el.addEventListener("click", (e) => { e.preventDefault(); fn(el); }));
  on("th[data-sort]", (el) => { const k = el.dataset.sort; state.desc = state.sortBy === k ? !state.desc : true; state.sortBy = k; render(); });
  on(".pl", (el) => { state.selectedId = el.dataset.id; state.tab = "detail"; render(); });
  on(".ml", (el) => { state.matchId = el.dataset.id; render(); });
  on("#hm-p", () => { state.hmMode = "participant"; render(); });
  on("#hm-a", () => { state.hmMode = "ai"; render(); });
  const rm = view.querySelector("#rating-method");
  if (rm) rm.addEventListener("change", () => { state.method = rm.value; render(); });
  /* 絞り込み欄は change で再描画する（input だと描画のたびに入力欄の焦点が外れるため）。 */
  const bindFilter = (id, target, key) => { const el = view.querySelector("#" + id); if (el) el.addEventListener("change", () => { target[key] = el.value.trim(); render(); }); };
  bindFilter("rank-kind", state.rankFilter, "kind");
  bindFilter("rank-family", state.rankFilter, "family");
  bindFilter("rank-text", state.rankFilter, "text");
  bindFilter("bf-kind", state.builderFilter, "kind");
  bindFilter("bf-family", state.builderFilter, "family");
  bindFilter("bf-hardware", state.builderFilter, "hardware");
  const hof = view.querySelector("#bf-hof");
  if (hof) hof.addEventListener("change", () => { state.builderFilter.hof = hof.checked; render(); });
  const sel = view.querySelector("#ai-select");
  if (sel) sel.addEventListener("change", () => { state.aiId = sel.value; render(); });
  const val = (id) => view.querySelector("#" + id).value;
  on("#build", () => {
    state.selected = Array.from(view.querySelectorAll(".pick:checked")).map((c) => c.value);
    const bf = state.builderFilter;
    const filter = { kinds: bf.kind ? [bf.kind] : undefined, family: bf.family || undefined, hardware: bf.hardware.toLowerCase() || undefined, hall_of_fame: bf.hof || undefined };
    const config = M.buildLeagueConfig(state.bundle, { filter: filter, versionSelect: val("vsel"), selectedIds: state.selected, rounds: parseInt(val("rounds"), 10), seed: parseInt(val("seed"), 10), pairing: val("pairing"), benchmarkMode: val("bmode"), timeControl: { main_ms: parseInt(val("main"), 10), per_move_ms: 10000 }, mirrored: view.querySelector("#mirrored").checked });
    const v = M.validateLeagueConfig(config);
    const schedule = v.ok ? M.generatePairings(config.participants, config.rounds, config.seed, config.mirrored, config.time_control) : [];
    state.config = { config: config, errors: v.errors, schedule: schedule, fair: M.checkFairness(schedule) };
    render();
  });
  on("#save-preset", () => { if (state.config) { state.presets["preset" + Object.keys(state.presets).length] = M.savePreset("preset", state.config.config); render(); } });
  on("#export-preset", () => {
    if (!state.config) return;
    const url = URL.createObjectURL(new Blob([M.savePreset("preset", state.config.config)], { type: "application/json" }));
    const a = document.createElement("a");
    a.href = url;
    a.download = "league_preset.json";
    a.click();
    URL.revokeObjectURL(url);
  });
  const imp = view.querySelector("#import-preset");
  if (imp) imp.addEventListener("change", () => {
    const f = imp.files[0];
    if (!f) return;
    f.text().then((t) => { state.config = { config: M.loadPreset(t).config, errors: [], schedule: [], fair: { issues: [] } }; render(); }).catch((err) => { document.getElementById("status").textContent = err.message; });
  });
  on("#apply-preset", () => {
    const id = val("preset");
    if (id.startsWith("saved:")) { state.config = { config: M.loadPreset(state.presets[id.slice(6)]).config, errors: [], schedule: [], fair: { issues: [] } }; }
    else { const p = M.BUILTIN_PRESETS.find((x) => x.id === id); state.config = { config: M.buildLeagueConfig(state.bundle, { versionSelect: p.version_select, filter: p.filter, timeControl: p.time_control }), errors: [], schedule: [], fair: { issues: [] } }; }
    render();
  });
  on("#direct-build", () => {
    state.directA = val("direct-a");
    state.directB = val("direct-b");
    try {
      const config = M.buildDirectMatchConfig(state.bundle, state.directA, state.directB, {});
      const v = M.validateLeagueConfig(config);
      const schedule = v.ok ? M.generatePairings(config.participants, config.rounds, config.seed, config.mirrored, config.time_control) : [];
      const fair = M.checkFairness(schedule);
      state.direct = { config: config, errors: v.errors.concat(fair.issues) };
    } catch (e) {
      state.direct = { config: null, errors: [e.message] };
    }
    render();
  });
  const live = (cmd) => () => { const cur = (state.bundle.live || {}).state || "idle"; const r = M.applyControl(cur, cmd, (state.bundle.league || {}).id); if (r.ok) state.bundle.live.state = r.nextState; view.querySelector("#ctl").textContent = r.ok ? JSON.stringify(r.request) : "この状態では " + cmd + " できません。"; };
  on("#pause", live("pause"));
  on("#resume", live("resume"));
}

/*
{
  "責務": { "setBundle": "読み込んだ LeagueBundle を検査して状態へ入れる" },
  "引数": { "bundle": "LeagueBundle" },
  "副作用": ["state を更新して再描画する", "状態表示を書き換える"]
}
*/
function setBundle(bundle) {
  const v = window.LeagueModel.validateBundle(bundle);
  document.getElementById("status").textContent = v.ok ? "読み込みました。" : v.errors.join(" ");
  if (v.ok) { state.bundle = bundle; state.selectedId = null; state.aiId = null; state.direct = null; }
  render();
}

/*
{
  "責務": { "init": "読み込みボタンを結び付けて初期表示を作る" },
  "副作用": ["イベントリスナーを登録する"]
}
*/
function init() {
  const read = (id, fn) => document.getElementById(id).addEventListener("change", (e) => { const f = e.target.files[0]; if (f) f.text().then(fn).catch((err) => { document.getElementById("status").textContent = err.message; }); });
  read("file-bundle", (t) => setBundle(JSON.parse(t)));
  read("file-jsonl", (t) => { const ids = new Set(); const ms = window.LeagueModel.parseMatchJsonl(t); ms.forEach((m) => { ids.add(m.sente); ids.add(m.gote); }); const ps = Array.from(ids).map((id) => ({ id: id, ai_id: id, family: "imported", kind: "custom", version: "-", generation: 0 })); setBundle({ schema: "kadoka.league_view.v1", league: { id: "headless" }, participants: ps, matches: ms, promotions: [], hall_of_fame: [] }); });
  document.getElementById("load-sample").addEventListener("click", () => fetch("sample_bundle.json").then((r) => r.json()).then(setBundle).catch((err) => { document.getElementById("status").textContent = err.message; }));
  document.getElementById("tabs").addEventListener("click", (e) => { if (e.target.dataset.tab) { state.tab = e.target.dataset.tab; render(); } });
  render();
}

if (typeof document !== "undefined") init();
