#include "kadoka/thompson/thompson_sampling.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::shogi::thompson {

namespace {

// 2^-53。上位 53 bit を (0,1] の実数へ変換するための係数
constexpr double kUnitScale = 1.0 / 9007199254740992.0;

// 引分と未完了（NeutralHalf）に与える報酬。旧実装の 0.5 補完と同じ値（#541）
constexpr double kNeutralReward = 0.5;

/*
{
  "責務": { "is_finite_positive": "値が有限で 1 以上かを判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "有限で 1 以上なら true" }
}
*/
bool is_finite_at_least_one(double value) {
    return std::isfinite(value) && value >= 1.0;
}

} // namespace

/*
{
  "責務": { "mean": "事後平均 α / (α + β) を返す" },
  "処理": ["α と β の和で α を割る"],
  "戻り値": { "mean": "事後平均" }
}
*/
double BetaPosterior::mean() const {
    return alpha / (alpha + beta);
}

/*
{
  "責務": { "completed": "完了した rollout の件数を返す" },
  "処理": ["Win・Loss・TrueDraw の件数を足す"],
  "戻り値": { "count": "完了した件数" },
  "副作用": { "状態": "なし" }
}
*/
std::uint64_t ArmTally::completed() const {
    return wins + losses + true_draws;
}

/*
{
  "責務": { "incomplete": "未完了の rollout の件数を返す" },
  "処理": ["Truncated と Undetermined の件数を足す"],
  "戻り値": { "count": "未完了の件数" },
  "副作用": { "状態": "なし" }
}
*/
std::uint64_t ArmTally::incomplete() const {
    return truncated + undetermined;
}

/*
{
  "責務": { "DeterministicRng": "seed を受けて乱数列を初期化する" },
  "引数": { "seed": "乱数の種" }
}
*/
DeterministicRng::DeterministicRng(std::uint64_t seed) : engine_(seed) {}

/*
{
  "責務": { "next_u64": "次の 64 bit の乱数を返す" },
  "戻り値": { "value": "一様な 64 bit 整数" }
}
*/
std::uint64_t DeterministicRng::next_u64() {
    return engine_();
}

