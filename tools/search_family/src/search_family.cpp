#include "kadoka/search_family/search_family.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace kadoka::search_family {
namespace {

/* 確率の合計が1からずれてよい許容誤差（浮動小数の丸め誤差の範囲） */
constexpr double kProbabilitySumTolerance = 1e-9;

/* {
  "責務": "require_finite: 値が有限であることを確かめる",
  "処理": ["1: 有限でなければ例外を送出する"],
  "引数": { "value": "検査する値", "message": "失敗時のメッセージ" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "invalid_argument": "値が無限大または NaN のとき" }
} */
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": "require_finite_nonnegative: 値が0以上の有限値であることを確かめる",
  "処理": ["1: 有限かつ0以上でなければ例外を送出する"],
  "引数": { "value": "検査する値", "message": "失敗時のメッセージ" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "invalid_argument": "値が範囲外のとき" }
} */
void require_finite_nonnegative(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(message);
}

/* {
  "責務": "require_positive_z: z 値が正の有限値であることを確かめる",
  "処理": ["1: 有限かつ正でなければ例外を送出する"],
  "引数": { "z": "検査する z 値" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "invalid_argument": "z が0以下または非有限のとき" }
} */
void require_positive_z(const double z) {
    if (!std::isfinite(z) || z <= 0.0)
        throw std::invalid_argument("confidence z must be finite and positive");
}

/* {
  "責務": "standard_error: 平均の標準誤差 sqrt(分散 / 試行回数) を返す",
  "処理": ["1: 分散を試行回数で割って平方根を取る"],
  "引数": { "stats": "候補の統計（試行回数は2以上であること）" },
  "戻り値": { "se": "標準誤差" },
  "副作用": "なし",
  "エラー": "なし"
} */
double standard_error(const ArmStats& stats) {
    return std::sqrt(stats.variance / static_cast<double>(stats.count));
}

/* {
  "責務": "validate_arm: 候補の統計の値域を確かめる",
  "処理": ["1: 平均が有限か確かめる", "2: 分散が0以上の有限値か確かめる"],
  "引数": { "stats": "検査する統計" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "invalid_argument": "平均または分散が範囲外のとき" }
} */
void validate_arm(const ArmStats& stats) {
    require_finite(stats.mean, "arm mean must be finite");
    require_finite_nonnegative(stats.variance, "arm variance must be finite and non-negative");
}

} /* namespace */

std::string_view family_name(const SearchFamily family) noexcept {
    switch (family) {
    case SearchFamily::alpha_beta:
        return "alpha_beta";
    case SearchFamily::mcts:
        return "mcts";
    case SearchFamily::expectimax:
        return "expectimax";
    case SearchFamily::beam:
        return "beam";
    }
    return "alpha_beta";
}

FamilyConfig default_config(const SearchFamily family) noexcept {
    FamilyConfig config;
    config.family = family;
    /* MCTS は反復回数（ノード数）で止めるため、深さ制限を入れない */
    if (family == SearchFamily::mcts)
        config.budget.max_depth = 0;
    return config;
}

void validate_config(const FamilyConfig& config) {
    if (config.budget.max_nodes == 0)
        throw std::invalid_argument("max_nodes must be at least 1");
    require_positive_z(config.confidence_z);
    require_finite_nonnegative(config.exploration, "exploration must be finite and non-negative");
    if (config.family == SearchFamily::beam && config.beam_width == 0)
        throw std::invalid_argument("beam_width must be at least 1");
}

bool separated_by_confidence(const ArmStats& best, const ArmStats& second, const double z) {
    validate_arm(best);
    validate_arm(second);
    require_positive_z(z);
    /* 標準誤差を求めるには、どちらも2回以上の試行が必要 */
    if (best.count < 2 || second.count < 2)
        return false;
    /* 最善の下側限界が次点の上側限界より大きければ、信頼度 z で上回ると判定する */
    const double lower = best.mean - z * standard_error(best);
    const double upper = second.mean + z * standard_error(second);
    return lower > upper;
}

StopReason decide_stop(const FamilyConfig& config, const SearchProgress& progress) {
    /* 1: ノード数の上限（計算量の予算） */
    if (progress.nodes >= config.budget.max_nodes)
        return StopReason::node_budget;
    /* 2: 深さの上限（0は制限なし） */
    if (config.budget.max_depth != 0 && progress.depth >= config.budget.max_depth)
        return StopReason::depth_limit;
    /* 3: 信頼度による停止は、確率的に推定する mcts と expectimax だけが使う */
    const bool statistical = config.family == SearchFamily::mcts || config.family == SearchFamily::expectimax;
    if (statistical && progress.best && progress.second &&
        separated_by_confidence(*progress.best, *progress.second, config.confidence_z))
        return StopReason::confident;
    return StopReason::none;
}

double expected_value(std::span<const double> probabilities, std::span<const double> values) {
    if (probabilities.empty())
        throw std::invalid_argument("chance node needs at least one child");
    if (probabilities.size() != values.size())
        throw std::invalid_argument("probabilities and values must have the same size");
    for (const double p : probabilities)
        require_finite_nonnegative(p, "probability must be finite and non-negative");
    const double total = std::accumulate(probabilities.begin(), probabilities.end(), 0.0);
    if (std::abs(total - 1.0) > kProbabilitySumTolerance)
        throw std::invalid_argument("probabilities must sum to 1");
    double sum = 0.0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        require_finite(values[i], "chance child value must be finite");
        sum += probabilities[i] * values[i];
    }
    return sum;
}

std::vector<std::size_t> select_beam(std::span<const double> scores, const std::size_t width) {
    if (width == 0)
        throw std::invalid_argument("beam width must be at least 1");
    for (const double score : scores)
        require_finite(score, "beam score must be finite");
    std::vector<std::size_t> indices(scores.size());
    std::iota(indices.begin(), indices.end(), std::size_t{0});
    /* stable_sort なので、同点は添字の小さい方が先に残る */
    std::stable_sort(indices.begin(), indices.end(),
                     [&](const std::size_t a, const std::size_t b) { return scores[a] > scores[b]; });
    if (indices.size() > width)
        indices.resize(width);
    return indices;
}

} /* namespace kadoka::search_family */
