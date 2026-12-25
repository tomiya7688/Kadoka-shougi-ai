// 将棋打ちのJS（#412）の v0 評価器。純粋な ECMAScript モジュールで、ブラウザと Node のどちらでも動く。
// 外部依存・Node 専用 API・WASM を使わない。設計: doc/ai/SHOGI_UCHI_JS_V0.md

// 先手と後手を表す定数。評価値は常に先手から見た値。
export const BLACK = 0;
export const WHITE = 1;
// 盤の升数（9x9）。
export const SQUARE_COUNT = 81;
// 持駒の基本駒種の数（歩・香・桂・銀・金・角・飛）。
export const HAND_KIND_COUNT = 7;
// 1 枚の持駒の上限。
export const HAND_MAX = 18;

// 駒種（1〜14）から基本駒種（1〜8）への対応。成駒は元の駒に戻す。
const KIND_TO_BASE = Int8Array.from([0, 1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 6, 7]);
// 基本駒種から成駒の駒種への対応。成れない駒（金・玉）は 0。
const PROMOTED_KIND = Int8Array.from([0, 9, 10, 11, 12, 0, 13, 14, 0]);

// 駒種ごとの価値（100 = 歩）。仮の値（#412）。
const PIECE_VALUE = Int16Array.from([0, 100, 300, 350, 500, 600, 800, 1000, 0, 600, 600, 600, 600, 1000, 1200]);
// 基本駒種ごとの持駒の価値。仮の値（#412）。
const HAND_VALUE = Int16Array.from([0, 90, 280, 320, 460, 560, 760, 940]);
// 駒種ごとの前進の重み。仮の値（#412）。
const ADVANCE_WEIGHT = Int16Array.from([0, 3, 2, 1, 1, 1, 1, 1, 0, 2, 1, 1, 1, 1, 1]);
// 駒種ごとの中央の重み。仮の値（#412）。
const CENTER_WEIGHT = Int16Array.from([0, 1, 0, 1, 1, 1, 2, 0, 0, 1, 0, 0, 0, 2, 0]);
// 玉の周囲の敵駒の危険度（駒種ごと）。仮の値（#412）。
const KING_RING_WEIGHT = Int16Array.from([0, 0, 1, 1, 2, 1, 3, 3, 0, 1, 1, 1, 1, 3, 3]);
// 玉周辺の危険度 1 単位の点数。仮の値（#412）。
const KING_RING_UNIT = 20;

/*
{
  "責務": { "buildPst": "駒種と先手から見た升ごとの PST（piece-square 値）を1度だけ作る" },
  "処理": ["駒種ごとに81升を走査する", "段の前進度と筋の中央度を重みで合成する", "Int16Array に詰める"],
  "引数": {},
  "戻り値": { "table": "駒種×81升の Int16Array。添字は kind * 81 + 位置" },
  "補足": ["位置は先手から見た升番号。後手の駒は 80 − sq で引く（点対称）"]
}
*/
function buildPst() {
  const table = new Int16Array(15 * SQUARE_COUNT);
  for (let kind = 1; kind <= 14; kind++) {
    for (let idx = 0; idx < SQUARE_COUNT; idx++) {
      // 段 0 が先手から見て最も前。前進度は 8 − 段
      const rank = Math.floor(idx / 9);
      const file = idx % 9;
      const advance = 8 - rank;
      // 中央（5筋）からの近さ。0 から 4
      const centrality = 4 - Math.abs(file - 4);
      table[kind * SQUARE_COUNT + idx] = ADVANCE_WEIGHT[kind] * advance + CENTER_WEIGHT[kind] * centrality;
    }
  }
  return table;
}

// 駒種と位置ごとの PST。仮の値（#412）。
const PST = buildPst();

/*
{
  "責務": { "MODEL": "公開する評価器の重みの artifact（version と scale を含む）" },
  "フィールド": {
    "version": "artifact の版",
    "scale": "100 = 歩",
    "pieceValue": "駒種の価値",
    "handValue": "基本駒種の持駒の価値",
    "pst": "駒種×位置の PST",
    "kingRingWeight": "玉周辺の危険度（駒種ごと）",
    "kingRingUnit": "危険度1単位の点数"
  },
  "補足": ["値は v0 の仮の値（#412）。確定は league 対局の測定による（doc/ai/SHOGI_UCHI_JS_V0.md）"]
}
*/
export const MODEL = Object.freeze({
  version: 1,
  scale: 100,
  pieceValue: PIECE_VALUE,
  handValue: HAND_VALUE,
  pst: PST,
  kingRingWeight: KING_RING_WEIGHT,
  kingRingUnit: KING_RING_UNIT,
});

