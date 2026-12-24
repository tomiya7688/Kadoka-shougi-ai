#include "kadoka/uncertainty/escalation.hpp"

#include <cmath>
#include <stdexcept>

namespace {

/* {
  "責務": "require_unit_interval: 0以上1以下の有限な値であることを検査する",
  "処理": [
    "1: 値が有限であることを検査する",
    "2: 値が0以上1以下であることを検査する"
  ],
  "引数": [
    "value: 検査する値",
    "message: 無効な場合にエラーへ含める説明"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "値が無効なら std::invalid_argument",
  "補足": "NaN は有限でないため拒否される。"
} */
void require_unit_interval(const double value, const char* message) {
    // NaN と無限大は std::isfinite で同時に拒否する。
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(message);
}

/* {
  "責務": "level_rank: 段階の順序を整数で返す",
  "処理": "L0 を 0、L1 を 1、L2 を 2 として返す",
  "引数": [
    "level: 段階"
  ],
  "戻り値": "段階の順序（0以上2以下）",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "enum class の大小比較を明示するために使う。"
} */
int level_rank(const kadoka::uncertainty::EscalationLevel level) {
    return static_cast<int>(level);
}

} // namespace

namespace kadoka::uncertainty {

/* {
  "責務": "EscalationPolicy: 閾値の組を検査して保持する",
  "処理": [
    "1: min_top_gap を0以上1以下の有限値として検査する",
    "2: max_disagreement を0以上1以下の有限値として検査する",
    "3: 両値を保持する"
  ],
  "引数": [
    "thresholds: 棄権閾値と上位閾値の組",
    "min_top_gap: 上位2候補の差の下限",
    "max_disagreement: 評価器間の不一致の上限"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "閾値が無効なら std::invalid_argument",
  "補足": "なし"
} */
EscalationPolicy::EscalationPolicy(AbstentionThresholds thresholds, const double min_top_gap,
                                   const double max_disagreement)
    : thresholds_(thresholds), min_top_gap_(min_top_gap), max_disagreement_(max_disagreement) {
    require_unit_interval(min_top_gap, "min_top_gap must be finite and within [0, 1]");
    require_unit_interval(max_disagreement, "max_disagreement must be finite and within [0, 1]");
}

/* {
  "責務": "thresholds: 棄権閾値と上位閾値の組を返す",
  "処理": "保持している閾値の組を参照で返す",
  "引数": "なし",
  "戻り値": "棄権閾値と上位閾値の組",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
const AbstentionThresholds& EscalationPolicy::thresholds() const noexcept {
    return thresholds_;
}

/* {
  "責務": "min_top_gap: 上位2候補の差の下限を返す",
  "処理": "保持している値を返す",
  "引数": "なし",
  "戻り値": "上位2候補の差の下限",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
double EscalationPolicy::min_top_gap() const noexcept {
    return min_top_gap_;
}

/* {
  "責務": "max_disagreement: 評価器間の不一致の上限を返す",
  "処理": "保持している値を返す",
  "引数": "なし",
  "戻り値": "評価器間の不一致の上限",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
double EscalationPolicy::max_disagreement() const noexcept {
    return max_disagreement_;
}

/* {
  "責務": "TimeBudgetContext: 時間管理の入力を検査して保持する",
  "処理": [
    "1: remaining_ms と byoyomi_ms が有限かつ0以上か検査する",
    "2: candidate_count が1以上か検査する",
    "3: uncertainty が有限かつ0以上1以下か検査する",
    "4: 検査を通った値を保持する"
  ],
  "引数": [
    "remaining_ms: 持ち時間の残り（ミリ秒）",
    "byoyomi_ms: 秒読みの時間（ミリ秒）",
    "candidate_count: 候補手の数",
    "uncertainty: 最良候補の不確かさ",
    "critical_state: 危険な局面かどうか"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "値が無効な場合は std::invalid_argument",
  "補足": "残り時間から予算への換算は行わない（仕様未確定、#300）。"
} */
TimeBudgetContext::TimeBudgetContext(const double remaining_ms, const double byoyomi_ms,
                                     const std::size_t candidate_count, const double uncertainty,
                                     const bool critical_state)
    : remaining_ms_(remaining_ms), byoyomi_ms_(byoyomi_ms), candidate_count_(candidate_count),
      uncertainty_(uncertainty), critical_state_(critical_state) {
    // 時間は有限かつ0以上であること。NaN と無限大は拒否する。
    if (!std::isfinite(remaining_ms) || remaining_ms < 0.0)
        throw std::invalid_argument("remaining_ms must be finite and non-negative");
    if (!std::isfinite(byoyomi_ms) || byoyomi_ms < 0.0)
        throw std::invalid_argument("byoyomi_ms must be finite and non-negative");
    // 候補手が無い局面は時間管理の対象にしない。
    if (candidate_count == 0)
        throw std::invalid_argument("candidate_count must be at least 1");
    require_unit_interval(uncertainty, "uncertainty must be finite and within [0, 1]");
}

/* {
  "責務": "remaining_ms: 持ち時間の残り（ミリ秒）を返す",
  "処理": "保持している値を返す",
  "引数": "なし",
  "戻り値": "0以上の有限値",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
double TimeBudgetContext::remaining_ms() const noexcept {
    return remaining_ms_;
}

/* {
  "責務": "byoyomi_ms: 秒読みの時間（ミリ秒）を返す",
  "処理": "保持している値を返す",
  "引数": "なし",
  "戻り値": "0以上の有限値",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
double TimeBudgetContext::byoyomi_ms() const noexcept {
    return byoyomi_ms_;
}

/* {
  "責務": "candidate_count: 候補手の数を返す",
  "処理": "保持している値を返す",
  "引数": "なし",
  "戻り値": "1以上の整数",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
std::size_t TimeBudgetContext::candidate_count() const noexcept {
    return candidate_count_;
}

/* {
  "責務": "uncertainty: 最良候補の不確かさを返す",
  "処理": "保持している値を返す",
  "引数": "なし",
  "戻り値": "0以上1以下の値",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
double TimeBudgetContext::uncertainty() const noexcept {
    return uncertainty_;
}

/* {
  "責務": "critical_state: 危険な局面かどうかを返す",
  "処理": "保持している値を返す",
  "引数": "なし",
  "戻り値": "危険な局面なら true",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
bool TimeBudgetContext::critical_state() const noexcept {
    return critical_state_;
}

/* {
  "責務": "decide_escalation: 不確かさの信号と方針から、行き先と追加探索の段階を決める（L0〜L2 の参照規則）",
  "処理": [
    "1: 数値の信号が0以上1以下の有限値か検査する",
    "2: 不確かさから行き先（route）を決める",
    "3: 候補間の差・評価器間の不一致・フラグから、追加探索が必要か決める",
    "4: 必要なければ L0、全候補 unsafe・矛盾・危険局面・Escalate の帯なら L2、それ以外は L1 とする",
    "5: max_level を超える段階は max_level に下げ、下げた事実を記録する"
  ],
  "引数": [
    "signal: 不確かさ信号の組",
    "policy: 閾値の組（検査済み）",
    "max_level: 予算が許す最大の段階"
  ],
  "戻り値": "EscalationDecision",
  "副作用": "なし",
  "エラー": "数値の信号が無効なら std::invalid_argument",
  "補足": "同じ入力からは同じ結果を返す。"
} */
EscalationDecision decide_escalation(const UncertaintySignal& signal, const EscalationPolicy& policy,
                                     const EscalationLevel max_level) {
    require_unit_interval(signal.best_uncertainty, "best_uncertainty must be finite and within [0, 1]");
    require_unit_interval(signal.top_gap, "top_gap must be finite and within [0, 1]");
    require_unit_interval(signal.evaluator_disagreement, "evaluator_disagreement must be finite and within [0, 1]");

    EscalationDecision decision{};
    decision.route = decide_route(signal.best_uncertainty, policy.thresholds());
    decision.by_gap = signal.top_gap < policy.min_top_gap();
    decision.by_disagreement = signal.evaluator_disagreement > policy.max_disagreement();
    decision.by_conflict = signal.collapse_badness_conflict;
    decision.by_critical = signal.critical_state;
    decision.by_all_unsafe = signal.all_unsafe;
    decision.needs_deeper_search = decision.route != Route::Act || decision.by_gap || decision.by_disagreement ||
                                   decision.by_conflict || decision.by_critical || decision.by_all_unsafe;

    // 最も深い段階は、上位へ回す帯・矛盾・危険局面・全候補 unsafe のいずれかで要求する。
    if (!decision.needs_deeper_search)
        decision.wanted_level = EscalationLevel::L0;
    else if (decision.route == Route::Escalate || decision.by_conflict || decision.by_critical ||
             decision.by_all_unsafe)
        decision.wanted_level = EscalationLevel::L2;
    else
        decision.wanted_level = EscalationLevel::L1;

    decision.capped_by_budget = level_rank(decision.wanted_level) > level_rank(max_level);
    decision.level = decision.capped_by_budget ? max_level : decision.wanted_level;
    return decision;
}

/* {
  "責務": "choose_fallback: 候補から最後に指す手を選ぶ。全候補 unsafe なら least-bad を選ぶ",
  "処理": [
    "1: 候補が空でないことと risk が0以上1以下の有限値か検査する",
    "2: Safe の候補が1つでもあれば、Safe の中で risk が最小のものを選ぶ",
    "3: Safe が無ければ、全候補の中で risk が最小のものを選び all_unsafe を true にする",
    "4: risk が同じなら添字が小さい方を選ぶ"
  ],
  "引数": "candidates: 候補の判定の列",
  "戻り値": "FallbackChoice",
  "副作用": "なし",
  "エラー": "候補が空、または risk が無効なら std::invalid_argument",
  "補足": "Unknown は Safe として選ばない。"
} */
FallbackChoice choose_fallback(const std::vector<CandidateJudgement>& candidates) {
    if (candidates.empty())
        throw std::invalid_argument("candidates must not be empty");
    bool any_safe = false;
    for (const CandidateJudgement& candidate : candidates) {
        require_unit_interval(candidate.risk, "risk must be finite and within [0, 1]");
        if (candidate.verdict == Verdict::Safe)
            any_safe = true;
    }

    // 添字の空を表す値。候補が空でないことは上で検査済みのため、必ず上書きされる。
    constexpr std::size_t no_index = static_cast<std::size_t>(-1);
    std::size_t best = no_index;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        // Safe が1つでもあれば Safe だけを対象にする。無ければ全候補を対象にする（least-bad）。
        if (any_safe && candidates[i].verdict != Verdict::Safe)
            continue;
        // 厳密な小なりのみで更新するため、同じ危険度では先に出た添字を残す。
        if (best == no_index || candidates[i].risk < candidates[best].risk)
            best = i;
    }
    return FallbackChoice{best, !any_safe};
}

