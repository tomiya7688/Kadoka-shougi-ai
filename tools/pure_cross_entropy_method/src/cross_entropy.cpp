#include "kadoka/cem/cross_entropy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::cem {

namespace {

// 乱数の上位 53 bit を [0,1) へ写すための除数（2^53）
constexpr double kUnitDivisor = 9007199254740992.0;

/*
{
  "責務": { "better_sample": "評価値の高い標本を先にする並びの比較を行う" },
  "処理": ["評価値が大きい方を先にし、同値なら候補の添字が小さい方を先にする"],
  "引数": {
    "lhs": "比べる一方の候補添字",
    "rhs": "比べるもう一方の候補添字",
    "scores": "候補ごとの評価値。評価済みであること"
  },
  "戻り値": { "before": "lhs を先にするなら true" }
}
*/
bool better_sample(std::size_t lhs, std::size_t rhs, const std::vector<std::optional<int>>& scores) {
    const int lhs_score = *scores[lhs];
    const int rhs_score = *scores[rhs];
    if (lhs_score != rhs_score) {
        return lhs_score > rhs_score;
    }
    return lhs < rhs;
}

} // namespace

/*
{
  "責務": { "validate_cross_entropy_config": "設定の値が交差エントロピー法として有効かを確かめる" },
  "処理": [
    "候補数、標本数、反復上限は 1 以上であることを確かめる",
    "精鋭率は (0,1]、平滑化は [0,1]、探索下限は 0 以上であることを確かめる",
    "候補数と探索下限の積が 1 未満であることを確かめる"
  ],
  "引数": {
    "config": "確かめる設定",
    "arm_count": "候補手の数"
  },
  "戻り値": { "valid": "有効なら空、無効なら理由の文字列" }
}
*/
std::optional<std::string> validate_cross_entropy_config(const CrossEntropyConfig& config, std::size_t arm_count) {
    if (arm_count == 0) {
        return "arm_count must be at least 1";
    }
    if (config.samples_per_iteration == 0) {
        return "samples_per_iteration must be at least 1";
    }
    if (config.max_iterations == 0) {
        return "max_iterations must be at least 1";
    }
    if (!(config.elite_fraction > 0.0 && config.elite_fraction <= 1.0)) {
        return "elite_fraction must be in (0, 1]";
    }
    if (!(config.smoothing >= 0.0 && config.smoothing <= 1.0)) {
        return "smoothing must be in [0, 1]";
    }
    if (!(config.exploration_floor >= 0.0)) {
        return "exploration_floor must be non-negative";
    }
    if (static_cast<double>(arm_count) * config.exploration_floor >= 1.0) {
        return "arm_count * exploration_floor must be less than 1";
    }
    return std::nullopt;
}

/*
{
  "責務": { "elite_count_of": "設定から 1 反復の精鋭数を求める" },
  "処理": ["samples_per_iteration に elite_fraction を掛けて切り捨て、1 以上 samples_per_iteration 以下に収める"],
  "引数": { "config": "交差エントロピー法の設定" },
  "戻り値": { "count": "精鋭数" }
}
*/
std::size_t elite_count_of(const CrossEntropyConfig& config) {
    const double raw = std::floor(static_cast<double>(config.samples_per_iteration) * config.elite_fraction);
    const auto count = static_cast<std::size_t>(std::max(raw, 1.0));
    return std::min(count, config.samples_per_iteration);
}

/*
{
  "責務": { "CrossEntropySampler": "候補数と設定を受けて、一様分布の標本器を作る" },
  "引数": {
    "arm_count": "候補手の数。1 以上",
    "config": "交差エントロピー法の設定"
  },
  "副作用": { "状態": "分布を一様にし、乱数列を seed で初期化する" },
  "エラー": { "std::invalid_argument": "候補数が 0、または設定が無効なとき" }
}
*/
CrossEntropySampler::CrossEntropySampler(std::size_t arm_count, const CrossEntropyConfig& config)
    : arm_count_(arm_count), config_(config), probabilities_(), engine_(config.seed) {
    if (const auto reason = validate_cross_entropy_config(config, arm_count)) {
        throw std::invalid_argument(*reason);
    }
    probabilities_.assign(arm_count_, 1.0 / static_cast<double>(arm_count_));
}

/*
{
  "責務": { "arm_count": "候補手の数を返す" },
  "戻り値": { "count": "候補手の数" }
}
*/
std::size_t CrossEntropySampler::arm_count() const noexcept {
    return arm_count_;
}

/*
{
  "責務": { "probabilities": "現在の分布を読み取り専用で返す" },
  "戻り値": { "probabilities": "候補ごとの確率。和は 1、各要素は探索下限以上" }
}
*/
const std::vector<double>& CrossEntropySampler::probabilities() const noexcept {
    return probabilities_;
}

/*
{
  "責務": { "draw_arm": "現在の分布から候補を 1 つ引く" },
  "処理": ["[0,1) の一様乱数 u を作り、累積確率が u を超える最初の候補を返す。丸めで超えなければ最後の候補"],
  "戻り値": { "arm": "引かれた候補の添字" },
  "副作用": { "状態": "乱数列を 1 つ進める。分布は変えない" }
}
*/
std::size_t CrossEntropySampler::draw_arm() {
    const double u = next_unit();
    double cumulative = 0.0;
    for (std::size_t arm = 0; arm < arm_count_; ++arm) {
        cumulative += probabilities_[arm];
        if (u < cumulative) {
            return arm;
        }
    }
    return arm_count_ - 1;
}

