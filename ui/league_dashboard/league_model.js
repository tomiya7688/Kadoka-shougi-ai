// リーグ結果の集計・順位・相性表を計算する純粋な関数群（Issue #323）。
// 画面（app.js）から独立しており、入力の契約 JSON（kadoka.league_view v1）だけを読みます。
// 対局の実行・Rating の更新・結果の保存は行いません。
"use strict";

const LEAGUE_VIEW_SCHEMA = "kadoka.league_view";
const LEAGUE_VIEW_SCHEMA_VERSION = 1;
// 以下3つは Issue #323 の仮の値です。確定は #323 の統計設計で行います。
const MIN_GAMES_FOR_RANKING = 30; // #323 仮: 少数局の勝率を確定扱いしない下限の局数
const WILSON_Z = 1.96; // #323 仮: 勝率の区間（Wilson、95%）の z 値
const REGRESSION_WIN_RATE = 0.5; // #323 仮: 前の版に対してこの勝率未満なら回帰の疑いとする

const PARTICIPANT_KINDS = ["official", "pure", "custom", "checkpoint"];
const GAME_RESULTS = ["win_sente", "win_gote", "draw", "incomplete"];

// {
//   "責務": { "validateLeagueView": "契約 JSON kadoka.league_view v1 の形と参照の整合を検査する" },
//   "処理": ["schema と schema_version を見る", "participant_id の空と重複を拒否する", "kind と Rating・RD の型を見る", "対局の先後の ID が参加者にあるか、自己対局でないか、result の値を見る"],
//   "引数": { "view": "パース済みの契約 JSON オブジェクト" },
//   "戻り値": { "errors": "日本語のエラー文の配列。空なら正常" },
//   "副作用": [],
//   "エラー": { "不正な入力": "例外は送出せず、errors に積む" }
// }
function validateLeagueView(view) {
  const errors = [];
  if (view === null || typeof view !== "object") {
    return ["契約 JSON がオブジェクトではありません。"];
  }
  if (view.schema !== LEAGUE_VIEW_SCHEMA || view.schema_version !== LEAGUE_VIEW_SCHEMA_VERSION) {
    errors.push("schema は " + LEAGUE_VIEW_SCHEMA + "、schema_version は " + LEAGUE_VIEW_SCHEMA_VERSION + " である必要があります。");
  }
  if (!Array.isArray(view.participants) || !Array.isArray(view.games)) {
    errors.push("participants と games は配列である必要があります。");
    return errors;
  }
  const ids = new Set();
  for (const p of view.participants) {
    if (typeof p.participant_id !== "string" || p.participant_id === "") {
      errors.push("participant_id は空でない文字列である必要があります。");
      continue;
    }
    if (ids.has(p.participant_id)) errors.push("participant_id が重複しています: " + p.participant_id);
    ids.add(p.participant_id);
    if (typeof p.ai_id !== "string" || p.ai_id === "") errors.push("ai_id が不正です: " + p.participant_id);
    if (!PARTICIPANT_KINDS.includes(p.kind)) errors.push("kind が不正です: " + p.participant_id);
    if (p.rating !== null && p.rating !== undefined && typeof p.rating !== "number") {
      errors.push("rating は数値か null です: " + p.participant_id);
    }
    if (p.rd !== null && p.rd !== undefined && typeof p.rd !== "number") {
      errors.push("rd は数値か null です: " + p.participant_id);
    }
  }
  for (const g of view.games) {
    if (!ids.has(g.sente) || !ids.has(g.gote)) {
      errors.push("対局 " + g.match_id + " に未知の参加者がいます。");
      continue;
    }
    if (g.sente === g.gote) errors.push("対局 " + g.match_id + " は自己対局です。");
    if (!GAME_RESULTS.includes(g.result)) errors.push("対局 " + g.match_id + " の result が不正です。");
  }
  return errors;
}

// {
//   "責務": { "recordFrom": "勝ち・負け・引き分けの件数から局数と勝率を作る" },
//   "処理": ["局数を勝ち・負け・引き分けの合計にする", "勝率は (勝ち + 0.5 × 引き分け) ÷ 局数 にする", "局数が0なら勝率は null"],
//   "引数": { "counts": "{wins, losses, draws} の件数" },
//   "戻り値": { "record": "{wins, losses, draws, games, winRate}" },
//   "副作用": [],
//   "エラー": {}
// }
function recordFrom(counts) {
  const games = counts.wins + counts.losses + counts.draws;
  const winRate = games === 0 ? null : (counts.wins + 0.5 * counts.draws) / games;
  return { wins: counts.wins, losses: counts.losses, draws: counts.draws, games: games, winRate: winRate };
}

