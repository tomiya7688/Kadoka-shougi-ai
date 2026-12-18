#include "kadoka/expert_iteration/gate.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace kadoka::expert_iteration {

namespace {

// {
//   "責務": "値を閉区間 [0, 1] に収める",
//   "引数": {"value": "収める値"},
//   "戻り値": "0 以上 1 以下の値"
// }
double clamp01(double value) {
    if (!std::isfinite(value))
        return 0.0;
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

/*
{
  "責務": "教師の出力を、浅さ・過去の教師精度・確信度に応じて重み付けし、矛盾するものを拒否する",
  "処理": ["1: 検証", "2: 強制局面の矛盾を拒否", "3: 重みを掛け合わせる", "4: フラグを付ける", "5: 重みの下限で拒否"],
  "引数": {"sample": "判定するサンプル", "config": "閾値", "teacher_accuracy": "教師の過去精度", "policy_size": "方策空間の大きさ", "feature_dim": "特徴量の次元"},
  "戻り値": "ゲートの判定"
}
*/
GateDecision evaluate_teacher_sample(const ExItSample& sample, const GateConfig& config, double teacher_accuracy,
                                     std::size_t policy_size, std::size_t feature_dim) {
    GateDecision decision;
    const ValidationResult valid = validate_sample(sample, policy_size, feature_dim);
    if (!valid.ok) {
        decision.reject_reason = valid.reason;
        return decision;
    }
    if (!std::isfinite(teacher_accuracy) || teacher_accuracy < 0.0 || teacher_accuracy > 1.0) {
        decision.reject_reason = "teacher_accuracy_out_of_range";
        return decision;
    }

    // 強制局面は最終結果と食い違えば、教師の出力を信用せず拒否する（Issue #313 の forced result との矛盾）。
    if (sample.provenance.forced && sample.game_result &&
        sample.value_target * (*sample.game_result) < -config.contradiction_margin) {
        decision.reject_reason = "forced_result_contradiction";
        return decision;
    }

    const double depth_factor =
        config.full_depth == 0 ? 1.0 : clamp01(static_cast<double>(sample.provenance.depth) / config.full_depth);
    const double weight = depth_factor * clamp01(sample.provenance.confidence) * teacher_accuracy;
    if (weight < config.min_weight) {
        decision.reject_reason = "low_weight";
        return decision;
    }

    decision.accepted = true;
    decision.weight = weight;
    if (sample.provenance.depth < config.full_depth)
        decision.flags.emplace_back("shallow_teacher");
    if (sample.provenance.disagreement > config.disagreement_flag) {
        decision.flags.emplace_back("teacher_disagreement");
    }
    return decision;
}

/*
{
  "責務": "局面の状態と教師の統計から、期待される情報利得に費用を割った価値で教師を選ぶ",
  "処理": ["1: 情報利得を作る", "2: 費用上限を超える教師を外す", "3: 価値で採点し並べる", "4: 上位を返す"],
  "引数": {"context": "局面の状態", "options": "教師の候補", "budget": "教師数と費用の上限"},
  "戻り値": "選ばれた teacher_id の列"
}
*/
std::vector<std::string> route_teachers(const RouteContext& context, const std::vector<TeacherOption>& options,
                                        const RouteBudget& budget) {
    // 情報利得の重み（0.5・0.3・0.2・0.2）は仮の値（Issue #313）。実測で見直す。
    const double gain = 0.5 * (1.0 - clamp01(context.student_confidence)) +
                        0.3 * clamp01(context.student_disagreement) + 0.2 * clamp01(context.complexity) +
                        (context.tactical ? 0.2 : 0.0);
    if (!(gain > 0.0) || budget.max_teachers == 0)
        return {};

    struct Scored {
        std::string id;
        double score;
    };
    std::vector<Scored> scored;
    for (const TeacherOption& option : options) {
        if (!(option.cost_ms <= budget.max_cost_ms))
            continue;
        const double accuracy = clamp01(option.accuracy);
        const double cost_factor = 1.0 + option.cost_ms / std::max(budget.max_cost_ms, 1e-9);
        const double score = gain * accuracy / cost_factor;
        if (!(score > 0.0))
            continue;
        scored.push_back(Scored{option.teacher_id, score});
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
        if (a.score != b.score)
            return a.score > b.score;
        return a.id < b.id;
    });

    std::vector<std::string> selected;
    for (const Scored& s : scored) {
        if (selected.size() >= budget.max_teachers)
            break;
        selected.push_back(s.id);
    }
    return selected;
}

/*
{
  "責務": "1局面の優先度（学習しやすさ）を重み付き和で求める",
  "処理": ["1: 不確実性・不一致・後悔・リーグ敗因を重みで掛けて足す"],
  "引数": {"candidate": "局面の指標", "weights": "重み"},
  "戻り値": "優先度"
}
*/
double active_priority(const SamplingCandidate& candidate, const ActiveWeights& weights) {
    const double uncertainty = 1.0 - clamp01(candidate.student_confidence);
    return weights.uncertainty * uncertainty + weights.disagreement * clamp01(candidate.disagreement) +
           weights.regret * clamp01(candidate.regret) + (candidate.league_loss ? weights.league_loss : 0.0);
}

/*
{
  "責務": "優先度の高い局面から budget 件を選び、計算を学習の伸びしろへ集中する",
  "処理": ["1: 優先度を求める", "2: 降順、同点は position_key の昇順", "3: 先頭 budget 件の添字を返す"],
  "引数": {"candidates": "局面の指標の列", "weights": "重み", "budget": "選ぶ件数"},
  "戻り値": "選んだ候補の添字"
}
*/
std::vector<std::size_t> select_active(const std::vector<SamplingCandidate>& candidates, const ActiveWeights& weights,
                                       std::size_t budget) {
    std::vector<std::size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::vector<double> priority(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i)
        priority[i] = active_priority(candidates[i], weights);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (priority[a] != priority[b])
            return priority[a] > priority[b];
        return candidates[a].position_key < candidates[b].position_key;
    });
    if (order.size() > budget)
        order.resize(budget);
    return order;
}

