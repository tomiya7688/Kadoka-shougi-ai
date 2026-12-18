// 願いの大樹のループ画面。/api/negai へ命令（start・status・stop・result）を送り、進捗と結果を表示する（Issue #197）。

// 条件の入力欄の定義。key は API の条件名、label は画面の名前、value は既定値。
const PARAMS = [
  { key: "rounds", label: "ラウンド数", value: 3 },
  { key: "games", label: "1ラウンドの自己対局数", value: 8 },
  { key: "max_plies", label: "手数上限", value: 128 },
  { key: "opening_plies", label: "開始の無作為手数", value: 4 },
  { key: "simulations", label: "1手あたりの再探索回数", value: 16 },
  { key: "compare_pairs", label: "比較の組数（1組2局）", value: 8 },
  { key: "compare_opening_plies", label: "比較の開始手数", value: 8 },
  { key: "seed", label: "乱数の種", value: 1 },
  { key: "min_score_rate", label: "採用の下限（得点率）", value: 0.5 },
];

const API_PATH = "/api/negai";
let pollTimer = null;

// {責務: 命令を API へ送り、応答の辞書を返す。失敗は例外にする}
async function callApi(payload) {
  const response = await fetch(API_PATH, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(payload),
  });
  const answer = await response.json();
  if (!response.ok || answer.ok === false) {
    throw new Error(answer.error || "要求に失敗しました");
  }
  return answer;
}

// {責務: 画面の条件欄を作る}
function buildParams() {
  const holder = document.getElementById("params");
  for (const param of PARAMS) {
    const label = document.createElement("label");
    label.textContent = param.label;
    const input = document.createElement("input");
    input.type = "number";
    input.id = "param-" + param.key;
    input.value = String(param.value);
    input.step = param.key === "min_score_rate" ? "0.05" : "1";
    label.appendChild(input);
    holder.appendChild(label);
  }
}

// {責務: 入力欄から条件の辞書を作る。数値でない欄は例外にする}
function readParams() {
  const payload = { cmd: "start" };
  for (const param of PARAMS) {
    const value = Number(document.getElementById("param-" + param.key).value);
    if (!Number.isFinite(value)) {
      throw new Error(param.label + " は数値で入力してください");
    }
    payload[param.key] = value;
  }
  return payload;
}

// {責務: エラー欄に文言を出す（空なら消す）}
function showError(message) {
  document.getElementById("error-text").textContent = message || "";
}

// {責務: 状態に応じてボタンと進捗の文言を更新する}
function renderStatus(status) {
  const labels = { idle: "未開始", running: "実行中", stopping: "停止中", done: "完了", stopped: "停止しました", failed: "失敗" };
  const text =
    (labels[status.state] || status.state) +
    "（ラウンド " + status.rounds_done + " / " + status.total_rounds + " 完了、採用 " + status.accepted_rounds + " 回）";
  document.getElementById("status-text").textContent = text;
  const active = status.state === "running" || status.state === "stopping";
  document.getElementById("start-button").disabled = active;
  document.getElementById("stop-button").disabled = status.state !== "running";
}

// {責務: 結果の表を作り直す}
function renderResult(answer) {
  const body = document.getElementById("result-body");
  body.textContent = "";
  for (const round of answer.result.rounds) {
    const reasons = Object.entries(round.end_reasons).map(([name, count]) => name + ":" + count).join(" ");
    const cells = [
      round.round + 1,
      round.black_wins + "/" + round.white_wins + "/" + round.draws,
      reasons,
      round.learned_games,
      round.compare_first_wins + "/" + round.compare_second_wins + "/" + round.compare_draws,
      round.first_score_rate,
      round.accepted ? "採用" : "棄却",
    ];
    const row = document.createElement("tr");
    for (const cell of cells) {
      const td = document.createElement("td");
      td.textContent = String(cell);
      row.appendChild(td);
    }
    body.appendChild(row);
  }
}

// {責務: 状態と結果を取得して表示し、終わっていなければ次の取得を予約する}
async function poll() {
  try {
    const status = await callApi({ cmd: "status" });
    renderStatus(status);
    renderResult(await callApi({ cmd: "result" }));
    const active = status.state === "running" || status.state === "stopping";
    pollTimer = active ? setTimeout(poll, 1000) : null;
  } catch (error) {
    showError(error.message);
    pollTimer = null;
  }
}

// {責務: 開始ボタン。条件を送り、取得を始める}
async function onStart() {
  showError("");
  try {
    await callApi(readParams());
    if (pollTimer === null) {
      poll();
    }
  } catch (error) {
    showError(error.message);
  }
}

// {責務: 停止ボタン。停止を要求し、取得を続ける}
async function onStop() {
  showError("");
  try {
    renderStatus(await callApi({ cmd: "stop" }));
    if (pollTimer === null) {
      poll();
    }
  } catch (error) {
    showError(error.message);
  }
}

buildParams();
document.getElementById("start-button").addEventListener("click", onStart);
document.getElementById("stop-button").addEventListener("click", onStop);
poll();
