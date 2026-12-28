#include "kadoka/expert_connection/expert_connection.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace kadoka::expert_connection {

namespace {

/* {
  "責務": "validate_evidence: 根の証拠1件の入力が統合に使える形かを検証する",
  "処理": [
    "1: expert_id が空なら例外",
    "2: 評価値が有限でなければ例外",
    "3: 完了の結果で根手が空なら例外（中断で根手の無い証拠は使わないだけで不正ではない）"
  ],
  "引数": { "item": "検証する根の証拠" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正な入力は std::invalid_argument"
} */
void validate_evidence(const RootEvidence& item) {
    if (item.expert_id.empty())
        throw std::invalid_argument("expert_id は空にできません");
    if (!std::isfinite(item.score))
        throw std::invalid_argument("評価値は有限の値である必要があります");
    if (item.stop == StopReason::Completed && item.move.empty())
        throw std::invalid_argument("完了した根の証拠は根手を持つ必要があります");
}

/* {
  "責務": "bound_rank: 評価値の種別の順位を返す。小さいほど優先する",
  "処理": ["1: Exact を 0、Estimate を 1、Lower と Upper を 2 として返す"],
  "引数": { "bound": "評価値の種別" },
  "戻り値": "順位（0 が最優先）",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["境界は点の値ではないため、点の推定より後に置く（#443 の統合・反論の方針）"]
} */
int bound_rank(const Bound bound) {
    switch (bound) {
    case Bound::Exact:
        return 0;
    case Bound::Estimate:
        return 1;
    case Bound::Lower:
    case Bound::Upper:
        return 2;
    }
    return 2;
}

/* {
  "責務": "is_preferred: 2つの使える根の証拠のうち、lhs を rhs より優先してよいかを判定する",
  "処理": [
    "1: 種別の順位が高い方を優先する",
    "2: 完了した結果を、途中で止まった結果より優先する",
    "3: 主探索の結果を、fallback の結果より優先する",
    "4: 深さが大きい方を優先する",
    "5: ノード数が多い方を優先する",
    "6: expert_id の辞書順で決める（入力の順序に依らず同じ結果にする）"
  ],
  "引数": { "lhs": "比較する根の証拠", "rhs": "比較される根の証拠" },
  "戻り値": "lhs を優先するなら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_preferred(const RootEvidence& lhs, const RootEvidence& rhs) {
    const int lhs_rank = bound_rank(lhs.bound);
    const int rhs_rank = bound_rank(rhs.bound);
    if (lhs_rank != rhs_rank)
        return lhs_rank < rhs_rank;

    const bool lhs_partial = lhs.stop != StopReason::Completed;
    const bool rhs_partial = rhs.stop != StopReason::Completed;
    if (lhs_partial != rhs_partial)
        return !lhs_partial;

    /* 既定の簡易手段の結果は、主探索の結果より後に置く。 */
    if (lhs.fallback != rhs.fallback)
        return !lhs.fallback;

    if (lhs.completed_depth != rhs.completed_depth)
        return lhs.completed_depth > rhs.completed_depth;

    if (lhs.nodes != rhs.nodes)
        return lhs.nodes > rhs.nodes;

    return lhs.expert_id < rhs.expert_id;
}

/* {
  "責務": "is_usable: 根の証拠が統合に使えるか（失敗でなく根手がある）を判定する",
  "処理": ["1: 停止理由が Failed でなく、根手が空でなければ true"],
  "引数": { "item": "根の証拠" },
  "戻り値": "使えるなら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_usable(const RootEvidence& item) {
    return item.stop != StopReason::Failed && !item.move.empty();
}

/* {
  "責務": "unused_evidence: 呼ばなかった、または失敗した expert の根手の無い証拠を作る",
  "処理": ["1: expert_id と停止理由だけを設定する"],
  "引数": { "id": "expert の識別子", "stop": "停止理由" },
  "戻り値": "根手の無い根の証拠",
  "副作用": "なし",
  "エラー": "なし"
} */
RootEvidence unused_evidence(const std::string& id, const StopReason stop) {
    RootEvidence evidence;
    evidence.expert_id = id;
    evidence.stop = stop;
    return evidence;
}

} /* namespace */

