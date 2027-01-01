#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/katai/katai_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveEvaluator;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move::RuleBasedBadMoveEvaluator;
using kadoka::bad_move::SafetySelectionConfig;
using kadoka::katai::choose_katai_move;
using kadoka::shogi::Move;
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
//   責務: [FixedBadnessEvaluator: 合法手の順番ごとに固定の badness を返す試験用の評価器],
//   処理: [1: 入力の合法手と同じ順で badness を並べる] [2: risk と collapse は未計算にする],
//   フィールド: [values_: 合法手の順番ごとの badness]
// }
class FixedBadnessEvaluator final : public BadMoveEvaluator {
  public:
    // {
    //   責務: [FixedBadnessEvaluator: 合法手の順番ごとの badness を受け取って作る],
    //   引数: [values: 合法手の順番ごとの badness（[0, 1]）],
    //   戻り値: [evaluator: 作った評価器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit FixedBadnessEvaluator(std::vector<double> values) : values_(std::move(values)) {}

    // {
    //   責務: [name: 試験用の評価器名を返す],
    //   戻り値: [name: "fixed_badness_test"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string_view name() const noexcept override {
        return "fixed_badness_test";
    }

    // {
    //   責務: [evaluate: 入力の合法手ごとに固定の badness を1件ずつ返す],
    //   処理: [1: 入力順に values_ の値を割り当てる] [2: confidence は 1 にする],
    //   引数: [position: 未使用] [legal_moves: 評価対象の合法手],
    //   戻り値: [evaluation: 合法手ごとの評価],
    //   副作用: [なし],
    //   エラー: [values_ の件数が足りなければ std::out_of_range]
    // }
    [[nodiscard]] BadMoveEvaluation evaluate(const Position& /*position*/,
                                             std::span<const Move> legal_moves) const override {
        BadMoveEvaluation evaluation{};
        for (std::size_t index = 0; index < legal_moves.size(); ++index) {
            BadMoveScore score{};
            score.move = legal_moves[index];
            score.badness = values_.at(index);
            score.confidence = 1.0;
            evaluation.moves.push_back(score);
        }
        return evaluation;
    }

  private:
    std::vector<double> values_;
};

// {
//   責務: [legal_moves_of_startpos: 平手初期局面の合法手を作る],
//   処理: [1: 合法手生成を呼ぶ] [2: 空でないことを確かめる],
//   引数: [position: 初期局面],
//   戻り値: [legal: 合法手の列],
//   副作用: [なし],
//   エラー: [合法手が空なら runtime_error]
// }
std::vector<Move> legal_moves_of_startpos(const Position& position) {
    std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(!legal.empty(), "startpos must have legal moves");
    return legal;
}

// {
//   責務: [test_picks_safe_minimum: 安全候補の中で最小 badness の手を選び、least_bad は偽になる],
//   処理: [1: 1手だけ低い badness を持たせる] [2: その手が選ばれることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_picks_safe_minimum() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = legal_moves_of_startpos(position);
    std::vector<double> values(legal.size(), 0.9);
    values[3] = 0.1;
    const FixedBadnessEvaluator evaluator(values);

    const auto choice = choose_katai_move(position, legal, evaluator, SafetySelectionConfig{});
    require(choice.has_value(), "a safe move must be chosen");
    require(kadoka::bad_move::same_move(choice->move, legal[3]), "the least bad safe move must be chosen");
    require(!choice->least_bad, "a safe choice must not be least-bad");
    require(choice->evaluator_name == "fixed_badness_test", "evaluator name must be recorded");
}

// {
//   責務: [test_all_unsafe_falls_back_to_least_bad: 全候補が危険なら投了せず least-bad の手を返す],
//   処理: [1: 全手を閾値以上の badness にする] [2: 最小の手が least_bad として選ばれることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_all_unsafe_falls_back_to_least_bad() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = legal_moves_of_startpos(position);
    std::vector<double> values(legal.size(), 0.9);
    values[7] = 0.6;
    const FixedBadnessEvaluator evaluator(values);

    const auto choice = choose_katai_move(position, legal, evaluator, SafetySelectionConfig{});
    require(choice.has_value(), "least-bad move must be returned when all moves are unsafe");
    require(kadoka::bad_move::same_move(choice->move, legal[7]), "least-bad move must be chosen");
    require(choice->least_bad, "all-unsafe choice must be marked least-bad");
}

// {
//   責務: [test_empty_and_invalid_config: 合法手が無ければ nullopt を返し、不正な閾値は拒否する],
//   処理: [1: 空の候補で nullopt を確かめる] [2: 信頼度の下限が範囲外なら invalid_argument を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_empty_and_invalid_config() {
    const Position position = Position::startpos();
    const FixedBadnessEvaluator evaluator(std::vector<double>{});
    require(!choose_katai_move(position, std::span<const Move>{}, evaluator, SafetySelectionConfig{}).has_value(),
            "empty candidates must return nullopt");

    const std::vector<Move> legal = legal_moves_of_startpos(position);
    const FixedBadnessEvaluator values(std::vector<double>(legal.size(), 0.1));
    SafetySelectionConfig config{};
    config.min_confidence = 1.5;
    bool rejected = false;
    try {
        (void)choose_katai_move(position, legal, values, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "out-of-range confidence threshold must be rejected");
}

// {
//   責務: [test_rule_based_is_deterministic: 参照評価器で初期局面の選択が再現し、駒損のない手が選ばれる],
//   処理: [1: 同じ入力で2回選び結果が同じことを確かめる] [2: badness が 0 の手が選ばれることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_rule_based_is_deterministic() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = legal_moves_of_startpos(position);
    const RuleBasedBadMoveEvaluator evaluator{};

    const auto first = choose_katai_move(position, legal, evaluator, SafetySelectionConfig{});
    const auto second = choose_katai_move(position, legal, evaluator, SafetySelectionConfig{});
    require(first.has_value() && second.has_value(), "startpos must yield a choice");
    require(kadoka::bad_move::same_move(first->move, second->move), "choice must be deterministic");
    require(first->badness == 0.0, "startpos has no material loss, so badness must be 0");
    require(!first->least_bad, "startpos choice must not be least-bad");
}

} // namespace

int main() {
    try {
        test_picks_safe_minimum();
        test_all_unsafe_falls_back_to_least_bad();
        test_empty_and_invalid_config();
        test_rule_based_is_deterministic();
    } catch (const std::exception& error) {
        std::cerr << "katai_engine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "katai_engine_test passed\n";
    return 0;
}
