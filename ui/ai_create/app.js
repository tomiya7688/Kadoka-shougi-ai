// AI作成画面（Issue #98）のスクリプト。
// フォルダ選択・読み込み確認・プリセット選択・学習開始・進捗/ログ/失敗理由の表示・登録モデルの一覧・対局への導線を扱います。
// 学習やimportの本体は配信サーバーの API（tools/ui_server/serve.py）経由で kadoka_ai_create が行い、この画面は表示と入力検査だけを持ちます。
"use strict";

// 対局画面への導線。対局画面は Issue #97 で作る。それまではリンク先が無いため、画面側で未実装を明示する。
const MATCH_PAGE_PATH = "../match/index.html";
// API の接頭辞。
const API_PREFIX = "/api/ai_create/";
// 進捗の問い合わせ間隔（ミリ秒）。
const POLL_INTERVAL_MS = 400;
// 段階ごとの表示名。
const STAGE_LABELS = {
  scan: "データを読み込み中",
  dataset: "学習データを作成中",
  train: "学習中",
  register: "モデルを登録中",
  done: "完了",
};

/*
{
  "責務": { "validateCreateInputs": "学習開始前の入力を検査し、利用者向けの失敗理由を返す" },
  "処理": ["フォルダが空でないか見る", "走査済みで使えるか見る", "プリセットとテンプレートが選ばれ、使えるか見る", "モデルIDの文字を見る"],
  "引数": { "inputs": "folder・scan・preset・template・templateAvailable・modelId を持つ辞書" },
  "戻り値": { "result": "valid と errors（日本語の理由の配列）" },
  "副作用": [],
  "エラー": {}
}
*/
function validateCreateInputs(inputs) {
  const errors = [];
  const folder = String(inputs.folder || "").trim();
  if (!folder) {
    errors.push("学習データのフォルダを選んでください。");
  } else if (!inputs.scan) {
    errors.push("「読み込み確認」を押して、データを確認してください。");
  } else if (!inputs.scan.usable) {
    errors.push("選んだフォルダには学習に使えるデータがありません。別のフォルダを選んでください。");
  }
  if (!inputs.preset) {
    errors.push("プリセットを選んでください。");
  }
  if (!inputs.template) {
    errors.push("学習テンプレートを選んでください。");
  } else if (inputs.templateAvailable === false) {
    errors.push("選んだ学習テンプレートは今は使えません。");
  }
  const modelId = String(inputs.modelId || "").trim();
  if (modelId && !/^[A-Za-z0-9][A-Za-z0-9._-]{0,99}$/.test(modelId)) {
    errors.push("モデルIDには英数字と . _ - だけを使ってください（先頭は英数字）。");
  }
  return { valid: errors.length === 0, errors: errors };
}

/*
{
  "責務": { "buildJobRequest": "検査済みの入力から、ジョブ開始 API の本文を作る" },
  "引数": { "inputs": "folder・preset・template・modelId を持つ辞書" },
  "戻り値": { "body": "folder・preset・template・model_id を持つ辞書" },
  "副作用": [],
  "エラー": {}
}
*/
function buildJobRequest(inputs) {
  return {
    folder: String(inputs.folder).trim(),
    preset: inputs.preset,
    template: inputs.template,
    model_id: String(inputs.modelId || "").trim(),
  };
}

/*
{
  "責務": { "describeScan": "走査結果を、画面に出す1行の要約にする" },
  "引数": { "scan": "API の走査結果" },
  "戻り値": { "text": "日本語の要約" },
  "副作用": [],
  "エラー": {}
}
*/
function describeScan(scan) {
  if (!scan || !scan.usable) {
    return "";
  }
  return "Kadoka Core標準形式を認識しました。" + scan.games + " 局・" + scan.trainable_positions + " 局面を学習に使えます。";
}

/*
{
  "責務": { "describeStage": "段階名を日本語の表示にする" },
  "引数": { "stage": "scan・dataset・train・register・done のいずれか" },
  "戻り値": { "label": "表示名。未知の段階はそのまま返す" },
  "副作用": [],
  "エラー": {}
}
*/
function describeStage(stage) {
  return STAGE_LABELS[stage] || String(stage);
}

/*
{
  "責務": { "describeFailure": "失敗したジョブの理由を、段階つきの文にする" },
  "引数": { "state": "ジョブの状態（result と error を持つ）" },
  "戻り値": { "text": "日本語の失敗理由" },
  "副作用": [],
  "エラー": {}
}
*/
function describeFailure(state) {
  const result = state && state.result;
  const reason = (result && result.failure_reason) || (state && state.error) || "原因を特定できませんでした。";
  const stage = result && result.failed_stage ? describeStage(result.failed_stage) + "で失敗しました。" : "";
  return stage + reason;
}