/* {
  "責務": "plan_budget: 残量から expert ごとの時間とノード上限を均等に割り当て、最終確定分を予約する",
  "処理": [
    "1: 残量と expert 数を検証する",
    "2: 残量の1割（kFinalReservePercent）と下限（kFinalReserveMinMs）の大きい方を、残量で切り詰めて時間の予約とする",
    "3: 残りを expert 数で均等に割り、端数は最終確定分に残す",
    "4: ノード上限があれば同じ割合で予約し、残りを均等に割る"
  ],
  "引数": { "input": "残量と expert 数" },
  "戻り値": "割当と予約。時間とノードの合計は、それぞれ残量と上限に一致する",
  "副作用": "なし",
  "エラー": "残量が負、または expert 数が 0 の時は std::invalid_argument"
} */
BudgetPlan plan_budget(const BudgetInput& input) {
    if (input.remaining.count() < 0)
        throw std::invalid_argument("残り時間は 0 以上である必要があります");
    if (input.expert_count == 0)
        throw std::invalid_argument("expert 数は 1 以上である必要があります");

    const auto count = static_cast<std::int64_t>(input.expert_count);
    const std::int64_t remaining = input.remaining.count();
    const std::int64_t percent_reserve = remaining * kFinalReservePercent / 100;
    const std::int64_t reserve = std::min(remaining, std::max(percent_reserve, kFinalReserveMinMs));
    const std::int64_t per_expert_ms = (remaining - reserve) / count;

    BudgetPlan plan;
    plan.experts.assign(input.expert_count, ExpertBudget{});
    std::int64_t assigned_ms = 0;
    for (auto& budget : plan.experts) {
        budget.time = std::chrono::milliseconds(per_expert_ms);
        assigned_ms += per_expert_ms;
    }
    plan.reserved_final = std::chrono::milliseconds(remaining - assigned_ms);

    if (input.node_limit) {
        /* ノード上限は時間と同じ割合で予約する。整数除算の誤差は limit / 100 の段階で切り捨てる。 */
        const std::uint64_t limit = *input.node_limit;
        const std::uint64_t node_reserve = limit / 100 * static_cast<std::uint64_t>(kFinalReservePercent);
        const std::uint64_t per_expert_nodes = (limit - node_reserve) / static_cast<std::uint64_t>(count);
        std::uint64_t assigned_nodes = 0;
        for (auto& budget : plan.experts) {
            budget.node_limit = per_expert_nodes;
            assigned_nodes += per_expert_nodes;
        }
        plan.reserved_nodes = limit - assigned_nodes;
    }
    return plan;
}

/* {
  "責務": "fuse_root_evidence: 複数の expert の根の証拠から、採用する1つを決める。決められない時は理由を返す",
  "処理": [
    "1: 各証拠を検証する",
    "2: 失敗した証拠を外す。使える証拠が無ければ AllFailed",
    "3: 使える証拠の尺度が混在すれば MixedScale を返し、統合しない",
    "4: 厳密（Exact）な証拠どうしで根手が異なれば ContradictoryExact を返す",
    "5: is_preferred の順で1つ選ぶ"
  ],
  "引数": { "evidence": "expert ごとの根の証拠" },
  "戻り値": "統合結果。採用できた時だけ chosen を持つ",
  "副作用": "なし",
  "エラー": "不正な証拠は std::invalid_argument"
} */
FusionResult fuse_root_evidence(std::span<const RootEvidence> evidence) {
    for (const auto& item : evidence)
        validate_evidence(item);
    if (evidence.empty())
        return FusionResult{FusionStatus::Empty, std::nullopt};

    /* 失敗した証拠と根手の無い証拠は使わない。 */
    std::vector<const RootEvidence*> usable;
    for (const auto& item : evidence) {
        if (is_usable(item))
            usable.push_back(&item);
    }
    if (usable.empty())
        return FusionResult{FusionStatus::AllFailed, std::nullopt};

    /* 尺度が違う値は比べられないので、統合を拒否する。 */
    const ScoreScale scale = usable.front()->scale;
    for (const auto* item : usable) {
        if (item->scale != scale)
            return FusionResult{FusionStatus::MixedScale, std::nullopt};
    }

    /* 厳密な証拠どうしが違う根手を指すなら矛盾として拒否する。 */
    const RootEvidence* exact_first = nullptr;
    for (const auto* item : usable) {
        if (item->bound != Bound::Exact)
            continue;
        if (exact_first == nullptr) {
            exact_first = item;
        } else if (item->move != exact_first->move) {
            return FusionResult{FusionStatus::ContradictoryExact, std::nullopt};
        }
    }

    const RootEvidence* best = usable.front();
    for (const auto* item : usable) {
        if (is_preferred(*item, *best))
            best = item;
    }
    return FusionResult{FusionStatus::Adopted, *best};
}

/* {
  "責務": "to_search_limits: 1つの expert の割当を既存の SearchLimits へ変換する（時間とノード上限）",
  "処理": [
    "1: 割当時間が負なら例外にする",
    "2: 割当時間を time_limit へ入れる",
    "3: ノード上限を node_limit へ入れる（無制限なら空のまま）"
  ],
  "引数": { "budget": "expert 1つの割当" },
  "戻り値": "SearchLimits。depth_limit は空のまま",
  "副作用": "なし",
  "エラー": "割当時間が負の時は std::invalid_argument"
} */
kadoka::shogi::SearchLimits to_search_limits(const ExpertBudget& budget) {
    if (budget.time.count() < 0)
        throw std::invalid_argument("割当時間は負にできません");
    kadoka::shogi::SearchLimits limits;
    limits.time_limit = budget.time;
    limits.node_limit = budget.node_limit;
    return limits;
}

