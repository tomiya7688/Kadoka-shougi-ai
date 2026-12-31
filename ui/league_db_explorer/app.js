"use strict";

// {
//   "責務": { "sections": "explorer_json の内容を見出し・列・行の組へ変換する" },
//   "引数": { "data": "explorer_json を解析したオブジェクト" },
//   "戻り値": { "sections": "表の一覧。DOM に依存しない" }
// }
function sections(data) {
  const pairs = (object) => Object.entries(object);
  return [
    { title: "snapshot と指標", head: ["項目", "値"], rows: [
      ["snapshot_id", data.snapshot_id], ["checksum", data.checksum], ["局面", data.sfen],
      ["棋譜数", data.game_count], ["手の観測数", data.position_count],
      ["完全一致", data.exact_hit ? data.exact_games + " 件" : "なし"],
      ...pairs(data.metrics),
    ] },
    { title: "決定と根拠", head: ["項目", "値"], rows: pairs(data.decision).filter(([key]) => key !== "votes") },
    { title: "投票と重み", head: ["手", "値", "件数"], rows: data.decision.votes.map((v) => [v.move, v.score, v.games]) },
    { title: "この局面の履歴", head: ["手", "件数", "勝", "分", "負", "勝率", "系統"], rows: data.moves.map((m) =>
      [m.move, m.games, m.wins, m.draws, m.losses, m.win_rate, JSON.stringify(m.families)]) },
    { title: "再評価", head: ["手", "cp", "深さ", "ノード", "評価個体"], rows: data.reanalysis.map((r) =>
      [r.move, r.score_cp, r.depth, r.nodes, r.source]) },
    { title: "類似局面", head: ["類似度", "手", "系統", "SFEN"], rows: data.neighbors.map((n) =>
      [n.similarity, n.move, n.family, n.sfen]) },
    { title: "類似度の分布", head: ["区間の下限", "件数"], rows: data.similarity_histogram.map((c, i) => [i / 10, c]) },
    { title: "系統の内訳（棋譜数）", head: ["系統", "件数"], rows: pairs(data.family_games) },
    { title: "DB の成長", head: ["時刻", "累計棋譜数"], rows: data.growth },
  ];
}

// {
//   "責務": { "render": "表の一覧を画面へ描く。値は textContent だけで入れる" },
//   "引数": { "root": "描画先の要素", "data": "explorer_json を解析したオブジェクト", "doc": "DOM の生成元" },
//   "副作用": { "root": "内容を置き換える" }
// }
function render(root, data, doc) {
  root.replaceChildren();
  for (const section of sections(data)) {
    const heading = doc.createElement("h2");
    heading.textContent = section.title;
    const table = doc.createElement("table");
    [section.head, ...section.rows].forEach((cells, index) => {
      const row = doc.createElement("tr");
      for (const cell of cells) {
        const element = doc.createElement(index === 0 ? "th" : "td");
        element.textContent = String(cell);
        row.appendChild(element);
      }
      table.appendChild(row);
    });
    root.append(heading, table);
  }
}

if (typeof document !== "undefined") {
  document.getElementById("file").addEventListener("change", async (event) => {
    const view = document.getElementById("view");
    try {
      render(view, JSON.parse(await event.target.files[0].text()), document);
    } catch (error) {
      view.textContent = "読み込めません: " + error.message;
    }
  });
} else {
  module.exports = { sections, render };
}