/*
{
  "責務": "出所ごとの在庫量から、忘却を防ぐために出所を偏らせず均等に配分する件数を求める",
  "処理": ["1: 均等に配る", "2: 在庫不足の出所の分を余裕のある出所へ回す", "3: 在庫の総和で上限を抑える"],
  "引数": {"source_sizes": "出所名と在庫量の組", "total": "配分する全体件数"},
  "戻り値": "出所ごとの配分件数"
}
*/
std::vector<std::size_t> balanced_source_quota(const std::vector<std::pair<std::string, std::size_t>>& source_sizes,
                                               std::size_t total) {
    std::vector<std::size_t> alloc(source_sizes.size(), 0);
    std::size_t capacity = 0;
    for (const auto& s : source_sizes)
        capacity += s.second;
    std::size_t remaining = std::min(total, capacity);

    while (remaining > 0) {
        std::vector<std::size_t> open;
        for (std::size_t i = 0; i < source_sizes.size(); ++i) {
            if (alloc[i] < source_sizes[i].second)
                open.push_back(i);
        }
        if (open.empty())
            break;
        const std::size_t share = remaining / open.size();
        const std::size_t extra = remaining % open.size();
        std::size_t given_total = 0;
        for (std::size_t k = 0; k < open.size(); ++k) {
            const std::size_t i = open[k];
            const std::size_t want = share + (k < extra ? 1 : 0);
            const std::size_t give = std::min(want, source_sizes[i].second - alloc[i]);
            alloc[i] += give;
            given_total += give;
        }
        if (given_total == 0)
            break;
        remaining -= given_total;
    }
    return alloc;
}

} // namespace kadoka::expert_iteration
