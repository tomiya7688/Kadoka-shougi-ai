#include "kadoka/sabaku/sabaku_core.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::sabaku {
namespace {

// {
//   責務: [採否の基準を実測で更新するときの境界（#304）。実測の値をこの範囲に収め、対局数が増えても基準が暴走しないようにする],
//   補足: [kMinAdoptMargin・kMaxAdoptMargin: 採用の余裕の下限・上限] [kMinMinGames・kMaxMinGames: 最少対局数の下限・上限]
// }
constexpr double kMinAdoptMargin = 0.005;
constexpr double kMaxAdoptMargin = 0.1;
constexpr std::size_t kMinMinGames = 50;
constexpr std::size_t kMaxMinGames = 1000;

// {
//   責務: [splitmix64: seed から決定的な64ビット値を作り、同点候補の選択に使う],
//   処理: [1: 状態を加算する] [2: 混合して返す],
//   引数: [state: 内部状態（参照で更新する）],
//   戻り値: [value: 混合後の64ビット値],
//   副作用: [state を更新する],
//   エラー: [なし]
// }
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

// {
//   責務: [validate_request: 選択の入力が使える値かを確かめる],
//   処理: [1: 予算が1以上か確かめる] [2: 版が空でないか確かめる] [3: 評価済みの候補のスコアが有限か確かめる],
//   引数: [request: 検査する入力],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正なら invalid_argument]
// }
void validate_request(const SelectionRequest& request) {
    if (request.node_budget == 0)
        throw std::invalid_argument("node_budget must be at least 1");
    if (request.version.empty())
        throw std::invalid_argument("version must not be empty");
    for (const CandidateMove& candidate : request.candidates) {
        if (candidate.score.has_value() && !std::isfinite(*candidate.score))
            throw std::invalid_argument("candidate score must be finite when present");
    }
}

// {
//   責務: [make_trace: 入力から追跡情報の土台を作る],
//   処理: [1: 版・seed・予算を写す],
//   引数: [request: 選択の入力],
//   戻り値: [trace: 停止理由以外が入った追跡情報],
//   副作用: [なし],
//   エラー: [なし]
// }
SelectionTrace make_trace(const SelectionRequest& request) {
    SelectionTrace trace;
    trace.version = request.version;
    trace.seed = request.seed;
    trace.node_budget = request.node_budget;
    return trace;
}

} // namespace

// {
//   責務: [select_move: 候補手から1手を決定的に選ぶ。取消・終局・空候補を先に判定し、最高スコアの同点は seed で決める],
//   処理: [1: 入力を検査する] [2: 取消なら Cancelled を返す] [3: 終局なら Terminal を返す]
//         [4: 合法かつスコアありの候補を集める] [5: 候補が無ければ NoCandidate を返す] [6: 最高スコアの候補を集め、seed で1つ選ぶ]
//   引数: [request: 選択の入力]
//   戻り値: [result: 選んだ手と追跡情報]
//   副作用: [is_cancelled を呼ぶ]
//   エラー: [スコアが非有限、予算が0、版が空なら invalid_argument]
// }
SelectionResult select_move(const SelectionRequest& request) {
    validate_request(request);

    SelectionResult result;
    result.trace = make_trace(request);

    if (request.is_cancelled && request.is_cancelled()) {
        result.trace.stop_reason = StopReason::Cancelled;
        return result;
    }
    if (request.terminal) {
        result.trace.stop_reason = StopReason::Terminal;
        return result;
    }

    std::vector<const CandidateMove*> eligible;
    for (const CandidateMove& candidate : request.candidates) {
        if (candidate.legal && candidate.score.has_value())
            eligible.push_back(&candidate);
    }
    result.trace.considered = eligible.size();

    if (request.is_cancelled && request.is_cancelled()) {
        result.trace.stop_reason = StopReason::Cancelled;
        return result;
    }
    if (eligible.empty()) {
        result.trace.stop_reason = StopReason::NoCandidate;
        return result;
    }

    double best = eligible.front()->score.value();
    for (const CandidateMove* candidate : eligible)
        best = std::max(best, candidate->score.value());

    std::vector<const CandidateMove*> tied;
    for (const CandidateMove* candidate : eligible) {
        if (candidate->score.value() == best)
            tied.push_back(candidate);
    }
    result.trace.tie_count = tied.size();

    std::uint64_t state = request.seed;
    const std::size_t index = static_cast<std::size_t>(splitmix64(state) % tied.size());

    result.move_id = tied[index]->move_id;
    result.best_score = best;
    result.trace.stop_reason = StopReason::Completed;
    return result;
}

// {
//   責務: [to_absolute_score: 手番側から見たスコアを先手視点へ変換する。後手番なら符号を反転する],
//   処理: [1: スコアが有限か確かめる] [2: 先手なら、そのまま返す] [3: 後手なら符号を反転する],
//   引数: [score: 手番側から見たスコア] [side: 手番],
//   戻り値: [absolute: 先手視点のスコア],
//   副作用: [なし],
//   エラー: [スコアが非有限なら invalid_argument]
// }
double to_absolute_score(const double score, const Side side) {
    if (!std::isfinite(score))
        throw std::invalid_argument("score must be finite");
    return side == Side::First ? score : -score;
}