// {
//   "責務": { "wilsonInterval": "勝率の Wilson 区間（簡易の信頼区間）を求める" },
//   "処理": ["局数が0なら null を返す", "勝率 p と局数 n から Wilson の中心と幅を求める", "区間を 0 から 1 に収める"],
//   "引数": { "winRate": "勝率（0〜1）", "games": "完了局数" },
//   "戻り値": { "interval": "[下限, 上限] または null" },
//   "副作用": [],
//   "エラー": {}
// }
function wilsonInterval(winRate, games) {
  if (winRate === null || games === 0) return null;
  const z2 = WILSON_Z * WILSON_Z;
  const denom = 1 + z2 / games;
  const center = (winRate + z2 / (2 * games)) / denom;
  const half = (WILSON_Z * Math.sqrt((winRate * (1 - winRate)) / games + z2 / (4 * games * games))) / denom;
  return [Math.max(0, center - half), Math.min(1, center + half)];
}

// {
//   "責務": { "tallyParticipants": "参加者ごとの先後別の成績を対局結果から数える" },
//   "処理": ["incomplete は勝率と局数に入れず、件数だけ数える", "先手・後手それぞれの局数と勝ち数を数える"],
//   "引数": { "view": "検査済みの契約 JSON" },
//   "戻り値": { "tally": "participant_id をキーとする Map（wins, losses, draws, senteGames, senteWins, goteGames, goteWins, incomplete）" },
//   "副作用": [],
//   "エラー": {}
// }
function tallyParticipants(view) {
  const tally = new Map();
  for (const p of view.participants) {
    tally.set(p.participant_id, { wins: 0, losses: 0, draws: 0, senteGames: 0, senteWins: 0, goteGames: 0, goteWins: 0, incomplete: 0 });
  }
  for (const g of view.games) {
    const s = tally.get(g.sente);
    const o = tally.get(g.gote);
    if (g.result === "incomplete") {
      s.incomplete += 1;
      o.incomplete += 1;
      continue;
    }
    s.senteGames += 1;
    o.goteGames += 1;
    if (g.result === "win_sente") {
      s.wins += 1;
      s.senteWins += 1;
      o.losses += 1;
    } else if (g.result === "win_gote") {
      o.wins += 1;
      o.goteWins += 1;
      s.losses += 1;
    } else {
      s.draws += 1;
      o.draws += 1;
    }
  }
  return tally;
}

// {
//   "責務": { "buildPairTable": "グループごとの対戦成績を、行のグループから見た件数で作る" },
//   "処理": ["incomplete を除く", "keyOf で先手と後手のグループを決める", "同じグループ同士の対局は除く（AI 名単位の表で同じ AI の対局を数えないため）", "両方向のキーに件数を積む"],
//   "引数": { "view": "検査済みの契約 JSON", "keyOf": "participant_id からグループのキーを返す関数" },
//   "戻り値": { "pairs": "キー『行のグループ』+ NUL + 『列のグループ』をキーとする Map（wins, losses, draws）" },
//   "副作用": [],
//   "エラー": {}
// }
function buildPairTable(view, keyOf) {
  const pairs = new Map();
  const bump = (row, col, field) => {
    const key = row + "\u0000" + col;
    if (!pairs.has(key)) pairs.set(key, { wins: 0, losses: 0, draws: 0 });
    pairs.get(key)[field] += 1;
  };
  for (const g of view.games) {
    if (g.result === "incomplete") continue;
    const s = keyOf(g.sente);
    const o = keyOf(g.gote);
    if (s === o) continue;
    if (g.result === "win_sente") {
      bump(s, o, "wins");
      bump(o, s, "losses");
    } else if (g.result === "win_gote") {
      bump(o, s, "wins");
      bump(s, o, "losses");
    } else {
      bump(s, o, "draws");
      bump(o, s, "draws");
    }
  }
  return pairs;
}

// {
//   "責務": { "pairRecord": "pairTable から、行のグループの列のグループに対する成績を取り出す" },
//   "処理": ["キーで件数を引く", "無ければ件数0の成績にする"],
//   "引数": { "pairs": "buildPairTable の戻り値", "row": "行のキー", "col": "列のキー" },
//   "戻り値": { "record": "recordFrom の戻り値" },
//   "副作用": [],
//   "エラー": {}
// }
function pairRecord(pairs, row, col) {
  const counts = pairs.get(row + "\u0000" + col) || { wins: 0, losses: 0, draws: 0 };
  return recordFrom(counts);
}

