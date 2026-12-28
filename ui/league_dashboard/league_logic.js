// League 画面の計算（描画に依存しない純粋な関数）。
// 入力は tools/league_dashboard/league_view.py が作る表示データ（kadoka.league_dashboard v1）です。
// 対局の実行や Rating の更新は行いません。選んだ参加者の組の集計を足し合わせるだけです。
"use strict";

// 少数局の警告を出す対局数（表示の既定値）。仮の値のため #323 で調整する。
const LOW_SAMPLE_GAMES = 30;
// 信頼区間の z 値（95%）。
const Z_95 = 1.96;

/*
{
  "責務": { "orientPair": "組の集計を、ある参加者から見た勝ち・負け・先手数に直す" },
  "処理": ["id が a なら a 側の値を、b なら b 側の値を取り出す", "先手数は id 側の先手局数にする"],
  "引数": { "pair": "view.pairs の1件", "id": "見る参加者 ID" },
  "戻り値": { "side": "{opp, wins, losses, draws, games, firstGames} の辞書" },
  "副作用": [],
  "エラー": {}
}
*/
function orientPair(pair, id) {
  if (pair.a === id) {
    return { opp: pair.b, wins: pair.a_wins, losses: pair.b_wins, draws: pair.draws, games: pair.games, firstGames: pair.a_sente_games };
  }
  return { opp: pair.a, wins: pair.b_wins, losses: pair.a_wins, draws: pair.draws, games: pair.games, firstGames: pair.games - pair.a_sente_games };
}

/*
{
  "責務": { "wilsonInterval": "勝ち点の割合に対する 95% の Wilson 区間を求める" },
  "処理": ["勝ち点（勝ち + 引き分けの半分）を対局数で割り、割合 p を求める", "Wilson の式で下限と上限を求め 0 から 1 に収める"],
  "引数": { "score": "勝ち点（勝ち + 0.5 × 引き分け）", "games": "対局数" },
  "戻り値": { "interval": "[下限, 上限] の配列。対局数が 0 なら null" },
  "副作用": [],
  "エラー": {},
  "補足": ["引き分けを 0.5 勝として扱う近似。Rating の不確実性ではない"]
}
*/
function wilsonInterval(score, games) {
  if (!(games > 0)) return null;
  const p = score / games;
  const z2 = Z_95 * Z_95;
  const denom = 1 + z2 / games;
  const center = (p + z2 / (2 * games)) / denom;
  const half = (Z_95 * Math.sqrt((p * (1 - p)) / games + z2 / (4 * games * games))) / denom;
  return [Math.max(0, center - half), Math.min(1, center + half)];
}

/*
{
  "責務": { "tally": "組の集計の一覧から、勝ち・負け・引き分け・対局数と勝率・区間を作る" },
  "処理": ["勝ち・負け・引き分け・対局数・先手数を足す", "勝ち点から勝率と Wilson 区間を求める", "少数局かどうかを印にする"],
  "引数": { "sides": "orientPair の結果の一覧" },
  "戻り値": { "tally": "wins, losses, draws, games, firstGames, secondGames, winRate, interval, lowSample の辞書" },
  "副作用": [],
  "エラー": {}
}
*/
function tally(sides) {
  let wins = 0, losses = 0, draws = 0, games = 0, firstGames = 0;
  for (const s of sides) {
    wins += s.wins;
    losses += s.losses;
    draws += s.draws;
    games += s.games;
    firstGames += s.firstGames;
  }
  const score = wins + 0.5 * draws;
  return {
    wins, losses, draws, games,
    firstGames, secondGames: games - firstGames,
    winRate: games > 0 ? score / games : null,
    interval: wilsonInterval(score, games),
    lowSample: games < LOW_SAMPLE_GAMES,
  };
}

/*
{
  "責務": { "selectedPairs": "選んだ参加者どうしの組で、指定の持ち時間に合う集計だけを返す" },
  "処理": ["両方の参加者が選択に入っている組を残す", "timeKey が空でなければ、持ち時間が一致する組だけを残す"],
  "引数": { "view": "表示データ", "selectedIds": "選んだ参加者 ID の配列", "timeKey": "持ち時間のキー。空なら全部" },
  "戻り値": { "pairs": "残した組の配列" },
  "副作用": [],
  "エラー": {}
}
*/
function selectedPairs(view, selectedIds, timeKey) {
  const set = new Set(selectedIds);
  return view.pairs.filter((p) => set.has(p.a) && set.has(p.b) && (timeKey === "" || p.time === timeKey));
}