/*
{
  "責務": { "matchUrl": "作成したモデルで対局へ進む URL を作る" },
  "引数": { "modelId": "モデルID", "version": "モデルの版" },
  "戻り値": { "url": "対局画面（Issue #97）へ model=ID@版 を渡す URL" },
  "副作用": [],
  "エラー": {}
}
*/
function matchUrl(modelId, version) {
  return MATCH_PAGE_PATH + "?model=" + encodeURIComponent(modelId + "@" + version);
}

/*
{
  "責務": { "apiCall": "配信サーバーの API を呼び、JSON を返す" },
  "処理": ["POST には X-Requested-By を付ける", "状態コードが 400 以上なら error の文を例外にする"],
  "引数": { "path": "API の接頭辞より後のパス", "body": "POST の本文（省略すると GET）" },
  "戻り値": { "data": "応答の JSON の Promise" },
  "副作用": ["HTTP 通信を行う"],
  "エラー": { "通信失敗": "利用者向けの文で例外を投げる" }
}
*/
async function apiCall(path, body) {
  const options = body === undefined
    ? {}
    : { method: "POST", headers: { "Content-Type": "application/json", "X-Requested-By": "kadoka-ui" }, body: JSON.stringify(body) };
  let response;
  try {
    response = await fetch(API_PREFIX + path, options);
  } catch (err) {
    throw new Error("配信サーバーに接続できません。tools/ui_server/serve.py が動いているか確認してください。");
  }
  let data = {};
  try {
    data = await response.json();
  } catch (err) {
    throw new Error("サーバーの応答を読めませんでした。");
  }
  if (!response.ok && response.status !== 202) {
    throw new Error(data.error || "サーバーがエラーを返しました（" + response.status + "）。");
  }
  return data;
}

// 画面全体の状態。scan は直近の走査結果、info はプリセットとテンプレート。
const state = { scan: null, info: null, running: false, browsePath: "" };

/*
{
  "責務": { "readInputs": "画面の入力欄から現在の入力を読む" },
  "引数": { "root": "画面の document" },
  "戻り値": { "inputs": "validateCreateInputs に渡す辞書" },
  "副作用": [],
  "エラー": {}
}
*/
function readInputs(root) {
  const preset = root.querySelector('input[name="preset"]:checked');
  const select = root.getElementById("template-select");
  const option = select.options[select.selectedIndex];
  return {
    folder: root.getElementById("folder-input").value,
    scan: state.scan,
    preset: preset ? preset.value : "",
    template: select.value,
    templateAvailable: option ? !option.disabled : undefined,
    modelId: root.getElementById("model-id-input").value,
  };
}

/*
{
  "責務": { "renderScan": "走査結果を画面に出す" },
  "処理": ["要約・警告・失敗理由を書き換える"],
  "引数": { "root": "画面の document", "scan": "走査結果（null で消す）" },
  "戻り値": {},
  "副作用": ["走査欄の文字列を書き換える"],
  "エラー": {}
}
*/
function renderScan(root, scan) {
  root.getElementById("scan-summary").textContent = describeScan(scan);
  root.getElementById("scan-error").textContent = scan && !scan.usable ? scan.errors.join(" ") : "";
  const list = root.getElementById("scan-warnings");
  list.textContent = "";
  for (const warning of scan ? scan.warnings : []) {
    const item = root.createElement("li");
    item.textContent = "注意: " + warning;
    list.appendChild(item);
  }
}

/*
{
  "責務": { "renderOptions": "プリセットとテンプレートの選択肢を作る" },
  "処理": ["推奨のプリセットを初期選択にする", "使えないテンプレートは選べなくし、理由を注記する"],
  "引数": { "root": "画面の document", "info": "info API の結果" },
  "戻り値": {},
  "副作用": ["選択肢の要素を作り直す"],
  "エラー": {}
}
*/
function renderOptions(root, info) {
  const presets = root.getElementById("preset-list");
  presets.textContent = "";
  for (const preset of info.presets) {
    const label = root.createElement("label");
    label.className = "preset-option";
    const radio = root.createElement("input");
    radio.type = "radio";
    radio.name = "preset";
    radio.value = preset.id;
    radio.checked = Boolean(preset.recommended);
    label.appendChild(radio);
    label.appendChild(root.createTextNode(" " + preset.display_name + (preset.recommended ? "（推奨）" : "") + ": " + preset.description));
    presets.appendChild(label);
  }
  const select = root.getElementById("template-select");
  select.textContent = "";
  for (const template of info.templates) {
    const option = root.createElement("option");
    option.value = template.id;
    option.disabled = !template.available;
    option.textContent = template.display_name + (template.available ? "" : "（今は使えません）");
    option.dataset.reason = template.unavailable_reason || "";
    select.appendChild(option);
  }
  const firstUsable = info.templates.findIndex((t) => t.available);
  select.selectedIndex = firstUsable < 0 ? 0 : firstUsable;
  renderTemplateNote(root);
}

