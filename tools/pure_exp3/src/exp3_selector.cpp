#include "kadoka/exp3/exp3_selector.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::shogi::exp3 {

namespace {

// 2^-53。上位 53 bit を (0,1] の実数へ変換するための係数
constexpr double kUnitScale = 1.0 / 9007199254740992.0;

/*
{
  "責務": { "is_valid_gamma": "探索混合率が (0,1] の有限値かを判定する" },
  "引数": { "gamma": "判定する値" },
  "戻り値": { "ok": "(0,1] の有限値なら true" }
}
*/
bool is_valid_gamma(double gamma) {
    return std::isfinite(gamma) && gamma > 0.0 && gamma <= 1.0;
}

/*
{
  "責務": { "is_valid_reward": "報酬が [0,1] の有限値かを判定する" },
  "引数": { "reward": "判定する値" },
  "戻り値": { "ok": "[0,1] の有限値なら true" }
}
*/
bool is_valid_reward(double reward) {
    return std::isfinite(reward) && reward >= 0.0 && reward <= 1.0;
}

} // namespace

/*
{
  "責務": { "Exp3Rng": "seed を受けて乱数列を初期化する" },
  "引数": { "seed": "乱数の種" }
}
*/
Exp3Rng::Exp3Rng(std::uint64_t seed) : engine_(seed) {}

/*
{
  "責務": { "next_u64": "次の 64 bit の乱数を返す" },
  "戻り値": { "value": "一様な 64 bit 整数" }
}
*/
std::uint64_t Exp3Rng::next_u64() {
    return engine_();
}

/*
{
  "責務": { "next_unit_open": "(0,1] の一様乱数を返す" },
  "処理": ["上位 53 bit に 1 を足し、2^-53 を掛ける"],
  "戻り値": { "value": "(0,1] の実数" }
}
*/
double Exp3Rng::next_unit_open() {
    // 上位 53 bit を取り、0 を含まない区間へ写す
    const std::uint64_t bits = next_u64() >> 11;
    return static_cast<double>(bits + 1) * kUnitScale;
}

/*
{
  "責務": { "next_index": "[0, count) の一様な添字を返す" },
  "引数": { "count": "添字の個数" },
  "戻り値": { "index": "0 以上 count 未満の添字" },
  "エラー": { "std::invalid_argument": "count が 0 のとき" }
}
*/
std::size_t Exp3Rng::next_index(std::size_t count) {
    // 空の範囲からは添字を選べないため拒否する
    if (count == 0) {
        throw std::invalid_argument("exp3 rng next_index requires a non-empty range");
    }
    return static_cast<std::size_t>(next_u64() % static_cast<std::uint64_t>(count));
}

/*
{
  "責務": { "Exp3Selector": "候補数・seed・探索混合率を受けて選択器を作る" },
  "引数": {
    "arm_count": "候補手の数",
    "seed": "乱数の種",
    "gamma": "探索混合率 γ"
  },
  "エラー": { "std::invalid_argument": "arm_count が 0、または γ が (0,1] の外・非有限のとき" }
}
*/
Exp3Selector::Exp3Selector(std::size_t arm_count, std::uint64_t seed, double gamma)
    : arms_(arm_count), gamma_(gamma), rng_(seed) {
    if (arm_count == 0) {
        throw std::invalid_argument("exp3 selector needs at least one arm");
    }
    if (!is_valid_gamma(gamma)) {
        throw std::invalid_argument("exp3 gamma must be finite and within (0,1]");
    }
}

/*
{
  "責務": { "probabilities": "全候補の混合確率を返す" },
  "処理": [
    "対数重みの最大値 M を求め、exp(logw_i - M) を作る",
    "和 Z で割って softmax を作り、(1 - γ) を掛けて γ / K を足す"
  ],
  "戻り値": { "probabilities": "各候補の確率。和は 1 で、各要素は γ / K 以上" }
}
*/
std::vector<double> Exp3Selector::probabilities() const {
    const double k = static_cast<double>(arms_.size());
    double max_log = -std::numeric_limits<double>::infinity();
    for (const Arm& arm : arms_) {
        max_log = std::max(max_log, arm.log_weight);
    }
    std::vector<double> exps(arms_.size());
    double total = 0.0;
    for (std::size_t i = 0; i < arms_.size(); ++i) {
        exps[i] = std::exp(arms_[i].log_weight - max_log);
        total += exps[i];
    }
    std::vector<double> probs(arms_.size());
    for (std::size_t i = 0; i < arms_.size(); ++i) {
        probs[i] = (1.0 - gamma_) * (exps[i] / total) + gamma_ / k;
    }
    return probs;
}

/*
{
  "責務": { "probability": "1 候補の混合確率を返す" },
  "引数": { "arm": "候補の添字" },
  "戻り値": { "probability": "候補の確率" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
}
*/
double Exp3Selector::probability(std::size_t arm) const {
    if (arm >= arms_.size()) {
        throw std::out_of_range("exp3 arm index out of range");
    }
    return probabilities()[arm];
}

