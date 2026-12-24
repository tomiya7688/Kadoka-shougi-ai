#include "kadoka/fear_lab/pure_reference.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace kadoka::fear_lab {

namespace {

/* {
  "責務": "[manifests: 6件の参照実装の manifest を識別子の順に保持する静的な表]",
  "補足": "[統合版の部品（fear_state・panic_controller・fear_horizon・fear_ordering・fear_components）は forbidden に列挙する]"
} */
const PureReferenceManifest kManifests[] = {
    {"pure_scariest_response_v1", "scariest_response", 1, "", "fear_state, fear_ordering, scariest_response", true},
    {"pure_fear_amplification_v1", "fear_amplification", 1, "", "fear_state, fear_components", true},
    {"pure_escape_value_v1", "escape_value", 1, "", "fear_state, fear_components", true},
    {"pure_unknown_fear_v1", "unknown_fear", 1, "", "fear_state, fear_components", true},
    {"pure_fear_search_v1", "fear_search", 1, "", "fear_horizon, fear_ordering", true},
    {"pure_catastrophe_aversion_v1", "catastrophe_aversion", 1, "", "fear_state, fear_components", true},
};

/* {
  "責務": "[require_replies: 応手の列が空でなく、全て有限かを確かめる内部補助]",
  "処理": "[1: 空なら invalid_argument] [2: 各値が有限かを否定形で確かめ、外れたら invalid_argument] [3: 範囲（[-1,1]）は確かめない（呼び出し側が必要な時に確かめる）]",
  "引数": "[replies: 応手評価の列]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[空または非有限の値は invalid_argument]"
} */
void require_replies(std::span<const double> replies) {
    if (replies.empty())
        throw std::invalid_argument("pure_reference_evaluate: replies must not be empty");
    for (const double value : replies) {
        if (!std::isfinite(value))
            throw std::invalid_argument("pure_reference_evaluate: replies must be finite");
    }
}

/* {
  "責務": "[index_of_min: 最小値の添字を求める（同値なら先頭）]",
  "処理": "[1: 先頭から走査し、strict に小さい時だけ更新する]",
  "引数": "[values: 空でない有限の値の列]",
  "戻り値": "[index: 最小値の添字]",
  "副作用": "[なし]",
  "エラー": "[なし（呼び出し側が空でないことを保証する）]"
} */
std::size_t index_of_min(std::span<const double> values) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < values.size(); ++i) {
        if (values[i] < values[best])
            best = i;
    }
    return best;
}

/* {
  "責務": "[index_of_max: 最大値の添字を求める（同値なら先頭）]",
  "処理": "[1: 先頭から走査し、strict に大きい時だけ更新する]",
  "引数": "[values: 空でない有限の値の列]",
  "戻り値": "[index: 最大値の添字]",
  "副作用": "[なし]",
  "エラー": "[なし（呼び出し側が空でないことを保証する）]"
} */
std::size_t index_of_max(std::span<const double> values) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < values.size(); ++i) {
        if (values[i] > values[best])
            best = i;
    }
    return best;
}

/* {
  "責務": "[clamp_unit: 値を [0,1] に頭打ちにする]",
  "処理": "[1: 0 未満は 0、1 超過は 1 にする]",
  "引数": "[value: 値（有限）]",
  "戻り値": "[clamped: [0,1] の値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double clamp_unit(double value) {
    return std::min(1.0, std::max(0.0, value));
}

/* {
  "責務": "[check_params: 参照実装の調整値が範囲内かを確かめる]",
  "処理": "[1: paranoia が有限かつ0以上かを否定形で確かめる] [2: safe_threshold が [-1,1] の有限値かを否定形で確かめる] [3: catastrophe_threshold が [0,1) の有限値かを否定形で確かめる]",
  "引数": "[params: 調整値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外は invalid_argument]"
} */
void check_params(const PureReferenceParams& params) {
    if (!(std::isfinite(params.paranoia) && params.paranoia >= 0.0))
        throw std::invalid_argument("pure_reference_evaluate: paranoia must be finite and non-negative");
    if (!(std::isfinite(params.safe_threshold) && params.safe_threshold >= -1.0 && params.safe_threshold <= 1.0))
        throw std::invalid_argument("pure_reference_evaluate: safe_threshold must be in [-1, 1]");
    if (!(std::isfinite(params.catastrophe_threshold) && params.catastrophe_threshold >= 0.0 &&
          params.catastrophe_threshold < 1.0))
        throw std::invalid_argument("pure_reference_evaluate: catastrophe_threshold must be in [0, 1)");
}

} // namespace

/* {
  "責務": "[pure_reference_manifest: 技法の参照実装の manifest を返す]",
  "処理": "[1: 識別子を添字にして静的な表から返す] [2: 範囲外の値は invalid_argument]",
  "引数": "[id: 技法の識別子]",
  "戻り値": "[manifest: 参照実装の manifest（静的な領域）]",
  "副作用": "[なし]",
  "エラー": "[未知の識別子は invalid_argument]"
} */
const PureReferenceManifest& pure_reference_manifest(PureReferenceId id) {
    const auto index = static_cast<std::size_t>(id);
    if (index >= std::size(kManifests))
        throw std::invalid_argument("pure_reference_manifest: unknown PureReferenceId");
    return kManifests[index];
}

