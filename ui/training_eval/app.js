// 学習・評価画面のスクリプト（Issue #99）。
// 学習用出力の生成設定と AI 仮対戦の実行・進捗・結果表示を扱います。
// 実際の対局は ADR-0003 の常駐バックエンド（JSON Lines）が行います。バックエンドが未接続の間は、
// 決定的な疑似バックエンド（createDemoBackend）で画面の動作を確かめます。実バックエンドの接続は Issue #69 で行います。
"use strict";

// 対局に参加できるモデルの一覧（バックエンド未接続時の既定）。実一覧の取得は Issue #69 で接続する。
const DEFAULT_MODELS = [
  { id: "sage_merry_slime", label: "賢者メリースライム" },
  { id: "yunomi_bat", label: "湯のみコウモリ" },
  { id: "katai_yatsu", label: "かたいやつ" },
];

// 設定値の範囲。
const LIMITS = {
  games: { min: 1, max: 10000 },
  seed: { min: 0, max: 4294967295 },
  moveSeconds: { min: 1, max: 600 },
  totalSeconds: { min: 1, max: 86400 },
};

// 既定の設定（D-52: 1手10秒・持ち時間5分）。
const DEFAULT_CONFIG = {
  modelA: "sage_merry_slime",
  modelB: "yunomi_bat",
  games: "10",
  seed: "1",
  moveSeconds: "10",
  totalSeconds: "300",
  emitBoardState: true,
  emitGameAux: true,
  mode: "provisional",
};

// 画面に出す状態名。
const STATE_LABELS = {
  idle: "待機中",
  running: "実行中",
  completed: "完了",
  stopped: "中断",
  failed: "エラー",
};

/*
{
  "責務": { "parseIntInRange": "文字列を範囲内の整数に直す" },
  "処理": ["空白を除く", "整数の形だけ許す", "範囲を確かめる"],
  "引数": { "raw": "入力値", "range": "{min, max}", "name": "エラー文に使う項目名" },
  "戻り値": { "result": "ok・value・message" },
  "エラー": { "不正": "ok を false にして理由を message に入れる" }
}
*/
function parseIntInRange(raw, range, name) {
  const text = String(raw === undefined || raw === null ? "" : raw).trim();
  if (!/^\d+$/.test(text)) {
    return { ok: false, value: 0, message: name + "は0以上の整数で入力してください。" };
  }
  const value = Number(text);
  if (!Number.isSafeInteger(value) || value < range.min || value > range.max) {
    return { ok: false, value: 0, message: name + "は" + range.min + "以上" + range.max + "以下にしてください。" };
  }
  return { ok: true, value: value, message: "" };
}

/*
{
  "責務": { "validateConfig": "仮対戦の設定を検査し、ジョブ要求に使える値へ直す" },
  "処理": ["参加モデルを検査する", "対局数・seed・時間を整数にする", "1手時間が持ち時間以下か見る", "出力ONの組み合わせを見る"],
  "引数": { "config": "画面の入力値（DEFAULT_CONFIG と同じ形）", "models": "選べるモデルの配列" },
  "戻り値": { "result": "valid・errors（日本語の配列）・values（検査済みの数値）" },
  "副作用": [],
  "エラー": { "不正": "valid を false にし、理由を errors に積む" }
}
*/
function validateConfig(config, models) {
  const errors = [];
  const ids = (models || DEFAULT_MODELS).map((m) => m.id);
  if (!ids.includes(config.modelA)) errors.push("モデルAを選んでください。");
  if (!ids.includes(config.modelB)) errors.push("モデルBを選んでください。");
  const games = parseIntInRange(config.games, LIMITS.games, "対局数");
  const seed = parseIntInRange(config.seed, LIMITS.seed, "seed");
  const move = parseIntInRange(config.moveSeconds, LIMITS.moveSeconds, "1手の時間（秒）");
  const total = parseIntInRange(config.totalSeconds, LIMITS.totalSeconds, "持ち時間（秒）");
  for (const r of [games, seed, move, total]) {
    if (!r.ok) errors.push(r.message);
  }
  if (move.ok && total.ok && move.value > total.value) {
    errors.push("1手の時間は持ち時間以下にしてください。");
  }
  if (config.mode !== "provisional" && config.mode !== "evaluation") {
    errors.push("対戦の種類を選んでください。");
  }
  // 仮対戦は学習用データを作る対戦なので、出力を両方OFFにすると目的を果たせない（Issue #99）。評価対戦は出力なしを許す。
  if (config.mode === "provisional" && !config.emitBoardState && !config.emitGameAux) {
    errors.push("仮対戦では BoardState か GameAux の少なくとも一方を出力してください。");
  }
  return {
    valid: errors.length === 0,
    errors: errors,
    values: { games: games.value, seed: seed.value, moveSeconds: move.value, totalSeconds: total.value },
  };
}