/*
{
  "責務": { "buildStandings": "選んだ参加者どうしの対局から順位表の行を作る" },
  "処理": ["各参加者について、選択内の相手との組を集計する", "対局数 0 の参加者は末尾にする", "勝率の高い順、対局数の多い順、ID の昇順に並べる"],
  "引数": { "view": "表示データ", "selectedIds": "選んだ参加者 ID の配列", "timeKey": "持ち時間のキー。空なら全部" },
  "戻り値": { "rows": "id と tally の項目を持つ行の配列" },
  "副作用": [],
  "エラー": {}
}
*/
function buildStandings(view, selectedIds, timeKey) {
  const pairs = selectedPairs(view, selectedIds, timeKey);
  const rows = selectedIds.map((id) => {
    const sides = pairs.filter((p) => p.a === id || p.b === id).map((p) => orientPair(p, id));
    return { id, ...tally(sides) };
  });
  rows.sort((x, y) => {
    if ((x.games === 0) !== (y.games === 0)) return x.games === 0 ? 1 : -1;
    if (x.winRate !== y.winRate) return (y.winRate || 0) - (x.winRate || 0);
    if (x.games !== y.games) return y.games - x.games;
    return x.id < y.id ? -1 : x.id > y.id ? 1 : 0;
  });
  return { rows };
}

/*
{
  "責務": { "buildMatrix": "選んだ参加者どうしの総当たりの表（行から見た相手の成績）を作る" },
  "処理": ["行と列の全組み合わせについて、組の集計を取り出す", "同じ参加者（対角）は null にする", "各セルに勝ち・負け・引き分け・対局数・勝率・区間を入れる"],
  "引数": { "view": "表示データ", "selectedIds": "選んだ参加者 ID の配列", "timeKey": "持ち時間のキー。空なら全部" },
  "戻り値": { "ids": "行と列に使う ID の配列", "cells": "cells[行][列] の2次元配列（対角は null）" },
  "副作用": [],
  "エラー": {}
}
*/
function buildMatrix(view, selectedIds, timeKey) {
  const pairs = selectedPairs(view, selectedIds, timeKey);
  const cells = selectedIds.map((row) => selectedIds.map((col) => {
    if (row === col) return null;
    const sides = pairs.filter((p) => (p.a === row && p.b === col) || (p.a === col && p.b === row)).map((p) => orientPair(p, row));
    return tally(sides);
  }));
  return { ids: selectedIds.slice(), cells };
}

/*
{
  "責務": { "buildDetail": "1人の参加者について、相手ごと・持ち時間ごとの内訳を作る" },
  "処理": ["全相手の組から、持ち時間の指定に合うものを集計する", "相手ごとの成績を対局数の多い順に並べる", "持ち時間ごとの成績を別に集計する（指定の持ち時間は無視する）"],
  "引数": { "view": "表示データ", "id": "参加者 ID", "timeKey": "持ち時間のキー。空なら全部" },
  "戻り値": { "total": "全体の tally", "opponents": "相手ごとの行の配列", "timeSplit": "持ち時間ごとの行の配列" },
  "副作用": [],
  "エラー": {}
}
*/
function buildDetail(view, id, timeKey) {
  const involved = view.pairs.filter((p) => p.a === id || p.b === id);
  const scoped = involved.filter((p) => timeKey === "" || p.time === timeKey);
  const sides = scoped.map((p) => orientPair(p, id));
  const byOpp = new Map();
  for (const s of sides) {
    if (!byOpp.has(s.opp)) byOpp.set(s.opp, []);
    byOpp.get(s.opp).push(s);
  }
  const opponents = [...byOpp.entries()].map(([opp, list]) => ({ opp, ...tally(list) }));
  opponents.sort((x, y) => (y.games - x.games) || (x.opp < y.opp ? -1 : x.opp > y.opp ? 1 : 0));
  const byTime = new Map();
  for (const p of involved) {
    if (!byTime.has(p.time)) byTime.set(p.time, []);
    byTime.get(p.time).push(orientPair(p, id));
  }
  const timeSplit = [...byTime.entries()].map(([time, list]) => ({ time, ...tally(list) }));
  timeSplit.sort((x, y) => (x.time < y.time ? -1 : x.time > y.time ? 1 : 0));
  return { total: tally(sides), opponents, timeSplit };
}

const LeagueLogic = { LOW_SAMPLE_GAMES, Z_95, orientPair, wilsonInterval, tally, selectedPairs, buildStandings, buildMatrix, buildDetail };
if (typeof module !== "undefined" && module.exports) {
  module.exports = LeagueLogic;
}
