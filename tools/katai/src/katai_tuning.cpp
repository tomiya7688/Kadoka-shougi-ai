#include "kadoka/katai/katai_tuning.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::katai {

namespace {

// {
//   責務: [require_unit: 値が [0, 1] の有限値であることを確かめる],
//   処理: [1: NaN・無限大・範囲外なら例外を送出する],
//   引数: [value: 確かめる値] [name: 例外メッセージに出す項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 値が [0, 1] の有限値でない場合]
// }
void require_unit(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は [0, 1] の有限値である必要があります");
}

} // namespace

// {
//   責務: [update_katai_thresholds: 集計から安全閾値を1ステップだけ動かし、新しい設定を返す],
//   処理: [1: 設定・方針・集計の値を検査する] [2: 対局数または判断数が 0 なら設定をそのまま返す]
//         [3: 敗率が上限を超えたら閾値を step だけ下げる] [4: そうでなく least-bad 率が上限を超えたら閾値を step だけ上げる]
//         [5: 閾値を [min, max] に収める。信頼度の下限は変えない],
//   引数: [current: 現在の安全手選択の設定] [summary: リーグ対局の集計] [policy: 更新の方針],
//   戻り値: [config: 更新後の安全手選択の設定],
//   副作用: [なし],
//   エラー: [値が範囲外・非有限・件数の矛盾・閾値の範囲の逆転がある場合 std::invalid_argument]
// }
bad_move::SafetySelectionConfig update_katai_thresholds(const bad_move::SafetySelectionConfig& current,
                                                        const LeagueTuningSummary& summary,
                                                        const KataiTuningPolicy& policy) {
    require_unit(current.unsafe_threshold, "unsafe_threshold");
    require_unit(current.min_confidence, "min_confidence");

    if (!std::isfinite(policy.step) || policy.step <= 0.0 || policy.step > 1.0)
        throw std::invalid_argument("step は (0, 1] の有限値である必要があります");
    require_unit(policy.min_unsafe_threshold, "min_unsafe_threshold");
    require_unit(policy.max_unsafe_threshold, "max_unsafe_threshold");
    if (policy.min_unsafe_threshold > policy.max_unsafe_threshold)
        throw std::invalid_argument("min_unsafe_threshold は max_unsafe_threshold 以下である必要があります");
    require_unit(policy.max_loss_rate, "max_loss_rate");
    require_unit(policy.max_least_bad_rate, "max_least_bad_rate");

    if (summary.losses > summary.games)
        throw std::invalid_argument("losses は games 以下である必要があります");
    if (summary.least_bad_decisions > summary.decisions)
        throw std::invalid_argument("least_bad_decisions は decisions 以下である必要があります");

    // 判断の材料が無ければ、閾値を動かさない。
    if (summary.games == 0 || summary.decisions == 0)
        return current;

    const double loss_rate = static_cast<double>(summary.losses) / static_cast<double>(summary.games);
    const double least_bad_rate =
        static_cast<double>(summary.least_bad_decisions) / static_cast<double>(summary.decisions);

    // 安全側を優先する。敗率が高ければ厳しくし、そうでなければ安全手が少なすぎる時に緩める。
    double threshold = current.unsafe_threshold;
    if (loss_rate > policy.max_loss_rate)
        threshold -= policy.step;
    else if (least_bad_rate > policy.max_least_bad_rate)
        threshold += policy.step;

    bad_move::SafetySelectionConfig next = current;
    next.unsafe_threshold = std::clamp(threshold, policy.min_unsafe_threshold, policy.max_unsafe_threshold);
    return next;
}

} // namespace kadoka::katai
