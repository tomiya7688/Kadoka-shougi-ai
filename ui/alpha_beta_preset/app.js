// αβ探索プリセットの評価項目を選ぶ画面のスクリプト。
// 対局や評価の計算は行わず、選んだ項目と重みから USI コマンドの文字列を作るだけです。
"use strict";

// 評価項目の固定順・説明・既定値。画面の並びと spec の並びは、この順に揃えます。
const EVAL_TERMS = [
  {
    id: "material",
    label: "駒の価値",
    description: "盤上と持ち駒の駒の価値の差を見ます。",
    defaultSelected: true,
    defaultWeight: 1,
  },
  {
    id: "king_safety",
    label: "玉の安全",
    description: "玉の周囲に味方の駒がいくつあるかを見ます。",
    defaultSelected: true,
    defaultWeight: 1,
  },
  {
    id: "mobility",
    label: "機動力",
    description: "手番側の合法手数と相手側の合法手数の差を見ます。",
    defaultSelected: false,
    defaultWeight: 1,
  },
  {
    id: "piece_square",
    label: "駒の位置",
    description: "駒の種類と位置ごとの表の値の差を見ます。",
    defaultSelected: false,
    defaultWeight: 1,
  },
  {
    id: "pawn_advance",
    label: "歩の前進",
    description: "歩が初期の段から進んだ段数を見ます。",
    defaultSelected: false,
    defaultWeight: 1,
  },
  {
    id: "hanging_piece",
    label: "取られそうな駒",
    description: "相手に攻められていて味方が守っていない駒の価値の差を見ます。",
    defaultSelected: false,
    defaultWeight: 1,
  },
];

// 重みの絶対値の上限。
const WEIGHT_LIMIT = 100000;

/*
{
  "責務": { "parseWeight": "画面の重みの文字列を整数に直す" },
  "処理": ["前後の空白を除く", "整数の形（符号は任意）だけを受け付ける", "範囲内なら整数を返す"],
  "引数": { "raw": "入力欄の文字列または数値" },
  "戻り値": { "result": "ok・value・message を持つ結果" },
  "エラー": { "不正": "整数でない、または上限を超えた時は ok を false にし、理由を message に入れる" }
}
*/
function parseWeight(raw) {
  // 入力を文字列にして前後の空白を除く（未入力は空文字）
  const text = String(raw === undefined || raw === null ? "" : raw).trim();
  if (!/^[+-]?\d+$/.test(text)) {
    return { ok: false, value: 0, message: "重みは整数で入力してください。" };
  }
  // 「+0」で -0 を 0 に直す（表示と比較を揃えるため）
  const value = Number(text) + 0;
  if (!Number.isSafeInteger(value) || Math.abs(value) > WEIGHT_LIMIT) {
    return { ok: false, value: 0, message: "重みの絶対値は 100000 以下にしてください。" };
  }
  return { ok: true, value: value, message: "" };
}

/*
{
  "責務": { "validateSelection": "選択内容が USI の spec にできるかを検査する" },
  "処理": ["選ばれた項目を数える", "0件ならエラーを積む", "選ばれた項目の重みを検査する"],
  "引数": { "selection": "項目ごとの {name, selected, weight} の配列（固定順）" },
  "戻り値": { "result": "valid（検査に通ったか）と errors（失敗理由の日本語の配列）" },
  "副作用": [],
  "エラー": { "未選択": "項目が1つも選ばれていない", "重み不正": "選ばれた項目の重みが整数でない、または範囲外" }
}
*/
function validateSelection(selection) {
  // errors は画面に出す失敗理由を溜める
  const errors = [];
  const list = Array.isArray(selection) ? selection : [];
  const chosen = list.filter((item) => item && item.selected);
  if (chosen.length === 0) {
    errors.push("評価項目が1つも選ばれていません。1つ以上選んでください。");
  }
  for (const item of chosen) {
    // 表示名が無い時は ID をそのまま使う
    const term = EVAL_TERMS.find((t) => t.id === item.name);
    const label = term ? term.label : String(item.name);
    const parsed = parseWeight(item.weight);
    if (!parsed.ok) {
      errors.push("「" + label + "」の" + parsed.message);
    }
  }
  return { valid: errors.length === 0, errors: errors };
}

/*
{
  "責務": { "buildEvalTermsSpec": "選択内容から EvalTerms の spec 文字列を作る" },
  "処理": ["validateSelection で検査する", "検査に通らない時は空文字を返す", "選ばれた項目を固定順に name=weight で連結する"],
  "引数": { "selection": "項目ごとの {name, selected, weight} の配列（固定順）" },
  "戻り値": { "spec": "例 material=1,king_safety=1,mobility=2。失敗時は空文字" },
  "副作用": [],
  "エラー": { "検査失敗": "例外は投げず空文字を返す。理由は validateSelection で取得する" }
}
*/
function buildEvalTermsSpec(selection) {
  const check = validateSelection(selection);
  if (!check.valid) {
    return "";
  }
  const parts = [];
  for (const term of EVAL_TERMS) {
    // 固定順に、選ばれた項目だけを並べる
    const item = (selection || []).find((s) => s && s.name === term.id);
    if (item && item.selected) {
      const parsed = parseWeight(item.weight);
      parts.push(term.id + "=" + String(parsed.value));
    }
  }
  return parts.join(",");
}

/*
{
  "責務": { "buildUsiCommand": "spec から USI コマンドの1行を作る" },
  "処理": ["spec が空なら空文字を返す", "setoption の行を組み立てる"],
  "引数": { "spec": "buildEvalTermsSpec の戻り値" },
  "戻り値": { "command": "setoption name EvalTerms value <spec> の1行。spec が空なら空文字" },
  "副作用": [],
  "エラー": {}
}
*/
function buildUsiCommand(spec) {
  if (!spec) {
    return "";
  }
  return "setoption name EvalTerms value " + spec;
}

