#include "kadoka/sabaku/sabaku_core.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::sabaku::AbObservation;
using kadoka::sabaku::calibrate_policy;
using kadoka::sabaku::CandidateMove;
using kadoka::sabaku::opposite;
using kadoka::sabaku::select_move;
using kadoka::sabaku::SelectionRequest;
using kadoka::sabaku::Side;
using kadoka::sabaku::StopReason;
using kadoka::sabaku::to_absolute_score;
using kadoka::sabaku::TuningDecision;
using kadoka::sabaku::TuningParameter;
using kadoka::sabaku::TuningPolicy;
using kadoka::sabaku::update_parameter;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_invalid: 関数が invalid_argument を送出することを確かめる],
//   処理: [1: 関数を呼ぶ] [2: invalid_argument なら成功とする],
//   引数: [call: 呼び出す関数] [message: 失敗理由],
//   戻り値: [],
//   エラー: [送出しなければruntime_error]
// }
template <typename Fn> void expect_invalid(Fn call, const std::string& message) {
    try {
        static_cast<void>(call());
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_request: 既定の入力（合法な候補2件・未終局・取消なし）を作る],
//   処理: [1: 候補を受け取って入力へ詰める],
//   引数: [candidates: 候補手の列],
//   戻り値: [request: 選択の入力],
//   副作用: [なし],
//   エラー: [なし]
// }
SelectionRequest make_request(const std::vector<CandidateMove>& candidates) {
    SelectionRequest request;
    request.candidates = candidates;
    request.seed = 7;
    request.node_budget = 100;
    return request;
}

// {
//   責務: [test_cancel_and_terminal: 取消と終局が候補より先に判定され、手を返さないことを検査する],
//   処理: [1: 取消済みの入力で Cancelled を確かめる] [2: 終局の入力で Terminal を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_cancel_and_terminal() {
    const std::vector<CandidateMove> candidates{{1, 10.0, true}, {2, 5.0, true}};

    SelectionRequest cancelled = make_request(candidates);
    cancelled.is_cancelled = [] { return true; };
    const auto cancelled_result = select_move(cancelled);
    require(cancelled_result.trace.stop_reason == StopReason::Cancelled, "cancel must stop before selection");
    require(!cancelled_result.move_id.has_value(), "cancelled selection must not return a move");

    SelectionRequest terminal = make_request(candidates);
    terminal.terminal = true;
    const auto terminal_result = select_move(terminal);
    require(terminal_result.trace.stop_reason == StopReason::Terminal, "terminal position must return Terminal");
    require(!terminal_result.move_id.has_value(), "terminal selection must not return a move");

    int calls = 0;
    SelectionRequest late_cancel = make_request(candidates);
    late_cancel.is_cancelled = [&calls] { return ++calls > 1; };
    const auto late_result = select_move(late_cancel);
    require(late_result.trace.stop_reason == StopReason::Cancelled, "cancel during scan must be honored");
    require(!late_result.move_id.has_value(), "late cancel must not return a move");
}

// {
//   責務: [test_empty_and_illegal_candidates: 空候補・非合法・評価なしの候補を NoCandidate として扱うことを検査する],
//   処理: [1: 空の列を確かめる] [2: 非合法と評価なしだけの列を確かめる] [3: 有効な候補が残る場合は Completed を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_empty_and_illegal_candidates() {
    const std::vector<CandidateMove> none;
    const auto empty_result = select_move(make_request(none));
    require(empty_result.trace.stop_reason == StopReason::NoCandidate, "empty candidates must be NoCandidate");
    require(empty_result.trace.considered == 0, "empty candidates must have considered 0");

    const std::vector<CandidateMove> unusable{{1, 9.0, false}, {2, std::nullopt, true}};
    const auto unusable_result = select_move(make_request(unusable));
    require(unusable_result.trace.stop_reason == StopReason::NoCandidate,
            "illegal or unscored only must be NoCandidate");

    const std::vector<CandidateMove> mixed{{1, 9.0, false}, {2, std::nullopt, true}, {3, -4.0, true}};
    const auto mixed_result = select_move(make_request(mixed));
    require(mixed_result.trace.stop_reason == StopReason::Completed, "one usable candidate must complete");
    require(mixed_result.move_id.value_or(-1) == 3, "only the usable candidate may be chosen");
    require(mixed_result.trace.considered == 1, "considered must count usable candidates only");
}

