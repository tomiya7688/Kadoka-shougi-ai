#include "kadoka/katai/katai_usi.hpp"

#include "kadoka/katai/katai_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <stdexcept>
#include <vector>

namespace kadoka::katai {

// {
//   責務: [choose_katai_usi_move: 局面の合法手から、かたいやつの安全な手を USI の文字列で返す],
//   処理: [1: 合法手を生成する] [2: 合法手が無ければ resign を返す] [3: choose_katai_move で手を選ぶ] [4: move_to_usi で文字列にする],
//   引数: [position: 現在の局面] [evaluator: 悪手評価器] [config: 安全手選択の設定],
//   戻り値: [text: USI の指し手文字列。合法手が無い時だけ "resign"],
//   副作用: [なし。評価器を呼ぶ],
//   エラー: [評価の契約違反や設定の不正は std::invalid_argument を送出する]
// }
std::string choose_katai_usi_move(const shogi::Position& position, const bad_move::BadMoveEvaluator& evaluator,
                                  const bad_move::SafetySelectionConfig& config) {
    // 合法手を生成する。指せる手が無い時だけ投了の文字列を返す。
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        return "resign";
    }

    // 安全手を選ぶ。合法手が1つ以上あるので、選択結果は必ず得られる。
    const auto choice = choose_katai_move(position, legal, evaluator, config);
    if (!choice) {
        throw std::invalid_argument("かたいやつの手を選べませんでした");
    }
    return shogi::move_to_usi(choice->move);
}

} // namespace kadoka::katai
