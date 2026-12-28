// 命絆の Ecosystem Viewer。
// kadoka.kizuna.dataset version 1 の記録を読んで表示するだけで、対局や学習は行いません。
"use strict";

const SPECIES = ["ATTACKER", "DEFENDER", "MATERIALIST", "MOBILITY", "KING_HUNTER", "SIMPLIFIER", "EXPLORER"];
const COLORS = ["#d55e00", "#0072b2", "#e69f00", "#009e73", "#cc79a7", "#56b4e9", "#999999"];
const TRAITS = ["物質", "玉の安全", "機動力", "攻撃", "単純化", "成り", "中央", "乱数", "危険", "読み"];
// 表示で「優勢種」とみなす占有率。
const DOMINANCE_SHARE = 0.5; // #391 仮の値

/*
{
  "責務": { "parseDataset": "JSON Lines の記録を検査して読み込む" },
  "処理": ["空行を除いて1行ずつ JSON にする", "先頭行の schema と version を確かめる", "turn 行と result 行に分ける"],
  "引数": { "text": "ファイルの全文" },
  "戻り値": { "dataset": "{header, turns, result}。result は未終局なら null" },
  "エラー": { "Error": "JSON でない行、知らない形式、必須の配列の欠け" }
}
*/
function parseDataset(text) {
  const rows = text
    .split("\n")
    .filter((line) => line.trim() !== "")
    .map((line, index) => {
      try {
        return JSON.parse(line);
      } catch {
        throw new Error(index + 1 + " 件目の行が JSON ではありません。");
      }
    });
  const header = rows[0];
  if (!header || header.schema !== "kadoka.kizuna.dataset" || header.version !== 1 || header.type !== "header") {
    throw new Error("命絆の記録（version 1）ではありません。");
  }
  const turns = rows.filter((row) => row.type === "turn");
  for (const row of [header, ...turns]) {
    if (!Array.isArray(row.organisms)) throw new Error("個体の一覧が欠けています。");
  }
  for (const row of turns) {
    if (!Array.isArray(row.events) || !Array.isArray(row.eco_vote) || !row.metrics) {
      throw new Error("手番の行の項目が欠けています。");
    }
  }
  return { header, turns, result: rows.find((row) => row.type === "result") || null };
}

/*
{
  "責務": { "speciesShare": "個体の一覧から種ごとの割合を求める" },
  "引数": { "organisms": "個体の配列" },
  "戻り値": { "shares": "SPECIES の順の割合。空なら全て 0" }
}
*/
function speciesShare(organisms) {
  return SPECIES.map((name) =>
    organisms.length === 0 ? 0 : organisms.filter((o) => o.species === name).length / organisms.length,
  );
}

/*
{
  "責務": { "timelineEvents": "記録の事象に、優勢種の交代と共生を加えた一覧を作る" },
  "処理": ["手番ごとに記録の事象を並べる", "占有率がしきい値以上の最大種が変わった手番に DOMINANCE を足す", "symbiosis_pairs が 1 以上の手番に SYMBIOSIS を足す"],
  "引数": { "turns": "turn 行の配列" },
  "戻り値": { "events": "[{turn, kind, text}]" }
}
*/
function timelineEvents(turns) {
  const events = [];
  let dominant = null;
  for (const row of turns) {
    for (const e of row.events) {
      events.push({ turn: row.turn, kind: e.kind, text: e.species + (e.organism_id ? " #" + e.organism_id : "") });
    }
    const shares = speciesShare(row.organisms);
    const top = shares.indexOf(Math.max(...shares));
    if (shares[top] >= DOMINANCE_SHARE && SPECIES[top] !== dominant) {
      dominant = SPECIES[top];
      events.push({ turn: row.turn, kind: "DOMINANCE", text: dominant });
    }
    if (row.symbiosis_pairs > 0) {
      events.push({ turn: row.turn, kind: "SYMBIOSIS", text: row.symbiosis_pairs + " 組" });
    }
  }
  return events;
}

/*
{
  "責務": { "genomeSummary": "値の大きい特性を3つ並べた文字列にする" },
  "引数": { "genome": "10個の特性" },
  "戻り値": { "text": "「名前 値」の列" }
}
*/
function genomeSummary(genome) {
  return genome
    .map((value, index) => ({ value, index }))
    .sort((a, b) => b.value - a.value || a.index - b.index)
    .slice(0, 3)
    .map((t) => TRAITS[t.index] + " " + t.value.toFixed(2))
    .join(" / ");
}