/*
{
  "責務": { "next_unit_open": "(0,1] の一様乱数を返す" },
  "処理": ["上位 53 bit に 1 を足し、2^-53 を掛ける"],
  "戻り値": { "value": "(0,1] の実数" }
}
*/
double DeterministicRng::next_unit_open() {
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
std::size_t DeterministicRng::next_index(std::size_t count) {
    // 空の範囲からは添字を選べないため拒否する
    if (count == 0) {
        throw std::invalid_argument("next_index requires a non-empty range");
    }
    return static_cast<std::size_t>(next_u64() % static_cast<std::uint64_t>(count));
}

/*
{
  "責務": { "next_normal": "標準正規分布 N(0,1) のサンプルを 1 つ返す" },
  "処理": ["2 つの一様乱数から Box-Muller 法で 1 つの値を作る"],
  "戻り値": { "value": "標準正規分布の実数" }
}
*/
double DeterministicRng::next_normal() {
    // 対数の引数は (0,1] なので 0 を取らない
    const double u1 = next_unit_open();
    const double u2 = next_unit_open();
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(kTwoPi * u2);
}

/*
{
  "責務": { "next_gamma": "形状 shape、尺度 1 のガンマ分布のサンプルを 1 つ返す" },
  "処理": [
    "shape < 1 のときは shape + 1 で作り、一様乱数の 1/shape 乗を掛ける",
    "それ以外は Marsaglia-Tsang の棄却法で作る"
  ],
  "引数": { "shape": "形状パラメータ" },
  "戻り値": { "value": "0 より大きい実数" },
  "エラー": { "std::invalid_argument": "shape が 0 以下、または非有限のとき" }
}
*/
double DeterministicRng::next_gamma(double shape) {
    // 形状が 0 以下や非有限だと分布が定義されないため拒否する
    if (!std::isfinite(shape) || shape <= 0.0) {
        throw std::invalid_argument("gamma shape must be finite and positive");
    }
    if (shape < 1.0) {
        // Gamma(a) = Gamma(a+1) * U^(1/a) の関係を使う
        const double boosted = next_gamma(shape + 1.0);
        return boosted * std::pow(next_unit_open(), 1.0 / shape);
    }
    // Marsaglia-Tsang の棄却法。d と c は論文の定数
    const double d = shape - 1.0 / 3.0;
    const double c = 1.0 / std::sqrt(9.0 * d);
    while (true) {
        double x = next_normal();
        const double v_base = 1.0 + c * x;
        if (v_base <= 0.0) {
            continue;
        }
        const double v = v_base * v_base * v_base;
        const double u = next_unit_open();
        // 高速な受理判定。通らなければ対数による厳密な判定を行う
        if (u < 1.0 - 0.0331 * x * x * x * x) {
            return d * v;
        }
        if (std::log(u) < 0.5 * x * x + d * (1.0 - v + std::log(v))) {
            return d * v;
        }
    }
}

/*
{
  "責務": { "next_beta": "Beta(alpha, beta) のサンプルを 1 つ返す" },
  "処理": ["X ~ Gamma(alpha)、Y ~ Gamma(beta) を作り、X / (X + Y) を返す"],
  "引数": { "alpha": "α", "beta": "β" },
  "戻り値": { "value": "[0,1] の実数" },
  "エラー": { "std::invalid_argument": "α または β が 1 未満、または非有限のとき" }
}
*/
double DeterministicRng::next_beta(double alpha, double beta) {
    // 事後分布の α・β は常に 1 以上のため、それ以外は不正として拒否する
    if (!is_finite_at_least_one(alpha) || !is_finite_at_least_one(beta)) {
        throw std::invalid_argument("beta parameters must be finite and at least one");
    }
    const double x = next_gamma(alpha);
    const double y = next_gamma(beta);
    return x / (x + y);
}

/*
{
  "責務": { "ThompsonSelector": "候補数と seed と事前分布を受けて選択器を作る" },
  "引数": {
    "arm_count": "候補手の数",
    "seed": "乱数の種",
    "prior": "全候補に与える事前分布"
  },
  "エラー": { "std::invalid_argument": "arm_count が 0 のとき、または prior が不正なとき" }
}
*/
ThompsonSelector::ThompsonSelector(std::size_t arm_count, std::uint64_t seed, BetaPosterior prior)
    : arms_(arm_count, prior), tallies_(arm_count), prior_(prior), rng_(seed) {
    // 候補が無い選択器では、どの手も選べないため拒否する
    if (arm_count == 0) {
        throw std::invalid_argument("ThompsonSelector requires at least one arm");
    }
    if (!is_finite_at_least_one(prior.alpha) || !is_finite_at_least_one(prior.beta)) {
        throw std::invalid_argument("prior parameters must be finite and at least one");
    }
    // 事前分布の試行数は 0 から始める
    for (BetaPosterior& arm : arms_) {
        arm.trials = 0;
    }
}

/*
{
  "責務": { "select_arm": "各候補の事後分布から sample を引き、最大 sample の候補を返す" },
  "戻り値": { "arm": "選ばれた候補の添字" }
}
*/
std::size_t ThompsonSelector::select_arm() {
    std::size_t best_index = 0;
    double best_sample = -1.0;
    // 候補の順に sample を引き、厳密に大きい値だけで更新して同値は小さい添字を残す
    for (std::size_t index = 0; index < arms_.size(); ++index) {
        const double sample = rng_.next_beta(arms_[index].alpha, arms_[index].beta);
        if (sample > best_sample) {
            best_sample = sample;
            best_index = index;
        }
    }
    // 選択回数は候補別の選択頻度の報告に使う
    tallies_[best_index].selected += 1;
    return best_index;
}

/*
{
  "責務": { "update": "候補に報酬を 1 回与えて事後分布を更新する" },
  "引数": {
    "arm": "報酬を与える候補の添字",
    "reward": "報酬。[0,1] の有限値"
  },
  "エラー": {
    "std::out_of_range": "arm が候補数以上のとき",
    "std::invalid_argument": "reward が [0,1] の外、または非有限のとき"
  }
}
*/
void ThompsonSelector::update(std::size_t arm, double reward) {
    // 添字の範囲外は状態を変えずに拒否する
    if (arm >= arms_.size()) {
        throw std::out_of_range("arm index is out of range");
    }
    // NaN は比較で素通りするため、有限性を先に確かめる
    if (!std::isfinite(reward) || reward < 0.0 || reward > 1.0) {
        throw std::invalid_argument("reward must be finite and within [0,1]");
    }
    BetaPosterior& posterior_ref = arms_[arm];
    posterior_ref.alpha += reward;
    posterior_ref.beta += 1.0 - reward;
    posterior_ref.trials += 1;
}

/*
{
  "責務": { "record": "rollout の結果を候補の件数へ数え、未完了の扱いに従って事後分布を更新する（#541）" },
  "処理": [
    "Win は 1、Loss は 0、TrueDraw は 0.5 の報酬で update する",
    "Truncated と Undetermined は NeutralHalf なら 0.5 で update し、Exclude なら更新しない",
    "Cancelled は件数だけを増やし、事後分布へは入れない"
  ],
  "引数": {
    "arm": "結果を受け取る候補の添字",
    "outcome": "rollout の結果の種類",
    "policy": "未完了の扱い"
  },
  "副作用": { "状態": "対象候補の件数と、必要なら事後分布を変える" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
}
*/
void ThompsonSelector::record(std::size_t arm, RolloutOutcome outcome, IncompletePolicy policy) {
    // 添字の範囲外は件数も更新も行わずに拒否する
    if (arm >= arms_.size()) {
        throw std::out_of_range("arm index is out of range");
    }
    ArmTally& counts = tallies_[arm];
    switch (outcome) {
    case RolloutOutcome::Win:
        counts.wins += 1;
        update(arm, 1.0);
        return;
    case RolloutOutcome::Loss:
        counts.losses += 1;
        update(arm, 0.0);
        return;
    case RolloutOutcome::TrueDraw:
        counts.true_draws += 1;
        update(arm, kNeutralReward);
        return;
    case RolloutOutcome::Truncated:
        counts.truncated += 1;
        break;
    case RolloutOutcome::Undetermined:
        counts.undetermined += 1;
        break;
    case RolloutOutcome::Cancelled:
        // 中断された結果は集計にも事後分布にも入れない
        counts.cancelled += 1;
        return;
    }
    // 未完了の反映は扱いごとに決める。Exclude は更新しない
    switch (policy) {
    case IncompletePolicy::NeutralHalf:
        update(arm, kNeutralReward);
        return;
    case IncompletePolicy::AsLoss:
        update(arm, 0.0);
        return;
    case IncompletePolicy::AsWin:
        update(arm, 1.0);
        return;
    case IncompletePolicy::Exclude:
        return;
    }
}

/*
{
  "責務": { "incomplete_policy_name": "未完了の扱いを固定名へ変換する（#541）" },
  "引数": { "policy": "未完了の扱い" },
  "戻り値": { "name": "neutral_half・exclude・as_loss・as_win のいずれか" }
}
*/
std::string_view incomplete_policy_name(IncompletePolicy policy) noexcept {
    switch (policy) {
    case IncompletePolicy::Exclude:
        return "exclude";
    case IncompletePolicy::AsLoss:
        return "as_loss";
    case IncompletePolicy::AsWin:
        return "as_win";
    case IncompletePolicy::NeutralHalf:
        break;
    }
    return "neutral_half";
}

/*
{
  "責務": { "best_arm_if_incomplete": "未完了を報酬 x とみなした平均が最大の候補を返す（#541）" },
  "引数": { "incomplete_reward": "未完了に与える仮の報酬 x。[0,1]（#541）" },
  "戻り値": { "arm": "最良候補の添字。試行が無ければ空" },
  "エラー": { "std::invalid_argument": "x が [0,1] の外、または非有限のとき" }
}
*/
std::optional<std::size_t> ThompsonSelector::best_arm_if_incomplete(double incomplete_reward) const {
    if (!std::isfinite(incomplete_reward) || incomplete_reward < 0.0 || incomplete_reward > 1.0) {
        throw std::invalid_argument("incomplete reward must be in [0, 1]");
    }
    std::optional<std::size_t> best;
    double best_mean = 0.0;
    for (std::size_t arm = 0; arm < tallies_.size(); ++arm) {
        const ArmTally& counts = tallies_[arm];
        const std::uint64_t attempted = counts.completed() + counts.incomplete();
        if (attempted == 0) {
            continue;
        }
        const double sum = static_cast<double>(counts.wins) + kNeutralReward * static_cast<double>(counts.true_draws) +
                           incomplete_reward * static_cast<double>(counts.incomplete());
        const double mean = (prior_.alpha + sum) / (prior_.alpha + prior_.beta + static_cast<double>(attempted));
        if (!best || mean > best_mean) {
            best = arm;
            best_mean = mean;
        }
    }
    return best;
}

/*
{
  "責務": { "tally": "候補の rollout 件数を読み取り専用で返す（#541）" },
  "引数": { "arm": "候補の添字" },
  "戻り値": { "tally": "候補の件数への参照" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
}
*/
const ArmTally& ThompsonSelector::tally(std::size_t arm) const {
    // 添字の範囲外は読ませずに拒否する
    if (arm >= tallies_.size()) {
        throw std::out_of_range("arm index is out of range");
    }
    return tallies_[arm];
}

/*
{
  "責務": { "value_bounds": "候補の全試行の平均報酬の下界と上界を計算する（#541）" },
  "処理": [
    "N を中断を除く試行数、S を完了した報酬の和（Win は 1、TrueDraw は 0.5）とする",
    "下界は S / N、上界は (S + 未完了数) / N"
  ],
  "引数": { "arm": "候補の添字" },
  "戻り値": { "bounds": "試行が 1 回以上あれば下界と上界。無ければ空" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" },
  "副作用": { "状態": "なし" }
}
*/
std::optional<ValueBounds> ThompsonSelector::value_bounds(std::size_t arm) const {
    const ArmTally& counts = tally(arm);
    const std::uint64_t attempted = counts.completed() + counts.incomplete();
    if (attempted == 0) {
        return std::nullopt;
    }
    const double count = static_cast<double>(attempted);
    const double sum = static_cast<double>(counts.wins) + kNeutralReward * static_cast<double>(counts.true_draws);
    const double incomplete = static_cast<double>(counts.incomplete());
    return ValueBounds{sum / count, (sum + incomplete) / count};
}

/*
{
  "責務": { "best_mean_arm": "試行済みの候補のうち事後平均が最大の添字を返す" },
  "戻り値": { "arm": "試行済み候補の添字。試行が無ければ空" }
}
*/
std::optional<std::size_t> ThompsonSelector::best_mean_arm() const {
    std::optional<std::size_t> best;
    double best_mean = -std::numeric_limits<double>::infinity();
    // 試行済みの候補だけを対象に、事後平均の最大を探す
    for (std::size_t index = 0; index < arms_.size(); ++index) {
        if (arms_[index].trials == 0) {
            continue;
        }
        const double mean = arms_[index].mean();
        if (mean > best_mean) {
            best_mean = mean;
            best = index;
        }
    }
    return best;
}

/*
{
  "責務": { "posterior": "候補の事後分布を読み取り専用で返す" },
  "引数": { "arm": "候補の添字" },
  "戻り値": { "posterior": "候補の事後分布への参照" },
  "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
}
*/
const BetaPosterior& ThompsonSelector::posterior(std::size_t arm) const {
    // 添字の範囲外は読ませずに拒否する
    if (arm >= arms_.size()) {
        throw std::out_of_range("arm index is out of range");
    }
    return arms_[arm];
}

/*
{
  "責務": { "arm_count": "候補の数を返す" },
  "戻り値": { "count": "候補の数" }
}
*/
std::size_t ThompsonSelector::arm_count() const noexcept {
    return arms_.size();
}

/*
{
  "責務": { "rng": "内部の乱数器への参照を返す" },
  "戻り値": { "rng": "内部の DeterministicRng への参照" }
}
*/
DeterministicRng& ThompsonSelector::rng() noexcept {
    return rng_;
}

} // namespace kadoka::shogi::thompson
