// リーグ GUI / Ranking Dashboard の画面スクリプト（Issue #323）。
// 契約 JSON（kadoka.league_view v1）を読み、league_model.js の計算結果を表に描きます。
// 対局や Rating の計算は行いません。表示する文字は textContent で入れ、HTML として解釈させません。
"use strict";

// {
//   "責務": { "el": "DOM 要素を作り、文字と class を入れる" },
//   "処理": ["タグを作る", "class があれば付ける", "text は textContent に入れる（HTML として解釈しない）"],
//   "引数": { "tag": "タグ名", "className": "class 名（空可）", "text": "表示する文字" },
//   "戻り値": { "element": "作った DOM 要素" },
//   "副作用": ["DOM 要素を1つ作る"],
//   "エラー": {}
// }
function el(tag, className, text) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined && text !== null) node.textContent = String(text);
  return node;
}

// {
//   "責務": { "formatRate": "勝率を % の文字にする（局数0は —）" },
//   "処理": ["null なら — を返す", "小数第1位まで % にする"],
//   "引数": { "rate": "0〜1 の勝率または null" },
//   "戻り値": { "text": "表示文字" },
//   "副作用": [],
//   "エラー": {}
// }
function formatRate(rate) {
  if (rate === null || rate === undefined) return "—";
  return (rate * 100).toFixed(1) + "%";
}

// {
//   "責務": { "formatRating": "Rating と RD を『1500 ± 350』の形の文字にする" },
//   "処理": ["Rating が null なら未評価と返す", "RD があれば ± を付ける"],
//   "引数": { "rating": "Rating または null", "rd": "RD または null" },
//   "戻り値": { "text": "表示文字" },
//   "副作用": [],
//   "エラー": {}
// }
function formatRating(rating, rd) {
  if (rating === null) return "未評価";
  const base = Math.round(rating).toString();
  return rd === null ? base : base + " ± " + Math.round(rd);
}

// {
//   "責務": { "formatRecord": "対戦成績を『勝ち-負け-引き分け（勝率、局数）』の文字にする" },
//   "処理": ["局数0なら —", "勝率を % にする"],
//   "引数": { "record": "recordFrom の戻り値、または null" },
//   "戻り値": { "text": "表示文字" },
//   "副作用": [],
//   "エラー": {}
// }
function formatRecord(record) {
  if (!record || record.games === 0) return "—";
  return record.wins + "-" + record.losses + "-" + record.draws + "（" + formatRate(record.winRate) + "、" + record.games + "局）";
}

// {
//   "責務": { "renderRanking": "順位表の行を tbody に描く" },
//   "処理": ["既存の行を消す", "各行の列を作る", "少数局・回帰の疑い・最新・最良の印を付ける"],
//   "引数": { "tbody": "表の tbody 要素", "rows": "行の配列" },
//   "戻り値": { "count": "描いた行数" },
//   "副作用": ["DOM を書き換える"],
//   "エラー": {}
// }
function renderRanking(tbody, rows) {
  tbody.textContent = "";
  for (const row of rows) {
    const tr = el("tr", row.regressionSuspect ? "row-warning" : "");
    const badges = [];
    if (row.isLatest) badges.push("最新");
    if (row.isBest) badges.push("最良");
    if (row.smallSample) badges.push("少数局");
    if (row.regressionSuspect) badges.push("回帰の疑い");
    const nameCell = el("td", "");
    nameCell.appendChild(el("span", "name", row.displayName));
    nameCell.appendChild(el("span", "muted", " " + row.participantId));
    nameCell.appendChild(el("span", "badges", badges.join(" / ")));
    tr.appendChild(el("td", "num", row.rank));
    tr.appendChild(nameCell);
    tr.appendChild(el("td", "", row.version === null ? "—" : "v" + row.version));
    tr.appendChild(el("td", "num", formatRating(row.rating, row.rd)));
    tr.appendChild(el("td", "num", row.wins));
    tr.appendChild(el("td", "num", row.losses));
    tr.appendChild(el("td", "num", row.draws));
    const rateText = formatRate(row.winRate) + (row.interval ? "（" + formatRate(row.interval[0]) + "〜" + formatRate(row.interval[1]) + "）" : "");
    tr.appendChild(el("td", "num", rateText));
    tr.appendChild(el("td", "num", row.games));
    tr.appendChild(el("td", "num", formatRate(row.senteWinRate)));
    tr.appendChild(el("td", "num", formatRate(row.goteWinRate)));
    tr.appendChild(el("td", "", formatRecord(row.vsPrev)));
    tr.appendChild(el("td", "", formatRecord(row.vsBest)));
    tr.appendChild(el("td", "num", row.avgMoveMs === null ? "—" : Math.round(row.avgMoveMs) + " ms"));
    const f = row.failures;
    tr.appendChild(el("td", "num", f ? "T" + (f.timeout || 0) + " E" + (f.error || 0) + " I" + (f.illegal || 0) : "—"));
    tbody.appendChild(tr);
  }
  return { count: rows.length };
}

