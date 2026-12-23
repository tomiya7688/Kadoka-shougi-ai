#include "kadoka/position.hpp"
#include "kadoka/uncertainty_escalation/escalation_policy.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveEvaluator;
using kadoka::bad_move::BadMoveScore;
using kadoka::escalation::DecisionKind;
using kadoka::escalation::EscalationConfig;
using kadoka::escalation::EscalationDecision;
using kadoka::escalation::EscalationExecutor;
using kadoka::escalation::EscalationLevel;
using kadoka::escalation::EscalationReason;
using kadoka::escalation::TimeContext;
using kadoka::escalation::UncertaintyExtras;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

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
//   責務: [make_move: 移動元と行先で区別できる指し手を作る],
//   処理: [1: 移動元と行先を設定する],
//   引数: [index: 区別用の番号（行先の段に使う）],
//   戻り値: [move: 作った指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move make_move(const std::uint8_t index) {
    Move move{};
    move.from = Square{1, 7};
    move.to = Square{static_cast<std::uint8_t>(1 + index), 3};
    return move;
}

// {
//   責務: [ScriptedEvaluator: 指定の badness と confidence を入力順に返す試験用の評価器],
//   フィールド: [values_: 入力順の (badness, confidence) の列]
// }
class ScriptedEvaluator final : public BadMoveEvaluator {
  public:
    // {
    //   責務: [ScriptedEvaluator: 評価値の列を受け取る],
    //   引数: [values: 入力順の (badness, confidence)],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit ScriptedEvaluator(std::vector<std::pair<double, double>> values) : values_(std::move(values)) {}

    // {
    //   責務: [name: 試験用の名前を返す],
    //   戻り値: [name: "scripted"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string_view name() const noexcept override {
        return "scripted";
    }

    // {
    //   責務: [evaluate: 入力順に決められた値を返す],
    //   処理: [1: 候補の件数だけ対応する値を並べる],
    //   引数: [position: 未使用] [legal_moves: 合法手],
    //   戻り値: [evaluation: 合法手ごとの評価],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] BadMoveEvaluation evaluate(const Position& position,
                                             std::span<const Move> legal_moves) const override {
        (void)position;
        BadMoveEvaluation evaluation;
        for (std::size_t i = 0; i < legal_moves.size(); ++i) {
            BadMoveScore score;
            score.move = legal_moves[i];
            score.badness = values_[i].first;
            score.confidence = values_[i].second;
            evaluation.moves.push_back(score);
        }
        return evaluation;
    }

  private:
    std::vector<std::pair<double, double>> values_;
};

// {
//   責務: [ScriptedExecutor: 深い評価の結果を固定で返し、受け取った seed を記録する試験用の executor],
//   フィールド: [values_: 入力順の (badness, confidence)] [seeds_: 受け取った seed の履歴]
// }
class ScriptedExecutor final : public EscalationExecutor {
  public:
    // {
    //   責務: [ScriptedExecutor: 深い評価の値を受け取る],
    //   引数: [values: 入力順の (badness, confidence)],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit ScriptedExecutor(std::vector<std::pair<double, double>> values) : values_(std::move(values)) {}

    // {
    //   責務: [deepen: 固定の深い評価を返し、seed を記録する],
    //   処理: [1: seed を記録する] [2: 候補の件数だけ対応する値を並べる],
    //   引数: [level: 未使用] [position: 未使用] [legal_moves: 合法手] [seed: 決定的な seed],
    //   戻り値: [evaluation: 深い評価],
    //   副作用: [seeds_ に seed を追加する],
    //   エラー: [なし]
    // }
    [[nodiscard]] BadMoveEvaluation deepen(EscalationLevel level, const Position& position,
                                           std::span<const Move> legal_moves, std::uint64_t seed) const override {
        (void)level;
        (void)position;
        seeds_.push_back(seed);
        BadMoveEvaluation evaluation;
        for (std::size_t i = 0; i < legal_moves.size(); ++i) {
            BadMoveScore score;
            score.move = legal_moves[i];
            score.badness = values_[i].first;
            score.confidence = values_[i].second;
            evaluation.moves.push_back(score);
        }
        return evaluation;
    }

    // {
    //   責務: [seeds: 受け取った seed の履歴を返す],
    //   戻り値: [seeds: 受け取った順の seed],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::vector<std::uint64_t>& seeds() const noexcept {
        return seeds_;
    }

  private:
    std::vector<std::pair<double, double>> values_;
    mutable std::vector<std::uint64_t> seeds_;
};

