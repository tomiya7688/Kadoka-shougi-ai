#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/katai/katai_usi.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::bad_move::RuleBasedBadMoveEvaluator;
using kadoka::bad_move::SafetySelectionConfig;
using kadoka::katai::choose_katai_usi_move;
using kadoka::shogi::Position;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [test_startpos_returns_legal_usi_move: 平手で返る USI の手が合法手であり、同じ入力で同じ手になるかを確かめる],
//   処理: [1: 平手で安全手の USI を求める] [2: move_from_usi で合法手として読めるかを確かめる] [3: 2回目の結果と一致するかを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_startpos_returns_legal_usi_move() {
    const Position start = Position::startpos();
    const RuleBasedBadMoveEvaluator evaluator{};
    const SafetySelectionConfig config{};
    const std::string first = choose_katai_usi_move(start, evaluator, config);
    require(first != "resign", "a position with legal moves must not resign");
    require(kadoka::shogi::move_from_usi(start, first).has_value(), "the returned move must be legal");
    require(choose_katai_usi_move(start, evaluator, config) == first, "the same input must give the same move");
}

// {
//   責務: [test_mate_returns_resign: 指せる手が無い局面だけ resign を返すかを確かめる],
//   処理: [1: 詰みの局面で合法手が無いことを確かめる] [2: resign が返ることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_mate_returns_resign() {
    const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
    require(kadoka::shogi::generate_legal_moves(mate).empty(), "the fixture must have no legal move");
    const RuleBasedBadMoveEvaluator evaluator{};
    require(choose_katai_usi_move(mate, evaluator, SafetySelectionConfig{}) == "resign",
            "a position without legal moves must return resign");
}

// {
//   責務: [test_all_unsafe_still_moves: 全手が危険でも投了せず least-bad の合法手を返すかを確かめる],
//   処理: [1: 閾値を0にして全手を危険にする] [2: 返った手が合法手であり resign でないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_all_unsafe_still_moves() {
    const Position start = Position::startpos();
    const RuleBasedBadMoveEvaluator evaluator{};
    SafetySelectionConfig config{};
    config.unsafe_threshold = 0.0;
    const std::string text = choose_katai_usi_move(start, evaluator, config);
    require(text != "resign", "all-unsafe positions must not resign");
    require(kadoka::shogi::move_from_usi(start, text).has_value(), "the least-bad move must be legal");
}

} // namespace

// {
//   責務: [main: かたいやつの USI 手の返し方を試験し、失敗があれば非0で終わる],
//   処理: [1: 平手・詰み・全危険の3件を順に試験する] [2: 例外があれば標準エラーに報告して 1 を返す],
//   引数: [],
//   戻り値: [exit_code: 全件成功なら0、失敗なら1],
//   副作用: [失敗時は標準エラーへ出力する],
//   エラー: [試験の例外は捕まえて報告する]
// }
int main() {
    try {
        test_startpos_returns_legal_usi_move();
        test_mate_returns_resign();
        test_all_unsafe_still_moves();
    } catch (const std::exception& error) {
        std::cerr << "katai_usi_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "katai_usi_test passed\n";
    return 0;
}