// {
//   "責務": { "renderMatrix": "相性表（行と列の見出し付き）を table に描く" },
//   "処理": ["見出し行を作る", "各セルに勝ち-負け-引き分けと勝率を書く", "対角線は — と書く"],
//   "引数": { "table": "table 要素", "matrix": "buildHeadToHead の matrix" },
//   "戻り値": { "size": "見出しの数" },
//   "副作用": ["DOM を書き換える"],
//   "エラー": {}
// }
function renderMatrix(table, matrix) {
  table.textContent = "";
  const head = el("tr", "");
  head.appendChild(el("th", "", ""));
  for (const label of matrix.labels) head.appendChild(el("th", "", label));
  table.appendChild(el("thead", "")).appendChild(head);
  const body = el("tbody", "");
  matrix.labels.forEach((label, i) => {
    const tr = el("tr", "");
    tr.appendChild(el("th", "", label));
    matrix.cells[i].forEach((cell) => {
      if (cell === null) {
        tr.appendChild(el("td", "muted", "—"));
      } else {
        const text = cell.games === 0 ? "—" : cell.wins + "-" + cell.losses + "-" + cell.draws + "\n" + formatRate(cell.winRate) + " / " + cell.games + "局";
        const td = el("td", "num", text);
        td.style.whiteSpace = "pre";
        tr.appendChild(td);
      }
    });
    body.appendChild(tr);
  });
  table.appendChild(body);
  return { size: matrix.labels.length };
}

// {
//   "責務": { "showErrors": "検査の結果を画面のエラー欄に出す" },
//   "処理": ["エラーがなければ欄を隠す", "エラーがあれば1件ずつ行にする"],
//   "引数": { "box": "エラー欄の要素", "errors": "日本語のエラー文の配列" },
//   "戻り値": { "shown": "表示した件数" },
//   "副作用": ["DOM を書き換える"],
//   "エラー": {}
// }
function showErrors(box, errors) {
  box.textContent = "";
  box.hidden = errors.length === 0;
  for (const message of errors) box.appendChild(el("p", "", message));
  return { shown: errors.length };
}

// {
//   "責務": { "readView": "入力欄の文字を契約 JSON として読み、検査する" },
//   "処理": ["JSON として読む（失敗は1件のエラー）", "validateLeagueView で検査する"],
//   "引数": { "text": "入力欄の文字" },
//   "戻り値": { "result": "{view, errors}。errors が空なら view を使える" },
//   "副作用": [],
//   "エラー": { "JSON の構文エラー": "errors に日本語で入れる" }
// }
function readView(text) {
  let view;
  try {
    view = JSON.parse(text);
  } catch (e) {
    return { view: null, errors: ["JSON の形式が正しくありません: " + e.message] };
  }
  return { view: view, errors: LeagueModel.validateLeagueView(view) };
}

// {
//   "責務": { "refresh": "入力と絞り込みの条件から、順位表と相性表を描き直す" },
//   "処理": ["入力を読んで検査する", "エラーがあれば表を消して欄に出す", "順位表を作り、並べ替えと絞り込みをかける", "相性表を選んだ方式で描く"],
//   "引数": { "doc": "document" },
//   "戻り値": { "ok": "描けたら true" },
//   "副作用": ["DOM を書き換える"],
//   "エラー": { "検査の失敗": "欄に日本語で出す" }
// }
function refresh(doc) {
  const { view, errors } = readView(doc.getElementById("json-input").value);
  showErrors(doc.getElementById("errors"), errors);
  if (errors.length > 0) return { ok: false };
  const rows = LeagueModel.buildRankingRows(view);
  const filtered = LeagueModel.filterRows(rows, {
    kind: doc.getElementById("kind-filter").value,
    aiId: doc.getElementById("ai-filter").value,
    minGames: Number(doc.getElementById("min-games").value) || 0,
  });
  const sorted = LeagueModel.sortRows(filtered, state.sortColumn, state.descending);
  renderRanking(doc.getElementById("ranking-body"), sorted);
  const mode = doc.getElementById("matrix-mode").value;
  const aiId = mode === "version" ? doc.getElementById("ai-filter").value : "";
  const matrix = LeagueModel.buildHeadToHead(view, mode === "ai" ? "ai" : "participant", aiId).matrix;
  renderMatrix(doc.getElementById("matrix"), matrix);
  doc.getElementById("summary").textContent = "参加者 " + view.participants.length + " 件、対局 " + view.games.length + " 局（表示 " + sorted.length + " 行）";
  return { ok: true };
}

// 画面の状態（並べ替えの列と向き）。
const state = { sortColumn: "rank", descending: false };

if (typeof document !== "undefined") {
  const doc = document;
  doc.getElementById("refresh-btn").addEventListener("click", () => refresh(doc));
  doc.getElementById("load-sample-btn").addEventListener("click", async () => {
    const response = await fetch("sample_league_view.json");
    doc.getElementById("json-input").value = await response.text();
    refresh(doc);
  });
  for (const id of ["kind-filter", "ai-filter", "min-games", "matrix-mode"]) {
    doc.getElementById(id).addEventListener("input", () => refresh(doc));
  }
  for (const th of doc.querySelectorAll("th[data-sort]")) {
    th.addEventListener("click", () => {
      const column = th.getAttribute("data-sort");
      state.descending = state.sortColumn === column ? !state.descending : false;
      state.sortColumn = column;
      refresh(doc);
    });
  }
}

if (typeof module !== "undefined" && module.exports) {
  module.exports = { formatRate, formatRating, formatRecord, readView, refresh, state };
}
