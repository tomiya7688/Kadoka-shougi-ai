#include "kadoka/fuzzy/feature_spec.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace kadoka::fuzzy {

namespace {

// {
//   責務: [is_usable: 観測値が欠損でも非有限でもないかを調べる],
//   引数: [raw: 観測値],
//   戻り値: [値があり有限ならtrue],
//   処理: [1: nulloptか非有限でないかを調べる]
// }
bool is_usable(std::optional<double> raw) {
    return raw.has_value() && std::isfinite(*raw);
}

} // namespace

std::optional<FeatureSpec> make_feature_spec(std::string name, std::string unit, double min, double max, bool balance,
                                             int version) {
    // 1: 名前の空判定と版を検査する
    if (name.empty() || version < 1) {
        return std::nullopt;
    }
    // 2: min と max の有限性と順序を検査する
    if (!std::isfinite(min) || !std::isfinite(max) || !(min < max)) {
        return std::nullopt;
    }
    // 3: 各フィールドを設定する
    FeatureSpec spec;
    spec.name = std::move(name);
    spec.unit = std::move(unit);
    spec.min = min;
    spec.max = max;
    spec.balance = balance;
    spec.version = version;
    return spec;
}

std::optional<double> normalize_feature(const FeatureSpec& spec, std::optional<double> raw) {
    // 1: 欠損と非有限を除外する
    if (!is_usable(raw)) {
        return std::nullopt;
    }
    // 2: (x-min)/(max-min) を求める
    const double scaled = (*raw - spec.min) / (spec.max - spec.min);
    // 3: 0以上1以下に切り詰める（値0は範囲内なら 0 として残る）
    return std::clamp(scaled, 0.0, 1.0);
}

std::optional<double> view_for_mover(const FeatureSpec& spec, Side mover, std::optional<double> sente_view) {
    // 1: 欠損と非有限を除外する
    if (!is_usable(sente_view)) {
        return std::nullopt;
    }
    // 2: 反転が不要なら値を返す
    if (!spec.balance || mover == Side::Sente) {
        return sente_view;
    }
    // 3: 後手かつ balance なら範囲の中心に対して反転する
    return spec.min + spec.max - *sente_view;
}

} // namespace kadoka::fuzzy
