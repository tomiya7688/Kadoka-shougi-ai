// 将棋打ちのJS（#412）v0 評価器の検査。実行: node tests/shogi_uchi_js_test.mjs
// 検査: 平手の対称性、成りと取りの差分、不正な手の拒否、擬似手列での増分と全計算の一致、重みの範囲、移植性。
// 設計: doc/ai/SHOGI_UCHI_JS_V0.md

import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

const evaluatorPath = fileURLToPath(new URL("../ui/shogi_uchi_js/evaluator.mjs", import.meta.url));
const evaluatorSource = readFileSync(evaluatorPath, "utf8");
const {
  BLACK,
  WHITE,
  MODEL,
  ShogiUchiEvaluator,
  fullEvaluate,
  boardMove,
  dropMove,
} = await import(new URL("../ui/shogi_uchi_js/evaluator.mjs", import.meta.url).href);

// 擬似手列の反復回数。合法性は見ず、増分と全計算の一致だけを確かめる。
const RANDOM_STEPS = 2000;

/*
{
  "責務": { "sq": "筋と段（1筋が file 0、1段が rank 0）から升番号を作る" },
  "引数": { "file": "筋の添字（0〜8）", "rank": "段の添字（0〜8）" },
  "戻り値": { "sq": "升番号（0〜80）" }
}
*/
function sq(file, rank) {
  return rank * 9 + file;
}

/*
{
  "責務": { "emptyBoard": "空の盤面と持駒を作る" },
  "引数": {},
  "戻り値": { "pieceAt": "81要素の Int8Array", "hands": "14要素の Uint8Array" }
}
*/
function emptyBoard() {
  return { pieceAt: new Int8Array(81), hands: new Uint8Array(14) };
}

/*
{
  "責務": { "startPosition": "平手の初形の盤面と持駒を作る（先手の駒は正、後手の駒は負）" },
  "引数": {},
  "戻り値": { "pieceAt": "81要素の Int8Array", "hands": "14要素の Uint8Array" }
}
*/
function startPosition() {
  const board = emptyBoard();
  // 先手の最奥の段（9段＝rank 8）の並び。1筋から9筋へ
  const backRank = [2, 3, 4, 5, 8, 5, 4, 3, 2];
  for (let file = 0; file < 9; file++) {
    board.pieceAt[sq(file, 8)] = backRank[file];
    board.pieceAt[sq(file, 6)] = 1;
    board.pieceAt[sq(file, 0)] = -backRank[file];
    board.pieceAt[sq(file, 2)] = -1;
  }
  // 先手の飛は2八（file 1, rank 7）、角は8八（file 7, rank 7）
  board.pieceAt[sq(1, 7)] = 7;
  board.pieceAt[sq(7, 7)] = 6;
  // 後手の飛は8二（file 7, rank 1）、角は2二（file 1, rank 1）
  board.pieceAt[sq(7, 1)] = -7;
  board.pieceAt[sq(1, 1)] = -6;
  return board;
}