/* {
  "責務": "[pure_reference_from_machine_name: 機械名から参照実装の識別子を引く]",
  "処理": "[1: 表の機械名を先頭から比較する] [2: 一致した識別子を返し、無ければ nullopt]",
  "引数": "[machine_name: 機械名（pure_*_v1）]",
  "戻り値": "[id: 一致した識別子。無ければ nullopt]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<PureReferenceId> pure_reference_from_machine_name(std::string_view machine_name) {
    for (std::size_t i = 0; i < std::size(kManifests); ++i) {
        if (kManifests[i].machine_name == machine_name)
            return static_cast<PureReferenceId>(i);
    }
    return std::nullopt;
}

/* {
  "責務": "[pure_reference_evaluate: 応手評価の列から、技法の参照実装の値と代表の応手を求める]",
  "処理": "[1: 応手と調整値を検査する] [2: 応手の最悪値・平均・分散などを独立に求める（統合版の部品は呼ばない）] [3: 識別子ごとの式で値を求め、[0,1] に頭打ちにする] [4: 代表の応手の添字を求める]",
  "引数": "[id: 技法の識別子] [replies: 応手ごとの評価（手番側から見て高いほど良い、[-1,1]）] [params: 調整値]",
  "戻り値": "[result: 値と代表の応手の添字]",
  "副作用": "[なし]",
  "エラー": "[応手が空・非有限、調整値が範囲外、未知の識別子は invalid_argument]"
} */
PureReferenceResult pure_reference_evaluate(PureReferenceId id, std::span<const double> replies,
                                            const PureReferenceParams& params) {
    require_replies(replies);
    check_params(params);
    const std::size_t count = replies.size();
    const double count_d = static_cast<double>(count);

    PureReferenceResult result;
    switch (id) {
    case PureReferenceId::ScariestResponse: {
        // 最も怖い応手: 最小評価の応手の不利さ（-r）の最大。代表は最小評価の応手
        result.index = index_of_min(replies);
        result.value = clamp_unit(-replies[result.index]);
        return result;
    }
    case PureReferenceId::FearAmplification: {
        // 平均の不利さ（max(0,-r) の平均）に恐れの強さを掛けて頭打ちにする
        double sum = 0.0;
        for (const double value : replies)
            sum += std::max(0.0, -value) / count_d;
        result.index = index_of_min(replies);
        result.value = clamp_unit(params.paranoia * sum);
        return result;
    }
    case PureReferenceId::EscapeValue: {
        // 安全な応手（r >= safe_threshold）の割合。代表は最良の応手
        std::size_t safe = 0;
        for (const double value : replies) {
            if (value >= params.safe_threshold)
                ++safe;
        }
        result.index = index_of_max(replies);
        result.value = clamp_unit(static_cast<double>(safe) / count_d);
        return result;
    }
    case PureReferenceId::UnknownFear: {
        // 二度の走査で平均と母分散を求め、母標準偏差を [0,1] に頭打ちにする
        double mean = 0.0;
        for (const double value : replies)
            mean += value / count_d;
        double variance = 0.0;
        for (const double value : replies)
            variance += (value - mean) * (value - mean) / count_d;
        result.index = index_of_min(replies);
        result.value = clamp_unit(std::sqrt(variance));
        return result;
    }
    case PureReferenceId::FearSearch: {
        // 怖い順（評価の昇順・同値は添字の昇順）に調べ、安全な応手に着くまでの割合を求める
        std::vector<std::size_t> order(count);
        for (std::size_t i = 0; i < count; ++i)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t a, std::size_t b) { return replies[a] < replies[b]; });
        std::size_t visited = count;
        for (std::size_t k = 0; k < count; ++k) {
            if (replies[order[k]] >= params.safe_threshold) {
                visited = k + 1;
                break;
            }
        }
        result.index = order[0];
        result.value = clamp_unit(static_cast<double>(visited) / count_d);
        return result;
    }
    case PureReferenceId::CatastropheAversion: {
        // 危険度 = max(0, 平均 - 最小)（fear_from_risk の objective_risk と同じ式）。閾値を超えた分の二乗を [0,1] に頭打ちにする
        double mean = 0.0;
        for (const double value : replies)
            mean += value / count_d;
        const double objective_risk = std::max(0.0, mean - replies[index_of_min(replies)]);
        const double threshold = params.catastrophe_threshold;
        const double excess = std::max(0.0, objective_risk - threshold);
        const double range = 1.0 - threshold;
        result.index = index_of_min(replies);
        result.value = clamp_unit((excess / range) * (excess / range));
        return result;
    }
    }
    throw std::invalid_argument("pure_reference_evaluate: unknown PureReferenceId");
}

} // namespace kadoka::fear_lab
