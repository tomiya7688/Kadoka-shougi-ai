// League 画面（順位・相性・詳細）の描画スクリプト。
// 計算は league_logic.js に任せ、ここは読み込み・選択・表示だけを行います。
// 表示データは利用者が選んだ JSON ファイルから読みます（サーバーは ui/ の外を配らないため）。
"use strict";

const VIEW_SCHEMA = "kadoka.league_dashboard";
const VIEW_SCHEMA_VERSION = 1;

// 表示データ。読み込み前は null。
let currentView = null;
// 詳細を表示中の参加者 ID（null なら詳細は閉じている）。
let detailId = null;

/*
{
  "責務": { "el": "要素を作り、文字列は textContent として入れる（HTML として解釈しない）" },
  "処理": ["タグを作る", "class があれば付ける", "text があれば textContent に入れる"],
  "引数": { "tag": "タグ名", "className": "class 名（省略可）", "text": "表示する文字列（省略可）" },
  "戻り値": { "node": "作った要素" },
  "副作用": [],
  "エラー": {}
}
*/
function el(tag, className, text) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined && text !== null) node.textContent = text;
  return node;
}

/*
{
  "責務": { "formatRate": "勝率や区間を、画面に出す百分率の文字列にする" },
  "処理": ["値が無ければ「-」にする", "割合を % に直し、小数点以下1桁で表示する"],
  "引数": { "value": "0 から 1 の割合、または null" },
  "戻り値": { "text": "表示用の文字列" },
  "副作用": [],
  "エラー": {}
}
*/
function formatRate(value) {
  if (value === null || value === undefined) return "-";
  return (value * 100).toFixed(1) + "%";
}

/*
{
  "責務": { "formatInterval": "95% 区間を「下限〜上限」の文字列にする" },
  "処理": ["区間が無ければ「-」にする", "両端を formatRate で文字列にする"],
  "引数": { "interval": "[下限, 上限] または null" },
  "戻り値": { "text": "表示用の文字列" },
  "副作用": [],
  "エラー": {}
}
*/
function formatInterval(interval) {
  if (!interval) return "-";
  return formatRate(interval[0]) + "〜" + formatRate(interval[1]);
}

/*
{
  "責務": { "checkViewSchema": "読み込んだ JSON が、この画面の対応する表示データか確かめる" },
  "処理": ["schema の名前を見る", "schema_version が対応する版か見る", "pairs が配列か見る"],
  "引数": { "data": "JSON.parse の結果" },
  "戻り値": { "error": "問題の説明の文字列。問題が無ければ空文字" },
  "副作用": [],
  "エラー": {}
}
*/
function checkViewSchema(data) {
  if (!data || data.schema !== VIEW_SCHEMA) return "League 表示データ（" + VIEW_SCHEMA + "）ではありません。";
  if (data.schema_version !== VIEW_SCHEMA_VERSION) return "未対応の版です: " + data.schema_version;
  if (!Array.isArray(data.pairs) || !Array.isArray(data.participants) || !Array.isArray(data.time_controls)) {
    return "表示データの項目が足りません。";
  }
  return "";
}

/*
{
  "責務": { "renderTable": "列の見出しと行から、表の要素を作る" },
  "処理": ["見出し行を作る", "各行の各セルに文字列を入れる", "行にクリック時の処理があれば付ける"],
  "引数": { "headers": "見出しの文字列の配列", "rows": "セル文字列の配列の配列", "onRowClick": "行クリック時の関数（省略可、引数は行の番号）" },
  "戻り値": { "table": "表の要素" },
  "副作用": [],
  "エラー": {}
}
*/
function renderTable(headers, rows, onRowClick) {
  const table = el("table", "terms");
  const thead = el("thead");
  const headRow = el("tr");
  for (const h of headers) headRow.appendChild(el("th", null, h));
  thead.appendChild(headRow);
  table.appendChild(thead);
  const tbody = el("tbody");
  rows.forEach((cells, index) => {
    const tr = el("tr");
    if (onRowClick) {
      tr.classList.add("clickable");
      tr.addEventListener("click", () => onRowClick(index));
    }
    for (const c of cells) tr.appendChild(el("td", null, c));
    tbody.appendChild(tr);
  });
  table.appendChild(tbody);
  return table;
}

/*
{
  "責務": { "selectedIds": "参加者の選択欄で、チェックされた ID の一覧を返す" },
  "処理": ["選択欄の checkbox を読む", "チェックされたものの value を集める"],
  "引数": {},
  "戻り値": { "ids": "選んだ参加者 ID の配列" },
  "副作用": [],
  "エラー": {}
}
*/
function selectedIds() {
  return Array.from(document.querySelectorAll("#participant-list input[type=checkbox]:checked")).map((box) => box.value);
}

