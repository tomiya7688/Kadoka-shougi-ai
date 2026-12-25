// Preset 選択画面のスクリプト。
// 選んだ Preset と設定から、契約 JSON（kadoka.preset_selection）の文字列を作るだけです。
// 対局や学習の計算は行いません。
"use strict";

// 選べる Preset。内蔵カタログ（preset_cli）の2件と揃える。全手法の登録は手法ごとの Issue で追加する（#302）。
const PRESETS = [
  { id: "alpha-beta", label: "Alpha-Beta", description: "αβ探索（学習なし）", hasHeavy: true },
  { id: "mcts-puct", label: "MCTS / PUCT", description: "木探索（学習できる）", hasHeavy: true },
];

const SELECTION_SCHEMA = "kadoka.preset_selection";
const SELECTION_SCHEMA_VERSION = 1;

/*
{
  "責務": { "validateSelection": "名前と部品の選択を契約に照らして検査する" },
  "処理": ["名前が英小文字・数字・ハイフン・アンダースコアで official- 始まりでないか見る", "部品が1件以上か見る", "Preset が既知か見る", "同じ Preset の重複と、重い設定が無い Preset の heavy を拒否する"],
  "引数": { "name": "custom AI の名前", "parts": "[{presetId, config}] の配列。config は lightweight か heavy" },
  "戻り値": { "errors": "日本語のエラー文の配列。空なら正常" },
  "副作用": [],
  "エラー": {}
}
*/
function validateSelection(name, parts) {
  const errors = [];
  if (typeof name !== "string" || !/^[a-z0-9_-]+$/.test(name)) {
    errors.push("名前は英小文字・数字・ハイフン・アンダースコアだけで、空にできません。");
  } else if (name.startsWith("official-")) {
    errors.push("official- で始まる名前は使えません。");
  }
  if (!Array.isArray(parts) || parts.length === 0) {
    errors.push("部品を1件以上選んでください。");
    return errors;
  }
  const seen = new Set();
  for (const part of parts) {
    const preset = PRESETS.find((p) => p.id === part.presetId);
    if (!preset) {
      errors.push("未知の Preset です: " + part.presetId);
      continue;
    }
    if (seen.has(part.presetId)) errors.push("同じ Preset を重ねて選べません: " + part.presetId);
    seen.add(part.presetId);
    if (part.config !== "lightweight" && part.config !== "heavy") {
      errors.push("設定は lightweight か heavy です: " + part.presetId);
    } else if (part.config === "heavy" && !preset.hasHeavy) {
      errors.push("重い設定が無い Preset です: " + part.presetId);
    }
  }
  return errors;
}

/*
{
  "責務": { "buildSelectionJson": "検査済みの選択を契約 JSON の文字列にする" },
  "処理": ["validateSelection で検査する", "schema・版・名前・部品の順で1行の JSON にする"],
  "引数": { "name": "custom AI の名前", "parts": "[{presetId, config}] の配列" },
  "戻り値": { "json": "契約 JSON の文字列" },
  "副作用": [],
  "エラー": { "Error": "検査に失敗した場合（メッセージは日本語のエラーを連結したもの）" }
}
*/
function buildSelectionJson(name, parts) {
  const errors = validateSelection(name, parts);
  if (errors.length > 0) throw new Error(errors.join(" "));
  return JSON.stringify({
    schema: SELECTION_SCHEMA,
    schema_version: SELECTION_SCHEMA_VERSION,
    name: name,
    parts: parts.map((p) => ({ preset_id: p.presetId, config: p.config })),
  });
}

/*
{
  "責務": { "readSelection": "画面の入力から名前と部品を読む" },
  "処理": ["名前欄を読む", "使うにチェックされた行だけ、設定の選択と一緒に集める"],
  "引数": { "root": "画面の document" },
  "戻り値": { "result": "{name, parts}" },
  "副作用": [],
  "エラー": {}
}
*/
function readSelection(root) {
  const parts = [];
  for (const preset of PRESETS) {
    const use = root.getElementById("use-" + preset.id);
    if (use && use.checked) {
      parts.push({ presetId: preset.id, config: root.getElementById("config-" + preset.id).value });
    }
  }
  return { name: root.getElementById("name-input").value, parts: parts };
}

/*
{
  "責務": { "render": "選択を検査し、JSON かエラーを表示する" },
  "処理": ["選択を読む", "JSON を作る", "失敗したらエラー欄へ出し JSON 欄を空にする"],
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["出力欄とエラー欄を書き換える"],
  "エラー": {}
}
*/
function render(root) {
  const sel = readSelection(root);
  const out = root.getElementById("json-output");
  const err = root.getElementById("error-box");
  try {
    out.value = buildSelectionJson(sel.name, sel.parts);
    err.textContent = "";
  } catch (e) {
    out.value = "";
    err.textContent = e.message;
  }
}

/*
{
  "責務": { "buildRows": "Preset ごとの行を表へ作る" },
  "処理": ["行ごとに使うチェックと設定の選択を作る", "検査用の data-testid と読み上げ名（aria-label）を付ける"],
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["表の本体を書き換える"],
  "エラー": {}
}
*/
function buildRows(root) {
  const body = root.getElementById("preset-rows");
  for (const preset of PRESETS) {
    const tr = root.createElement("tr");
    const cells = [];
    const useCell = root.createElement("td");
    const use = root.createElement("input");
    use.type = "checkbox";
    use.id = "use-" + preset.id;
    use.setAttribute("data-testid", "use-" + preset.id);
    use.setAttribute("aria-label", preset.label + " を使う");
    useCell.appendChild(use);
    cells.push(useCell);
    const nameCell = root.createElement("td");
    nameCell.textContent = preset.label + " (" + preset.id + ")";
    cells.push(nameCell);
    const cfgCell = root.createElement("td");
    const select = root.createElement("select");
    select.id = "config-" + preset.id;
    select.setAttribute("data-testid", "config-" + preset.id);
    select.setAttribute("aria-label", preset.label + " の設定");
    for (const value of preset.hasHeavy ? ["lightweight", "heavy"] : ["lightweight"]) {
      const option = root.createElement("option");
      option.value = value;
      option.textContent = value === "heavy" ? "重い" : "軽量";
      select.appendChild(option);
    }
    cfgCell.appendChild(select);
    cells.push(cfgCell);
    const descCell = root.createElement("td");
    descCell.textContent = preset.description;
    cells.push(descCell);
    for (const c of cells) tr.appendChild(c);
    body.appendChild(tr);
  }
}

/*
{
  "責務": { "init": "画面を初期化し、入力の変更とコピーに反応させる" },
  "処理": ["行を作る", "イベントを付ける", "初期表示を作る"],
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["イベントリスナーを登録する", "クリップボードへ書く（コピー時）"],
  "エラー": {}
}
*/
function init(root) {
  buildRows(root);
  root.addEventListener("input", () => render(root));
  root.addEventListener("change", () => render(root));
  root.getElementById("copy-button").addEventListener("click", () => {
    const out = root.getElementById("json-output");
    const status = root.getElementById("copy-status");
    if (!out.value) {
      status.textContent = "コピーできる JSON がありません。";
      return;
    }
    out.select();
    status.textContent = root.execCommand && root.execCommand("copy") ? "コピーしました。" : "コピーできませんでした。";
  });
  render(root);
}

// ブラウザで開いた時だけ画面を初期化する（Node のテストからは読むだけにする）
if (typeof document !== "undefined") {
  init(document);
}

// Node のテストから require できるように公開する
if (typeof module !== "undefined" && module.exports) {
  module.exports = { PRESETS, validateSelection, buildSelectionJson };
}