// {
//   "責務": { "findPreviousVersion": "同じ AI の、版の番号が一つ前の参加者を探す" },
//   "処理": ["版の番号が無い参加者は null", "同じ ai_id で版の番号が自分より小さいものの中で最大のものを返す"],
//   "引数": { "participant": "対象の参加者", "participants": "全参加者の配列" },
//   "戻り値": { "previous": "前の版の参加者、無ければ null" },
//   "副作用": [],
//   "エラー": {}
// }
function findPreviousVersion(participant, participants) {
  if (typeof participant.version !== "number") return null;
  let previous = null;
  for (const q of participants) {
    if (q.ai_id !== participant.ai_id || typeof q.version !== "number") continue;
    if (q.version >= participant.version) continue;
    if (previous === null || q.version > previous.version) previous = q;
  }
  return previous;
}

// {
//   "責務": { "compareRanking": "既定の順位の比較関数（Rating、勝率、局数、ID の順）を返す" },
//   "処理": ["Rating の高い順。null は最後", "同じなら勝率の高い順", "次に局数の多い順", "最後に participant_id の昇順"],
//   "引数": { "a": "行", "b": "行" },
//   "戻り値": { "order": "負なら a が前" },
//   "副作用": [],
//   "エラー": {}
// }
function compareRanking(a, b) {
  const byRating = compareNullableDesc(a.rating, b.rating);
  if (byRating !== 0) return byRating;
  const byRate = compareNullableDesc(a.winRate, b.winRate);
  if (byRate !== 0) return byRate;
  if (a.games !== b.games) return b.games - a.games;
  return a.participantId < b.participantId ? -1 : a.participantId > b.participantId ? 1 : 0;
}

// {
//   "責務": { "compareNullableDesc": "降順の比較で null を常に後ろに置く" },
//   "処理": ["両方 null なら 0", "片方が null なら null の方を後ろにする", "両方あれば大きい方を前にする"],
//   "引数": { "x": "値または null", "y": "値または null" },
//   "戻り値": { "order": "負なら x が前" },
//   "副作用": [],
//   "エラー": {}
// }
function compareNullableDesc(x, y) {
  if (x === null && y === null) return 0;
  if (x === null) return 1;
  if (y === null) return -1;
  return y - x;
}

// {
//   "責務": { "buildRankingRows": "契約 JSON から順位表の行（順位・成績・版の比較・印・警告）を作る" },
//   "処理": ["参加者ごとの成績を数える", "前の版との対局、最良版との対局を求める", "少数局と回帰の疑いを判定する", "既定の順位で並べて順位を振る"],
//   "引数": { "view": "検査済みの契約 JSON" },
//   "戻り値": { "rows": "行の配列。順位表の既定の並び" },
//   "副作用": [],
//   "エラー": {}
// }
function buildRankingRows(view) {
  const tally = tallyParticipants(view);
  const pairs = buildPairTable(view, (id) => id);
  const rows = view.participants.map((p) => {
    const t = tally.get(p.participant_id);
    const total = recordFrom(t);
    const sente = t.senteGames === 0 ? null : t.senteWins / t.senteGames;
    const gote = t.goteGames === 0 ? null : t.goteWins / t.goteGames;
    const previous = findPreviousVersion(p, view.participants);
    const vsPrev = previous ? pairRecord(pairs, p.participant_id, previous.participant_id) : null;
    const best = view.participants.find((q) => q.ai_id === p.ai_id && q.is_best === true && q.participant_id !== p.participant_id);
    const vsBest = best && !p.is_best ? pairRecord(pairs, p.participant_id, best.participant_id) : null;
    const regressionSuspect = vsPrev !== null && vsPrev.games >= MIN_GAMES_FOR_RANKING && vsPrev.winRate < REGRESSION_WIN_RATE;
    return {
      rank: 0,
      participantId: p.participant_id,
      aiId: p.ai_id,
      displayName: p.display_name || p.participant_id,
      version: typeof p.version === "number" ? p.version : null,
      kind: p.kind,
      family: p.family || "",
      rating: typeof p.rating === "number" ? p.rating : null,
      rd: typeof p.rd === "number" ? p.rd : null,
      wins: total.wins,
      losses: total.losses,
      draws: total.draws,
      games: total.games,
      winRate: total.winRate,
      interval: wilsonInterval(total.winRate, total.games),
      smallSample: total.games < MIN_GAMES_FOR_RANKING,
      senteWinRate: sente,
      goteWinRate: gote,
      incomplete: t.incomplete,
      vsPrev: vsPrev && vsPrev.games > 0 ? vsPrev : null,
      vsBest: vsBest && vsBest.games > 0 ? vsBest : null,
      isLatest: p.is_latest === true,
      isBest: p.is_best === true,
      regressionSuspect: regressionSuspect,
      avgMoveMs: typeof p.avg_move_ms === "number" ? p.avg_move_ms : null,
      failures: p.failures || null,
    };
  });
  rows.sort(compareRanking);
  rows.forEach((row, index) => {
    row.rank = index + 1;
  });
  return rows;
}

