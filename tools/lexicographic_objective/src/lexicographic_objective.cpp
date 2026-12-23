#include "kadoka/lexicographic/lexicographic_objective.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::lexicographic {
namespace {

// {
//   責務: [require_unit: 値が有限かつ [0, 1] の範囲にあることを確かめる],
//   処理: [1: NaN と無限大を拒否する] [2: 範囲外を拒否する],
//   引数: [value: 検査する値] [label: エラーメッセージに入れる項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [値が非有限または範囲外なら std::invalid_argument]
// }
void require_unit(const double value, const std::string& label) {
    // NaN と無限大は比較が成り立たないため、先に有限性を確かめる。
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(label + " は有限かつ [0, 1] の値である必要があります");
}

// {
//   責務: [require_finite: 値が有限であることを確かめる],
//   処理: [1: NaN と無限大を拒否する],
//   引数: [value: 検査する値] [label: エラーメッセージに入れる項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [値が非有限なら std::invalid_argument]
// }
void require_finite(const double value, const std::string& label) {
    if (!std::isfinite(value))
        throw std::invalid_argument(label + " は有限の値である必要があります");
}

// {
//   責務: [validate_candidate: 1候補の特徴量が契約を満たすか検査する],
//   処理: [1: loss_risk・win_conversion・opponent_pressure を [0, 1] として検査する] [2: secondary を有限値として検査する],
//   引数: [feature: 検査する特徴量],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [契約違反なら std::invalid_argument]
// }
void validate_candidate(const CandidateFeatures& feature) {
    require_unit(feature.loss_risk, "loss_risk");
    require_unit(feature.win_conversion, "win_conversion");
    require_unit(feature.opponent_pressure, "opponent_pressure");
    require_finite(feature.secondary, "secondary");
}

// {
//   責務: [validate_config: 目的関数の設定が契約を満たすか検査する],
//   処理: [1: 閾値と各許容差を [0, 1] として検査する],
//   引数: [config: 検査する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [契約違反なら std::invalid_argument]
// }
void validate_config(const ObjectiveConfig& config) {
    require_unit(config.catastrophic_threshold, "catastrophic_threshold");
    require_unit(config.loss_epsilon, "loss_epsilon");
    require_unit(config.win_epsilon, "win_epsilon");
    require_unit(config.pressure_epsilon, "pressure_epsilon");
}

// {
//   責務: [keep_within: 値の列のうち、最良から許容差以内の位置だけを残す],
//   処理: [1: 候補の中の最良値を求める] [2: 最良から epsilon 以内の位置を入力順に残す],
//   引数: [candidates: 特徴量の列] [indices: 対象の位置の列] [value_of: 特徴量から比べる値を取り出す関数] [best_is_max: true なら最大を最良とする] [epsilon: 同程度とみなす許容差],
//   戻り値: [kept: 残した位置の列（入力順）],
//   副作用: [なし],
//   エラー: [対象が空なら空を返す]
// }
template <typename ValueOf>
std::vector<std::size_t> keep_within(std::span<const CandidateFeatures> candidates,
                                     const std::vector<std::size_t>& indices, ValueOf value_of, const bool best_is_max,
                                     const double epsilon) {
    if (indices.empty())
        return {};
    // 最良値は対象の中から求める。最大を最良とする場合と最小を最良とする場合を分ける。
    double best = value_of(candidates[indices.front()]);
    for (const std::size_t index : indices) {
        const double value = value_of(candidates[index]);
        if (best_is_max ? value > best : value < best)
            best = value;
    }
    std::vector<std::size_t> kept;
    for (const std::size_t index : indices) {
        const double value = value_of(candidates[index]);
        // 最良からの差が許容差以内なら同程度として次の段へ送る。
        const double gap = best_is_max ? best - value : value - best;
        if (gap <= epsilon)
            kept.push_back(index);
    }
    return kept;
}

} // namespace

// {
//   責務: [LexicographicObjective: 閾値と許容差を指定して目的関数を作る],
//   処理: [1: 閾値と許容差が [0, 1] の有限値か確かめる] [2: 設定を保持する],
//   引数: [config: 危険の閾値と各段の許容差],
//   戻り値: [objective: 作った目的関数],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 値が非有限または [0, 1] の範囲外の場合]
// }
LexicographicObjective::LexicographicObjective(ObjectiveConfig config) : config_(config) {
    validate_config(config_);
}

// {
//   責務: [choose: 合法手ごとの特徴量から辞書順で1手を選ぶ],
//   処理: [1: 特徴量の値域を検査する] [2: 危険でない候補を残す] [3: 危険でない候補が無ければ least-bad を選ぶ]
//         [4: loss_risk 最小から loss_epsilon 以内を残す] [5: win_conversion の最良から win_epsilon 以内を残す]
//         [6: opponent_pressure の最良から pressure_epsilon 以内を残す] [7: secondary 最大を選び、同点は入力順で先にする],
//   引数: [candidates: 合法手と1対1に対応する特徴量の列（順序が同点処理の基準になる）],
//   戻り値: [choice: 選ばれた位置と least-bad 接続の有無。候補が空なら nullopt],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 特徴量が非有限または範囲外の場合]
// }
std::optional<ObjectiveChoice> LexicographicObjective::choose(std::span<const CandidateFeatures> candidates) const {
    if (candidates.empty())
        return std::nullopt;
    for (const CandidateFeatures& feature : candidates)
        validate_candidate(feature);

    // 全位置を入力順に並べた列から、段ごとに候補を絞る。
    std::vector<std::size_t> all(candidates.size());
    for (std::size_t i = 0; i < all.size(); ++i)
        all[i] = i;

    // 段1: 危険とみなさない候補（loss_risk が閾値未満）を残す。
    std::vector<std::size_t> safe;
    for (const std::size_t index : all) {
        if (candidates[index].loss_risk < config_.catastrophic_threshold)
            safe.push_back(index);
    }
    // 全候補が危険なら、負けにくさが最小の手（least-bad）を入力順で先の手から選ぶ。
    if (safe.empty()) {
        const auto least_bad =
            keep_within(candidates, all, [](const CandidateFeatures& f) { return f.loss_risk; }, false, 0.0);
        return ObjectiveChoice{least_bad.front(), true};
    }

    // 段2: 負けにくさが最小の手から loss_epsilon 以内の候補だけを残す（同程度の安全性）。
    const auto safest = keep_within(
        candidates, safe, [](const CandidateFeatures& f) { return f.loss_risk; }, false, config_.loss_epsilon);

    // 段3: 勝ち切りの度合いが最良から win_epsilon 以内の候補だけを残す。
    const auto winning = keep_within(
        candidates, safest, [](const CandidateFeatures& f) { return f.win_conversion; }, true, config_.win_epsilon);

    // 段4: 相手への判断要求が最良から pressure_epsilon 以内の候補だけを残す。
    const auto pressing = keep_within(
        candidates, winning, [](const CandidateFeatures& f) { return f.opponent_pressure; }, true,
        config_.pressure_epsilon);

    // 段5: 副次的な有用度が最大の候補を選ぶ。同点は入力順で先の候補を選ぶ。
    std::size_t chosen = pressing.front();
    for (const std::size_t index : pressing) {
        if (candidates[index].secondary > candidates[chosen].secondary)
            chosen = index;
    }
    return ObjectiveChoice{chosen, false};
}

} // namespace kadoka::lexicographic
