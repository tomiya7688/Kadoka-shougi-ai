// 将棋打ちのJS（#412）v0 評価器の microbenchmark。実行: node tests/shogi_uchi_js_bench.mjs
// 測定: 全計算、評価値の読み出し、擬似手の適用と取り消しの1組あたりの時間。
// 合否は判定しない（速度は環境に依存するため CTest には登録しない）。結果は JSON で標準出力に出す。
// 設計: doc/ai/SHOGI_UCHI_JS_V0.md

const {
  BLACK,
  WHITE,
  ShogiUchiEvaluator,
  fullEvaluate,
  boardMove,
  dropMove,
} = await import(new URL("../ui/shogi_uchi_js/evaluator.mjs", import.meta.url).href);

// 測定に使う擬似手の数。適用できた手だけを数える。
const MOVE_COUNT = 20000;
// 全計算の反復回数。
const FULL_REPEAT = 2000;
// 評価値の読み出しの反復回数。
const EVAL_REPEAT = 2000000;
// 乱数の種（再現用）。
const SEED = 412;

/*
{
  "責務": { "makeRng": "再現できる擬似乱数（mulberry32）を作る" },
  "引数": { "seed": "乱数の種（整数）" },
  "戻り値": { "rng": "0以上1未満の実数を返す関数" }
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
  "責務": { "startPosition": "平手の初形の盤面と持駒を作る（検査と同じ配置）" },
  "処理": ["81升の駒コードを初形に並べる", "持駒は空にする"],
  "引数": {},
  "戻り値": { "board": "{ pieceAt: Int8Array(81), hands: Uint8Array(14) }" }
}
*/
function startPosition() {
  const pieceAt = new Int8Array(81);
  const hands = new Uint8Array(14);
  const back = [3, 2, 4, 5, 8, 5, 4, 2, 3];
  for (let file = 0; file < 9; file++) {
    pieceAt[file] = -back[file];
    pieceAt[72 + file] = back[file];
    pieceAt[18 + file] = -1;
    pieceAt[54 + file] = 1;
  }
  pieceAt[1 * 9 + 1] = -6;
  pieceAt[1 * 9 + 7] = -7;
  pieceAt[7 * 9 + 7] = 6;
  pieceAt[7 * 9 + 1] = 7;
  return { pieceAt, hands };
}

/*
{
  "責務": { "buildMoves": "初形から擬似手を適用し、適用できた手の列を作る（合法性は見ない）" },
  "処理": ["味方の駒か持駒から手を選ぶ", "適用できた手だけを列に残す", "手番を交互にする"],
  "引数": { "count": "残す手の数" },
  "戻り値": { "moves": "初形から順に適用できる手の配列" }
}
*/
function buildMoves(count) {
  const board = startPosition();
  const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);
  const rng = makeRng(SEED);
  const moves = [];
  let side = BLACK;
  for (let attempt = 0; moves.length < count && attempt < count * 50; attempt++) {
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
      move = boardMove(from, Math.floor(rng() * 81), rng() < 0.3);
    }
    try {
      evaluator.applyMove(move);
    } catch (e) {
      continue;
    }
    moves.push(move);
    side = side === BLACK ? WHITE : BLACK;
  }
  return moves;
}

/*
{
  "責務": { "timeNs": "関数を反復して1回あたりの時間（ナノ秒）を測る" },
  "処理": ["高精度の時計で開始時刻を取る", "反復して終了時刻との差を回数で割る"],
  "引数": { "repeat": "反復回数", "fn": "1回分の処理を行う関数" },
  "戻り値": { "nsPerOp": "1回あたりの時間（ナノ秒、小数第1位で丸める）" }
}
*/
function timeNs(repeat, fn) {
  const start = process.hrtime.bigint();
  for (let i = 0; i < repeat; i++) {
    fn(i);
  }
  const elapsed = process.hrtime.bigint() - start;
  return Math.round((Number(elapsed) / repeat) * 10) / 10;
}

const moves = buildMoves(MOVE_COUNT);
const board = startPosition();
const evaluator = new ShogiUchiEvaluator(board.pieceAt, board.hands);

// 1組の適用と取り消しを、列の全手に対して行う（検査は行わず時間だけを測る）
const applyUndoNs = timeNs(1, () => {
  const records = [];
  for (const move of moves) {
    records.push(evaluator.applyMove(move));
  }
  while (records.length > 0) {
    evaluator.undoMove(records.pop());
  }
});

const result = {
  "版": "shogi_uchi_js v0（#412）",
  "実行環境": `node ${process.version} ${process.platform} ${process.arch}`,
  "適用できた手数": moves.length,
  "全計算 ns/回": timeNs(FULL_REPEAT, () => fullEvaluate(board.pieceAt, board.hands)),
  "評価値の読み出し ns/回": timeNs(EVAL_REPEAT, () => evaluator.evaluate()),
  "適用と取り消し 1手あたり ns": Math.round((applyUndoNs / moves.length) * 10) / 10,
  "注意": "この環境の Node での参考値です。ブラウザでの測定と Elo/ms の比較は未実施（#412）",
};
console.log(JSON.stringify(result, null, 2));