/*
{
  "責務": { "select_arm": "混合確率に従って候補を 1 つ引く" },
  "処理": [
    "(0,1] の一様乱数 u を引く",
    "確率の累積和が u 以上になる最初の候補を返す",
    "丸め誤差で届かなければ末尾を返す"
  ],
  "戻り値": { "arm": "選ばれた候補の添字" },
  "副作用": { "状態": "乱数列を 1 つ進める。重みは変えない" }
}
*/
std::size_t Exp3Selector::select_arm() {
    const std::vector<double> probs = probabilities();
    const double u = rng_.next_unit_open();
    double cumulative = 0.0;
    for (std::size_t i = 0; i < probs.size(); ++i) {
        cumulative += probs[i];
        if (u <= cumulative) {
            return i;
        }
    }
    return probs.size() - 1;
}

/*
{
  "責務": { "update": "選ばれた候補に報酬を 1 回与え、重要度補正で対数重みを更新する" },
  "処理": [
    "p を現在の重みから計算する",
    "logw_arm += γ * reward / (K * p) を加える",
    "報酬の合計と試行数を増やし、対数重みの最大値を 0 に寄せる"
  ],
  "引数": {
    "arm": "報酬を与える候補の添字",
    "reward": "根の手番から見た報酬。[0,1]"
  },
  "エラー": {
    "std::out_of_range": "arm が候補数以上のとき",
    "std::invalid_argument": "reward が [0,1] の外、または非有限のとき"
  },
  "補足": ["最大値を 0 に寄せても確率は変わらない。対数重みの桁落ちと発散を防ぐ（#489）"]
}
*/
void Exp3Selector::update(std::size_t arm, double reward) {
    if (arm >= arms_.size()) {
        throw std::out_of_range("exp3 arm index out of range");
    }
    if (!is_valid_reward(reward)) {
        throw std::invalid_argument("exp3 reward must be finite and within [0,1]");
    }
    const double k = static_cast<double>(arms_.size());
    // 選択時の確率で重要度補正する。p >= γ / K のため除算は安全で、更新幅は r 以下に収まる
    const double p = probability(arm);
    Arm& target = arms_[arm];
    target.log_weight += gamma_ * reward / (k * p);
    target.reward_sum += reward;
    ++target.trials;

    double max_log = -std::numeric_limits<double>::infinity();
    for (const Arm& candidate : arms_) {
        max_log = std::max(max_log, candidate.log_weight);
    }
    for (Arm& candidate : arms_) {
        candidate.log_weight -= max_log;
    }
}

/*
{
  "責務": { "best_mean_arm": "試行済みの候補のうち平均報酬が最大の添字を返す" },
  "処理": [
    "trials が 1 以上の候補だけを対象にする",
    "平均報酬が最大の候補を返す（同値は小さい添字）"
  ],
  "戻り値": { "arm": "試行済み候補の添字。試行が無ければ空" }
}
*/
std::optional<std::size_t> Exp3Selector::best_mean_arm() const {
    std::optional<std::size_t> best;
    double best_mean = -1.0;
    for (std::size_t i = 0; i < arms_.size(); ++i) {
        if (arms_[i].trials == 0) {
            continue;
        }
        const double mean = mean_reward(i);
        if (!best || mean > best_mean) {
            best = i;
            best_mean = mean;
        }
    }
    return best;
}

/*
{
  "責務": { "log_weight": "候補の対数重みを読み取り専用で返す" },
  "引数": { "arm": "候補の添字" },
  "戻り値": { "log_weight": "対数重み" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
}
*/
double Exp3Selector::log_weight(std::size_t arm) const {
    if (arm >= arms_.size()) {
        throw std::out_of_range("exp3 arm index out of range");
    }
    return arms_[arm].log_weight;
}

/*
{
  "責務": { "mean_reward": "候補の平均報酬を返す" },
  "引数": { "arm": "候補の添字" },
  "戻り値": { "mean": "報酬の合計 / 試行数。未試行なら 0" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
}
*/
double Exp3Selector::mean_reward(std::size_t arm) const {
    if (arm >= arms_.size()) {
        throw std::out_of_range("exp3 arm index out of range");
    }
    const Arm& target = arms_[arm];
    if (target.trials == 0) {
        return 0.0;
    }
    return target.reward_sum / static_cast<double>(target.trials);
}

/*
{
  "責務": { "trials": "候補に報酬を与えた回数を返す" },
  "引数": { "arm": "候補の添字" },
  "戻り値": { "trials": "試行数" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
}
*/
std::uint64_t Exp3Selector::trials(std::size_t arm) const {
    if (arm >= arms_.size()) {
        throw std::out_of_range("exp3 arm index out of range");
    }
    return arms_[arm].trials;
}

/*
{
  "責務": { "arm_count": "候補の数を返す" },
  "戻り値": { "count": "候補の数" }
}
*/
std::size_t Exp3Selector::arm_count() const noexcept {
    return arms_.size();
}

/*
{
  "責務": { "gamma": "探索混合率 γ を返す" },
  "戻り値": { "gamma": "探索混合率" }
}
*/
double Exp3Selector::gamma() const noexcept {
    return gamma_;
}

/*
{
  "責務": { "rng": "同じ乱数列を rollout に使うため、内部の乱数器への参照を返す" },
  "戻り値": { "rng": "内部の Exp3Rng への参照" }
}
*/
Exp3Rng& Exp3Selector::rng() noexcept {
    return rng_;
}

} // namespace kadoka::shogi::exp3