/*
{
  "責務": { "buildJobRequest": "検査済みの設定からバックエンドへ送るジョブ要求（1行のJSON）を作る" },
  "処理": ["validateConfig で検査する", "失敗なら null を返す", "契約の形のオブジェクトを組み立てる"],
  "引数": { "config": "画面の入力値", "models": "選べるモデルの配列" },
  "戻り値": { "request": "{cmd:'start', schema:'kadoka.match_job', version:1, ...}。失敗時は null" },
  "副作用": [],
  "エラー": { "検査失敗": "null を返す。理由は validateConfig で取る" }
}
*/
function buildJobRequest(config, models) {
  const check = validateConfig(config, models);
  if (!check.valid) return null;
  return {
    cmd: "start",
    schema: "kadoka.match_job",
    version: 1,
    mode: config.mode,
    players: { a: config.modelA, b: config.modelB },
    games: check.values.games,
    seed: check.values.seed,
    clock: { move_seconds: check.values.moveSeconds, total_seconds: check.values.totalSeconds },
    outputs: { board_state: Boolean(config.emitBoardState), game_aux: Boolean(config.emitGameAux) },
  };
}

/*
{
  "責務": { "initialJobState": "仮対戦ジョブの初期状態を作る" },
  "処理": ["待機中の空の集計を返す"],
  "引数": {},
  "戻り値": { "state": "state・total・done・wins・aborted・errors・outputDir・files・message・outputs（開始時の出力設定の写し）" },
  "副作用": [],
  "エラー": {}
}
*/
function initialJobState() {
  return {
    state: "idle", total: 0, done: 0,
    wins: { a: 0, b: 0, draw: 0 }, aborted: 0, errors: 0,
    outputDir: "", files: [], message: "",
    outputs: { board_state: false, game_aux: false },
  };
}

/*
{
  "責務": { "reduceJobEvent": "バックエンドのイベントを受けて、ジョブ状態を進める" },
  "処理": ["start・progress・finished・stopped・error を状態へ反映する", "started では開始時の outputs を引き継ぐ", "未知のイベントは無視する"],
  "引数": { "prev": "直前の状態", "event": "バックエンドが返した1行のJSON（オブジェクト）" },
  "戻り値": { "state": "新しい状態（prev は変更しない）" },
  "副作用": [],
  "エラー": { "error イベント": "state を failed にし、message に理由を入れる" }
}
*/
function reduceJobEvent(prev, event) {
  const next = Object.assign({}, prev, { wins: Object.assign({}, prev.wins), files: prev.files.slice() });
  if (!event || typeof event.event !== "string") return next;
  switch (event.event) {
    case "started":
      return Object.assign(initialJobState(), {
        state: "running", total: Number(event.total) || 0, outputDir: String(event.output_dir || ""), outputs: prev.outputs,
      });
    case "progress":
      next.done = Number(event.done) || 0;
      next.wins = { a: Number(event.wins_a) || 0, b: Number(event.wins_b) || 0, draw: Number(event.draws) || 0 };
      next.aborted = Number(event.aborted) || 0;
      next.errors = Number(event.errors) || 0;
      return next;
    case "finished":
      next.state = "completed";
      next.files = Array.isArray(event.files) ? event.files.map(String) : [];
      next.outputDir = String(event.output_dir || next.outputDir);
      return next;
    case "stopped":
      next.state = "stopped";
      next.message = "ユーザーが中断しました。";
      next.files = Array.isArray(event.files) ? event.files.map(String) : [];
      return next;
    case "error":
      next.state = "failed";
      next.message = String(event.message || "不明なエラーです。");
      return next;
    default:
      return next;
  }
}