/* {
  "責務": "budget_max_level: 時間管理の入力から、予算が許す追加探索の最大段階を決める（時間管理の接続点）",
  "処理": [
    "1: 残り時間と秒読みの合計を、候補手の数で割って1候補あたりの時間を求める",
    "2: 1候補あたりの時間が L1 の下限未満なら L0、L2 の下限未満なら L1、それ以外は L2 を返す"
  ],
  "引数": [
    "budget: 検査済みの時間管理の入力"
  ],
  "戻り値": "EscalationLevel: decide_escalation の max_level に渡す段階",
  "副作用": "なし",
  "エラー": "なし（入力は TimeBudgetContext の生成時に検査済み）",
  "補足": "換算の閾値は Issue #300 の仮の値で、実測後に見直す。危険な局面でも時間を超えて深く探さない。"
} */
EscalationLevel budget_max_level(const TimeBudgetContext& budget) {
    // 1候補あたりの時間（ミリ秒）。残り時間と秒読みを合計し、候補数で割る。候補数は1以上が検査済み。
    const double per_candidate_ms =
        (budget.remaining_ms() + budget.byoyomi_ms()) / static_cast<double>(budget.candidate_count());
    // L1 を許す下限（1候補あたりのミリ秒）。仮の値（#300）。
    constexpr double l1_min_ms_per_candidate = 100.0; // #300 仮
    // L2 を許す下限（1候補あたりのミリ秒）。仮の値（#300）。
    constexpr double l2_min_ms_per_candidate = 500.0; // #300 仮
    if (per_candidate_ms < l1_min_ms_per_candidate)
        return EscalationLevel::L0;
    if (per_candidate_ms < l2_min_ms_per_candidate)
        return EscalationLevel::L1;
    return EscalationLevel::L2;
}

} // namespace kadoka::uncertainty
