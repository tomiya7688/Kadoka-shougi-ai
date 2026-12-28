// 学習テンプレート選択画面のスクリプト。
// templates.json（C++ の登録簿と同じ内容）から選び、選択 JSON（kadoka.training_selection）を作るだけです。
"use strict";

const SELECTION_SCHEMA = "kadoka.training_selection";
const AUTO = "auto";

/*
{
  "責務": { "buildSelection": "テンプレートと入力値を検査して選択 JSON の文字列にする" },
  "処理": ["各項目の値を数値にする", "範囲と整数を検査する", "学習率の自動推定が指定されれば auto を入れる"],
  "引数": { "template": "templates.json の1件", "inputs": "項目名から入力文字列への対応", "autoLr": "学習率を自動推定するか" },
  "戻り値": { "json": "選択 JSON の文字列" },
  "副作用": [],
  "エラー": { "Error": "値が数値でない、範囲外、整数でない場合" }
}
*/
function buildSelection(template, inputs, autoLr) {
  const values = {};
  for (const range of template.hyperparameters) {
    if (autoLr && range.name === "learning_rate") {
      values[range.name] = AUTO;
      continue;
    }
    const text = String(inputs[range.name] ?? "").trim();
    const value = Number(text);
    if (text === "" || !Number.isFinite(value) || value < range.minimum || value > range.maximum) {
      throw new Error(range.name + " は " + range.minimum + " 以上 " + range.maximum + " 以下の数値です。");
    }
    if (range.integer && !Number.isInteger(value)) throw new Error(range.name + " は整数です。");
    values[range.name] = value;
  }
  return JSON.stringify({
    schema: SELECTION_SCHEMA,
    schema_version: 1,
    template_id: template.template_id,
    version: template.version,
    hyperparameters: values,
  });
}

/*
{
  "責務": { "initPage": "テンプレート一覧を読み込み、選択と入力に応じて JSON を更新する" },
  "処理": ["templates.json を取得する", "選択肢を作る", "選んだテンプレートの入力欄を作る", "入力のたびに JSON を作り直す", "コピーのボタンを接続する"],
  "引数": { "doc": "画面の document" },
  "戻り値": { "promise": "初期化の完了" },
  "副作用": ["画面を書き換える", "templates.json を取得する", "クリップボードへ書く"],
  "エラー": { "読み込み失敗": "エラー欄に表示する" }
}
*/
async function initPage(doc) {
  const byId = (id) => doc.getElementById(id);
  let templates;
  try {
    const response = await fetch("templates.json");
    if (!response.ok) throw new Error(String(response.status));
    templates = (await response.json()).templates;
  } catch (error) {
    byId("error-box").textContent = "テンプレート一覧を読めません: " + error.message;
    return;
  }
  const select = byId("template-select");
  const rows = byId("param-rows");
  templates.forEach((t, i) => select.add(new Option(t.display_name + " (" + t.template_id + " v" + t.version + ")", String(i))));
  const current = () => templates[Number(select.value)];
  const update = () => {
    const inputs = {};
    for (const input of rows.querySelectorAll("input")) inputs[input.name] = input.value;
    try {
      byId("json-output").value = buildSelection(current(), inputs, byId("auto-lr").checked);
      byId("error-box").textContent = "";
    } catch (error) {
      byId("json-output").value = "";
      byId("error-box").textContent = error.message;
    }
  };
  const render = () => {
    const t = current();
    byId("template-info").textContent = "学習方式: " + t.trainer_type + " / 必要メモリの目安: " + t.hardware.min_memory_mb + " MB";
    rows.textContent = "";
    for (const range of t.hyperparameters) {
      const label = doc.createElement("label");
      label.textContent = range.name + "（" + range.minimum + " - " + range.maximum + "） ";
      const input = doc.createElement("input");
      input.name = range.name;
      input.value = String(range.default_value);
      input.addEventListener("input", update);
      label.appendChild(input);
      rows.appendChild(label);
      rows.appendChild(doc.createElement("br"));
    }
    update();
  };
  select.addEventListener("change", render);
  byId("auto-lr").addEventListener("change", update);
  byId("copy-button").addEventListener("click", async () => {
    await navigator.clipboard.writeText(byId("json-output").value);
    byId("copy-status").textContent = "コピーしました。";
  });
  render();
}

if (typeof document !== "undefined") initPage(document);
if (typeof module !== "undefined") module.exports = { buildSelection };