/*
{
  "責務": { "progressPercent": "進捗を0から100の整数にする" },
  "処理": ["total が0なら0", "done/total を丸める"],
  "引数": { "job": "ジョブ状態" },
  "戻り値": { "percent": "0〜100 の整数" },
  "副作用": [],
  "エラー": {}
}
*/
function progressPercent(job) {
  if (!job.total) return 0;
  return Math.max(0, Math.min(100, Math.round((job.done * 100) / job.total)));
}

/*
{
  "責務": { "summarizeJob": "勝敗・中断・エラーの概要を日本語1行にする" },
  "処理": ["各件数を並べる"],
  "引数": { "job": "ジョブ状態" },
  "戻り値": { "text": "概要の文字列" },
  "副作用": [],
  "エラー": {}
}
*/
function summarizeJob(job) {
  return "完了 " + job.done + "/" + job.total + " 局 / Aの勝ち " + job.wins.a + " / Bの勝ち " + job.wins.b +
    " / 引き分け " + job.wins.draw + " / 中断 " + job.aborted + " / エラー " + job.errors;
}

/*
{
  "責務": { "canProceedToDataset": "Dataset・学習工程へ進める状態かを返す" },
  "処理": ["完了で、学習用出力が1つ以上あるか見る（開始時の outputs を使い、画面の現在値は見ない）"],
  "引数": { "job": "ジョブ状態" },
  "戻り値": { "ok": "進めるなら true" },
  "副作用": [],
  "エラー": {}
}
*/
function canProceedToDataset(job) {
  return job.state === "completed" && job.files.length > 0 && Boolean(job.outputs.board_state || job.outputs.game_aux);
}

/*
{
  "責務": { "buildDatasetLink": "完了後にDataset選択へ渡すURLを作る" },
  "処理": ["出力先を encodeURIComponent で渡す"],
  "引数": { "job": "ジョブ状態" },
  "戻り値": { "href": "Dataset画面（AI作成UI #98 で実装予定）のURL" },
  "副作用": [],
  "エラー": {}
}
*/
function buildDatasetLink(job) {
  return "../ai_create/index.html?dataset_source=" + encodeURIComponent(job.outputDir);
}

/*
{
  "責務": { "createDemoBackend": "実バックエンド未接続の間に使う、決定的な疑似バックエンドを作る" },
  "処理": ["seed から線形合同法で勝敗を決める", "timer で1局ずつ進める", "stop で中断する"],
  "引数": { "config": "buildJobRequest の戻り値", "emit": "イベントを受ける関数", "schedule": "遅延実行関数（既定 setTimeout）" },
  "戻り値": { "handle": "stop() を持つ操作オブジェクト" },
  "副作用": ["emit を呼ぶ", "timer を使う"],
  "エラー": { "補足": "実バックエンド（match job の常駐プロセス）の接続は Issue #69 で行う" }
}
*/
function createDemoBackend(request, emit, schedule) {
  const later = schedule || ((fn) => setTimeout(fn, 150));
  const outputDir = "runs/demo_seed" + request.seed + "/";
  const wins = { a: 0, b: 0, draw: 0 };
  let done = 0;
  let stopped = false;
  let rng = request.seed >>> 0;
  const files = [];
  if (request.outputs.board_state) files.push(outputDir + "board_state.jsonl");
  if (request.outputs.game_aux) files.push(outputDir + "game_aux.jsonl");
  emit({ event: "started", total: request.games, output_dir: outputDir });
  const step = () => {
    if (stopped) return;
    rng = (Math.imul(rng, 1664525) + 1013904223) >>> 0;
    const r = rng % 10;
    if (r < 4) wins.a += 1; else if (r < 8) wins.b += 1; else wins.draw += 1;
    done += 1;
    emit({ event: "progress", done: done, wins_a: wins.a, wins_b: wins.b, draws: wins.draw, aborted: 0, errors: 0 });
    if (done >= request.games) {
      emit({ event: "finished", output_dir: outputDir, files: files });
    } else {
      later(step);
    }
  };
  later(step);
  return {
    stop: function () {
      if (stopped || done >= request.games) return;
      stopped = true;
      emit({ event: "stopped", files: files });
    },
  };
}

