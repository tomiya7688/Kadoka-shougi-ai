#pragma once

// {
//   責務: [かたいやつを USI プロトコルで動かす読み取りループを提供する],
//   依存: [kadoka_shogi_core（局面・USI 変換）] [kadoka_katai（Engine）]
// }

#include "kadoka/engine.hpp"

#include <iosfwd>

namespace kadoka::katai {

// {
//   責務: [run_usi_loop: 標準入力相当の入力から USI コマンドを読み、Engine の結果を返す],
//   処理: [1: usi と isready に応答する] [2: position で局面を組み立てる] [3: go で探索し bestmove を返す]
//         [4: quit で終える] [5: 未知・無視対象のコマンドは何もしない],
//   引数: [in: コマンドの入力] [out: 応答の出力] [engine: 指し手を選ぶ Engine]
//   戻り値: [status: 正常終了なら 0。途中の不正な position は無視して 1 を返す],
//   副作用: [out へ応答を書く]
// }
int run_usi_loop(std::istream& in, std::ostream& out, shogi::Engine& engine);

} // namespace kadoka::katai
