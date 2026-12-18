// 願いの大樹のループ画面の部品（Issue #197、D-58）。
// 統合の画面（#98 AI作成UI・#99 学習・評価UI・#323 リーグ画面）が mountNegaiLeaguePanel(container) を呼んで組み込む。
// 単独の入口 index.html は、統合画面ができるまでの確認用の薄い外枠にすぎない。
// 命令は共通の入口（start・status・stop・result・trigger）の形で /api/negai へ送る。

(function () {
  // 条件の入力欄の定義。key は API の条件名、label は画面の名前、value は既定値。
  const PARAMS = [
    { key: "rounds", label: "ラウンド数", value: 3 },
    { key: "games", label: "1ラウンドの自己対局数", value: 8 },
    { key: "learn_every_n_games", label: "N（何局ごとに学習するか。既定 8）", value: 8 },
    { key: "max_plies", label: "手数上限", value: 128 },
    { key: "opening_plies", label: "開始の無作為手数", value: 4 },
    { key: "simulations", label: "1手あたりの再探索回数", value: 16 },
    { key: "compare_pairs", label: "比較の組数（1組2局）", value: 8 },
    { key: "compare_opening_plies", label: "比較の開始手数", value: 8 },
    { key: "seed", label: "乱数の種", value: 1 },
    { key: "min_score_rate", label: "採用の下限（得点率）", value: 0.5 },
    { key: "mix_ratio", label: "league_random_mix の混ぜる割合", value: 0.5 },
  ];
  // 学習データの元の選択肢。既定は own_games。
  const DATA_SOURCES = [
    ["own_games", "自分の対局だけ（既定）"],
    ["league_all", "リーグ全体"],
    ["auto", "自動選択"],
    ["league_random_mix", "リーグからの無作為な一部を混ぜる"],
  ];
  const API_PATH = "/api/negai";
  const STATE_LABELS = { idle: "未開始", running: "実行中", stopping: "停止中", done: "完了", stopped: "停止しました", failed: "失敗" };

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

  // {責務: 要素を作って子を付ける小さな補助}
  function el(tag, props, children) {
    const node = document.createElement(tag);
    Object.assign(node, props || {});
    for (const child of children || []) node.appendChild(child);
    return node;
  }

  // {責務: 部品の DOM を container の中に作り、操作を結び付ける。戻り値は後片付けの関数}
  function mountNegaiLeaguePanel(container) {
    let pollTimer = null;
    const inputs = {};
    const grid = el("div", { className: "param-grid" });
    for (const param of PARAMS) {
      const input = el("input", { type: "number", value: String(param.value), step: param.key === "min_score_rate" || param.key === "mix_ratio" ? "0.05" : "1" });
      inputs[param.key] = input;
      grid.appendChild(el("label", { textContent: param.label }, [input]));
    }
    const source = el("select", {}, DATA_SOURCES.map(([value, label]) => el("option", { value, textContent: label })));
    grid.appendChild(el("label", { textContent: "学習データの元" }, [source]));
    const startButton = el("button", { type: "button", className: "button", textContent: "開始" });
    const stopButton = el("button", { type: "button", className: "button", textContent: "停止", disabled: true });
    const statusText = el("p", { textContent: "未開始" });
    statusText.setAttribute("role", "status");
    const errorText = el("p", { className: "error" });
    errorText.setAttribute("role", "alert");
    const body = el("tbody");
    const head = ["ラウンド", "自己対局 先手勝/後手勝/分", "終局理由", "N・学習回数", "学習データの元", "取り込み局数", "同条件比較 勝/負/分", "得点率", "採用"];
    const table = el("table", { className: "result-table" }, [el("thead", {}, [el("tr", {}, head.map((h) => el("th", { textContent: h })))]), body]);
    const section = (title, nodes) => el("section", { className: "card" }, [el("h2", { textContent: title }), ...nodes]);
    container.appendChild(section("条件", [grid, el("p", { className: "muted", textContent: "採用の下限・N・混ぜる割合の既定は仮の値です（#197）。強さの実測は、リーグの稼働後に行います。" }), startButton, stopButton]));
    container.appendChild(section("進捗", [statusText, errorText]));
    container.appendChild(section("結果（ラウンドごと）", [table]));

    const showError = (message) => { errorText.textContent = message || ""; };

    // {責務: 入力欄から start の条件を作る。数値でない欄は例外にする}
    function readParams() {
      const payload = { cmd: "start", data_source: source.value };
      for (const param of PARAMS) {
        const value = Number(inputs[param.key].value);
        if (!Number.isFinite(value)) throw new Error(param.label + " は数値で入力してください");
        payload[param.key] = value;
      }
      return payload;
    }

    function renderStatus(status) {
      statusText.textContent = (STATE_LABELS[status.state] || status.state) + "（ラウンド " + status.rounds_done + " / " + status.total_rounds + " 完了、採用 " + status.accepted_rounds + " 回、N=" + status.learn_every_n_games + "、データ元=" + status.data_source + "）";
      const active = status.state === "running" || status.state === "stopping";
      startButton.disabled = active;
      stopButton.disabled = status.state !== "running";
    }

    function renderResult(answer) {
      body.textContent = "";
      for (const round of answer.result.rounds) {
        const reasons = Object.entries(round.end_reasons).map(([name, count]) => name + ":" + count).join(" ");
        const cells = [
          round.round + 1,
          round.black_wins + "/" + round.white_wins + "/" + round.draws,
          reasons,
          "N=" + round.learn_every_n_games + "・" + round.learn_events + "回",
          round.data_source + "（実際: " + round.effective_sources.join(",") + "）",
          round.learned_games,
          round.compare_first_wins + "/" + round.compare_second_wins + "/" + round.compare_draws,
          round.first_score_rate,
          round.accepted ? "採用 " + round.accepted_events + "回" : "棄却",
        ];
        body.appendChild(el("tr", {}, cells.map((cell) => el("td", { textContent: String(cell) }))));
      }
    }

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

    startButton.addEventListener("click", async () => {
      showError("");
      try {
        await callApi(readParams());
        if (pollTimer === null) poll();
      } catch (error) {
        showError(error.message);
      }
    });
    stopButton.addEventListener("click", async () => {
      showError("");
      try {
        renderStatus(await callApi({ cmd: "stop" }));
        if (pollTimer === null) poll();
      } catch (error) {
        showError(error.message);
      }
    });
    poll();
    return function unmount() {
      if (pollTimer !== null) clearTimeout(pollTimer);
      container.textContent = "";
    };
  }

  window.mountNegaiLeaguePanel = mountNegaiLeaguePanel;
})();