/*
{
  "責務": { "sideOf": "駒コードの持ち主（BLACK か WHITE）を返す" },
  "引数": { "code": "駒コード（正は先手、負は後手）" },
  "戻り値": { "side": "BLACK か WHITE" }
}
*/
function sideOf(code) {
  return code > 0 ? BLACK : WHITE;
}

/*
{
  "責務": { "signOf": "陣営の符号（先手は +1、後手は −1）を返す" },
  "引数": { "side": "BLACK か WHITE" },
  "戻り値": { "sign": "+1 か −1" }
}
*/
function signOf(side) {
  return side === BLACK ? 1 : -1;
}

/*
{
  "責務": { "signed": "陣営と駒種から駒コードを作る" },
  "引数": { "side": "BLACK か WHITE", "kind": "駒種（1〜14）" },
  "戻り値": { "code": "駒コード（先手は正、後手は負）" }
}
*/
function signed(side, kind) {
  return side === BLACK ? kind : -kind;
}

/*
{
  "責務": { "assertSquare": "升番号が盤内（0〜80 の整数）であることを確かめる" },
  "処理": ["整数かつ 0〜80 の範囲か調べる", "外れていれば例外にする"],
  "引数": { "sq": "升番号" },
  "戻り値": [],
  "エラー": { "不正な手": "升番号が盤外、または整数でない" }
}
*/
function assertSquare(sq) {
  if (!Number.isInteger(sq) || sq < 0 || sq >= SQUARE_COUNT) {
    throw new Error("不正な手: 升番号が盤外です");
  }
}

/*
{
  "責務": { "assertSide": "陣営が BLACK か WHITE であることを確かめる" },
  "処理": ["0 か 1 の整数か調べる", "外れていれば例外にする"],
  "引数": { "side": "陣営の値" },
  "戻り値": [],
  "エラー": { "不正な手": "陣営が 0・1 以外" }
}
*/
function assertSide(side) {
  if (side !== BLACK && side !== WHITE) {
    throw new Error("不正な手: 陣営の値が不正です");
  }
}

/*
{
  "責務": { "boardTerm": "1升の駒の material と PST の寄与（先手から見た値）を返す" },
  "処理": ["駒種と持ち主を取り出す", "後手の駒は 80 − sq で PST を引く", "価値と PST の和に符号を掛ける"],
  "引数": { "sq": "升番号（0〜80）", "code": "駒コード（0 以外）" },
  "戻り値": { "value": "先手から見た寄与の点数" }
}
*/
function boardTerm(sq, code) {
  const kind = code > 0 ? code : -code;
  const side = sideOf(code);
  // 後手の駒は盤を 180 度回転した位置で PST を引く
  const idx = side === BLACK ? sq : SQUARE_COUNT - 1 - sq;
  return signOf(side) * (PIECE_VALUE[kind] + PST[kind * SQUARE_COUNT + idx]);
}

/*
{
  "責務": { "ringDanger": "玉の周囲8マスにある、玉と反対の陣営の駒の危険度の和を返す" },
  "処理": ["玉の位置が無ければ 0 を返す", "玉の周囲8升を読む", "玉と反対の陣営の駒の重みを足す", "1単位の点数を掛ける"],
  "引数": {
    "pieceAt": "81升の駒コード（Int8Array(81)）",
    "kingSq": "玉の升番号（無ければ −1）",
    "kingSide": "玉の陣営（BLACK か WHITE）"
  },
  "戻り値": { "danger": "危険度の点数（0 以上）" }
}
*/
function ringDanger(pieceAt, kingSq, kingSide) {
  if (kingSq < 0) {
    return 0;
  }
  const rank = Math.floor(kingSq / 9);
  const file = kingSq % 9;
  let weight = 0;
  for (let dr = -1; dr <= 1; dr++) {
    for (let df = -1; df <= 1; df++) {
      if (dr === 0 && df === 0) {
        continue;
      }
      const nr = rank + dr;
      const nf = file + df;
      if (nr < 0 || nr > 8 || nf < 0 || nf > 8) {
        continue;
      }
      const code = pieceAt[nr * 9 + nf];
      // 玉と同じ陣営の駒は危険ではない
      if (code !== 0 && sideOf(code) !== kingSide) {
        weight += KING_RING_WEIGHT[code > 0 ? code : -code];
      }
    }
  }
  return weight * KING_RING_UNIT;
}