// {
//   責務: [legal_moves_of: 件数分の合法手の列を作る],
//   処理: [1: make_move で件数分作る],
//   引数: [count: 件数],
//   戻り値: [moves: 合法手の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<Move> legal_moves_of(const std::size_t count) {
    std::vector<Move> moves;
    for (std::size_t i = 0; i < count; ++i)
        moves.push_back(make_move(static_cast<std::uint8_t>(i)));
    return moves;
}

// {
//   責務: [test_clean_position_is_confident: 迷いの無い局面は L0 のまま信頼できる安全手を選ぶことを確かめる],
//   処理: [1: 安全で信頼度の高い候補1つ・危険な候補1つを評価する] [2: 追加探索が起きないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_clean_position_is_confident() {
    const ScriptedEvaluator evaluator({{0.05, 0.95}, {0.9, 0.95}});
    const auto moves = legal_moves_of(2);
    const EscalationDecision decision =
        kadoka::escalation::decide_with_escalation(Position::startpos(), moves, evaluator, nullptr, EscalationConfig{},
                                                   TimeContext{10000, 0, 2}, UncertaintyExtras{}, 7);
    require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, moves[0]),
            "clean case must pick the safe move");
    require(decision.telemetry.kind == DecisionKind::SafeConfident, "clean case must be SafeConfident");
    require(decision.telemetry.reasons.empty(), "clean case must have no escalation reason");
    require(decision.telemetry.reached_level == EscalationLevel::L0, "clean case must stay at L0");
}

// {
//   責務: [test_low_confidence_is_not_safe: 信頼度の低い安全候補は安全扱いせず、信頼できる候補を選ぶことを確かめる],
//   処理: [1: 低信頼で安全に見える候補と、信頼できる危険な候補を評価する] [2: 低信頼の候補が選ばれないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_low_confidence_is_not_safe() {
    const ScriptedEvaluator evaluator({{0.1, 0.2}, {0.6, 0.9}});
    const auto moves = legal_moves_of(2);
    const EscalationDecision decision =
        kadoka::escalation::decide_with_escalation(Position::startpos(), moves, evaluator, nullptr, EscalationConfig{},
                                                   TimeContext{0, 0, 2}, UncertaintyExtras{}, 1);
    require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, moves[1]),
            "low confidence safe-looking move must not be chosen");
    require(decision.telemetry.kind == DecisionKind::LeastBadAllUnsafe,
            "without confident safe move the least-bad confident move is returned");
    require(decision.telemetry.reasons.size() >= 1, "low confidence must produce a reason");
}

// {
//   責務: [test_unknown_only_returns_min_risk: 全候補の信頼度が低い時は最小リスクの手を返すが安全とは記録しないことを確かめる],
//   処理: [1: 全候補の信頼度を閾値未満にする] [2: 最小 badness の手と MinRiskUnknown を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_unknown_only_returns_min_risk() {
    const ScriptedEvaluator evaluator({{0.1, 0.2}, {0.4, 0.3}});
    const auto moves = legal_moves_of(2);
    const EscalationDecision decision =
        kadoka::escalation::decide_with_escalation(Position::startpos(), moves, evaluator, nullptr, EscalationConfig{},
                                                   TimeContext{0, 0, 2}, UncertaintyExtras{}, 1);
    require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, moves[0]),
            "unknown-only case must return the minimum-risk move");
    require(decision.telemetry.kind == DecisionKind::MinRiskUnknown, "unknown-only case must be MinRiskUnknown");
}

// {
//   責務: [test_escalation_resolves_uncertainty: 低信頼の判定が追加探索で確かめられ、安全と記録されることを確かめる],
//   処理: [1: L0 では低信頼、L1 の深い評価で信頼できる安全手になる] [2: budget 10 単位で L1 に到達し seed が渡ることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_escalation_resolves_uncertainty() {
    const ScriptedEvaluator evaluator({{0.1, 0.2}, {0.9, 0.95}, {0.8, 0.95}});
    const ScriptedExecutor executor({{0.1, 0.9}, {0.9, 0.95}, {0.8, 0.95}});
    const auto moves = legal_moves_of(3);
    const EscalationDecision decision = kadoka::escalation::decide_with_escalation(
        Position::startpos(), moves, evaluator, &executor, EscalationConfig{}, TimeContext{1000, 0, 3},
        UncertaintyExtras{}, 42);
    require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, moves[0]),
            "escalation must resolve to the now-confident safe move");
    require(decision.telemetry.kind == DecisionKind::SafeAfterEscalation, "must be SafeAfterEscalation");
    require(decision.telemetry.reached_level == EscalationLevel::L1, "budget 10 units must reach L1");
    require(decision.telemetry.spent_units == 10, "L1 must spend its cost");
    require(executor.seeds().size() == 1 && executor.seeds()[0] == 43, "executor must receive seed + level");
}

