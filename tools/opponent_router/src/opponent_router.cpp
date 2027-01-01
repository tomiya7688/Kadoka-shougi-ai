#include "kadoka/opponent/opponent_router.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>

namespace kadoka::opponent {

namespace {

/*
{
  "責務": { "require_positive_finite": "値が有限で0より大きいことを検証する" },
  "処理": ["値が有限かつ正であることを確かめ、違えば例外にする"],
  "引数": { "value": "検査する値", "name": "エラーへ含める入力名" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値が有限でない、または0以下" }
}
*/
void require_positive_finite(const double value, const char* name) {
    if (!std::isfinite(value) || value <= 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and positive");
}

/*
{
  "責務": { "require_unit_interval": "値が有限で0から1の範囲にあることを検証する" },
  "処理": ["値が有限かつ0以上1以下であることを確かめ、違えば例外にする"],
  "引数": { "value": "検査する値", "name": "エラーへ含める入力名" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値が有限でない、または0から1の範囲外" }
}
*/
void require_unit_interval(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be within [0, 1]");
}

} /* namespace */

/*
{
  "責務": { "OpponentModel": "カテゴリ数と事前・基準値を受け取り、空の観測から始める" },
  "処理": [
    "カテゴリ数が2以上であることを検証する",
    "事前擬似観測数と基準観測数が有限で正であることを検証する",
    "全カテゴリの観測回数を0で初期化する"
  ],
  "引数": {
    "category_count": "行動カテゴリの数",
    "prior_count": "各カテゴリへ与える事前の擬似観測数",
    "sample_scale": "観測数の信頼度を立ち上げる基準"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "カテゴリ数が2未満、または数値が有限で正でない" }
}
*/
OpponentModel::OpponentModel(const std::size_t category_count, const double prior_count, const double sample_scale)
    : category_count_(category_count), prior_count_(prior_count), sample_scale_(sample_scale) {
    /* 一様分布の偏りを1-1/Kで割るため、カテゴリは2種類以上必要 */
    if (category_count < 2)
        throw std::invalid_argument("category_count must be at least 2");
    require_positive_finite(prior_count, "prior_count");
    require_positive_finite(sample_scale, "sample_scale");
    counts_.assign(category_count, 0);
}

/*
{
  "責務": { "observe": "相手が行ったカテゴリの行動を1回分として記録する" },
  "処理": [
    "カテゴリ番号が範囲内であることを検証する",
    "そのカテゴリの観測回数と合計を1増やす"
  ],
  "引数": { "category": "観測された行動カテゴリ（0からcategory_count-1）" },
  "戻り値": {},
  "副作用": { "counts": "該当カテゴリの観測回数を増やす", "total": "合計を増やす" },
  "エラー": { "std::invalid_argument": "カテゴリ番号が範囲外" }
}
*/
void OpponentModel::observe(const std::size_t category) {
    if (category >= category_count_)
        throw std::invalid_argument("category is out of range");
    ++counts_[category];
    ++total_;
}

/*
{
  "責務": { "reset": "観測を消し、新しい対局の相手として推定を始め直す" },
  "処理": ["全カテゴリの観測回数と合計を0に戻す"],
  "引数": {},
  "戻り値": {},
  "副作用": { "counts": "全て0にする", "total": "0にする" }
}
*/
void OpponentModel::reset() {
    std::fill(counts_.begin(), counts_.end(), 0);
    total_ = 0;
}

/*
{
  "責務": { "category_count": "行動カテゴリの数を返す" },
  "処理": ["保持しているカテゴリ数を返す"],
  "引数": {},
  "戻り値": { "category_count": "カテゴリ数" }
}
*/
std::size_t OpponentModel::category_count() const {
    return category_count_;
}

/*
{
  "責務": { "observation_count": "記録された観測の合計を返す" },
  "処理": ["合計観測回数を返す"],
  "引数": {},
  "戻り値": { "observation_count": "観測回数の合計" }
}
*/
std::uint64_t OpponentModel::observation_count() const {
    return total_;
}

/*
{
  "責務": { "posterior": "事前分布を加えた各カテゴリの推定確率を返す" },
  "処理": [
    "各カテゴリの観測回数に事前擬似観測数を加える",
    "全体の和で割って確率にする"
  ],
  "引数": {},
  "戻り値": { "posterior": "カテゴリごとの推定確率（合計1）" }
}
*/
std::vector<double> OpponentModel::posterior() const {
    /* 観測が無い時も一様分布になるように、事前分布だけで分母を作る */
    const double denominator = static_cast<double>(total_) + prior_count_ * static_cast<double>(category_count_);
    std::vector<double> result(category_count_);
    for (std::size_t i = 0; i < category_count_; ++i)
        result[i] = (static_cast<double>(counts_[i]) + prior_count_) / denominator;
    return result;
}

/*
{
  "責務": { "top_category": "推定確率が最大のカテゴリを返す" },
  "処理": [
    "事後分布を求める",
    "最大値を持つ最小の番号を返す（同値は先頭を採る）"
  ],
  "引数": {},
  "戻り値": { "top_category": "最も多く行う行動カテゴリ" }
}
*/
std::size_t OpponentModel::top_category() const {
    const std::vector<double> probabilities = posterior();
    /* max_elementは同値の時に先頭を返すため、結果は観測順に依らない */
    return static_cast<std::size_t>(
        std::distance(probabilities.begin(), std::max_element(probabilities.begin(), probabilities.end())));
}

/*
{
  "責務": { "skew": "最大カテゴリの偏りを0から1へ正規化して返す。一様分布なら0" },
  "処理": [
    "最大の事後確率から一様分布の1/Kを引く",
    "最大の偏り（1-1/K）で割って0から1へ正規化する"
  ],
  "引数": {},
  "戻り値": { "skew": "0から1の偏り" }
}
*/
double OpponentModel::skew() const {
    const std::vector<double> probabilities = posterior();
    const double maximum = *std::max_element(probabilities.begin(), probabilities.end());
    const double uniform = 1.0 / static_cast<double>(category_count_);
    /* 一様分布の時は0、全てを1カテゴリに集中した時は1になる */
    const double normalized = (maximum - uniform) / (1.0 - uniform);
    return std::clamp(normalized, 0.0, 1.0);
}

/*
{
  "責務": { "confidence": "観測数と偏りから、搾取の根拠としての信頼度（0から1）を返す" },
  "処理": [
    "観測数の要因 n / (n + sample_scale) を求める",
    "偏りを掛ける",
    "0から1の値として返す"
  ],
  "引数": {},
  "戻り値": { "confidence": "0から1の信頼度。観測が無ければ0" },
  "補足": [
    "観測が無い相手は信頼度0になり、ルーターはrobust側へ戻す",
    "相手IDは使わず、観測された行動の頻度だけから計算する"
  ]
}
*/
double OpponentModel::confidence() const {
    if (total_ == 0)
        return 0.0;
    const double observations = static_cast<double>(total_);
    /* 観測数が増えるほど1へ近づき、少ない観測では偏りがあっても信頼度を抑える */
    const double sample_factor = observations / (observations + sample_scale_);
    return std::clamp(sample_factor * skew(), 0.0, 1.0);
}

/*
{
  "責務": { "ExploitRouter": "条件と上限を受け取り、対局の開始状態を作る" },
  "処理": [
    "信頼度の条件が0から1の有限値であることを検証する",
    "損失の上限が0以上の有限値であることを検証する",
    "使用回数と損失を0で初期化する"
  ],
  "引数": {
    "config": "信頼度の条件",
    "budget": "搾取の上限"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "条件または上限が無効な値" }
}
*/
ExploitRouter::ExploitRouter(const RouterConfig config, const ExploitBudget budget) : config_(config), budget_(budget) {
    require_unit_interval(config.min_confidence, "min_confidence");
    /* 損失の上限は0を許す（一度でも負の結果が出たら停止する設定になる） */
    if (!std::isfinite(budget.max_deficit) || budget.max_deficit < 0.0)
        throw std::invalid_argument("max_deficit must be finite and nonnegative");
}

/*
{
  "責務": { "route": "この手で搾取とrobustのどちらを使うかを決め、搾取を選んだ時は使用回数を増やす" },
  "処理": [
    "搾取の候補が無ければrobustを選ぶ",
    "rollback済みならrobustを選ぶ",
    "使用回数が上限に達していればrobustを選ぶ",
    "観測が無ければ未知相手としてrobustを選ぶ",
    "観測回数と信頼度が条件に届かなければrobustを選ぶ",
    "条件を満たせば搾取を選び、使用回数を増やす"
  ],
  "引数": {
    "model": "相手の行動から推定したモデル",
    "exploit_available": "搾取手の候補があるか"
  },
  "戻り値": { "decision": "搾取かrobustか、その理由、判定時の信頼度" },
  "副作用": { "exploit_used_": "搾取を選んだ時だけ1増やす" }
}
*/
RouteDecision ExploitRouter::route(const OpponentModel& model, const bool exploit_available) {
    const double confidence = model.confidence();
    /* 判定の順序は安全側を優先する。候補がなければ、その他の条件を見ても搾取はできない */
    if (!exploit_available)
        return {false, RouteReason::kNoExploitCandidate, confidence};
    if (rolled_back_)
        return {false, RouteReason::kRolledBack, confidence};
    if (exploit_used_ >= budget_.max_exploit_decisions)
        return {false, RouteReason::kBudgetExhausted, confidence};
    if (model.observation_count() == 0)
        return {false, RouteReason::kUnknownOpponent, confidence};
    if (model.observation_count() < config_.min_observations)
        return {false, RouteReason::kInsufficientObservations, confidence};
    if (confidence < config_.min_confidence)
        return {false, RouteReason::kLowConfidence, confidence};
    ++exploit_used_;
    return {true, RouteReason::kConfidenceGatePassed, confidence};
}

/*
{
  "責務": { "record_outcome": "搾取手の結果を、robust手の期待値との差として受け取り、損失を累積する" },
  "処理": [
    "差が有限であることを検証する",
    "差が負の時だけ損失の累積へ加える",
    "累積が上限を超えたらrollbackする"
  ],
  "引数": { "exploit_minus_robust": "搾取手の結果から、robust手の期待値を引いた差（正なら搾取が有利）" },
  "戻り値": {},
  "副作用": { "deficit_": "負の差を加算する", "rolled_back_": "累積が上限を超えたらtrueにする" },
  "エラー": { "std::invalid_argument": "差が有限でない" }
}
*/
void ExploitRouter::record_outcome(const double exploit_minus_robust) {
    if (!std::isfinite(exploit_minus_robust))
        throw std::invalid_argument("exploit_minus_robust must be finite");
    if (exploit_minus_robust < 0.0)
        deficit_ += -exploit_minus_robust;
    /* 一度rollbackした対局では、後から結果が良くなっても搾取へ戻さない */
    if (deficit_ > budget_.max_deficit)
        rolled_back_ = true;
}

/*
{
  "責務": { "reset": "新しい対局を始めるため、使用回数・損失・rollbackを初期化する" },
  "処理": ["使用回数と損失を0にし、rollbackを解除する"],
  "引数": {},
  "戻り値": {},
  "副作用": { "exploit_used_": "0にする", "deficit_": "0にする", "rolled_back_": "falseにする" }
}
*/
void ExploitRouter::reset() {
    exploit_used_ = 0;
    deficit_ = 0.0;
    rolled_back_ = false;
}

/*
{
  "責務": { "exploit_used": "この対局で搾取手を選んだ回数を返す" },
  "処理": ["使用回数を返す"],
  "引数": {},
  "戻り値": { "exploit_used": "搾取手を選んだ回数" }
}
*/
std::uint32_t ExploitRouter::exploit_used() const {
    return exploit_used_;
}

/*
{
  "責務": { "deficit": "搾取の結果が基準を下回った累積量を返す" },
  "処理": ["累積量を返す"],
  "引数": {},
  "戻り値": { "deficit": "0以上の累積量" }
}
*/
double ExploitRouter::deficit() const {
    return deficit_;
}

/*
{
  "責務": { "rolled_back": "損失の上限を超えて搾取を停止しているかを返す" },
  "処理": ["rollback状態を返す"],
  "引数": {},
  "戻り値": { "rolled_back": "停止中ならtrue" }
}
*/
bool ExploitRouter::rolled_back() const {
    return rolled_back_;
}

} /* namespace kadoka::opponent */