/*
{
  "責務": { "kingLocalTerm": "玉周辺の危険度の差（先手から見た値）を返す" },
  "処理": ["後手玉の周囲の先手の駒を後手に不利な加点として求める", "先手玉の周囲の後手の駒を先手に不利な減点として求める", "両者の差を返す"],
  "引数": {
    "pieceAt": "81升の駒コード",
    "kingSquare": "先手玉と後手玉の升番号（Int8Array(2)、無ければ −1）"
  },
  "戻り値": { "value": "先手から見た玉周辺の点数" }
}
*/
function kingLocalTerm(pieceAt, kingSquare) {
  // 後手玉の周囲にいる先手の駒は先手に有利
  const whiteKingDanger = ringDanger(pieceAt, kingSquare[WHITE], WHITE);
  // 先手玉の周囲にいる後手の駒は後手に有利
  const blackKingDanger = ringDanger(pieceAt, kingSquare[BLACK], BLACK);
  return whiteKingDanger - blackKingDanger;
}

/*
{
  "責務": { "findKings": "盤面を走査して先手玉と後手玉の升番号を探す" },
  "処理": ["81升を順に読む", "玉（駒種 8）の升番号を陣営ごとに記録する"],
  "引数": { "pieceAt": "81升の駒コード" },
  "戻り値": { "kingSquare": "Int8Array(2)。先手玉、後手玉の順。無ければ −1" }
}
*/
function findKings(pieceAt) {
  const kingSquare = new Int8Array([-1, -1]);
  for (let sq = 0; sq < SQUARE_COUNT; sq++) {
    const code = pieceAt[sq];
    if (code === 8 || code === -8) {
      kingSquare[sideOf(code)] = sq;
    }
  }
  return kingSquare;
}

/*
{
  "責務": { "fullEvaluate": "盤面と持駒から評価値を全計算する（増分の検査と初期化に使う）" },
  "処理": ["81升の material と PST を足す", "持駒を陣営ごとに足す", "玉の周囲の項を足す"],
  "引数": {
    "pieceAt": "81升の駒コード（Int8Array(81)）",
    "hands": "持駒の枚数（Uint8Array(14)。添字は side * 7 + 基本駒種 − 1）"
  },
  "戻り値": { "score": "先手から見た評価値（整数）" },
  "補足": ["増分の経路とは別の実装。増分との一致を検査で確かめる"]
}
*/
export function fullEvaluate(pieceAt, hands) {
  let score = 0;
  for (let sq = 0; sq < SQUARE_COUNT; sq++) {
    if (pieceAt[sq] !== 0) {
      score += boardTerm(sq, pieceAt[sq]);
    }
  }
  for (let side = BLACK; side <= WHITE; side++) {
    for (let base = 1; base <= HAND_KIND_COUNT; base++) {
      score += signOf(side) * hands[side * HAND_KIND_COUNT + base - 1] * HAND_VALUE[base];
    }
  }
  score += kingLocalTerm(pieceAt, findKings(pieceAt));
  return score;
}

/*
{
  "責務": { "boardMove": "盤上の手のオブジェクトを作る" },
  "引数": {
    "from": "移動元の升番号",
    "to": "移動先の升番号",
    "promote": "成るなら true（省略時は false）"
  },
  "戻り値": { "move": "{kind:'board', from, to, promote}" }
}
*/
export function boardMove(from, to, promote = false) {
  return { kind: "board", from, to, promote };
}

/*
{
  "責務": { "dropMove": "駒打ちのオブジェクトを作る" },
  "引数": {
    "side": "BLACK か WHITE",
    "base": "基本駒種（1〜7）",
    "to": "打つ升番号"
  },
  "戻り値": { "move": "{kind:'drop', side, base, to}" }
}
*/
export function dropMove(side, base, to) {
  return { kind: "drop", side, base, to };
}

