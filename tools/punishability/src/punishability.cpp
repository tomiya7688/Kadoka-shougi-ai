#include "kadoka/punishability/punishability.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::punishability {
namespace {

/*
{
  "責務": { "is_unit_interval": "値が有限で0以上1以下か判定する" },
  "処理": ["有限性を確認する", "0以上1以下か確認する"],
  "引数": { "value": "判定する値" },
  "戻り値": { "result": "範囲内なら真" }
}
*/
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": { "is_value_range": "評価値が有限で -1 以上 1 以下か判定する" },
  "処理": ["有限性を確認する", "値域 [kValueMin, kValueMax] に入るか確認する"],
  "引数": { "value": "判定する評価値" },
  "戻り値": { "result": "範囲内なら真" }
}
*/
bool is_value_range(const double value) {
    return std::isfinite(value) && value >= kValueMin && value <= kValueMax;
}

/*
{
  "責務": { "is_valid_alpha": "CVaR の下位割合が有限で0より大きく1以下か判定する" },
  "処理": ["有限性を確認する", "0より大きく1以下か確認する"],
  "引数": { "alpha": "判定する下位割合" },
  "戻り値": { "result": "範囲内なら真" }
}
*/
bool is_valid_alpha(const double alpha) {
    return std::isfinite(alpha) && alpha > 0.0 && alpha <= 1.0;
}

/*
{
  "責務": { "gap_to_degree": "手の評価と応手の代表値の差を幅で割り、0以上1以下の度合いにする" },
  "処理": ["差（move_value - reply）を値域の幅 2 で割る", "0以上1以下に切り詰める"],
  "引数": {
    "move_value": "候補手を指した後の評価",
    "reply": "相手の応手の代表値（最悪応手または CVaR）"
  },
  "戻り値": { "degree": "0以上1以下の度合い" }
}
*/
double gap_to_degree(const double move_value, const double reply) {
    // 評価差の最大は値域の幅 2 であるため、差をその幅で割って 0 以上 1 以下にする
    const double width = kValueMax - kValueMin;
    // 相手が報復できない（差が0以下）場合は度合い0、上限を超えないよう1で切り詰める
    return std::clamp((move_value - reply) / width, 0.0, 1.0);
}

/*
{
  "責務": { "is_adoptable_degree": "度合いが教師として採用できる値か判定する" },
  "処理": ["度合いが0より大きく、かつ閾値以上か確認する"],
  "引数": {
    "degree": "判定する度合い",
    "min_degree": "採用する最低の度合い"
  },
  "戻り値": { "result": "採用できるなら真" }
}
*/
bool is_adoptable_degree(const double degree, const double min_degree) {
    return degree > 0.0 && degree >= min_degree;
}

/*
{
  "責務": { "sampling_priority": "サンプリングの優先度を候補手の属性から決める" },
  "処理": [
    "安全判定かつ高確信度なら 1",
    "実戦採用なら 2",
    "閾値からの距離が kNearBoundaryWindow 以下なら 3",
    "不一致が kDisagreementMin 以上なら 4",
    "いずれにも当たらなければ 0（選ばない）"
  ],
  "引数": { "candidate": "優先度を決める候補手の属性" },
  "戻り値": { "priority": "1から4の優先度。選ばない場合は0" }
}
*/
int sampling_priority(const SamplingCandidate& candidate) {
    if (candidate.safe_high_confidence)
        return 1;
    if (candidate.played_in_practice)
        return 2;
    if (candidate.distance_to_threshold <= kNearBoundaryWindow)
        return 3;
    if (candidate.disagreement >= kDisagreementMin)
        return 4;
    return 0;
}

