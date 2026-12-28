// Propeller Model Dashboard（Issue #399）。計測報告 JSON を表にする。共通 GUI（#323）への組み込みは未接続。
"use strict";

// { "責務": {"COLUMNS": "表の列。報告の行の鍵と同じ名前"} }
const COLUMNS = [
  "name", "size", "block", "width", "depth", "expansion", "kernel", "se_ratio", "params", "macs",
  "mean_ms", "p95_ms", "eval_per_s", "vram_mb", "elo", "elo_per_ms", "elo_per_gmacs",
];

// {
//   "責務": {"toTable": "報告を表の行（文字列の配列）にする"},
//   "処理": ["schema を検査する", "見出しを作る", "値がない列は - にする", "Pareto frontier の行に印を付ける"],
//   "引数": {"report": "kadoka.propeller_benchmark.v1 の報告"},
//   "戻り値": {"table": "先頭が見出しの 2 次元配列"},
//   "エラー": {"Error": "schema が違う、または rows がない"}
// }
function toTable(report) {
  if (!report || report.schema !== "kadoka.propeller_benchmark.v1" || !Array.isArray(report.rows)) {
    throw new Error("対応していない報告です");
  }
  const body = report.rows.map((row) => {
    const cells = COLUMNS.map((key) => (row[key] === null || row[key] === undefined ? "-" : String(row[key])));
    cells.push([
      (report.frontier_ms || []).includes(row.name) ? "ms" : "",
      (report.frontier_macs || []).includes(row.name) ? "MACs" : "",
    ].filter(Boolean).join(" "));
    return cells;
  });
  return [COLUMNS.concat("frontier"), ...body];
}

// {
//   "責務": {"showReport": "選んだファイルを読んで表を描く"},
//   "処理": ["JSON を読む", "textContent だけで表を作る", "失敗は画面に表示する"],
//   "引数": {"file": "選んだファイル"},
//   "戻り値": {"promise": "描画の完了"}
// }
async function showReport(file) {
  const status = document.getElementById("status");
  const table = document.getElementById("rows");
  table.replaceChildren();
  try {
    const report = JSON.parse(await file.text());
    for (const cells of toTable(report)) {
      const tr = table.insertRow();
      for (const cell of cells) {
        tr.insertCell().textContent = cell;
      }
    }
    status.textContent = "装置: " + report.device;
  } catch (error) {
    status.textContent = "読み込みに失敗しました: " + error.message;
  }
}

if (typeof document !== "undefined") {
  document.getElementById("report").addEventListener("change", (event) => {
    if (event.target.files.length > 0) {
      showReport(event.target.files[0]);
    }
  });
}

if (typeof module !== "undefined") {
  module.exports = { COLUMNS, toTable };
}