/*
{
  "責務": { "ShogiUchiEvaluator": "盤面と持駒を持ち、着手の適用と取り消しで評価値を増分更新する v0 の評価器" },
  "フィールド": {
    "pieceAt": "81升の駒コード（Int8Array(81)）",
    "hands": "持駒の枚数（Uint8Array(14)。添字は side * 7 + 基本駒種 − 1）",
    "kingSquare": "先手玉と後手玉の升番号（Int8Array(2)、無ければ −1）",
    "boardScore": "盤上の material と PST の和（先手から見た値）",
    "handScore": "持駒の和（先手から見た値）"
  },
  "処理": ["盤面と持駒を複製して保持する", "駒の出入りごとに盤上の和を差分更新する", "持駒の増減ごとに持駒の和を差分更新する", "評価時は玉周辺の項を局所に読み直す"],
  "補足": ["合法性は見ない。手の妥当性は適用時の最小限の検査だけ行う", "評価値は常に先手から見た値"]
}
*/
export class ShogiUchiEvaluator {
  /*
  {
    "責務": { "constructor": "盤面と持駒を複製し、初期の評価値を全計算で求める" },
    "処理": ["長さを検査して複製する", "駒コードと持駒の範囲を検査する", "玉の位置と盤上・持駒の和を求める"],
    "引数": {
      "pieceAt": "81升の駒コード",
      "hands": "14要素の持駒の枚数"
    },
    "戻り値": { "evaluator": "生成した評価器" },
    "エラー": {
      "長さ違い": "pieceAt が 81、hands が 14 でない",
      "範囲外": "駒コードや持駒の枚数が範囲外",
      "玉の二重": "同じ陣営の玉が2枚以上ある"
    }
  }
  */
  constructor(pieceAt, hands) {
    if (pieceAt.length !== SQUARE_COUNT || hands.length !== 2 * HAND_KIND_COUNT) {
      throw new Error("盤面は81、持駒は14の長さが必要です");
    }
    this.pieceAt = Int8Array.from(pieceAt);
    this.hands = Uint8Array.from(hands);
    // 陣営ごとの玉の数（先手、後手の順）
    const kingCount = [0, 0];
    for (let sq = 0; sq < SQUARE_COUNT; sq++) {
      const code = this.pieceAt[sq];
      if (code < -14 || code > 14) {
        throw new Error("駒コードが範囲外です");
      }
      if (code === 8 || code === -8) {
        kingCount[sideOf(code)] += 1;
        if (kingCount[sideOf(code)] > 1) {
          throw new Error("玉は各陣営に1枚だけです");
        }
      }
    }
    for (let i = 0; i < this.hands.length; i++) {
      if (this.hands[i] > HAND_MAX) {
        throw new Error("持駒の枚数が上限を超えています");
      }
    }
    this.kingSquare = findKings(this.pieceAt);
    this.boardScore = 0;
    for (let sq = 0; sq < SQUARE_COUNT; sq++) {
      if (this.pieceAt[sq] !== 0) {
        this.boardScore += boardTerm(sq, this.pieceAt[sq]);
      }
    }
    this.handScore = 0;
    for (let side = BLACK; side <= WHITE; side++) {
      for (let base = 1; base <= HAND_KIND_COUNT; base++) {
        this.handScore += signOf(side) * this.hands[side * HAND_KIND_COUNT + base - 1] * HAND_VALUE[base];
      }
    }
  }

  /*
  {
    "責務": { "evaluate": "現在の盤面の評価値（先手から見た値）を返す" },
    "処理": ["盤上と持駒の増分の和を読む", "玉周辺の項を局所に読み直して足す"],
    "引数": {},
    "戻り値": { "score": "先手から見た評価値（整数）" }
  }
  */
  evaluate() {
    return this.boardScore + this.handScore + kingLocalTerm(this.pieceAt, this.kingSquare);
  }

  /*
  {
    "責務": { "evaluateFor": "指定した陣営から見た評価値を返す" },
    "処理": ["先手なら evaluate をそのまま返す", "後手なら符号を反転して返す"],
    "引数": { "side": "BLACK か WHITE" },
    "戻り値": { "score": "指定した陣営から見た評価値（整数）" }
  }
  */
  evaluateFor(side) {
    return side === BLACK ? this.evaluate() : -this.evaluate();
  }