// {
//   責務: [test_ties_are_deterministic: 同点は seed で決まり、同じ seed では同じ手になり、seed を変えると同点の全候補に届くことを検査する],
//   処理: [1: 同点3件で同じ seed を2回呼び同一性を確かめる] [2: 多数の seed で全同点候補が選ばれることを確かめる] [3: 同点数を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_ties_are_deterministic() {
    const std::vector<CandidateMove> candidates{{10, 3.0, true}, {11, 3.0, true}, {12, 1.0, true}, {13, 3.0, true}};

    const auto first = select_move(make_request(candidates));
    const auto second = select_move(make_request(candidates));
    require(first.move_id == second.move_id, "same seed must choose the same tied move");
    require(first.trace.tie_count == 3, "tie_count must count only the best-scored candidates");
    require(first.best_score == 3.0, "best_score must be the maximum score");

    std::set<std::int32_t> chosen;
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        SelectionRequest request = make_request(candidates);
        request.seed = seed;
        chosen.insert(select_move(request).move_id.value_or(-1));
    }
    require(chosen == std::set<std::int32_t>({10, 11, 13}), "every tied candidate must be reachable by some seed");
}

// {
//   責務: [test_side_mirror: 手番側スコアで同じ局面を先後反転しても選ばれる手が変わらず、符号変換が往復で元に戻ることを検査する],
//   処理: [1: 先手番と後手番で同じ相対スコアを使い同じ手を確かめる] [2: 先手視点への変換の符号を確かめる] [3: 2回反転で元に戻ることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_side_mirror() {
    const std::vector<CandidateMove> candidates{{1, -2.0, true}, {2, 6.0, true}, {3, 1.5, true}};

    SelectionRequest first_side = make_request(candidates);
    first_side.side_to_move = Side::First;
    SelectionRequest second_side = make_request(candidates);
    second_side.side_to_move = Side::Second;
    require(select_move(first_side).move_id == select_move(second_side).move_id,
            "side-relative scores must choose the same move for both sides");

    require(to_absolute_score(4.0, Side::First) == 4.0, "first side keeps the score");
    require(to_absolute_score(4.0, Side::Second) == -4.0, "second side flips the score");
    require(opposite(opposite(Side::First)) == Side::First, "double opposite must return the original side");
    require(opposite(Side::Second) == Side::First, "opposite of second must be first");
}

// {
//   責務: [test_invalid_inputs: 非有限スコア・予算0・空の版・非有限の値を invalid_argument として拒否することを検査する],
//   処理: [1: 選択の不正入力を拒否する] [2: 変換の非有限値を拒否する] [3: 自動調整の不正な設定を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_invalid_inputs() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<CandidateMove> nan_candidates{{1, nan, true}};
    expect_invalid([&] { static_cast<void>(select_move(make_request(nan_candidates))); }, "NaN score must be rejected");

    const std::vector<CandidateMove> one{{1, 1.0, true}};
    SelectionRequest zero_budget = make_request(one);
    zero_budget.node_budget = 0;
    expect_invalid([&] { static_cast<void>(select_move(zero_budget)); }, "zero budget must be rejected");

    SelectionRequest empty_version = make_request(one);
    empty_version.version = "";
    expect_invalid([&] { static_cast<void>(select_move(empty_version)); }, "empty version must be rejected");

    expect_invalid([&] { static_cast<void>(to_absolute_score(nan, Side::First)); },
                   "non-finite score must be rejected");

    const TuningParameter parameter{"weight", 0.5, 0.0, 1.0, 0.1};
    expect_invalid([&] { static_cast<void>(update_parameter(parameter, AbObservation{0, 0, 0}, TuningPolicy{})); },
                   "zero games must be rejected");
    expect_invalid(
        [&] {
            static_cast<void>(
                update_parameter(TuningParameter{"w", 2.0, 0.0, 1.0, 0.1}, AbObservation{1, 0, 0}, TuningPolicy{}));
        },
        "value outside range must be rejected");
    expect_invalid(
        [&] {
            static_cast<void>(
                update_parameter(TuningParameter{"w", 0.5, 0.0, 1.0, 0.0}, AbObservation{1, 0, 0}, TuningPolicy{}));
        },
        "non-positive step must be rejected");
}

