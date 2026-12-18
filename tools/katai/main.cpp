// {
//   責務: [kadoka_katai_usi: かたいやつを USI プロトコルの実行ファイルとして起動する],
//   依存: [kadoka_katai]
// }

#include "kadoka/katai/bad_move_evaluator.hpp"
#include "kadoka/katai/katai_engine.hpp"
#include "kadoka/katai/usi_driver.hpp"

#include <iostream>
#include <memory>

// {
//   責務: [main: 既定の設定（仮（#200）値）でかたいやつを作り、標準入出力で USI を処理する],
//   処理: [1: 既定の KataiConfig と浅い悪手評価器で Engine を作る] [2: USI ループを回す],
//   引数: [なし],
//   戻り値: [status: USI ループの終了状態],
//   副作用: [標準入出力を読み書きする]
// }
int main() {
    kadoka::katai::KataiEngine engine(kadoka::katai::KataiConfig{},
                                      std::make_unique<kadoka::katai::ShallowBadMoveEvaluator>());
    return kadoka::katai::run_usi_loop(std::cin, std::cout, engine);
}