/*
{
  "責務": { "validate_sampling_candidate": "サンプリング候補の属性が正しいか検査する" },
  "処理": [
    "候補手の表記が空でないか確認する",
    "距離が有限で0以上か確認する",
    "不一致が有限で0以上1以下か確認する"
  ],
  "引数": { "candidate": "検査する候補手の属性" },
  "戻り値": { "void": "問題がなければ何も返さない" },
  "エラー": { "std::invalid_argument": "上記のいずれかに反するとき" }
}
*/
void validate_sampling_candidate(const SamplingCandidate& candidate) {
    if (candidate.candidate_action.empty())
        throw std::invalid_argument("candidate_action must not be empty");
    if (!std::isfinite(candidate.distance_to_threshold) || candidate.distance_to_threshold < 0.0)
        throw std::invalid_argument("distance_to_threshold must be finite and non-negative");
    if (!is_unit_interval(candidate.disagreement))
        throw std::invalid_argument("disagreement must be finite and within [0, 1]");
}

} // namespace

bool is_known_source(const std::string_view source) {
    return source == kSourceObserved || source == kSourceCounterfactual || source == kSourceProven;
}

void validate_provenance(const PunishabilityProvenance& provenance) {
    if (!is_known_source(provenance.source))
        throw std::invalid_argument("provenance source must be observed, counterfactual, or proven");
    if (provenance.evaluator.empty())
        throw std::invalid_argument("provenance evaluator must not be empty");
    if (provenance.search_depth < 0)
        throw std::invalid_argument("provenance search_depth must be non-negative");
    // 反事実の教師は、実際に再評価した探索の深さを必ず持つ
    if (provenance.source == kSourceCounterfactual && provenance.search_depth < 1)
        throw std::invalid_argument("counterfactual provenance requires search_depth of at least 1");
}

PunishabilityTarget attach_provenance(PunishabilityTarget target, const PunishabilityProvenance& provenance) {
    validate_provenance(provenance);
    // 来歴の出所は教師の出所と一致していなければ、教師の由来を取り違える
    if (provenance.source != target.source)
        throw std::invalid_argument("provenance source must match the target source");
    target.provenance = provenance;
    return target;
}

double punishability_degree(const double move_value, std::span<const double> reply_values) {
    // 手の評価は有限かつ値域内でなければ計算できない
    if (!is_value_range(move_value))
        throw std::invalid_argument("move_value must be finite and within [-1, 1]");
    // 応手が無いと最善応手の評価が定まらない
    if (reply_values.empty())
        throw std::invalid_argument("reply_values must not be empty");

    // 相手にとって最も有利な応手（手番側から見て最小の評価）を探す
    double worst_reply = std::numeric_limits<double>::infinity();
    for (const double reply : reply_values) {
        if (!is_value_range(reply))
            throw std::invalid_argument("reply_values must be finite and within [-1, 1]");
        worst_reply = std::min(worst_reply, reply);
    }

    return gap_to_degree(move_value, worst_reply);
}

double reply_cvar(std::span<const double> reply_values, const double alpha) {
    if (!is_valid_alpha(alpha))
        throw std::invalid_argument("alpha must be finite and within (0, 1]");
    if (reply_values.empty())
        throw std::invalid_argument("reply_values must not be empty");

    std::vector<double> sorted(reply_values.begin(), reply_values.end());
    for (const double reply : sorted) {
        if (!is_value_range(reply))
            throw std::invalid_argument("reply_values must be finite and within [-1, 1]");
    }
    // 相手に有利な順（評価の小さい順）に並べ、下位の応手から数える
    std::sort(sorted.begin(), sorted.end());

    const auto count = static_cast<double>(sorted.size());
    // 浮動小数の誤差で 3.0000000000000004 のように増えても件数が変わらないよう、1e-9 を引いてから切り上げる
    const auto tail = static_cast<std::size_t>(std::ceil(alpha * count - 1e-9));
    const std::size_t used = std::clamp(tail, std::size_t{1}, sorted.size());

    double sum = 0.0;
    for (std::size_t i = 0; i < used; ++i)
        sum += sorted[i];
    return sum / static_cast<double>(used);
}

double punishability_degree_cvar(const double move_value, std::span<const double> reply_values, const double alpha) {
    if (!is_value_range(move_value))
        throw std::invalid_argument("move_value must be finite and within [-1, 1]");
    return gap_to_degree(move_value, reply_cvar(reply_values, alpha));
}