// {
//   責務: [opposite: 先後を反転した手番を返す],
//   処理: [1: First なら Second を返す] [2: Second なら First を返す],
//   引数: [side: 手番],
//   戻り値: [other: 反対側の手番],
//   副作用: [なし],
//   エラー: [なし]
// }
Side opposite(const Side side) {
    return side == Side::First ? Side::Second : Side::First;
}

// {
//   責務: [update_parameter: リーグ対局の集計から、試行値（現在値 + 幅）へ動かすか現在値を保つかを決める。リーグを繰り返すたびに呼ぶことで自動調整する],
//   処理: [1: 設定と基準を検査する] [2: 対局数が最少数に満たなければ Hold] [3: 候補勝率が 0.5 + 余裕以上なら試行値へ動かし、範囲内に収める]
//         [4: それ以外（候補が劣る・差が小さい・上限で動けない）は Hold し現在値を保つ],
//   引数: [parameter: 現在の設定] [observation: 対局集計] [policy: 採否の基準],
//   戻り値: [update: 更新後の設定と判定],
//   副作用: [なし（呼び出し側が結果を保存する）],
//   エラー: [範囲・幅・余裕が不正、または対局数が0なら invalid_argument]
// }
TuningUpdate update_parameter(const TuningParameter& parameter, const AbObservation& observation,
                              const TuningPolicy& policy) {
    if (!std::isfinite(parameter.value) || !std::isfinite(parameter.min_value) || !std::isfinite(parameter.max_value) ||
        !std::isfinite(parameter.step))
        throw std::invalid_argument("tuning parameter values must be finite");
    if (parameter.min_value > parameter.max_value)
        throw std::invalid_argument("tuning parameter min must not exceed max");
    if (parameter.value < parameter.min_value || parameter.value > parameter.max_value)
        throw std::invalid_argument("tuning parameter value must be within [min, max]");
    if (!(parameter.step > 0.0))
        throw std::invalid_argument("tuning parameter step must be positive");
    if (!std::isfinite(policy.adopt_margin) || policy.adopt_margin < 0.0 || policy.adopt_margin >= 0.5)
        throw std::invalid_argument("adopt_margin must be within [0, 0.5)");

    const std::size_t games = observation.wins + observation.losses + observation.draws;
    if (games == 0)
        throw std::invalid_argument("observation must contain at least one game");

    TuningUpdate update;
    update.parameter = parameter;
    update.games = games;
    update.candidate_rate = (static_cast<double>(observation.wins) + 0.5 * static_cast<double>(observation.draws)) /
                            static_cast<double>(games);

    if (games < policy.min_games)
        return update;
    if (update.candidate_rate < 0.5 + policy.adopt_margin)
        return update;

    const double moved = std::min(parameter.value + parameter.step, parameter.max_value);
    if (moved == parameter.value)
        return update;

    update.parameter.value = moved;
    update.decision = TuningDecision::Adopt;
    return update;
}

// {
//   責務: [calibrate_policy: 全サイクルの累積 A/B 実測から採否の基準（最少対局数・採用の余裕）を更新する。候補勝率が0.5のときの標準誤差 0.5/√N を採用の余裕とし、その余裕に見合う対局数を最少対局数とする。どちらも境界内に収める（#304）],
//   処理: [1: 現在の基準を検査する] [2: 累積対局数が0なら現在の基準を返す] [3: 余裕を 0.5/√N にし境界に収める]
//         [4: 最少対局数を 0.25/余裕² の四捨五入にし境界に収める],
//   引数: [current: 現在の基準] [cumulative: 全サイクルの累積集計],
//   戻り値: [policy: 更新後の基準],
//   副作用: [なし（呼び出し側が学習状態として保存する）],
//   エラー: [現在の余裕が範囲外、または最少対局数が0なら invalid_argument]
// }
TuningPolicy calibrate_policy(const TuningPolicy& current, const AbObservation& cumulative) {
    if (!std::isfinite(current.adopt_margin) || current.adopt_margin < 0.0 || current.adopt_margin >= 0.5)
        throw std::invalid_argument("adopt_margin must be within [0, 0.5)");
    if (current.min_games == 0)
        throw std::invalid_argument("min_games must be at least 1");

    const std::size_t games = cumulative.wins + cumulative.losses + cumulative.draws;
    if (games == 0)
        return current;

    // 候補勝率が0.5のときの標準誤差は 0.5/√N。これを採用の余裕にして、データが増えるほど狭める
    const double standard_error = 0.5 / std::sqrt(static_cast<double>(games));
    TuningPolicy next;
    next.adopt_margin = std::clamp(standard_error, kMinAdoptMargin, kMaxAdoptMargin);
    // 余裕がちょうど1標準誤差になる対局数 (0.5/余裕)^2 を最少対局数にする
    const double needed = std::round(0.25 / (next.adopt_margin * next.adopt_margin));
    next.min_games = static_cast<std::size_t>(
        std::clamp(needed, static_cast<double>(kMinMinGames), static_cast<double>(kMaxMinGames)));
    return next;
}

} // namespace kadoka::sabaku