// {
//   責務: [test_budget_exhausted_is_not_safe: budget が無い時は深めず、不確実な候補を安全扱いしないことを確かめる],
//   処理: [1: 持ち時間が min_time_ms 未満にする] [2: 深い評価器があっても呼ばれず、低信頼の安全候補が選ばれないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_budget_exhausted_is_not_safe() {
    const ScriptedEvaluator evaluator({{0.05, 0.1}, {0.7, 0.9}});
    const ScriptedExecutor executor({{0.05, 0.99}, {0.7, 0.9}});
    const auto moves = legal_moves_of(2);
    const EscalationDecision decision =
        kadoka::escalation::decide_with_escalation(Position::startpos(), moves, evaluator, &executor,
                                                   EscalationConfig{}, TimeContext{500, 0, 2}, UncertaintyExtras{}, 5);
    require(executor.seeds().empty(), "no budget must not call the executor");
    require(decision.telemetry.reached_level == EscalationLevel::L0, "no budget must stay at L0");
    require(decision.telemetry.budget_units == 0, "short time must give zero units");
    require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, moves[1]),
            "unknown safe-looking move must not be chosen after budget exhaustion");
}

// {
//   責務: [test_all_unsafe_returns_least_bad: 全候補が危険なら追加探索を要求し、尽きたら least-bad を返すことを確かめる],
//   処理: [1: 全候補の badness を閾値以上にする] [2: AllUnsafe が立つことと least-bad の手を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_all_unsafe_returns_least_bad() {
    const ScriptedEvaluator evaluator({{0.8, 0.9}, {0.6, 0.9}, {0.95, 0.9}});
    const auto moves = legal_moves_of(3);
    const EscalationDecision decision =
        kadoka::escalation::decide_with_escalation(Position::startpos(), moves, evaluator, nullptr, EscalationConfig{},
                                                   TimeContext{0, 0, 3}, UncertaintyExtras{}, 0);
    require(decision.move.has_value() && kadoka::bad_move::same_move(*decision.move, moves[1]),
            "all-unsafe must return the least-bad move, not nullopt");
    require(decision.telemetry.kind == DecisionKind::LeastBadAllUnsafe, "must be LeastBadAllUnsafe");
    require(decision.telemetry.required_level == EscalationLevel::L2, "all unsafe must require L2");
    bool has_all_unsafe = false;
    for (const auto reason : decision.telemetry.reasons)
        has_all_unsafe = has_all_unsafe || reason == EscalationReason::AllUnsafe;
    require(has_all_unsafe, "all unsafe reason must be recorded");
}

// {
//   責務: [test_required_level_mapping: 理由から要求レベルを決める規則を確かめる],
//   処理: [1: 理由なしは L0] [2: 単独の理由は L1] [3: 強い理由は L2] [4: allow_l3 の有無で L3 が決まる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_required_level_mapping() {
    EscalationConfig config{};
    using R = EscalationReason;
    require(kadoka::escalation::required_level({}, config) == EscalationLevel::L0, "no reason must be L0");
    require(kadoka::escalation::required_level({R::LowConfidence}, config) == EscalationLevel::L1,
            "single weak reason must be L1");
    require(kadoka::escalation::required_level({R::HeadConflict}, config) == EscalationLevel::L2,
            "head conflict must be L2");
    require(kadoka::escalation::required_level({R::LowConfidence, R::CloseTop}, config) == EscalationLevel::L2,
            "two reasons must be L2");
    require(kadoka::escalation::required_level({R::EvaluatorDisagreement}, config) == EscalationLevel::L1,
            "disagreement without allow_l3 must be L1");
    config.allow_l3 = true;
    require(kadoka::escalation::required_level({R::EvaluatorDisagreement}, config) == EscalationLevel::L3,
            "disagreement with allow_l3 must be L3");
}