  /*
  {
    "責務": { "fullRecompute": "盤面と持駒から評価値を全計算する（増分との一致の検査用）" },
    "処理": ["fullEvaluate に現在の盤面と持駒を渡す"],
    "引数": {},
    "戻り値": { "score": "先手から見た評価値（全計算）" }
  }
  */
  fullRecompute() {
    return fullEvaluate(this.pieceAt, this.hands);
  }

  /*
  {
    "責務": { "applyMove": "着手を適用し、取り消しに使う記録を返す" },
    "処理": ["駒打ちなら applyDrop に渡す", "盤上の手なら applyBoardMove に渡す"],
    "引数": { "move": "盤上の手 {kind:'board', from, to, promote} か駒打ち {kind:'drop', side, base, to}" },
    "戻り値": { "record": "undoMove に渡す記録（盤上の手は from/to/piece/captured/side、駒打ちは side/base/to を持つ）" },
    "副作用": { "盤面・持駒・玉の位置・評価値の和": "着手の分だけ変える" },
    "エラー": { "不正な手": "applyBoardMove と applyDrop の条件を参照" }
  }
  */
  applyMove(move) {
    if (move.kind === "drop") {
      return this.applyDrop(move);
    }
    return this.applyBoardMove(move);
  }

  /*
  {
    "責務": { "applyBoardMove": "盤上の手を適用する" },
    "処理": ["移動元の駒と持ち主を取る", "移動先の味方の駒と玉を拒否する", "成りを決める", "移動元を空にし移動先へ置く", "取った駒を持駒にする"],
    "引数": { "move": "盤上の手 {kind:'board', from, to, promote}" },
    "戻り値": { "record": "取り消しの記録 {kind:'board', from, to, piece, captured, side}" },
    "副作用": { "盤面と持駒": "移動と取り駒で変える" },
    "エラー": {
      "不正な手": "升が盤外、移動元が空、味方の駒の上へ動く、玉を取る、成れない駒を成る、取った駒の持駒が上限を超える"
    },
    "補足": ["拒否する手は、盤面と持駒を1つも変えない（すべての検査を変更の前に行う）"]
  }
  */
  applyBoardMove(move) {
    const { from, to } = move;
    assertSquare(from);
    assertSquare(to);
    const piece = this.pieceAt[from];
    if (piece === 0) {
      throw new Error("不正な手: 移動元に駒がありません");
    }
    const side = sideOf(piece);
    const captured = this.pieceAt[to];
    if (captured !== 0) {
      if (sideOf(captured) === side) {
        throw new Error("不正な手: 味方の駒の上へ動けません");
      }
      if (Math.abs(captured) === 8) {
        throw new Error("不正な手: 玉は取れません");
      }
    }
    let newKind = Math.abs(piece);
    if (move.promote) {
      // 成れるのは成っていない歩・香・桂・銀・角・飛だけ（金・玉・成駒は不可）
      const promoted = PROMOTED_KIND[KIND_TO_BASE[newKind]];
      if (newKind >= 9 || promoted === 0) {
        throw new Error("不正な手: 成れない駒です");
      }
      newKind = promoted;
    }
    // 取った駒を持駒に足す前に上限を確かめる（変更の後で失敗すると盤面が壊れるため）
    if (captured !== 0) {
      const handIdx = side * HAND_KIND_COUNT + KIND_TO_BASE[Math.abs(captured)] - 1;
      if (this.hands[handIdx] >= HAND_MAX) {
        throw new Error("不正な手: 持駒の枚数が上限を超えます");
      }
    }
    // 移動元を空にしてから移動先へ置く。取った駒は setSquare が盤上の和から引く
    this.setSquare(from, 0);
    this.setSquare(to, signed(side, newKind));
    if (captured !== 0) {
      this.handAdd(side, KIND_TO_BASE[Math.abs(captured)], 1);
    }
    return { kind: "board", from, to, piece, captured, side };
  }