/*
{
  "責務": { "currentTimeKey": "持ち時間の選択欄の値を、計算に使うキーにする" },
  "処理": ["選択欄の value を読む", "「すべて」の値なら空文字にする"],
  "引数": {},
  "戻り値": { "key": "持ち時間のキー。空なら全部" },
  "副作用": [],
  "エラー": {}
}
*/
function currentTimeKey() {
  const value = document.getElementById("time-select").value;
  return value === "__all__" ? "" : value;
}

/*
{
  "責務": { "renderParticipants": "読み込んだ参加者の一覧を、チェックボックスで並べる" },
  "処理": ["既定では全員を選ぶ", "参加者 ID ごとに checkbox と名前を作る", "選択が変わったら再描画する"],
  "引数": {},
  "戻り値": {},
  "副作用": ["参加者の選択欄を作り直す"],
  "エラー": {}
}
*/
function renderParticipants() {
  const list = document.getElementById("participant-list");
  list.replaceChildren();
  for (const id of currentView.participants) {
    const label = el("label", "check");
    const box = el("input");
    box.type = "checkbox";
    box.value = id;
    box.checked = true;
    box.addEventListener("change", renderAll);
    label.appendChild(box);
    label.appendChild(el("span", null, " " + id));
    list.appendChild(label);
  }
}

/*
{
  "責務": { "renderTimeOptions": "持ち時間の選択欄を、表示データに含まれる設定で作る" },
  "処理": ["「すべて」を先頭に置く", "表示データの持ち時間のキーを順に入れる"],
  "引数": {},
  "戻り値": {},
  "副作用": ["持ち時間の選択欄を作り直す"],
  "エラー": {}
}
*/
function renderTimeOptions() {
  const select = document.getElementById("time-select");
  select.replaceChildren();
  select.appendChild(new Option("すべての持ち時間", "__all__"));
  for (const key of currentView.time_controls) select.appendChild(new Option(key, key));
}

/*
{
  "責務": { "renderStandings": "選んだ参加者の順位表を描く（勝率・対局数・区間・先後・少数局の印）" },
  "処理": ["buildStandings で行を作る", "並べ替えの選択に従って並べ替える", "表を作り直す", "行をクリックすると詳細を開く"],
  "引数": {},
  "戻り値": {},
  "副作用": ["順位表の欄を作り直す"],
  "エラー": {}
}
*/
function renderStandings() {
  const ids = selectedIds();
  const box = document.getElementById("standings");
  box.replaceChildren();
  if (ids.length === 0) {
    box.appendChild(el("p", "muted", "参加者を1人以上選んでください。"));
    return;
  }
  const rows = LeagueLogic.buildStandings(currentView, ids, currentTimeKey()).rows;
  // 順位は勝率順での番号。並べ替えを変えても番号は変えない。
  const rankById = new Map(rows.map((r, i) => [r.id, r.games > 0 ? String(i + 1) : "-"]));
  const sortKey = document.getElementById("sort-select").value;
  if (sortKey === "games") rows.sort((x, y) => (y.games - x.games) || (x.id < y.id ? -1 : 1));
  if (sortKey === "id") rows.sort((x, y) => (x.id < y.id ? -1 : x.id > y.id ? 1 : 0));
  const table = renderTable(
    ["順位", "AI（参加者 ID）", "W", "L", "D", "勝率", "95% 区間", "対局数", "先手 / 後手", "注意"],
    rows.map((r) => [
      rankById.get(r.id),
      r.id,
      String(r.wins),
      String(r.losses),
      String(r.draws),
      formatRate(r.winRate),
      formatInterval(r.interval),
      String(r.games),
      r.firstGames + " / " + r.secondGames,
      r.games === 0 ? "対局なし" : (r.lowSample ? "少数局（確定とみなさない）" : ""),
    ]),
    (index) => {
      detailId = rows[index].id;
      renderDetail();
    },
  );
  box.appendChild(table);
}

/*
{
  "責務": { "renderMatrix": "選んだ参加者どうしの相性の表（行から見た勝ち・負け・引き分け・勝率）を描く" },
  "処理": ["buildMatrix で表の値を作る", "対角は「-」にする", "各セルに W-L-D と勝率、対局数を入れる"],
  "引数": {},
  "戻り値": {},
  "副作用": ["相性の欄を作り直す"],
  "エラー": {}
}
*/
function renderMatrix() {
  const ids = selectedIds();
  const box = document.getElementById("matrix");
  box.replaceChildren();
  if (ids.length < 2) {
    box.appendChild(el("p", "muted", "相性を見るには2人以上選んでください。"));
    return;
  }
  const matrix = LeagueLogic.buildMatrix(currentView, ids, currentTimeKey());
  const rows = matrix.ids.map((rowId, r) => [rowId].concat(matrix.cells[r].map((cell) => {
    if (cell === null) return "-";
    if (cell.games === 0) return "対局なし";
    return cell.wins + "-" + cell.losses + "-" + cell.draws + " / " + formatRate(cell.winRate) + " (" + cell.games + "局)";
  })));
  box.appendChild(renderTable([" 行 \\ 相手 "].concat(matrix.ids), rows));
}