/*
{
  "責務": { "renderTemplateNote": "選択中のテンプレートが使えない時の理由を出す" },
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["注記の文字列を書き換える"],
  "エラー": {}
}
*/
function renderTemplateNote(root) {
  const select = root.getElementById("template-select");
  const option = select.options[select.selectedIndex];
  root.getElementById("template-note").textContent = option ? option.dataset.reason || "" : "";
}

/*
{
  "責務": { "renderModels": "登録済みモデルの一覧を出す" },
  "引数": { "root": "画面の document", "models": "models API の配列" },
  "戻り値": {},
  "副作用": ["一覧の要素を作り直す"],
  "エラー": {}
}
*/
function renderModels(root, models) {
  const list = root.getElementById("model-list");
  list.textContent = "";
  if (models.length === 0) {
    const item = root.createElement("li");
    item.textContent = "登録済みのモデルはまだありません。";
    list.appendChild(item);
    return;
  }
  for (const model of models) {
    const item = root.createElement("li");
    item.textContent = model.model_id + "@" + model.model_version;
    list.appendChild(item);
  }
}

/*
{
  "責務": { "setRunning": "学習中の表示と操作の可否を切り替える" },
  "引数": { "root": "画面の document", "running": "学習中か" },
  "戻り値": {},
  "副作用": ["開始ボタンの有効・無効を変える"],
  "エラー": {}
}
*/
function setRunning(root, running) {
  state.running = running;
  root.getElementById("start-button").disabled = running;
}

/*
{
  "責務": { "refreshModels": "登録済みモデル一覧を取り直して表示する" },
  "引数": { "root": "画面の document" },
  "戻り値": { "done": "完了を表す Promise" },
  "副作用": ["HTTP 通信と一覧の書き換え"],
  "エラー": { "通信失敗": "一覧に理由を出す" }
}
*/
async function refreshModels(root) {
  try {
    renderModels(root, (await apiCall("models")).models);
  } catch (err) {
    root.getElementById("model-list").textContent = err.message;
  }
}

/*
{
  "責務": { "handleScan": "選んだフォルダを走査して結果を表示する" },
  "引数": { "root": "画面の document" },
  "戻り値": { "done": "完了を表す Promise" },
  "副作用": ["HTTP 通信と走査欄の書き換え"],
  "エラー": { "通信・入力不正": "失敗理由を走査欄の失敗表示に出す" }
}
*/
async function handleScan(root) {
  state.scan = null;
  renderScan(root, null);
  const folder = root.getElementById("folder-input").value.trim();
  if (!folder) {
    root.getElementById("scan-error").textContent = "学習データのフォルダを選んでください。";
    return;
  }
  try {
    const data = await apiCall("scan", { folder: folder });
    state.scan = data.scan;
    renderScan(root, state.scan);
  } catch (err) {
    root.getElementById("scan-error").textContent = err.message;
  }
}

/*
{
  "責務": { "handleBrowse": "フォルダ一覧を取得して、選択パネルに出す" },
  "引数": { "root": "画面の document", "path": "見るフォルダ（空なら既定）" },
  "戻り値": { "done": "完了を表す Promise" },
  "副作用": ["HTTP 通信とパネルの書き換え"],
  "エラー": { "通信・読み取り失敗": "走査欄の失敗表示に理由を出す" }
}
*/
async function handleBrowse(root, path) {
  try {
    const data = await apiCall("browse?path=" + encodeURIComponent(path || ""));
    state.browsePath = data.path;
    root.getElementById("browse-panel").hidden = false;
    root.getElementById("browse-path").textContent = data.path;
    const list = root.getElementById("browse-list");
    list.textContent = "";
    const entries = data.parent ? [{ name: "..（1つ上へ）", path: data.parent }] : [];
    for (const name of data.entries) {
      entries.push({ name: name, path: data.path.replace(/\/$/, "") + "/" + name });
    }
    for (const entry of entries) {
      const item = root.createElement("li");
      const button = root.createElement("button");
      button.type = "button";
      button.textContent = entry.name;
      button.addEventListener("click", () => handleBrowse(root, entry.path));
      item.appendChild(button);
      list.appendChild(item);
    }
  } catch (err) {
    root.getElementById("scan-error").textContent = err.message;
  }
}

