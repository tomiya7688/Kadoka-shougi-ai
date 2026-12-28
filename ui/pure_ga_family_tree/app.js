"use strict";

// { "責務": "祖先の ID 集合を返す", "引数": { "data": "系譜JSON", "id": "個体ID" }, "戻り値": "自分を含む ID の Set" }
function ancestors(data, id) {
  const seen = new Set();
  const pending = [id];
  while (pending.length > 0) {
    const current = pending.pop();
    if (current === null || seen.has(current)) continue;
    seen.add(current);
    pending.push(data.individuals[current].parent_a, data.individuals[current].parent_b);
  }
  return seen;
}

// { "責務": "個体を選ぶボタンを作る。DOM は textContent で組み立てる", "引数": { "data": "系譜JSON", "label": "見出し", "id": "個体ID" }, "戻り値": "button 要素" }
function link(data, label, id) {
  const button = document.createElement("button");
  button.textContent = id === null ? `${label}: なし` : `${label}: #${id}`;
  button.disabled = id === null;
  button.addEventListener("click", () => show(data, id));
  return button;
}

// { "責務": "個体の父母・祖先数・生存 founder・近親度・突然変異を表示する", "引数": { "data": "系譜JSON", "id": "個体ID" }, "戻り値": "なし" }
function show(data, id) {
  const one = data.individuals[id];
  const family = ancestors(data, id);
  const founders = [...family].filter((a) => data.individuals[a].parent_a === null);
  const text = document.createElement("pre");
  text.textContent = [
    `個体 #${id}（世代 ${one.generation}）`,
    `適応度: ${one.fitness}`,
    `祖先数: ${family.size - 1} / founder: ${founders.length}`,
    `父母の近親度: ${one.kinship}`,
    ...one.mutations.map((m) => `変異 ${data.genes[m.gene]}: ${m.before} -> ${m.after}`),
  ].join("\n");
  document.getElementById("detail").replaceChildren(
    text,
    link(data, "父", one.parent_a),
    link(data, "母", one.parent_b),
  );
}

// { "責務": "読み込んだ系譜JSONの全体を表示する", "引数": { "data": "系譜JSON" }, "戻り値": "なし", "エラー": "形式が違えば Error" }
function render(data) {
  if (data.format !== "kadoka.pure_ga.family_tree.v1") throw new Error("形式が違います");
  document.getElementById("hall").replaceChildren(
    ...Object.entries(data.hall_of_fathers).map(([name, id]) => link(data, name, id)),
  );
  const columns = ["generation", "best", "mean", "worst", "diversity", "founders", "kinship", "collapsed", "decision"];
  const table = document.getElementById("generations");
  table.replaceChildren();
  const head = table.insertRow();
  for (const name of [...columns, "champion候補"]) head.insertCell().textContent = name;
  for (const record of data.generations) {
    const row = table.insertRow();
    for (const name of columns) row.insertCell().textContent = String(record[name]);
    row.insertCell().append(link(data, "最良", record.best_id));
  }
  const current = data.hall_of_fathers.current_champion;
  if (current !== null) show(data, current);
}

document.getElementById("file").addEventListener("change", async (event) => {
  try {
    render(JSON.parse(await event.target.files[0].text()));
  } catch (error) {
    document.getElementById("detail").textContent = `読み込めません: ${error.message}`;
  }
});
