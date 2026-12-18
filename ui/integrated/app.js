// 統合の画面の外枠（D-58）。画面を 1 つにまとめ、タブの切り替えと、各タブへの部品の組み込みを行う。
// タブは #98（AI作成）・#99（学習・評価）・#323（リーグ）の入口。中身が未実装のタブは「未実装（Issue 番号）」と表示する。
// 学習・評価タブは ui/negai_league/panel.js の mountNegaiLeaguePanel を組み込む（読み込み順は index.html で保証する）。

(function () {
  // タブの定義。id は URL の #の値、label は画面の名前、issue は担当の Issue 番号、
  // mount は部品を組み込む関数（未実装のタブは null）。
  const TABS = [
    { id: "create", label: "AI作成", issue: "#98", mount: null },
    { id: "learn", label: "学習・評価", issue: "#99", mount: (container) => window.mountNegaiLeaguePanel(container) },
    { id: "league", label: "リーグ", issue: "#323", mount: null },
  ];

  // {責務: URL の#の値から既定のタブの id を選ぶ。該当が無ければ先頭のタブ}
  function initialTabId() {
    const requested = window.location.hash.replace(/^#/, "");
    return TABS.some((tab) => tab.id === requested) ? requested : TABS[0].id;
  }

  // {責務: 統合の画面の DOM を container に作り、タブの切り替えを結び付ける。戻り値は後片付けの関数}
  function mountIntegratedApp(container) {
    const tabList = document.createElement("div");
    tabList.className = "tab-list";
    tabList.setAttribute("role", "tablist");
    const content = document.createElement("div");
    content.className = "tab-content";
    container.appendChild(tabList);
    container.appendChild(content);

    let unmountCurrent = null;
    const buttons = {};

    // {責務: 指定したタブの中身を組み込む。前のタブの後片付けを先に行う}
    function showTab(id) {
      if (unmountCurrent) {
        unmountCurrent();
        unmountCurrent = null;
      }
      content.textContent = "";
      for (const tab of TABS) {
        const selected = tab.id === id;
        buttons[tab.id].setAttribute("aria-selected", String(selected));
        buttons[tab.id].tabIndex = selected ? 0 : -1;
      }
      const tab = TABS.find((item) => item.id === id);
      const panel = document.createElement("section");
      panel.className = "card";
      panel.setAttribute("role", "tabpanel");
      panel.setAttribute("aria-label", tab.label);
      content.appendChild(panel);
      if (tab.mount) {
        // 部品は container の中に DOM を作り、後片付けの関数を返す
        unmountCurrent = tab.mount(panel) || null;
      } else {
        // 未実装の入口は、ダミーの値を出さず Issue 番号だけを示す（手抜き禁止）
        const note = document.createElement("p");
        note.textContent = "未実装（" + tab.issue + "）";
        panel.appendChild(note);
      }
    }

    for (const tab of TABS) {
      const button = document.createElement("button");
      button.type = "button";
      button.className = "tab-button";
      button.setAttribute("role", "tab");
      button.textContent = tab.label;
      button.addEventListener("click", () => {
        window.location.hash = tab.id;
        showTab(tab.id);
      });
      buttons[tab.id] = button;
      tabList.appendChild(button);
    }

    // {責務: #の値が変わった時（戻る・進むなど）にタブを切り替える}
    function onHashChange() {
      showTab(initialTabId());
    }
    window.addEventListener("hashchange", onHashChange);
    showTab(initialTabId());

    // {責務: 後片付けの関数。組み込んだ部品を止め、イベントを外し、DOM を空にする}
    return function unmount() {
      window.removeEventListener("hashchange", onHashChange);
      if (unmountCurrent) unmountCurrent();
      unmountCurrent = null;
      container.textContent = "";
    };
  }

  window.mountIntegratedApp = mountIntegratedApp;
})();