/*
{
  "責務": { "makeRng": "再現できる擬似乱数（mulberry32）を作る" },
  "引数": { "seed": "乱数の種（整数）" },
  "戻り値": { "next": "0以上1未満の実数を返す関数" }
}
*/
function makeRng(seed) {
  let state = seed >>> 0;
  return () => {
    state = (state + 0x6d2b79f5) >>> 0;
    let t = state;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

/*
{
  "責務": { "check": "1件の検査を実行し、結果を表示して失敗数を更新する" },
  "引数": { "name": "検査名", "fn": "検査の関数" },
  "戻り値": [],
  "副作用": { "failures": "失敗した件数を増やす" }
}
*/
let failures = 0;
function check(name, fn) {
  try {
    fn();
    console.log("ok: " + name);
  } catch (e) {
    failures += 1;
    console.error("FAILED: " + name + ": " + e.message);
  }
}

/*
{
  "責務": { "playPseudoSequence": "初形から擬似手を固定の種で適用し、適用できた手の取り消し記録を返す" },
  "処理": ["種を固定した乱数で盤上の味方の駒の移動か持駒の打ちを作る", "適用できた手だけを記録し、毎手増分と全計算を比べる", "規則違反の擬似手は盤面を変えずに捨てる"],
  "引数": {
    "evaluator": "初形を持つ評価器（ShogiUchiEvaluator）",
    "seed": "乱数の種（整数）",
    "steps": "適用する手数"
  },
  "戻り値": { "records": "適用した手の取り消し記録の配列" },
  "副作用": { "evaluator": "盤面・持駒・評価値を手数分だけ変える" },
  "補足": ["合法性は見ない。増分と全計算の一致だけを確かめる"]
}
*/
function playPseudoSequence(evaluator, seed, steps) {
  const rng = makeRng(seed);
  const records = [];
  let side = BLACK;
  // 適用できた擬似手が steps 手になるまで試す
  for (let attempt = 0; records.length < steps && attempt < steps * 50; attempt++) {
    const step = records.length;
    // 盤上の味方の駒をひとつ選び、非玉の移動先へ動かす（擬似手。合法性は見ない）
    // 持駒があり空き升を選べたら、確率1/4で打つ
    let move = null;
    if (rng() < 0.25 && evaluator.hands[side * 7] > 0) {
      const to = Math.floor(rng() * 81);
      if (evaluator.pieceAt[to] === 0) {
        move = dropMove(side, 1, to);
      }
    }
    if (move === null) {
      const from = Math.floor(rng() * 81);
      const piece = evaluator.pieceAt[from];
      if (piece === 0 || (piece > 0 ? BLACK : WHITE) !== side || Math.abs(piece) === 8) {
        continue;
      }
      const to = Math.floor(rng() * 81);
      const promote = rng() < 0.3;
      move = boardMove(from, to, promote);
    }
    let record;
    try {
      record = evaluator.applyMove(move);
    } catch (e) {
      // 擬似手が規則違反になった時は、盤面を変えずに次へ進む
      continue;
    }
    records.push(record);
    assert.equal(evaluator.evaluate(), evaluator.fullRecompute(), "step " + step);
    assert.ok(Number.isInteger(evaluator.evaluate()), "評価値は整数");
    assert.ok(Math.abs(evaluator.evaluate()) < 2 ** 31, "Int32 の範囲内");
    side = side === BLACK ? WHITE : BLACK;
  }
  assert.equal(records.length, steps, "擬似手が指定の手数だけ適用された");
  return records;
}

check("平手の初形は0点で、先後の点対称を満たす", () => {
  const board = startPosition();
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  assert.equal(evaluator.evaluate(), 0);
  assert.equal(evaluator.fullRecompute(), 0);
  // 点対称の盤を作ると符号だけ反転する
  const mirrored = new Int8Array(81);
  for (let i = 0; i < 81; i++) {
    mirrored[80 - i] = -board.pieceAt[i];
  }
  assert.equal(fullEvaluate(mirrored, board.hands), 0);
});

check("成りの差分は駒の価値と PST の差に一致する", () => {
  const board = emptyBoard();
  board.pieceAt[sq(4, 8)] = 8; // 先手玉
  board.pieceAt[sq(4, 0)] = -8; // 後手玉
  board.pieceAt[sq(0, 3)] = 1; // 先手の歩（4段目、1筋）
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  const before = evaluator.evaluate();
  // 歩が3段目へ進んで成る（と金）
  evaluator.applyMove(boardMove(sq(0, 3), sq(0, 2), true));
  const after = evaluator.evaluate();
  assert.equal(after, evaluator.fullRecompute());
  // と金の価値 600 から歩の価値 100 を引いた差、PST の差を足す
  const pst = (kind, file, rank) => MODEL.pst[kind * 81 + rank * 9 + file];
  const expected = (600 - 100) + (pst(9, 0, 2) - pst(1, 0, 3));
  assert.equal(after - before, expected);
});

check("取った駒は持駒になり、取り消しで元の値に戻る", () => {
  const board = emptyBoard();
  board.pieceAt[sq(4, 8)] = 8;
  board.pieceAt[sq(4, 0)] = -8;
  board.pieceAt[sq(2, 4)] = 6; // 先手の角
  board.pieceAt[sq(7, 4)] = -2; // 後手の香（同じ段）
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  const before = evaluator.evaluate();
  const record = evaluator.applyMove(boardMove(sq(2, 4), sq(7, 4)));
  assert.equal(evaluator.hands[BLACK * 7 + 2 - 1], 1, "香が先手の持駒になる");
  assert.equal(evaluator.evaluate(), evaluator.fullRecompute());
  evaluator.undoMove(record);
  assert.equal(evaluator.evaluate(), before);
  assert.equal(evaluator.pieceAt[sq(2, 4)], 6);
  assert.equal(evaluator.pieceAt[sq(7, 4)], -2);
  assert.equal(evaluator.hands[BLACK * 7 + 2 - 1], 0);
});

check("持駒を打つと持駒の和と盤上の和が正しく変わる", () => {
  const board = emptyBoard();
  board.pieceAt[sq(4, 8)] = 8;
  board.pieceAt[sq(4, 0)] = -8;
  board.hands[BLACK * 7 + 1 - 1] = 2; // 先手の歩を2枚持つ
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  const before = evaluator.evaluate();
  const record = evaluator.applyMove(dropMove(BLACK, 1, sq(0, 5)));
  assert.equal(evaluator.hands[0], 1);
  assert.equal(evaluator.pieceAt[sq(0, 5)], 1);
  assert.equal(evaluator.evaluate(), evaluator.fullRecompute());
  evaluator.undoMove(record);
  assert.equal(evaluator.hands[0], 2);
  assert.equal(evaluator.evaluate(), before);
});

check("不正な手は例外になり、盤面と持駒を変えない", () => {
  const board = emptyBoard();
  board.pieceAt[sq(4, 8)] = 8;
  board.pieceAt[sq(4, 0)] = -8;
  board.pieceAt[sq(0, 3)] = 1; // 先手の歩
  board.pieceAt[sq(1, 3)] = 1; // 先手の歩（味方）
  board.pieceAt[sq(2, 3)] = -1; // 後手の歩
  board.pieceAt[sq(3, 3)] = 5; // 先手の金（成れない）
  board.hands[0] = 0;
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  const snapshot = Int8Array.from(evaluator.pieceAt);
  const handSnapshot = Uint8Array.from(evaluator.hands);
  const cases = [
    ["移動元が空", boardMove(sq(5, 5), sq(5, 4))],
    ["味方の駒の上へ動く", boardMove(sq(0, 3), sq(1, 3))],
    ["玉を取る", boardMove(sq(0, 3), sq(4, 0))],
    ["金を成る", boardMove(sq(3, 3), sq(3, 2), true)],
    ["空でない升へ打つ", dropMove(BLACK, 1, sq(0, 3))],
    ["持駒が無い", dropMove(BLACK, 1, sq(5, 5))],
    ["打てない駒種", dropMove(BLACK, 8, sq(5, 5))],
    ["移動元が盤外", boardMove(-1, sq(5, 5))],
    ["移動先が盤外", boardMove(sq(0, 3), 81)],
    ["陣営が不正な打ち", dropMove(2, 1, sq(5, 5))],
    ["打つ升が盤外", dropMove(BLACK, 1, 81)],
  ];
  for (const [label, move] of cases) {
    assert.throws(() => evaluator.applyMove(move), Error, label);
  }
  assert.deepEqual(Int8Array.from(evaluator.pieceAt), snapshot);
  assert.deepEqual(Uint8Array.from(evaluator.hands), handSnapshot);
  assert.equal(evaluator.evaluate(), evaluator.fullRecompute());
});

check("擬似手列 2000 手で、増分の評価値が全計算に一致し、取り消しで初形に戻る", () => {
  const board = startPosition();
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  const initial = evaluator.evaluate();
  const initialPieces = Int8Array.from(evaluator.pieceAt);
  const initialHands = Uint8Array.from(evaluator.hands);
  // 適用できた擬似手が RANDOM_STEPS 手になるまで試す（乱数の種は固定）
  const records = playPseudoSequence(evaluator, 412, RANDOM_STEPS);
  while (records.length > 0) {
    evaluator.undoMove(records.pop());
  }
  assert.equal(evaluator.evaluate(), initial);
  assert.deepEqual(Int8Array.from(evaluator.pieceAt), initialPieces);
  assert.deepEqual(Uint8Array.from(evaluator.hands), initialHands);
});

check("先後反転（盤を180度回し陣営を入れ替える）で評価値の符号が反転する", () => {
  const board = startPosition();
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  // 擬似手列の途中の局面で検査する（持駒と成駒を含む）
  playPseudoSequence(evaluator, 7, 300);
  const mirroredPieces = new Int8Array(81);
  for (let i = 0; i < 81; i++) {
    mirroredPieces[80 - i] = -evaluator.pieceAt[i];
  }
  const mirroredHands = new Uint8Array(14);
  for (let side = BLACK; side <= WHITE; side++) {
    for (let base = 0; base < 7; base++) {
      mirroredHands[(1 - side) * 7 + base] = evaluator.hands[side * 7 + base];
    }
  }
  const mirrored = new ShogiUchiEvaluator(mirroredPieces, mirroredHands);
  assert.equal(mirrored.evaluate(), -evaluator.evaluate());
  assert.equal(fullEvaluate(mirroredPieces, mirroredHands), -fullEvaluate(evaluator.pieceAt, evaluator.hands));
});

check("重みの表は Int16 に収まり、盤上と持駒の最大和は Int32 に収まる", () => {
  const int16Min = -32768;
  const int16Max = 32767;
  const tables = [MODEL.pieceValue, MODEL.handValue, MODEL.pst, MODEL.kingRingWeight];
  for (const table of tables) {
    for (const value of table) {
      assert.ok(value >= int16Min && value <= int16Max, "Int16 の範囲外: " + value);
    }
  }
  // 盤上40枚の最大の寄与（価値と PST の最大の和）
  let maxPieceTerm = 0;
  for (let kind = 1; kind <= 14; kind++) {
    let maxPst = 0;
    for (let idx = 0; idx < 81; idx++) {
      maxPst = Math.max(maxPst, MODEL.pst[kind * 81 + idx]);
    }
    maxPieceTerm = Math.max(maxPieceTerm, MODEL.pieceValue[kind] + maxPst);
  }
  // 持駒の最大（18枚 × 7種）と玉周辺の最大（周囲8マス × 危険度の最大）
  const maxHand = 18 * 7 * Math.max(...MODEL.handValue);
  const maxRing = 8 * Math.max(...MODEL.kingRingWeight) * MODEL.kingRingUnit;
  const bound = 40 * maxPieceTerm + maxHand * 2 + maxRing * 2;
  assert.ok(bound < 2 ** 31, "見積もりが Int32 を超える: " + bound);
  assert.equal(MODEL.scale, 100);
  assert.equal(MODEL.version, 1);
});

check("評価器のソースに Node 専用の記述や import が無い（移植性）", () => {
  const forbidden = [/\brequire\s*\(/, /\bprocess\b/, /\bBuffer\b/, /\bmodule\.exports\b/, /\bfrom\s+["'][^"']+["']/, /\bimport\s*\(/];
  for (const pattern of forbidden) {
    assert.equal(pattern.test(evaluatorSource), false, "禁止された記述: " + pattern);
  }
  assert.ok(/^export /m.test(evaluatorSource), "ECMAScript module の export を持つ");
});

check("持駒の上限と玉の二重を拒否する", () => {
  const board = emptyBoard();
  board.pieceAt[sq(4, 8)] = 8;
  board.pieceAt[sq(4, 0)] = -8;
  board.pieceAt[sq(0, 0)] = 1;
  board.hands[0] = 18;
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  // 持駒が上限の 18 枚のとき、さらに1枚増やす操作は拒否される
  assert.throws(() => evaluator.handAdd(BLACK, 1, 1), Error, "上限超え");
  assert.throws(() => evaluator.handAdd(WHITE, 1, -1), Error, "持駒不足");
  assert.throws(() => new ShogiUchiEvaluator(new Int8Array(80), new Uint8Array(14)), Error, "長さ違い");
  // 先手玉が既にある陣営へ、もう1枚の玉を置く
  assert.throws(() => evaluator.setSquare(sq(5, 5), 8), Error, "玉の二重");
  // 構築の時点で、同じ陣営の玉が2枚ある局面を拒否する
  const twoBlackKings = new Int8Array(81);
  twoBlackKings[sq(4, 8)] = 8;
  twoBlackKings[sq(0, 8)] = 8;
  assert.throws(() => new ShogiUchiEvaluator(twoBlackKings, new Uint8Array(14)), Error, "構築時の玉の二重");
});

check("取った駒の持駒が上限のとき、盤面と持駒を変えずに拒否する", () => {
  const board = emptyBoard();
  board.pieceAt[sq(4, 8)] = 8;
  board.pieceAt[sq(4, 0)] = -8;
  board.pieceAt[sq(0, 3)] = 1; // 先手の歩
  board.pieceAt[sq(0, 2)] = -1; // 後手の歩（取られる）
  board.hands[BLACK * 7] = 18; // 先手の歩は上限の18枚
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  const snapshot = Int8Array.from(evaluator.pieceAt);
  const handSnapshot = Uint8Array.from(evaluator.hands);
  const score = evaluator.evaluate();
  assert.throws(() => evaluator.applyMove(boardMove(sq(0, 3), sq(0, 2))), Error, "持駒の上限超え");
  assert.deepEqual(Int8Array.from(evaluator.pieceAt), snapshot);
  assert.deepEqual(Uint8Array.from(evaluator.hands), handSnapshot);
  assert.equal(evaluator.evaluate(), score);
  assert.equal(evaluator.evaluate(), evaluator.fullRecompute());
});

if (failures > 0) {
  console.error(failures + " 件失敗");
  process.exit(1);
}
console.log("shogi_uchi_js_test: すべて成功");