/*
{
  "責務": { "showJob": "ジョブの状態を進捗・ログ・結果に反映する" },
  "処理": ["新しい進捗を追記する", "進み具合を更新する", "成功なら結果と対局への導線、失敗なら理由を出す"],
  "引数": { "root": "画面の document", "job": "job API の応答" },
  "戻り値": { "finished": "終了していれば true" },
  "副作用": ["進捗欄・ログ・完了欄を書き換える"],
  "エラー": {}
}
*/
function showJob(root, job) {
  const log = root.getElementById("log-box");
  for (const item of job.progress) {
    log.textContent += item.message + "\n";
    root.getElementById("progress-bar").value = item.percent;
    root.getElementById("progress-stage").textContent = describeStage(item.stage);
  }
  log.scrollTop = log.scrollHeight;
  if (job.state === "running") {
    return false;
  }
  setRunning(root, false);
  if (job.state === "succeeded") {
    const result = job.result;
    root.getElementById("progress-bar").value = 100;
    root.getElementById("done-summary").textContent =
      "モデル " + result.model_id + "@" + result.model_version + " を登録しました（損失 " + result.first_loss + " → " + result.last_loss + "）。";
    const link = root.getElementById("match-link");
    link.href = matchUrl(result.model_id, result.model_version);
    link.hidden = false;
    refreshModels(root);
  } else {
    root.getElementById("run-error").textContent = describeFailure(job);
  }
  return true;
}

/*
{
  "責務": { "handleStart": "入力を検査して学習ジョブを開始し、終了まで進捗を追う" },
  "処理": ["検査に通らなければ理由を出して止める", "ジョブを開始する", "一定間隔で状態を取り、showJob で反映する"],
  "引数": { "root": "画面の document" },
  "戻り値": { "done": "ジョブ終了時に解決する Promise" },
  "副作用": ["HTTP 通信とログ・進捗の書き換え"],
  "エラー": { "検査失敗・通信失敗": "失敗表示に理由を出し、開始ボタンを戻す" }
}
*/
async function handleStart(root) {
  const errorBox = root.getElementById("run-error");
  errorBox.textContent = "";
  const inputs = readInputs(root);
  const check = validateCreateInputs(inputs);
  if (!check.valid) {
    errorBox.textContent = check.errors.join(" ");
    return;
  }
  root.getElementById("log-box").textContent = "";
  root.getElementById("progress-bar").value = 0;
  root.getElementById("match-link").hidden = true;
  root.getElementById("done-summary").textContent = "学習中です。";
  setRunning(root, true);
  try {
    const started = await apiCall("jobs", buildJobRequest(inputs));
    let seen = 0;
    for (;;) {
      const job = await apiCall("jobs/" + started.job_id + "?since=" + seen);
      seen = job.progress_count;
      if (showJob(root, job)) {
        if (job.state !== "succeeded") {
          root.getElementById("done-summary").textContent = "作成できませんでした。";
        }
        return;
      }
      await new Promise((resolve) => setTimeout(resolve, POLL_INTERVAL_MS));
    }
  } catch (err) {
    setRunning(root, false);
    errorBox.textContent = err.message;
    root.getElementById("done-summary").textContent = "作成できませんでした。";
  }
}

/*
{
  "責務": { "init": "部品にイベントを付け、選択肢と登録済みモデルを読み込む" },
  "引数": { "root": "画面の document" },
  "戻り値": { "done": "初期化の Promise" },
  "副作用": ["イベントリスナーの登録と HTTP 通信"],
  "エラー": { "info 取得失敗": "失敗理由を学習欄の失敗表示に出す" }
}
*/
async function init(root) {
  root.getElementById("scan-button").addEventListener("click", () => handleScan(root));
  root.getElementById("browse-button").addEventListener("click", () => handleBrowse(root, root.getElementById("folder-input").value.trim()));
  root.getElementById("browse-use").addEventListener("click", () => {
    root.getElementById("folder-input").value = state.browsePath;
    root.getElementById("browse-panel").hidden = true;
    handleScan(root);
  });
  root.getElementById("folder-input").addEventListener("input", () => {
    // フォルダが変わったら、前の走査結果は無効にする
    state.scan = null;
    renderScan(root, null);
  });
  root.getElementById("template-select").addEventListener("change", () => renderTemplateNote(root));
  root.getElementById("start-button").addEventListener("click", () => handleStart(root));
  try {
    state.info = await apiCall("info");
    renderOptions(root, state.info);
  } catch (err) {
    root.getElementById("run-error").textContent = err.message;
  }
  refreshModels(root);
}

// ブラウザで開いた時だけ画面を初期化する（Node のテストからは読むだけにする）
if (typeof document !== "undefined") {
  init(document);
}

// Node のテストから require できるように公開する
if (typeof module !== "undefined" && module.exports) {
  module.exports = {
    validateCreateInputs: validateCreateInputs,
    buildJobRequest: buildJobRequest,
    describeScan: describeScan,
    describeStage: describeStage,
    describeFailure: describeFailure,
    matchUrl: matchUrl,
  };
}