  /*
  {
    "責務": { "applyDrop": "持駒を盤上へ打つ" },
    "処理": ["基本駒種の範囲と空き升を検査する", "持駒を1枚減らす", "盤上へ置く"],
    "引数": { "move": "駒打ち {kind:'drop', side, base, to}" },
    "戻り値": { "record": "取り消しの記録 {kind:'drop', side, base, to}" },
    "副作用": { "盤面と持駒": "打った分だけ変える" },
    "エラー": {
      "不正な手": "陣営が不正、升が盤外、基本駒種が範囲外、空でない升、持駒が無い"
    }
  }
  */
  applyDrop(move) {
    const { side, base, to } = move;
    assertSide(side);
    assertSquare(to);
    if (!Number.isInteger(base) || base < 1 || base > HAND_KIND_COUNT) {
      throw new Error("不正な手: 打てない駒種です");
    }
    if (this.pieceAt[to] !== 0) {
      throw new Error("不正な手: 空でない升へは打てません");
    }
    if (this.hands[side * HAND_KIND_COUNT + base - 1] === 0) {
      throw new Error("不正な手: 持駒がありません");
    }
    this.handAdd(side, base, -1);
    this.setSquare(to, signed(side, base));
    return { kind: "drop", side, base, to };
  }

  /*
  {
    "責務": { "undoMove": "適用した着手を取り消し、盤面と持駒と評価値を元に戻す" },
    "処理": ["記録が駒打ちなら、置いた駒を空にして持駒へ戻す", "盤上の手なら、取った駒を持駒から戻す", "移動先と移動元を元に戻す"],
    "引数": { "record": "applyMove が返した記録" },
    "戻り値": [],
    "副作用": { "盤面・持駒・玉の位置・評価値の和": "着手の分だけ元に戻す" }
  }
  */
  undoMove(record) {
    if (record.kind === "drop") {
      this.setSquare(record.to, 0);
      this.handAdd(record.side, record.base, 1);
      return;
    }
    if (record.captured !== 0) {
      this.handAdd(record.side, KIND_TO_BASE[Math.abs(record.captured)], -1);
    }
    this.setSquare(record.to, record.captured);
    this.setSquare(record.from, record.piece);
  }

  /*
  {
    "責務": { "setSquare": "1升の駒を置き換え、盤上の和と玉の位置を更新する" },
    "処理": ["旧い駒の寄与を盤上の和から引く", "玉なら位置を外す", "玉の二重を拒否する", "新しい駒を置いて寄与を足す", "玉なら位置を記録する"],
    "引数": {
      "sq": "升番号（0〜80）",
      "code": "新しい駒コード（0 は空）"
    },
    "戻り値": [],
    "副作用": { "pieceAt・boardScore・kingSquare": "升の内容に合わせて変える" },
    "エラー": {
      "不正な手": "同じ陣営に玉が既にあるのに別の升へ玉を置こうとした"
    }
  }
  */
  setSquare(sq, code) {
    const old = this.pieceAt[sq];
    if (old !== 0) {
      this.boardScore -= boardTerm(sq, old);
      if (Math.abs(old) === 8) {
        this.kingSquare[sideOf(old)] = -1;
      }
    }
    if (code !== 0 && Math.abs(code) === 8) {
      if (this.kingSquare[sideOf(code)] >= 0) {
        throw new Error("不正な手: 同じ陣営の玉は1枚だけです");
      }
    }
    this.pieceAt[sq] = code;
    if (code !== 0) {
      this.boardScore += boardTerm(sq, code);
      if (Math.abs(code) === 8) {
        this.kingSquare[sideOf(code)] = sq;
      }
    }
  }

  /*
  {
    "責務": { "handAdd": "持駒の枚数を増減し、持駒の和を差分更新する" },
    "処理": ["結果の枚数が 0 から上限の範囲か検査する", "枚数を書き換える", "持駒の和を差分で更新する"],
    "引数": {
      "side": "BLACK か WHITE",
      "base": "基本駒種（1〜7）",
      "delta": "増減（+1 か −1）"
    },
    "戻り値": [],
    "副作用": { "hands・handScore": "枚数と持駒の和を変える" },
    "エラー": {
      "不正な手": "結果が 0 未満または HAND_MAX を超える"
    }
  }
  */
  handAdd(side, base, delta) {
    const idx = side * HAND_KIND_COUNT + base - 1;
    const next = this.hands[idx] + delta;
    if (next < 0 || next > HAND_MAX) {
      throw new Error("不正な手: 持駒の枚数が範囲外です");
    }
    this.hands[idx] = next;
    this.handScore += signOf(side) * delta * HAND_VALUE[base];
  }
}
