#include "kadoka/policy_distillation/policy_distillation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::policy_distillation {
namespace {

/* {
  "責務": "[kDistributionTolerance: 確率の合計と1との差の許容誤差。dataset_splitter・risk_search と同じ 1e-9 に合わせる]"
} */
constexpr double kDistributionTolerance = 1e-9;

/* {
  "責務": "[validate_distribution: 確率の列が空でなく、0以上の有限値で合計が1かを確かめる]",
  "処理": "[1: 空なら例外にする] [2: 各値が有限で0以上かを確かめ、合計する] [3: 合計と1の差が許容誤差を超えたら例外にする]",
  "引数": "[probabilities: 検査する確率の列]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[空・負・非有限・合計が1でない場合は invalid_argument]"
} */
void validate_distribution(std::span<const double> probabilities) {
    if (probabilities.empty())
        throw std::invalid_argument("probabilities must not be empty");
    double sum = 0.0;
    for (const double probability : probabilities) {
        if (!std::isfinite(probability) || probability < 0.0)
            throw std::invalid_argument("probability must be finite and non-negative");
        sum += probability;
    }
    if (std::abs(sum - 1.0) > kDistributionTolerance)
        throw std::invalid_argument("probabilities must sum to 1");
}

/* {
  "責務": "[entropy: 分布の Shannon entropy（nat）を返す]",
  "処理": "[1: 確率が正の成分だけ -p log p を足す（0 log 0 = 0 とする）]",
  "引数": "[probabilities: 検査済みの確率の列]",
  "戻り値": "[entropy: entropy（nat、0以上）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double entropy(std::span<const double> probabilities) {
    double value = 0.0;
    for (const double probability : probabilities) {
        if (probability > 0.0)
            value -= probability * std::log(probability);
    }
    return value;
}

/* {
  "責務": "[validate_temperature_and_logits: soft cross entropy の入力が使える値かを確かめる]",
  "処理": "[1: 温度が正の有限値か確かめる] [2: target と logits の長さが一致するか確かめる] [3: target が分布か確かめる] [4: logits が有限値か確かめる]",
  "引数": "[target: soft target] [logits: 学習器の出力] [temperature: 温度]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不正なら invalid_argument]"
} */
void validate_temperature_and_logits(std::span<const double> target, std::span<const double> logits,
                                     double temperature) {
    if (!std::isfinite(temperature) || temperature <= 0.0)
        throw std::invalid_argument("temperature must be finite and positive");
    if (target.size() != logits.size())
        throw std::invalid_argument("target and logits must have the same length");
    validate_distribution(target);
    for (const double logit : logits) {
        if (!std::isfinite(logit))
            throw std::invalid_argument("logits must be finite");
    }
}

/* {
  "責務": "[log_softmax: 温度で割った logits の log softmax を、オーバーフローしない形で求める]",
  "処理": "[1: logits / temperature の最大値を求める] [2: 最大値を引いた指数の和の対数を求める] [3: 各成分から対数の和を引く]",
  "引数": "[logits: 検査済みの学習器の出力] [temperature: 検査済みの温度]",
  "戻り値": "[log_probabilities: 各行動の対数確率]",
  "副作用": "[なし]",
  "エラー": "[なし（呼び出し側が検査済みであること）]"
} */
std::vector<double> log_softmax(std::span<const double> logits, double temperature) {
    double max_scaled = -std::numeric_limits<double>::infinity();
    for (const double logit : logits)
        max_scaled = std::max(max_scaled, logit / temperature);
    double sum_exp = 0.0;
    for (const double logit : logits)
        sum_exp += std::exp(logit / temperature - max_scaled);
    const double log_norm = max_scaled + std::log(sum_exp);
    std::vector<double> log_probabilities;
    log_probabilities.reserve(logits.size());
    for (const double logit : logits)
        log_probabilities.push_back(logit / temperature - log_norm);
    return log_probabilities;
}

} // namespace