/*
{
  "責務": { "renderDetail": "選んだ1人の詳細（全体・相手ごと・持ち時間ごと・先後）を描く" },
  "処理": ["detailId が無ければ欄を閉じる", "全体の成績と先後の内訳を作る", "相手ごとの表と持ち時間ごとの表を作る"],
  "引数": {},
  "戻り値": {},
  "副作用": ["詳細の欄を作り直す"],
  "エラー": {}
}
*/
function renderDetail() {
  const box = document.getElementById("detail");
  box.replaceChildren();
  if (detailId === null) return;
  const detail = LeagueLogic.buildDetail(currentView, detailId, currentTimeKey());
  const t = detail.total;
  box.appendChild(el("h3", null, "詳細: " + detailId));
  box.appendChild(el("p", null,
    "対局 " + t.games + "（W " + t.wins + " / L " + t.losses + " / D " + t.draws + "）、勝率 " + formatRate(t.winRate) +
    "、95% 区間 " + formatInterval(t.interval) + "、先手 " + t.firstGames + " / 後手 " + t.secondGames +
    (t.lowSample ? "（少数局のため確定とみなさない）" : "")));
  box.appendChild(el("h4", null, "相手ごと"));
  box.appendChild(renderTable(["相手", "W", "L", "D", "勝率", "対局数", "先手 / 後手"],
    detail.opponents.map((o) => [o.opp, String(o.wins), String(o.losses), String(o.draws), formatRate(o.winRate), String(o.games), o.firstGames + " / " + o.secondGames])));
  box.appendChild(el("h4", null, "持ち時間ごと"));
  box.appendChild(renderTable(["持ち時間", "W", "L", "D", "勝率", "対局数"],
    detail.timeSplit.map((s) => [s.time, String(s.wins), String(s.losses), String(s.draws), formatRate(s.winRate), String(s.games)])));
}

/*
{
  "責務": { "renderAll": "選択が変わった時に、順位・相性・詳細を描き直す" },
  "処理": ["順位表を描く", "相性の表を描く", "詳細が開いていれば描く"],
  "引数": {},
  "戻り値": {},
  "副作用": ["3つの欄を作り直す"],
  "エラー": {}
}
*/
function renderAll() {
  if (currentView === null) return;
  renderStandings();
  renderMatrix();
  renderDetail();
}

/*
{
  "責務": { "loadViewFile": "利用者が選んだ表示データの JSON を読み、画面を作る" },
  "処理": ["ファイルを文字列として読む", "JSON として読み、schema と版を確かめる", "参加者と持ち時間の選択欄を作る", "表を描く。失敗時は理由を画面に出す"],
  "引数": { "file": "選んだ File オブジェクト" },
  "戻り値": {},
  "副作用": ["画面の表示を更新する", "エラー欄に理由を出す"],
  "エラー": { "読めない・JSON が不正・形式違い": "エラー欄に日本語の理由を出し、表示を空にする" }
}
*/
async function loadViewFile(file) {
  const errorBox = document.getElementById("error-box");
  errorBox.textContent = "";
  try {
    const data = JSON.parse(await file.text());
    const problem = checkViewSchema(data);
    if (problem) throw new Error(problem);
    currentView = data;
    detailId = null;
    renderParticipants();
    renderTimeOptions();
    document.getElementById("summary").textContent =
      "対局 " + data.game_count + " 局、参加者 " + data.participants.length + " 人、未完了（除外）" + data.incomplete_count + " 局";
    renderAll();
  } catch (exc) {
    currentView = null;
    detailId = null;
    document.getElementById("summary").textContent = "";
    document.getElementById("standings").replaceChildren();
    document.getElementById("matrix").replaceChildren();
    document.getElementById("detail").replaceChildren();
    errorBox.textContent = "表示データを読めません: " + exc.message;
  }
}

/*
{
  "責務": { "setupLeagueDashboard": "画面の部品に処理を結び付ける" },
  "処理": ["ファイル選択、並べ替え、持ち時間の変更を結ぶ", "全選択・全解除のボタンを結ぶ"],
  "引数": {},
  "戻り値": {},
  "副作用": ["イベントの登録"],
  "エラー": {}
}
*/
function setupLeagueDashboard() {
  document.getElementById("file-input").addEventListener("change", (event) => {
    const file = event.target.files[0];
    if (file) loadViewFile(file);
  });
  document.getElementById("sort-select").addEventListener("change", renderAll);
  document.getElementById("time-select").addEventListener("change", () => {
    detailId = null;
    renderAll();
  });
  const setAll = (checked) => {
    document.querySelectorAll("#participant-list input[type=checkbox]").forEach((box) => { box.checked = checked; });
    renderAll();
  };
  document.getElementById("select-all").addEventListener("click", () => setAll(true));
  document.getElementById("clear-all").addEventListener("click", () => setAll(false));
}

if (typeof document !== "undefined") {
  setupLeagueDashboard();
}