// {
//   "責務": { "filterRows": "順位表の行を種別・AI の ID・最低局数で絞る" },
//   "処理": ["kind が空でなければ一致する行だけ残す", "aiId が空でなければ部分一致（大文字小文字を区別しない）で残す", "minGames 以上の局数の行だけ残す"],
//   "引数": { "rows": "buildRankingRows の戻り値", "options": "{kind, aiId, minGames}。空や未指定は絞らない" },
//   "戻り値": { "rows": "絞り込んだ行の配列（元の順位は変えない）" },
//   "副作用": [],
//   "エラー": {}
// }
function filterRows(rows, options) {
  const kind = options.kind || "";
  const aiId = (options.aiId || "").toLowerCase();
  const minGames = options.minGames || 0;
  return rows.filter((row) => {
    if (kind !== "" && row.kind !== kind) return false;
    if (aiId !== "" && !row.aiId.toLowerCase().includes(aiId)) return false;
    return row.games >= minGames;
  });
}

// {
//   "責務": { "sortRows": "順位表の行を指定の列で並べ替える（null は向きに関係なく最後）" },
//   "処理": ["列名から値を取り出す", "null を最後に置く", "数値・文字列を向きに従って比べる", "同値は順位の昇順で並べる"],
//   "引数": { "rows": "行の配列", "column": "rank / aiId / version / rating / wins / losses / draws / winRate / games / senteWinRate / goteWinRate のいずれか", "descending": "降順なら true" },
//   "戻り値": { "rows": "新しい並び順の配列（入力は変えない）" },
//   "副作用": [],
//   "エラー": { "未知の列": "rank 順のまま返す" }
// }
function sortRows(rows, column, descending) {
  const allowed = ["rank", "aiId", "version", "rating", "wins", "losses", "draws", "winRate", "games", "senteWinRate", "goteWinRate"];
  if (!allowed.includes(column)) return rows.slice().sort((a, b) => a.rank - b.rank);
  const sign = descending ? -1 : 1;
  return rows.slice().sort((a, b) => {
    const x = a[column];
    const y = b[column];
    if (x === null && y === null) return a.rank - b.rank;
    if (x === null) return 1;
    if (y === null) return -1;
    let order = 0;
    if (typeof x === "string") order = x < y ? -1 : x > y ? 1 : 0;
    else order = x - y;
    if (order !== 0) return sign * order;
    return a.rank - b.rank;
  });
}

// {
//   "責務": { "buildHeadToHead": "参加者単位または AI 名単位の相性表を作る（版の比較は aiId で絞る）" },
//   "処理": ["mode が ai なら ai_id でグループ化、それ以外は participant_id のまま", "aiId が指定されたら、その AI の参加者だけを版の番号順に並べる", "行と列の組ごとに成績を作る（対角線は null）"],
//   "引数": { "view": "検査済みの契約 JSON", "mode": "participant か ai", "aiId": "版の比較のときの AI の ID（空なら全体）" },
//   "戻り値": { "matrix": "{labels: 行列の見出し, cells: 行ごとの配列（record か null）}" },
//   "副作用": [],
//   "エラー": {}
// }
function buildHeadToHead(view, mode, aiId) {
  const byId = new Map(view.participants.map((p) => [p.participant_id, p]));
  const keyOf = mode === "ai" ? (id) => byId.get(id).ai_id : (id) => id;
  let members = view.participants.filter((p) => !aiId || p.ai_id === aiId);
  if (aiId) {
    members = members.slice().sort((a, b) => (a.version || 0) - (b.version || 0));
  }
  let labels;
  if (mode === "ai") {
    labels = Array.from(new Set(members.map((p) => p.ai_id))).sort();
  } else {
    labels = members.map((p) => p.participant_id);
  }
  const pairs = buildPairTable(view, keyOf);
  const cells = labels.map((row) =>
    labels.map((col) => (row === col ? null : pairRecord(pairs, row, col)))
  );
  return { matrix: { labels: labels, cells: cells } };
}

// 画面（app.js）と Node の検査から使う入口。ブラウザでは const LeagueModel が全体の名前になります。
const LeagueModel = {
  LEAGUE_VIEW_SCHEMA,
  LEAGUE_VIEW_SCHEMA_VERSION,
  MIN_GAMES_FOR_RANKING,
  WILSON_Z,
  REGRESSION_WIN_RATE,
  validateLeagueView,
  recordFrom,
  wilsonInterval,
  tallyParticipants,
  buildPairTable,
  pairRecord,
  findPreviousVersion,
  buildRankingRows,
  filterRows,
  sortRows,
  buildHeadToHead,
};

if (typeof module !== "undefined" && module.exports) {
  module.exports = LeagueModel;
}