/*
{
  "責務": { "readConfigFromDom": "画面の入力欄から設定を読む" },
  "処理": ["各入力欄の値を集める"],
  "引数": { "root": "画面の document" },
  "戻り値": { "config": "DEFAULT_CONFIG と同じ形" },
  "副作用": [],
  "エラー": {}
}
*/
function readConfigFromDom(root) {
  const v = (id) => root.getElementById(id).value;
  return {
    modelA: v("model-a"), modelB: v("model-b"), games: v("games"), seed: v("seed"),
    moveSeconds: v("move-seconds"), totalSeconds: v("total-seconds"),
    emitBoardState: root.getElementById("emit-board-state").checked,
    emitGameAux: root.getElementById("emit-game-aux").checked,
    mode: root.getElementById("mode").value,
  };
}

/*
{
  "責務": { "renderJob": "ジョブ状態を画面へ反映する" },
  "処理": ["状態名・進捗バー・概要・出力先・ボタンの有効無効・導線を書き換える"],
  "引数": { "root": "画面の document", "job": "ジョブ状態" },
  "戻り値": {},
  "副作用": ["DOM を書き換える"],
  "エラー": { "failed": "エラー欄に理由を出す" }
}
*/
function renderJob(root, job) {
  const running = job.state === "running";
  root.getElementById("job-state").textContent = STATE_LABELS[job.state];
  const bar = root.getElementById("progress-bar");
  bar.value = progressPercent(job);
  root.getElementById("progress-text").textContent = progressPercent(job) + "%";
  root.getElementById("result-summary").textContent = job.total ? summarizeJob(job) : "まだ実行していません。";
  root.getElementById("output-dir").textContent = job.outputDir || "（未実行）";
  root.getElementById("output-files").textContent = job.files.length ? job.files.join(", ") : "（なし）";
  root.getElementById("job-error").textContent = job.state === "failed" || job.state === "stopped" ? job.message : "";
  root.getElementById("start-button").disabled = running;
  root.getElementById("stop-button").disabled = !running;
  const link = root.getElementById("dataset-link");
  const ok = canProceedToDataset(job);
  link.setAttribute("aria-disabled", ok ? "false" : "true");
  if (ok) link.setAttribute("href", buildDatasetLink(job)); else link.removeAttribute("href");
}

/*
{
  "責務": { "init": "画面の部品にイベントを付ける" },
  "処理": ["モデル選択肢を作る", "開始・停止ボタンを付ける", "初期表示を作る"],
  "引数": { "root": "画面の document" },
  "戻り値": {},
  "副作用": ["イベントリスナー登録", "DOM 書き換え"],
  "エラー": { "設定不正": "エラー欄に理由を出して開始しない" }
}
*/
function init(root) {
  for (const id of ["model-a", "model-b"]) {
    const select = root.getElementById(id);
    DEFAULT_MODELS.forEach((m, i) => {
      const option = root.createElement("option");
      option.value = m.id;
      option.textContent = m.label;
      if (m.id === (id === "model-a" ? DEFAULT_CONFIG.modelA : DEFAULT_CONFIG.modelB)) option.selected = true;
      select.appendChild(option);
    });
  }
  let job = initialJobState();
  let handle = null;
  const update = () => renderJob(root, job);
  root.getElementById("start-button").addEventListener("click", () => {
    const request = buildJobRequest(readConfigFromDom(root), DEFAULT_MODELS);
    if (!request) {
      root.getElementById("config-error").textContent = validateConfig(readConfigFromDom(root), DEFAULT_MODELS).errors.join(" ");
      return;
    }
    root.getElementById("config-error").textContent = "";
    job = Object.assign(initialJobState(), { outputs: { board_state: request.outputs.board_state, game_aux: request.outputs.game_aux } });
    handle = createDemoBackend(request, (ev) => { job = reduceJobEvent(job, ev); update(); });
  });
  root.getElementById("stop-button").addEventListener("click", () => { if (handle) handle.stop(); });
  root.addEventListener("input", update);
  root.addEventListener("change", update);
  update();
}

// ブラウザで開いた時だけ画面を初期化する
if (typeof document !== "undefined") {
  init(document);
}

if (typeof module !== "undefined" && module.exports) {
  module.exports = {
    DEFAULT_MODELS, DEFAULT_CONFIG, LIMITS, validateConfig, buildJobRequest, initialJobState,
    reduceJobEvent, progressPercent, summarizeJob, canProceedToDataset, buildDatasetLink, createDemoBackend,
  };
}
