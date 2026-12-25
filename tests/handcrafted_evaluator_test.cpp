#include "kadoka/handcrafted_evaluator/handcrafted_evaluator.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::handcrafted_evaluator;
using kadoka::shogi::Position;

/* {
  "責務": "[require: 条件が偽なら失敗理由つきで例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[test_count_non_king_pieces: 平手の非玉駒数と持ち駒を含む非玉駒数を確かめる]",
  "処理": "[1: 平手の非玉駒数が 38 であることを確かめる] [2: 持ち駒を含む局面の非玉駒数を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void test_count_non_king_pieces() {
    require(count_non_king_pieces(Position::startpos()) == 38, "平手の非玉駒は両対局者で 38 枚");
    const Position with_hands = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P3p 1");
    require(count_non_king_pieces(with_hands) == 5, "持ち駒の枚数も非玉駒に含める");
}

/* {
  "責務": "[test_game_phase_range: 段階が序盤で1、終盤で0、中盤で線形に補間され、範囲外に収まることを確かめる]",
  "処理": "[1: 開始の基準で 1 になることを確かめる] [2: 終了の基準で 0 になることを確かめる] [3: 中央の値で 0.5 になることを確かめる] [4: 基準より外の値が 0 から 1 に収まることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void test_game_phase_range() {
    const GamePhaseConfig config{};
    require(std::fabs(game_phase(config.opening_piece_count, config) - 1.0) < 1e-12, "序盤の基準で段階は 1");
    require(std::fabs(game_phase(config.endgame_piece_count, config) - 0.0) < 1e-12, "終盤の基準で段階は 0");
    const int middle = (config.opening_piece_count + config.endgame_piece_count) / 2;
    require(std::fabs(game_phase(middle, config) - 0.5) < 1e-12, "中央の値で段階は 0.5");
    require(game_phase(0, config) == 0.0, "終盤より少ない駒数は 0 に収める");
    require(game_phase(100, config) == 1.0, "序盤より多い駒数は 1 に収める");
}

/* {
  "責務": "[test_game_phase_rejects_invalid_config: 不正な段階の設定と負の駒数を拒否することを確かめる]",
  "処理": "[1: 負の駒数を渡して拒否されることを確かめる] [2: 開始が終了以下の設定を渡して拒否されることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[拒否されない入力があれば runtime_error]"
} */
void test_game_phase_rejects_invalid_config() {
    bool rejected = false;
    try {
        (void)game_phase(-1, GamePhaseConfig{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "負の非玉駒数を拒否する");

    rejected = false;
    GamePhaseConfig bad{};
    bad.opening_piece_count = 10;
    bad.endgame_piece_count = 10;
    try {
        (void)game_phase(5, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "開始の基準が終了の基準以下の設定を拒否する");
}

/* {
  "責務": "[test_breakdown: 内訳の駒割・玉安全点の差・合計が整合し、持ち駒の価値が駒割に出ることを確かめる]",
  "処理": "[1: 平手の内訳が 0 であることを確かめる] [2: 黒の持ち歩1枚の局面で駒割が 100 になり、玉安全点の差が 0 であることを確かめる] [3: 合計が駒割と玉安全点の差の和に一致することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void test_breakdown() {
    const EvaluationBreakdown start = evaluate_breakdown(Position::startpos());
    require(start.material == 0 && start.king_safety == 0 && start.total == 0, "平手の内訳は 0 になる");

    const EvaluationBreakdown hand = evaluate_breakdown(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1"));
    require(hand.material == 100, "黒の持ち歩1枚の駒割は 100");
    require(hand.king_safety == 0, "玉の周りに駒が無ければ玉安全点の差は 0");
    require(hand.total == hand.material + hand.king_safety, "合計は駒割と玉安全点の差の和");
}

} /* namespace */

int main() {
    try {
        test_count_non_king_pieces();
        test_game_phase_range();
        test_game_phase_rejects_invalid_config();
        test_breakdown();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