// {
//   責務: [test_tuning_update: 対局不足・差が小さい・候補が劣る・上限到達を保持し、十分な優位だけ試行値へ動かすことを検査する],
//   処理: [1: 対局不足で Hold を確かめる] [2: 差が小さい・劣る場合に保持を確かめる] [3: 優位で幅だけ動くことを確かめる] [4: 上限では Hold を確かめる] [5: 引き分けを0.5勝として数えることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_tuning_update() {
    const TuningParameter parameter{"weight", 0.5, 0.0, 1.0, 0.1};
    const TuningPolicy policy{200, 0.02};

    const auto short_run = update_parameter(parameter, AbObservation{150, 0, 0}, policy);
    require(short_run.decision == TuningDecision::Hold, "fewer games than min_games must hold");
    require(short_run.parameter.value == 0.5, "hold must keep the value");

    const auto close = update_parameter(parameter, AbObservation{102, 98, 0}, policy);
    require(close.decision == TuningDecision::Hold, "difference within margin must hold");

    const auto worse = update_parameter(parameter, AbObservation{60, 140, 0}, policy);
    require(worse.decision == TuningDecision::Hold && worse.parameter.value == 0.5, "worse candidate must hold");

    const auto better = update_parameter(parameter, AbObservation{130, 70, 0}, policy);
    require(better.decision == TuningDecision::Adopt, "clear advantage must adopt");
    require(std::abs(better.parameter.value - 0.6) < 1e-12, "adopt must move by one step");
    require(better.games == 200, "games must count all results");

    const TuningParameter at_max{"weight", 1.0, 0.0, 1.0, 0.1};
    const auto capped = update_parameter(at_max, AbObservation{130, 70, 0}, policy);
    require(capped.decision == TuningDecision::Hold && capped.parameter.value == 1.0, "cannot move beyond max");

    const auto draws = update_parameter(parameter, AbObservation{0, 0, 200}, policy);
    require(draws.candidate_rate == 0.5 && draws.decision == TuningDecision::Hold, "draws must count as half");
}

// {
//   責務: [test_policy_calibration: 累積の実測から採否の基準を更新し、境界に収めることを検査する],
//   処理: [1: 対局が無ければ基準を変えない] [2: 200局では余裕が 0.5/√200 で最少対局数が200になる] [3: 対局が多い場合は境界に収まる]
//         [4: 対局が少ない場合も境界に収まる] [5: 不正な現在の基準は拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_policy_calibration() {
    const TuningPolicy initial{200, 0.02};
    const auto unchanged = calibrate_policy(initial, AbObservation{0, 0, 0});
    require(unchanged.min_games == 200 && unchanged.adopt_margin == 0.02, "no games must keep the policy");

    const auto at_200 = calibrate_policy(initial, AbObservation{120, 80, 0});
    require(std::abs(at_200.adopt_margin - 0.5 / std::sqrt(200.0)) < 1e-12,
            "the margin must be one standard error of a 0.5 rate");
    require(at_200.min_games == 200, "the games needed for that margin must be 200");

    const auto many = calibrate_policy(initial, AbObservation{20000, 20000, 0});
    require(many.adopt_margin == 0.005 && many.min_games == 1000, "large evidence must stop at the bounds");

    const auto few = calibrate_policy(initial, AbObservation{2, 2, 0});
    require(few.adopt_margin == 0.1 && few.min_games == 50, "small evidence must stop at the other bounds");

    bool rejected = false;
    try {
        static_cast<void>(calibrate_policy(TuningPolicy{0, 0.02}, AbObservation{1, 0, 0}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a policy with zero min_games must be rejected");
}

} // namespace

int main() {
    try {
        test_cancel_and_terminal();
        test_empty_and_illegal_candidates();
        test_ties_are_deterministic();
        test_side_mirror();
        test_invalid_inputs();
        test_tuning_update();
        test_policy_calibration();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
