// 学習器の画面のスクリプト（Issue #211）。
// 一覧はサーバーの /api/learners（学習テンプレートの registry）から取り、学習は /api/learners/train で起動します。
"use strict";

/*
{
  "責務": { "buildRequest": "画面の入力値から学習の要求を作る" },
  "引数": { "form": "{learner, name, seed, resume, datasetVersion, data, params}" },
  "戻り値": { "request": "/api/learners/train の本文" },
  "副作用": [],
  "エラー": { "Error": "実データに版が無い" }
}
*/
function buildRequest(form) {
  if (form.data && !form.datasetVersion) throw new Error("データを指定する時は、データの版を入力してください。");
  return {
    learner: form.learner,
    name: form.name,
    seed: form.seed,
    resume: form.resume,
    dataset_version: form.datasetVersion,
    data: form.data,
    params: form.params,
  };
}

/*
{
  "責務": { "showParameters": "選んだ学習器のハイパーパラメータの入力欄を作り直す" },
  "引数": { "root": "画面の document", "learner": "一覧の1件" },
  "戻り値": {},
  "副作用": ["入力欄を書き換える"]
}
*/
function showParameters(root, learner) {
  const rows = root.getElementById("param-rows");
  rows.textContent = "";
  for (const parameter of learner.hyperparameters) {
    const line = root.createElement("p");
    const label = root.createElement("label");
    label.textContent = parameter.name + " ";
    const input = root.createElement("input");
    input.type = "number";
    input.className = "output";
    input.min = parameter.minimum;
    input.max = parameter.maximum;
    input.step = parameter.integer ? "1" : "any";
    input.value = parameter.default;
    input.dataset.parameter = parameter.name;
    label.appendChild(input);
    line.appendChild(label);
    rows.appendChild(line);
  }
}

/*
{
  "責務": { "train": "入力を読み、学習を起動して結果かエラーを表示する" },
  "引数": { "root": "画面の document" },
  "戻り値": { "done": "完了の Promise" },
  "副作用": ["HTTP 要求を送る", "表示を書き換える", "実行中はボタンを無効にする"]
}
*/
async function train(root) {
  const button = root.getElementById("train-button");
  const result = root.getElementById("result-box");
  const error = root.getElementById("error-box");
  button.disabled = true;
  error.textContent = "";
  result.textContent = "学習中です。";
  try {
    const params = {};
    for (const input of root.querySelectorAll("[data-parameter]")) params[input.dataset.parameter] = input.value;
    const file = root.getElementById("data-input").files[0];
    const request = buildRequest({
      learner: root.getElementById("learner-select").value,
      name: root.getElementById("name-input").value,
      seed: root.getElementById("seed-input").value,
      resume: root.getElementById("resume-input").checked,
      datasetVersion: root.getElementById("version-input").value,
      data: file ? await file.text() : "",
      params: params,
    });
    const response = await fetch("/api/learners/train", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(request),
    });
    const body = await response.json();
    if (!response.ok) throw new Error(body.error);
    result.textContent =
      "保存しました: " + body.model + "（更新 " + body.updates + " 回、" + JSON.stringify(body.metrics) + "）";
  } catch (e) {
    result.textContent = "";
    error.textContent = e.message;
  } finally {
    button.disabled = false;
  }
}

/*
{
  "責務": { "init": "学習器の一覧を読み、選択と実行に反応させる" },
  "引数": { "root": "画面の document" },
  "戻り値": { "done": "完了の Promise" },
  "副作用": ["HTTP 要求を送る", "イベントリスナーを登録する"]
}
*/
async function init(root) {
  const select = root.getElementById("learner-select");
  const button = root.getElementById("train-button");
  button.disabled = true;
  try {
    const response = await fetch("/api/learners");
    if (!response.ok) throw new Error("学習器の一覧を取得できません。サーバーを --learner-cli 付きで起動してください。");
    const learners = (await response.json()).learners;
    for (const learner of learners) {
      const option = root.createElement("option");
      option.value = learner.family;
      option.textContent = learner.name + " (" + learner.family + ")";
      select.appendChild(option);
    }
    select.addEventListener("change", () => showParameters(root, learners[select.selectedIndex]));
    showParameters(root, learners[0]);
    button.addEventListener("click", () => train(root));
    button.disabled = false;
  } catch (e) {
    root.getElementById("error-box").textContent = e.message;
  }
}

// ブラウザで開いた時だけ画面を初期化する
if (typeof document !== "undefined") {
  init(document);
}

if (typeof module !== "undefined" && module.exports) {
  module.exports = { buildRequest };
}