void validate_punishability_config(const PunishabilityConfig& config) {
    if (!is_unit_interval(config.min_degree))
        throw std::invalid_argument("min_degree must be finite and within [0, 1]");
}

std::optional<PunishabilityTarget> to_punishability_target(const std::string& candidate_action, const double move_value,
                                                           std::span<const double> reply_values,
                                                           const PunishabilityConfig& config) {
    // 空の候補手は教師の対象を特定できないため拒否する
    if (candidate_action.empty())
        throw std::invalid_argument("candidate_action must not be empty");
    validate_punishability_config(config);

    const double degree = punishability_degree(move_value, reply_values);
    // 採用条件: 度合いは0より大きく、かつ閾値以上であること
    if (!is_adoptable_degree(degree, config.min_degree))
        return std::nullopt;

    PunishabilityTarget target;
    target.candidate_action = candidate_action;
    target.degree = degree;
    // 重みは度合いそのもの。度合いが大きい手ほど教師として強く扱う
    target.weight = degree;
    target.source = kSourceCounterfactual;
    return target;
}

bool is_hidden_false_negative(const ReviewedMove& move, const PunishabilityConfig& config) {
    if (move.candidate_action.empty())
        throw std::invalid_argument("candidate_action must not be empty");
    if (!is_unit_interval(move.degree))
        throw std::invalid_argument("degree must be finite and within [0, 1]");
    validate_punishability_config(config);

    // 安全と誤判定され、実戦でも咎められず、反事実では採用条件を満たす罰せられ方をする手
    return move.safe_by_evaluator && !move.observed_punished && is_adoptable_degree(move.degree, config.min_degree);
}

std::vector<std::string> mine_hidden_false_negatives(std::span<const ReviewedMove> moves,
                                                     const PunishabilityConfig& config) {
    std::vector<std::string> actions;
    for (const ReviewedMove& move : moves) {
        if (is_hidden_false_negative(move, config))
            actions.push_back(move.candidate_action);
    }
    return actions;
}

std::vector<std::string> sample_for_relabeling(std::span<const SamplingCandidate> candidates,
                                               const std::size_t budget) {
    // 先に全件を検査し、予算が0でも不正な入力を見逃さない
    std::vector<std::pair<int, std::size_t>> ranked;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        validate_sampling_candidate(candidates[i]);
        const int priority = sampling_priority(candidates[i]);
        if (priority > 0)
            ranked.emplace_back(priority, i);
    }
    // 優先度の小さい順に並べる。stable_sort により同じ優先度では入力の順を保つ
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });

    std::vector<std::string> actions;
    for (const auto& [priority, index] : ranked) {
        if (actions.size() >= budget)
            break;
        actions.push_back(candidates[index].candidate_action);
    }
    return actions;
}

bool is_false_positive_candidate(const DepthReview& review, const PunishabilityConfig& config) {
    if (review.candidate_action.empty())
        throw std::invalid_argument("candidate_action must not be empty");
    if (!is_unit_interval(review.shallow_degree) || !is_unit_interval(review.deep_degree))
        throw std::invalid_argument("degree must be finite and within [0, 1]");
    if (review.shallow_depth < 1 || review.deep_depth <= review.shallow_depth)
        throw std::invalid_argument("search depth must satisfy 1 <= shallow_depth < deep_depth");
    validate_punishability_config(config);

    // 浅い探索だけが採用条件を満たす危険を見つけ、深い探索では採用条件を満たさない手
    return is_adoptable_degree(review.shallow_degree, config.min_degree) &&
           !is_adoptable_degree(review.deep_degree, config.min_degree);
}

std::vector<std::string> mine_false_positive_candidates(std::span<const DepthReview> reviews,
                                                        const PunishabilityConfig& config) {
    std::vector<std::string> actions;
    for (const DepthReview& review : reviews) {
        if (is_false_positive_candidate(review, config))
            actions.push_back(review.candidate_action);
    }
    return actions;
}

} // namespace kadoka::punishability