/*
{
  "責務": { "defaultSelection": "既定のプリセットの選択内容を作る" },
  "処理": ["EVAL_TERMS の既定値を固定順に並べる"],
  "引数": {},
  "戻り値": { "selection": "項目ごとの {name, selected, weight} の配列" },
  "副作用": [],
  "エラー": {}
}
*/
function defaultSelection() {
  return EVAL_TERMS.map((term) => ({
    name: term.id,
    selected: term.defaultSelected,
    weight: String(term.defaultWeight),
  }));
}

/*
{
  "責務": { "readSelectionFromDom": "画面の入力欄から選択内容を読む" },
  "処理": ["EVAL_TERMS の順に項目の入力欄を探す", "チェックと重みの値を取る"],
  "引数": { "root": "画面の document" },
  "戻り値": { "selection": "項目ごとの {name, selected, weight} の配列" },
  "副作用": [],
  "エラー": { "部品なし": "入力欄が無い項目は selected を false、weight を空文字にする" }
}
*/
function readSelectionFromDom(root) {
  return EVAL_TERMS.map((term) => {
    const check = root.querySelector('input[type="checkbox"][data-term="' + term.id + '"]');
    const weight = root.querySelector('input[type="text"][data-weight-for="' + term.id + '"]');
    return {
      name: term.id,
      selected: Boolean(check && check.checked),
      weight: weight ? weight.value : "",
    };
  });
}

/*
{
  "責務": { "writeDefaultsToDom": "画面の入力欄を既定値に戻す" },
  "処理": ["各項目のチェックを既定値に戻す", "各項目の重みを既定値に戻す"],
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["チェックと重みの入力欄の値を変える"],
  "エラー": {}
}
*/
function writeDefaultsToDom(root) {
  for (const item of defaultSelection()) {
    const check = root.querySelector('input[type="checkbox"][data-term="' + item.name + '"]');
    const weight = root.querySelector('input[type="text"][data-weight-for="' + item.name + '"]');
    if (check) check.checked = item.selected;
    if (weight) weight.value = item.weight;
  }
}

/*
{
  "責務": { "render": "検査結果を出力欄とエラー欄に反映する" },
  "処理": ["選択内容を読む", "検査する", "検査に通れば spec と USI 文字列を作る", "失敗理由を並べてエラー欄に出す"],
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["出力欄・エラー欄・選択中の要約の文字列を書き換える"],
  "エラー": { "検査失敗": "出力欄を空にし、理由をエラー欄に出す" }
}
*/
function render(root) {
  const selection = readSelectionFromDom(root);
  const check = validateSelection(selection);
  const spec = check.valid ? buildEvalTermsSpec(selection) : "";
  const output = root.getElementById("usi-output");
  const errorBox = root.getElementById("error-box");
  const summary = root.getElementById("spec-summary");
  output.value = buildUsiCommand(spec);
  errorBox.textContent = check.valid ? "" : check.errors.join(" ");
  summary.textContent = check.valid ? "選択中: " + spec : "選択中の項目はありません。";
}

/*
{
  "責務": { "copyOutput": "出力欄の USI コマンドをクリップボードへ写す" },
  "処理": ["出力欄が空なら何もしない", "clipboard API で写す", "使えない時は選択して execCommand で写す"],
  "引数": { "root": "画面の document" },
  "戻り値": { "result": "写せた時 true の Promise" },
  "副作用": ["クリップボードの内容を変える", "コピーの結果を表示する"],
  "エラー": { "コピー失敗": "写せない時は false を返し、手動コピーを促す文を表示する" }
}
*/
async function copyOutput(root) {
  const output = root.getElementById("usi-output");
  const status = root.getElementById("copy-status");
  if (!output.value) {
    status.textContent = "コピーする内容がありません。";
    return false;
  }
  try {
    await navigator.clipboard.writeText(output.value);
    status.textContent = "コピーしました。";
    return true;
  } catch (err) {
    // clipboard API が使えない環境では、選択して従来の方法で写す
    output.select();
    const ok = document.execCommand("copy");
    status.textContent = ok
      ? "コピーしました。"
      : "コピーできませんでした。文字列を選んで手動でコピーしてください。";
    return ok;
  }
}

/*
{
  "責務": { "init": "画面の部品にイベントを付け、初期表示を作る" },
  "処理": ["入力の変更で再計算する", "既定値に戻すボタンを付ける", "コピーボタンを付ける", "初期表示を作る"],
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["イベントリスナーを登録する", "出力欄を書き換える"],
  "エラー": {}
}
*/
function init(root) {
  root.addEventListener("input", () => render(root));
  root.addEventListener("change", () => render(root));
  root.getElementById("reset-button").addEventListener("click", () => {
    writeDefaultsToDom(root);
    render(root);
  });
  root.getElementById("copy-button").addEventListener("click", () => {
    copyOutput(root);
  });
  render(root);
}

// ブラウザで開いた時だけ画面を初期化する（Node のテストからは読むだけにする）
if (typeof document !== "undefined") {
  init(document);
}

// Node のテストから require できるように公開する（ブラウザでは module が無いので何もしない）
if (typeof module !== "undefined" && module.exports) {
  module.exports = {
    EVAL_TERMS: EVAL_TERMS,
    WEIGHT_LIMIT: WEIGHT_LIMIT,
    parseWeight: parseWeight,
    validateSelection: validateSelection,
    buildEvalTermsSpec: buildEvalTermsSpec,
    buildUsiCommand: buildUsiCommand,
    defaultSelection: defaultSelection,
  };
}