/* {
  "責務": "fuse_by_scale: 使える根の証拠を尺度ごとに分けて統合する",
  "処理": ["1: 全証拠を検証する", "2: 尺度の列挙順に使える証拠を集めて統合する"],
  "引数": { "evidence": "expert ごとの根の証拠" },
  "戻り値": "尺度ごとの統合結果",
  "副作用": "なし",
  "エラー": "不正な証拠は std::invalid_argument"
} */
std::vector<ScaleFusion> fuse_by_scale(std::span<const RootEvidence> evidence) {
    for (const auto& item : evidence)
        validate_evidence(item);
    std::vector<ScaleFusion> fused;
    for (const auto scale : {ScoreScale::Centipawn, ScoreScale::WinRate}) {
        std::vector<RootEvidence> group;
        for (const auto& item : evidence) {
            if (item.scale == scale && is_usable(item))
                group.push_back(item);
        }
        if (!group.empty())
            fused.push_back(ScaleFusion{scale, fuse_root_evidence(group)});
    }
    return fused;
}

/* {
  "責務": "select_root_evidence: 実行結果から最終の着手に使う根の証拠を1つ選ぶ",
  "処理": ["1: 全体が採用ならそれを返す", "2: 尺度混在なら最初の使える証拠の尺度の統合結果を返す", "3: それ以外は nullopt"],
  "引数": { "result": "run_experts の結果" },
  "戻り値": "選んだ証拠または nullopt",
  "副作用": "なし",
  "エラー": "なし"
} */
std::optional<RootEvidence> select_root_evidence(const ExpertRunResult& result) {
    if (result.fusion.status == FusionStatus::Adopted)
        return result.fusion.chosen;
    if (result.fusion.status != FusionStatus::MixedScale)
        return std::nullopt;
    const auto primary = std::find_if(result.records.begin(), result.records.end(), is_usable);
    for (const auto& group : result.by_scale) {
        if (primary != result.records.end() && group.scale == primary->scale)
            return group.result.chosen;
    }
    return std::nullopt;
}

/* {
  "責務": "run_experts: 残量を expert へ割り当て、各 expert を順に呼び、根の証拠を記録して統合する",
  "処理": [
    "1: 入力を検証する",
    "2: expert_count を expert の数にして plan_budget で割り当てる",
    "3: 取消し・期限切れの expert は呼ばずに記録し、他は呼んで例外を Failed にする",
    "4: 超過した完了結果を Deadline にする",
    "5: 全体と尺度ごとに統合する"
  ],
  "引数": { "input": "残量と予算の入力", "experts": "呼び出す expert の一覧", "options": "取消しと時計" },
  "戻り値": "ExpertRunResult",
  "副作用": "呼ぶと決めた expert の呼び出し口を1回ずつ呼ぶ",
  "エラー": "expert が空、呼び出し口が空、expert_id が空、または呼び出し口が返した証拠が不正な時は std::invalid_argument"
} */
ExpertRunResult run_experts(const BudgetInput& input, std::span<const ExpertEntry> experts, const RunOptions& options) {
    if (experts.empty())
        throw std::invalid_argument("expert は1つ以上必要です");
    for (const auto& entry : experts) {
        if (entry.expert_id.empty())
            throw std::invalid_argument("expert_id は空にできません");
        if (!entry.invoke)
            throw std::invalid_argument("呼び出し口は空にできません");
    }

    BudgetInput budget_input = input;
    budget_input.expert_count = experts.size();

    ExpertRunResult result;
    result.plan = plan_budget(budget_input);
    result.records.reserve(experts.size());

    const auto now = [&options] { return options.now ? options.now() : std::chrono::steady_clock::now(); };
    const auto start = now();
    const auto window = input.remaining - result.plan.reserved_final;

    for (std::size_t i = 0; i < experts.size(); ++i) {
        const auto& entry = experts[i];
        const auto& budget = result.plan.experts[i];
        const auto before = now();
        if (options.stop.stop_requested()) {
            result.records.push_back(unused_evidence(entry.expert_id, StopReason::Cancelled));
            result.elapsed.emplace_back(0);
            continue;
        }
        if (budget.time.count() == 0 || before - start >= window) {
            result.records.push_back(unused_evidence(entry.expert_id, StopReason::Deadline));
            result.elapsed.emplace_back(0);
            continue;
        }
        RootEvidence evidence;
        try {
            evidence = entry.invoke(to_search_limits(budget), options.stop);
        } catch (const std::exception&) {
            /* 例外は失敗として記録し、他の expert の結果は続けて使う。 */
            evidence = unused_evidence(entry.expert_id, StopReason::Failed);
        }
        const auto used = std::chrono::duration_cast<std::chrono::milliseconds>(now() - before);
        evidence.expert_id = entry.expert_id;
        if (evidence.stop == StopReason::Completed && used.count() > budget.time.count() + kOverrunGraceMs)
            evidence.stop = StopReason::Deadline;
        result.records.push_back(std::move(evidence));
        result.elapsed.push_back(used);
    }

    result.fusion = fuse_root_evidence(result.records);
    result.by_scale = fuse_by_scale(result.records);
    return result;
}

} /* namespace kadoka::expert_connection */