/*
{
  "責務": { "append": "要素を作り、属性と文字を設定して親へ足す（記録の値は文字として扱う）" },
  "引数": { "parent": "親の要素", "tag": "要素名", "attributes": "属性の組", "text": "文字（省略可）", "ns": "名前空間（省略可）" },
  "戻り値": { "element": "作った要素" },
  "副作用": ["DOM を変更する"]
}
*/
function append(parent, tag, attributes, text, ns) {
  const element = ns ? document.createElementNS(ns, tag) : document.createElement(tag);
  for (const [key, value] of Object.entries(attributes || {})) element.setAttribute(key, String(value));
  if (text !== undefined) element.textContent = String(text);
  parent.appendChild(element);
  return element;
}

const SVG_NS = "http://www.w3.org/2000/svg";

/*
{
  "責務": { "render": "選んだ手番の生態系と、一局の時系列を表示する" },
  "引数": { "dataset": "parseDataset の結果", "turnIndex": "0 は初期集団、n は n 手目の確定後" },
  "戻り値": {},
  "副作用": ["DOM を置き換える"]
}
*/
function render(dataset, turnIndex) {
  const byId = (id) => document.getElementById(id);
  const row = turnIndex === 0 ? dataset.header : dataset.turns[turnIndex - 1];
  const states = [dataset.header, ...dataset.turns];
  for (const id of ["share-chart", "legend", "dots", "organism-rows", "votes", "events"]) byId(id).replaceChildren();

  const header = dataset.header;
  byId("game-info").textContent =
    "対局 " + header.game_id + " / 由来 " + header.source + " / 結果 " + (dataset.result ? dataset.result.result : "未終局");
  byId("turn-label").textContent = turnIndex === 0 ? "初期集団" : row.turn + " 手目";

  const width = 600 / states.length;
  states.forEach((state, column) => {
    let y = 0;
    speciesShare(state.organisms).forEach((share, s) => {
      append(byId("share-chart"), "rect", { x: column * width, y, width, height: share * 160, fill: COLORS[s] }, undefined, SVG_NS);
      y += share * 160;
    });
  });
  SPECIES.forEach((name, s) => {
    const share = speciesShare(row.organisms)[s];
    append(byId("legend"), "span", { style: "color:" + COLORS[s] }, "● " + name + " " + Math.round(share * 100) + "% ");
  });

  const m = row.metrics;
  byId("metrics").textContent = m
    ? "種の数 " + m.richness + " / Shannon " + m.shannon.toFixed(2) + " / 遺伝的多様性 " +
      m.genome_diversity.toFixed(2) + " / 占有率 " + m.dominance.toFixed(2)
    : "";

  row.organisms.forEach((o, i) => {
    const color = COLORS[SPECIES.indexOf(o.species)] || "#000000";
    const dot = append(byId("dots"), "circle", { cx: 20 + (i % 16) * 37, cy: 20 + Math.floor(i / 16) * 45, r: 4 + Math.max(0, o.energy) * 6, fill: color }, undefined, SVG_NS);
    append(dot, "title", {}, "#" + o.id + " " + o.species, SVG_NS);
    const tr = append(byId("organism-rows"), "tr");
    const cells = [o.id, o.species, o.energy.toFixed(2), o.fitness.toFixed(2), o.age, o.parent_id ?? "初代", genomeSummary(o.genome)];
    for (const cell of cells) append(tr, "td", {}, cell);
  });

  (row.eco_vote || []).forEach((vote, i) => {
    append(byId("votes"), "li", {}, "候補 " + i + ": " + vote.toFixed(4) + (i === row.selected_index ? "（選択）" : ""));
  });
  for (const e of timelineEvents(dataset.turns.slice(0, turnIndex))) {
    append(byId("events"), "li", {}, e.turn + " 手目 " + e.kind + " " + e.text);
  }
}

/*
{
  "責務": { "start": "ファイル選択と手番の操作を画面につなぐ" },
  "引数": {},
  "戻り値": {},
  "副作用": ["イベントを登録する"]
}
*/
function start() {
  const slider = document.getElementById("turn-input");
  const errorBox = document.getElementById("error-box");
  let dataset = null;
  document.getElementById("file-input").addEventListener("change", async (event) => {
    const file = event.target.files[0];
    if (!file) return;
    try {
      dataset = parseDataset(await file.text());
      slider.max = String(dataset.turns.length);
      slider.value = slider.max;
      errorBox.textContent = "";
      render(dataset, dataset.turns.length);
    } catch (error) {
      errorBox.textContent = error.message;
    }
  });
  slider.addEventListener("input", () => {
    if (dataset) render(dataset, Number(slider.value));
  });
}

if (typeof document !== "undefined") start();
if (typeof module !== "undefined") module.exports = { parseDataset, speciesShare, timelineEvents, genomeSummary };
