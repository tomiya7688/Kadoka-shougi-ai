#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/random_avoid/random_avoid.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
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
using kadoka::random_avoid::AvoidPreset;
using kadoka::random_avoid::choose_uniform;
using kadoka::random_avoid::derive_seed;
using kadoka::random_avoid::preset_config;
using kadoka::random_avoid::preset_name;
using kadoka::random_avoid::RandomAvoidConfig;
using kadoka::random_avoid::RandomAvoidSelector;
using kadoka::random_avoid::RandomDecision;
using kadoka::random_avoid::RandomSeedKey;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/*
{
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "期待条件が偽の場合"
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "make_move: 移動元と行先で区別できる盤上の指し手を作る",
  "引数": {
    "from_file": "移動元の筋",
    "from_rank": "移動元の段",
    "to_file": "行先の筋",
    "to_rank": "行先の段"
  },
  "戻り値": {
    "move": "作った指し手"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
Move make_move(const std::uint8_t from_file, const std::uint8_t from_rank, const std::uint8_t to_file,
               const std::uint8_t to_rank) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    return move;
}

/*
{
  "責務": "FixedEvaluator: 合法手の順に、指定の悪さと信頼度を返すテスト用の評価器",
  "フィールド": {
    "badness_": "合法手の順に返す悪さ",
    "confidence_": "合法手の順に返す信頼度"
  }
}
*/
class FixedEvaluator final : public BadMoveEvaluator {
  public:
    /*
    {
      "責務": "FixedEvaluator: 悪さと信頼度の列を受け取って作る",
      "引数": {
        "badness": "合法手の順の悪さ",
        "confidence": "合法手の順の信頼度"
      },
      "戻り値": {},
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    FixedEvaluator(std::vector<double> badness, std::vector<double> confidence)
        : badness_(std::move(badness)), confidence_(std::move(confidence)) {}

    /*
    {
      "責務": "name: テスト用の評価器名を返す",
      "戻り値": {
        "name": "fixed_test"
      },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::string_view name() const noexcept override {
        return "fixed_test";
    }

    /*
    {
      "責務": "evaluate: 合法手の順に、設定された悪さと信頼度を返す",
      "引数": {
        "position": "局面（使わない）",
        "legal_moves": "評価対象の合法手"
      },
      "戻り値": {
        "evaluation": "合法手と1対1の評価"
      },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] BadMoveEvaluation evaluate(const Position& position,
                                             std::span<const Move> legal_moves) const override {
        (void)position;
        BadMoveEvaluation evaluation;
        for (std::size_t i = 0; i < legal_moves.size(); ++i) {
            BadMoveScore score;
            score.move = legal_moves[i];
            score.badness = badness_.at(i);
            score.confidence = confidence_.at(i);
            evaluation.moves.push_back(score);
        }
        return evaluation;
    }

  private:
    std::vector<double> badness_;
    std::vector<double> confidence_;
};

/*
{
  "責務": "make_selector: テスト用の固定評価器を持つ選択器を作る",
  "引数": {
    "badness": "合法手の順の悪さ",
    "confidence": "合法手の順の信頼度",
    "config": "悪手判定の設定",
    "seed": "seed の元となる global_seed"
  },
  "戻り値": {
    "selector": "作った選択器"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
RandomAvoidSelector make_selector(std::vector<double> badness, std::vector<double> confidence,
                                  const RandomAvoidConfig& config, const std::uint64_t seed) {
    return RandomAvoidSelector(std::make_unique<FixedEvaluator>(std::move(badness), std::move(confidence)), config,
                               RandomSeedKey{seed, 1, 2});
}

/*
{
  "責務": "contains: 手の列に同じ着手が含まれるかを判定する",
  "引数": {
    "moves": "手の列",
    "move": "探す手"
  },
  "戻り値": {
    "found": "含まれていればtrue"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool contains(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (kadoka::bad_move::same_move(candidate, move))
            return true;
    }
    return false;
}

/* 4手の合法手（区別できる手の並び）を返す */
std::vector<Move> four_moves() {
    return {make_move(0, 0, 0, 1), make_move(1, 0, 1, 1), make_move(2, 0, 2, 1), make_move(3, 0, 3, 1)};
}

void test_presets() {
    require(preset_config(AvoidPreset::loose).unsafe_threshold == 0.8, "loose threshold");
    require(preset_config(AvoidPreset::standard).unsafe_threshold == 0.5, "standard threshold");
    require(preset_config(AvoidPreset::strict).unsafe_threshold == 0.2, "strict threshold");
    require(preset_config(AvoidPreset::strict).min_confidence == 0.0, "preset min_confidence");
    require(preset_name(AvoidPreset::loose) == "loose", "loose name");
    require(preset_name(AvoidPreset::standard) == "standard", "standard name");
    require(preset_name(AvoidPreset::strict) == "strict", "strict name");
}

void test_seed_is_deterministic_and_separates_fields() {
    const RandomSeedKey key{7, 3, 5};
    require(derive_seed(key, 10, 4) == derive_seed(key, 10, 4), "same inputs must give same seed");
    require(derive_seed(key, 10, 4) != derive_seed(key, 10, 5), "ply must change seed");
    require(derive_seed(key, 10, 4) != derive_seed(key, 11, 4), "game_id must change seed");
    /* 和で衝突しやすい組（participant と game の入れ替え）も区別する。 */
    require(derive_seed(RandomSeedKey{7, 1, 0}, 2, 0) != derive_seed(RandomSeedKey{7, 2, 0}, 1, 0),
            "swapped participant and game must differ");
    require(derive_seed(key, 10, 4) != derive_seed(RandomSeedKey{7, 3, 6}, 10, 4), "component must change seed");
}

void test_uniform_is_reproducible_and_covers_all_legal() {
    const std::vector<Move> legal = four_moves();
    const RandomSeedKey key{42, 1, 0};
    const RandomDecision first = choose_uniform(key, 9, 3, legal);
    const RandomDecision second = choose_uniform(key, 9, 3, legal);
    require(first.selected.has_value(), "uniform must select when legal moves exist");
    require(second.selected.has_value() && kadoka::bad_move::same_move(*first.selected, *second.selected),
            "same seed must select the same move");
    require(first.candidates.size() == legal.size(), "uniform candidates must be all legal moves");
    require(first.probability == 0.25, "uniform probability must be 1/n");
    require(first.evaluator_name == "uniform", "uniform evaluator name");
    require(contains(legal, *first.selected), "selected must be legal");
    require(first.excluded.empty() && !first.least_bad_fallback, "uniform must not exclude");
}

void test_excludes_blunders_above_threshold() {
    /* 悪さ 0.0, 0.9, 0.3, 0.6 のうち、standard（0.5 以上を悪手）では 0.9 と 0.6 の手が除外される。 */
    const std::vector<Move> legal = four_moves();
    auto selector = make_selector({0.0, 0.9, 0.3, 0.6}, {1.0, 1.0, 1.0, 1.0}, preset_config(AvoidPreset::standard), 11);
    const RandomDecision decision = selector.choose(Position::startpos(), legal, 1, 0);
    require(decision.excluded.size() == 2, "two blunders must be excluded");
    require(contains(decision.excluded, legal[1]) && contains(decision.excluded, legal[3]),
            "excluded must be the high-badness moves");
    require(decision.candidates.size() == 2, "candidates must be the remaining moves");
    require(contains(decision.candidates, legal[0]) && contains(decision.candidates, legal[2]),
            "candidates must be the low-badness moves");
    require(!decision.least_bad_fallback, "fallback must not be used when candidates remain");
    require(decision.probability == 0.5, "probability must be 1/2");
    require(decision.selected.has_value() && contains(decision.candidates, *decision.selected),
            "selected must be a candidate");
    require(decision.evaluator_name == "fixed_test", "evaluator name must be propagated");
    require(selector.name() == "pure_random_avoid", "selector name");
}

void test_all_blunders_use_least_bad_set() {
    /* 全手が閾値以上なので、悪さが最小の 0.6 の手だけが候補になる。 */
    const std::vector<Move> legal = four_moves();
    auto selector = make_selector({0.9, 0.7, 0.6, 0.8}, {1.0, 1.0, 1.0, 1.0}, preset_config(AvoidPreset::standard), 3);
    const RandomDecision decision = selector.choose(Position::startpos(), legal, 1, 0);
    require(decision.least_bad_fallback, "fallback must be flagged");
    require(decision.candidates.size() == 1 && kadoka::bad_move::same_move(decision.candidates[0], legal[2]),
            "least-bad candidate must be the minimum badness move");
    require(decision.selected.has_value() && kadoka::bad_move::same_move(*decision.selected, legal[2]),
            "the only least-bad move must be selected");
    require(decision.probability == 1.0, "single candidate probability must be 1");
}

void test_least_bad_ties_are_all_candidates() {
    /* 最小の悪さ 0.6 が2手あるので、両方が候補になる。 */
    const std::vector<Move> legal = four_moves();
    auto selector = make_selector({0.9, 0.6, 0.6, 0.8}, {1.0, 1.0, 1.0, 1.0}, preset_config(AvoidPreset::standard), 5);
    const RandomDecision decision = selector.choose(Position::startpos(), legal, 1, 0);
    require(decision.least_bad_fallback, "fallback must be flagged for ties");
    require(decision.candidates.size() == 2, "both least-bad moves must be candidates");
    require(decision.probability == 0.5, "tied candidates probability must be 1/2");
}

void test_low_confidence_is_not_excluded() {
    /* 信頼度 0.1 の手は min_confidence 0.5 未満なので、悪さが高くても悪手として除外しない。 */
    const std::vector<Move> legal = four_moves();
    RandomAvoidConfig config{0.5, 0.5};
    auto selector = make_selector({0.9, 0.0, 0.0, 0.0}, {0.1, 1.0, 1.0, 1.0}, config, 8);
    const RandomDecision decision = selector.choose(Position::startpos(), legal, 1, 0);
    require(decision.excluded.empty(), "low-confidence move must not be excluded");
    require(decision.candidates.size() == 4, "all moves must remain candidates");
}

void test_empty_legal_returns_nullopt() {
    auto selector = make_selector({}, {}, preset_config(AvoidPreset::standard), 1);
    const RandomDecision decision = selector.choose(Position::startpos(), {}, 1, 0);
    require(!decision.selected.has_value(), "empty legal must give no move");
    require(decision.candidates.empty() && decision.excluded.empty(), "empty legal must give no candidates");
}

void test_same_inputs_reproduce_and_ply_changes_seed() {
    const std::vector<Move> legal = four_moves();
    auto selector = make_selector({0.0, 0.1, 0.2, 0.3}, {1.0, 1.0, 1.0, 1.0}, preset_config(AvoidPreset::loose), 99);
    const RandomDecision a = selector.choose(Position::startpos(), legal, 4, 6);
    const RandomDecision b = selector.choose(Position::startpos(), legal, 4, 6);
    require(a.seed == b.seed, "same inputs must give same seed");
    require(a.selected.has_value() && b.selected.has_value() && kadoka::bad_move::same_move(*a.selected, *b.selected),
            "same inputs must give same move");
    const RandomDecision c = selector.choose(Position::startpos(), legal, 4, 7);
    require(a.seed != c.seed, "different ply must give different seed");
}

void test_invalid_config_and_null_evaluator_rejected() {
    bool null_rejected = false;
    try {
        RandomAvoidSelector(nullptr, preset_config(AvoidPreset::standard), RandomSeedKey{});
    } catch (const std::invalid_argument&) {
        null_rejected = true;
    }
    require(null_rejected, "null evaluator must be rejected");

    bool threshold_rejected = false;
    try {
        make_selector({0.0}, {1.0}, RandomAvoidConfig{1.5, 0.0}, 1);
    } catch (const std::invalid_argument&) {
        threshold_rejected = true;
    }
    require(threshold_rejected, "threshold above 1 must be rejected");

    bool confidence_rejected = false;
    try {
        make_selector({0.0}, {1.0}, RandomAvoidConfig{0.5, std::numeric_limits<double>::quiet_NaN()}, 1);
    } catch (const std::invalid_argument&) {
        confidence_rejected = true;
    }
    require(confidence_rejected, "NaN min_confidence must be rejected");
}

void test_real_evaluator_on_startpos() {
    /* 平手の初形から1手目では駒損がなく、悪手は除外されない。 */
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(!legal.empty(), "startpos must have legal moves");
    RandomAvoidSelector selector(std::make_unique<RuleBasedBadMoveEvaluator>(), preset_config(AvoidPreset::strict),
                                 RandomSeedKey{1, 2, 3});
    const RandomDecision decision = selector.choose(position, legal, 0, 0);
    require(decision.excluded.empty(), "startpos must have no blunders under the rule-based evaluator");
    require(decision.candidates.size() == legal.size(), "all startpos moves must remain candidates");
    require(decision.evaluator_name == "rule_based_material_loss", "real evaluator name");
}

} /* namespace */

int main() {
    try {
        test_presets();
        test_seed_is_deterministic_and_separates_fields();
        test_uniform_is_reproducible_and_covers_all_legal();
        test_excludes_blunders_above_threshold();
        test_all_blunders_use_least_bad_set();
        test_least_bad_ties_are_all_candidates();
        test_low_confidence_is_not_excluded();
        test_empty_legal_returns_nullopt();
        test_same_inputs_reproduce_and_ply_changes_seed();
        test_invalid_config_and_null_evaluator_rejected();
        test_real_evaluator_on_startpos();
    } catch (const std::exception& error) {
        std::cerr << "random_avoid_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "random_avoid_test passed\n";
    return 0;
}