// {
//   責務: [test_budget_mapping: 時間・候補数・critical から budget と最大レベルを決めることを確かめる],
//   処理: [1: 持ち時間不足は 0] [2: 候補数の上限で頭打ちになる] [3: critical で単位が増える] [4: 単位からレベルを決める],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_budget_mapping() {
    const EscalationConfig config{};
    const auto short_time = kadoka::escalation::make_budget(TimeContext{999, 0, 10}, UncertaintyExtras{}, config);
    require(short_time.units == 0 && short_time.max_level == EscalationLevel::L0, "short time must give no budget");

    // 40 単位は per_candidate 上限 4*3=12 で頭打ちになり、L1 まで。
    const auto capped = kadoka::escalation::make_budget(TimeContext{4000, 0, 3}, UncertaintyExtras{}, config);
    require(capped.units == 12 && capped.max_level == EscalationLevel::L1, "candidate cap must limit the units");

    const auto normal = kadoka::escalation::make_budget(TimeContext{4000, 0, 10}, UncertaintyExtras{}, config);
    require(normal.units == 40 && normal.max_level == EscalationLevel::L2, "40 units must reach L2");

    UncertaintyExtras critical{};
    critical.critical_state = true;
    const auto bonus = kadoka::escalation::make_budget(TimeContext{1000, 0, 10}, critical, config);
    require(bonus.units == 30, "critical state must add the bonus units");
    require(bonus.max_level == EscalationLevel::L1, "30 units must reach L1 only");
}

// {
//   責務: [test_determinism: 同じ入力と seed なら判断の記録まで同じになることを確かめる],
//   処理: [1: 同じ入力で2回判断する] [2: 手と telemetry の主要な値が一致することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_determinism() {
    const ScriptedEvaluator evaluator({{0.1, 0.2}, {0.9, 0.95}, {0.8, 0.95}});
    const ScriptedExecutor executor({{0.1, 0.9}, {0.9, 0.95}, {0.8, 0.95}});
    const auto moves = legal_moves_of(3);
    const auto first =
        kadoka::escalation::decide_with_escalation(Position::startpos(), moves, evaluator, &executor,
                                                   EscalationConfig{}, TimeContext{1000, 0, 3}, UncertaintyExtras{}, 9);
    const auto second =
        kadoka::escalation::decide_with_escalation(Position::startpos(), moves, evaluator, &executor,
                                                   EscalationConfig{}, TimeContext{1000, 0, 3}, UncertaintyExtras{}, 9);
    require(first.move.has_value() && second.move.has_value() && kadoka::bad_move::same_move(*first.move, *second.move),
            "same input must pick the same move");
    require(first.telemetry.kind == second.telemetry.kind &&
                first.telemetry.spent_units == second.telemetry.spent_units &&
                first.telemetry.reasons == second.telemetry.reasons,
            "same input must record the same telemetry");
}

// {
//   責務: [test_empty_and_invalid_inputs: 合法手が無い場合と不正な設定・追加値を拒否することを確かめる],
//   処理: [1: 合法手が無ければ NoLegalMove] [2: l1 > l2 の設定を拒否する] [3: NaN の不一致を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_empty_and_invalid_inputs() {
    const ScriptedEvaluator evaluator({{0.1, 0.9}});
    const EscalationDecision empty =
        kadoka::escalation::decide_with_escalation(Position::startpos(), std::span<const Move>{}, evaluator, nullptr,
                                                   EscalationConfig{}, TimeContext{}, UncertaintyExtras{}, 0);
    require(!empty.move.has_value() && empty.telemetry.kind == DecisionKind::NoLegalMove,
            "empty legal moves must give NoLegalMove");

    EscalationConfig inverted{};
    inverted.l1_cost = 50;
    bool rejected = false;
    try {
        kadoka::escalation::validate_config(inverted);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "inverted level costs must be rejected");

    UncertaintyExtras bad{};
    bad.evaluator_disagreement = std::numeric_limits<double>::quiet_NaN();
    rejected = false;
    try {
        (void)kadoka::escalation::make_signal(BadMoveEvaluation{}, EscalationConfig{}, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN disagreement must be rejected");
}

} // namespace

// {
//   責務: [main: 追加探索方針の試験を順に実行し、失敗があれば終了コードを非0にする],
//   処理: [1: 各試験を実行する] [2: 例外を失敗として報告する],
//   引数: [なし],
//   戻り値: [終了コード: 成功なら0],
//   副作用: [標準出力と標準エラーに結果を出す],
//   エラー: [試験の失敗は標準エラーに出し、1を返す]
// }
int main() {
    try {
        test_clean_position_is_confident();
        test_low_confidence_is_not_safe();
        test_unknown_only_returns_min_risk();
        test_escalation_resolves_uncertainty();
        test_budget_exhausted_is_not_safe();
        test_all_unsafe_returns_least_bad();
        test_required_level_mapping();
        test_budget_mapping();
        test_determinism();
        test_empty_and_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "uncertainty_escalation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "uncertainty_escalation_test passed\n";
    return 0;
}