/* {
  "責務": "[build_soft_target: teacherの方策分布を、強さ×信頼度の有効重みで統合した soft target を作る]",
  "処理": "[1: teacherを検査する] [2: 有効重み（strength×confidence）を計算し、合計で割って正規化する] [3: 正規化した重みの加重平均で統合分布を作る] [4: 統合分布の entropy から teacher 各分布の重み付き entropy を引き、0未満は0に丸めて不一致度とする] [5: teacherごとの寄与を入力と同じ順に保存する]",
  "引数": "[teachers: teacherの方策分布の列（空不可。全員の行動数が一致すること）]",
  "戻り値": "[target: 統合結果。有効重みの合計が0なら nullopt（0で割らない）]",
  "副作用": "[なし]",
  "エラー": "[teacherが空、名前が空、行動数が不一致、確率が不正、強さが負または非有限、信頼度が0〜1の外の場合は invalid_argument]"
} */
std::optional<SoftTarget> build_soft_target(std::span<const TeacherPolicy> teachers) {
    if (teachers.empty())
        throw std::invalid_argument("teachers must not be empty");
    const std::size_t action_count = teachers.front().probabilities.size();

    std::vector<double> effective_weights;
    effective_weights.reserve(teachers.size());
    double total_weight = 0.0;
    for (const auto& teacher : teachers) {
        if (teacher.name.empty())
            throw std::invalid_argument("teacher name must not be empty");
        if (!std::isfinite(teacher.strength) || teacher.strength < 0.0)
            throw std::invalid_argument("teacher strength must be finite and non-negative");
        if (!std::isfinite(teacher.confidence) || teacher.confidence < 0.0 || teacher.confidence > 1.0)
            throw std::invalid_argument("teacher confidence must be finite and within [0, 1]");
        validate_distribution(teacher.probabilities);
        if (teacher.probabilities.size() != action_count)
            throw std::invalid_argument("all teachers must have the same number of actions");
        const double effective = teacher.strength * teacher.confidence;
        effective_weights.push_back(effective);
        total_weight += effective;
    }
    // 有効な重みが無いときは統合結果を作らない（0で割らない）。
    if (total_weight <= 0.0)
        return std::nullopt;

    SoftTarget result;
    result.distribution.assign(action_count, 0.0);
    result.contributions.reserve(teachers.size());
    double mean_entropy = 0.0;
    for (std::size_t index = 0; index < teachers.size(); ++index) {
        const auto& teacher = teachers[index];
        const double weight = effective_weights[index] / total_weight;
        for (std::size_t action = 0; action < action_count; ++action)
            result.distribution[action] += weight * teacher.probabilities[action];
        mean_entropy += weight * entropy(teacher.probabilities);
        // 重み0のteacherも寄与として残し、どの teacher が何を言ったかを追えるようにする。
        result.contributions.push_back(TeacherContribution{teacher.name, weight, teacher.probabilities});
    }
    // 浮動小数の誤差で負になった値は0に丸める（Jensen-Shannon 型の不一致度は0以上）。
    result.disagreement = std::max(0.0, entropy(result.distribution) - mean_entropy);
    return result;
}

/* {
  "責務": "[soft_cross_entropy: soft target に対する学習器の出力分布の交差エントロピーを返す]",
  "処理": "[1: 温度・長さ・target の分布性を検査する] [2: logits を温度で割って log softmax を求める] [3: -Σ target_a × log_softmax_a を計算する]",
  "引数": "[target: soft target（0以上で合計1）] [logits: 学習器の出力（target と同じ長さ）] [temperature: 温度（正の有限値）]",
  "戻り値": "[loss: 交差エントロピー（nat）]",
  "副作用": "[なし]",
  "エラー": "[長さが不一致、温度が正の有限値でない、値が非有限、target が分布でない場合は invalid_argument]"
} */
double soft_cross_entropy(std::span<const double> target, std::span<const double> logits, double temperature) {
    validate_temperature_and_logits(target, logits, temperature);
    const auto log_probabilities = log_softmax(logits, temperature);
    double loss = 0.0;
    for (std::size_t action = 0; action < target.size(); ++action)
        loss -= target[action] * log_probabilities[action];
    return loss;
}

/* {
  "責務": "[soft_cross_entropy_gradient: soft_cross_entropy の logits に対する勾配を返す]",
  "処理": "[1: soft_cross_entropy と同じ検査をする] [2: softmax(logits / temperature) を求める] [3: 各成分を (softmax - target) / temperature とする]",
  "引数": "[target: soft target（0以上で合計1）] [logits: 学習器の出力] [temperature: 温度（正の有限値）]",
  "戻り値": "[gradient: logits と同じ長さの勾配]",
  "副作用": "[なし]",
  "エラー": "[soft_cross_entropy と同じ]"
} */
std::vector<double> soft_cross_entropy_gradient(std::span<const double> target, std::span<const double> logits,
                                                double temperature) {
    validate_temperature_and_logits(target, logits, temperature);
    const auto log_probabilities = log_softmax(logits, temperature);
    std::vector<double> gradient;
    gradient.reserve(target.size());
    for (std::size_t action = 0; action < target.size(); ++action)
        gradient.push_back((std::exp(log_probabilities[action]) - target[action]) / temperature);
    return gradient;
}

} // namespace kadoka::policy_distillation