/*
{
  "責務": { "update_from_elites": "精鋭の候補の頻度で分布を更新する" },
  "処理": [
    "精鋭の各候補の頻度 f_i（精鋭数で割った個数）を作る",
    "p_i ← α p_i + (1 - α) f_i を計算する",
    "探索下限 ε を (1 - n ε) 倍と ε の混合で付け、和を 1 に保つ"
  ],
  "引数": { "elite_arms": "精鋭の標本の候補添字（重複を含む）" },
  "副作用": { "状態": "probabilities を変える。adapt_distribution が false なら変えない" },
  "エラー": { "std::invalid_argument": "精鋭が空のとき", "std::out_of_range": "精鋭の添字が候補数以上のとき" }
}
*/
void CrossEntropySampler::update_from_elites(const std::vector<std::size_t>& elite_arms) {
    if (elite_arms.empty()) {
        throw std::invalid_argument("elite_arms must not be empty");
    }
    for (const std::size_t arm : elite_arms) {
        if (arm >= arm_count_) {
            throw std::out_of_range("elite arm index is out of range");
        }
    }
    // uniform sampling の対照群では分布を変えない
    if (!config_.adapt_distribution) {
        return;
    }

    std::vector<double> frequency(arm_count_, 0.0);
    const double weight = 1.0 / static_cast<double>(elite_arms.size());
    for (const std::size_t arm : elite_arms) {
        frequency[arm] += weight;
    }

    const double keep = 1.0 - static_cast<double>(arm_count_) * config_.exploration_floor;
    double sum = 0.0;
    for (std::size_t arm = 0; arm < arm_count_; ++arm) {
        const double smoothed = config_.smoothing * probabilities_[arm] + (1.0 - config_.smoothing) * frequency[arm];
        probabilities_[arm] = keep * smoothed + config_.exploration_floor;
        sum += probabilities_[arm];
    }
    // 丸め誤差を抑えるため、和で割って 1 に揃える
    for (double& probability : probabilities_) {
        probability /= sum;
    }
}

/*
{
  "責務": { "config": "設定を読み取り専用で返す" },
  "戻り値": { "config": "交差エントロピー法の設定への参照" }
}
*/
const CrossEntropyConfig& CrossEntropySampler::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "next_unit": "[0,1) の一様乱数を返す" },
  "処理": ["64 bit 乱数の上位 53 bit を 2^-53 倍する"],
  "戻り値": { "value": "[0,1) の実数" },
  "副作用": { "状態": "乱数列を 1 つ進める" }
}
*/
double CrossEntropySampler::next_unit() {
    return static_cast<double>(engine_() >> 11) / kUnitDivisor;
}

/*
{
  "責務": { "run_cross_entropy": "交差エントロピー法の反復で候補を評価し、評価値最大の候補を返す" },
  "処理": [
    "分布から標本を samples_per_iteration 個引く",
    "未評価の候補だけ scorer で評価し、評価済みは結果を再利用して duplicate_trials を増やす",
    "評価値の高い順に精鋭を選び、分布を精鋭の頻度で更新する",
    "scorer が空を返したら、その評価を捨てて止める。反復上限でも止める"
  ],
  "引数": {
    "arm_count": "候補手の数。1 以上",
    "config": "交差エントロピー法の設定",
    "scorer": "候補の評価関数"
  },
  "戻り値": { "result": "最良の候補と統計" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "候補数が 0、または設定が無効なとき" }
}
*/
CrossEntropyResult run_cross_entropy(std::size_t arm_count, const CrossEntropyConfig& config, const ArmScorer& scorer) {
    CrossEntropySampler sampler(arm_count, config);
    const std::size_t elite_n = elite_count_of(config);
    std::vector<std::optional<int>> cache(arm_count);
    CrossEntropyResult result;

    // 評価を 1 件行い、最良を更新する。打ち切りなら false を返す
    const auto evaluate = [&](std::size_t arm) -> bool {
        std::optional<int> score = scorer(arm);
        if (!score) {
            return false;
        }
        cache[arm] = score;
        ++result.evaluations;
        const bool better =
            !result.best_arm || *score > result.best_score || (*score == result.best_score && arm < *result.best_arm);
        if (better) {
            result.best_arm = arm;
            result.best_score = *score;
        }
        return true;
    };

    for (std::uint32_t iteration = 0; iteration < config.max_iterations; ++iteration) {
        std::vector<std::size_t> samples(config.samples_per_iteration);
        for (std::size_t& arm : samples) {
            arm = sampler.draw_arm();
        }
        for (const std::size_t arm : samples) {
            ++result.samples;
            if (cache[arm]) {
                ++result.duplicate_trials;
                continue;
            }
            if (!evaluate(arm)) {
                result.stop = CrossEntropyStop::ScorerStopped;
                result.final_probabilities = sampler.probabilities();
                return result;
            }
        }
        ++result.iterations;

        // 評価値の高い順に並べ、上位を精鋭として分布を更新する
        std::stable_sort(samples.begin(), samples.end(),
                         [&](std::size_t lhs, std::size_t rhs) { return better_sample(lhs, rhs, cache); });
        const std::vector<std::size_t> elites(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(elite_n));
        sampler.update_from_elites(elites);

        // 更新後の分布から収束の記録（最大確率とエントロピー）を取る
        const std::vector<double>& probabilities = sampler.probabilities();
        CrossEntropyTrace row;
        row.iteration = iteration;
        row.best_score = result.best_score;
        row.max_probability = *std::max_element(probabilities.begin(), probabilities.end());
        for (const double probability : probabilities) {
            if (probability > 0.0) {
                row.entropy -= probability * std::log(probability);
            }
        }
        result.trace.push_back(row);
    }
    result.stop = CrossEntropyStop::IterationLimit;
    result.final_probabilities = sampler.probabilities();
    return result;
}

} // namespace kadoka::shogi::cem
