#include "kadoka/plan_consistency/plan_consistency.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::plan_consistency {

namespace {

/* {
  "責務": {
    "require_finite_nonnegative": "値が0以上の有限値かを検証する"
  },
  "処理": [
    "非有限または負なら例外を送出する"
  ],
  "引数": {
    "value": "検証する値",
    "name": "エラー文に出す名前"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "値が負または非有限なら invalid_argument"
  ]
} */
void require_finite_nonnegative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " は0以上の有限値が必要です");
}

/* {
  "責務": {
    "require_unit": "値が0以上1以下の有限値かを検証する"
  },
  "処理": [
    "非有限、または0未満・1超なら例外を送出する"
  ],
  "引数": {
    "value": "検証する値",
    "name": "エラー文に出す名前"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "値が範囲外または非有限なら invalid_argument"
  ]
} */
void require_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は0以上1以下の有限値が必要です");
}

/* {
  "責務": {
    "clamp_unit": "値を0以上1以下に切り詰める"
  },
  "処理": [
    "0未満は0、1超は1にする"
  ],
  "引数": {
    "value": "切り詰める値（有限値であること）"
  },
  "戻り値": {
    "clamped": "0以上1以下の値"
  },
  "副作用": [],
  "エラー": []
} */
double clamp_unit(double value) {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

/* {
  "責務": {
    "validate_plan": "計画の状態が契約どおりかを検証する"
  },
  "処理": [
    "識別子が空でないかを確かめる",
    "各値の範囲を確かめる"
  ],
  "引数": {
    "plan": "検証する計画の状態"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "契約に反する場合は invalid_argument"
  ]
} */
void validate_plan(const PlanState& plan) {
    if (plan.plan_id.empty())
        throw std::invalid_argument("plan_id は空にできません");
    require_unit(plan.progress, "progress");
    require_unit(plan.confidence, "confidence");
    require_unit(plan.commitment, "commitment");
    require_finite_nonnegative(plan.evidence_for, "evidence_for");
    require_finite_nonnegative(plan.evidence_against, "evidence_against");
    if (plan.start_ply < 0 || plan.revision_count < 0)
        throw std::invalid_argument("start_ply と revision_count は0以上が必要です");
    // 手の型の列は、空の要素を含まないことを確かめる（Issue #375 の PlanState 契約）
    for (const auto& pattern : plan.preferred_patterns) {
        if (pattern.empty())
            throw std::invalid_argument("preferred_patterns の要素は空にできません");
    }
    for (const auto& pattern : plan.forbidden_or_avoid_patterns) {
        if (pattern.empty())
            throw std::invalid_argument("forbidden_or_avoid_patterns の要素は空にできません");
    }
    for (const auto& subgoal : plan.subgoals) {
        if (subgoal.id.empty())
            throw std::invalid_argument("subgoal の id は空にできません");
        require_finite_nonnegative(subgoal.weight, "subgoal.weight");
    }
}

/* {
  "責務": {
    "subgoal_progress": "中間目標の重み付き達成率を返す（0以上1以下）"
  },
  "処理": [
    "達成済みの重みの合計を全体の重みの合計で割る",
    "中間目標が無い、または重みの合計が0なら0を返す"
  ],
  "引数": {
    "plan": "中間目標を持つ計画の状態"
  },
  "戻り値": {
    "progress": "重み付き達成率"
  },
  "副作用": [],
  "エラー": [
    "重みが負または非有限なら invalid_argument"
  ]
} */
double subgoal_progress(const PlanState& plan) {
    double achieved = 0.0;
    double total = 0.0;
    for (const auto& subgoal : plan.subgoals) {
        require_finite_nonnegative(subgoal.weight, "subgoal.weight");
        total += subgoal.weight;
        if (subgoal.achieved)
            achieved += subgoal.weight;
    }
    if (total <= 0.0)
        return 0.0;
    return achieved / total;
}

/* {
  "責務": {
    "plan_consistency": "候補手の計画との一貫性を、前進の和から矛盾を引いて求める（PlanConsistency）"
  },
  "処理": [
    "各成分が0以上1以下かを確かめる",
    "目的・中間目標・陣形・準備の前進の和から矛盾を引く"
  ],
  "引数": {
    "effect": "候補手の寄与"
  },
  "戻り値": {
    "consistency": "一貫性（-1以上4以下）"
  },
  "副作用": [],
  "エラー": [
    "成分が範囲外または非有限なら invalid_argument"
  ]
} */
double plan_consistency(const CandidateEffect& effect) {
    require_unit(effect.goal_progress, "goal_progress");
    require_unit(effect.subgoal_progress, "subgoal_progress");
    require_unit(effect.structural_alignment, "structural_alignment");
    require_unit(effect.future_plan_enablement, "future_plan_enablement");
    require_unit(effect.contradiction, "contradiction");
    return effect.goal_progress + effect.subgoal_progress + effect.structural_alignment +
           effect.future_plan_enablement - effect.contradiction;
}

/* {
  "責務": {
    "plan_switch_cost": "計画変更の費用の合計を返す（PlanSwitchCost）"
  },
  "処理": [
    "4成分が0以上の有限値かを確かめる",
    "4成分の和を返す"
  ],
  "引数": {
    "parts": "費用の内訳"
  },
  "戻り値": {
    "cost": "費用の合計（0以上）"
  },
  "副作用": [],
  "エラー": [
    "成分が負または非有限なら invalid_argument"
  ]
} */
double plan_switch_cost(const SwitchCostParts& parts) {
    require_finite_nonnegative(parts.abandoned_investment, "abandoned_investment");
    require_finite_nonnegative(parts.structural_incompatibility, "structural_incompatibility");
    require_finite_nonnegative(parts.lost_tempo, "lost_tempo");
    require_finite_nonnegative(parts.commitment_cost, "commitment_cost");
    return parts.abandoned_investment + parts.structural_incompatibility + parts.lost_tempo + parts.commitment_cost;
}

/* {
  "責務": {
    "candidate_score": "候補手のスコアを求める（Score(a) = BoardValue + lambda * PlanConsistency - mu * PlanSwitchCost）"
  },
  "処理": [
    "重みが0以上の有限値かを確かめる",
    "緊急時は lambda と mu を0として扱い、盤面の評価値だけで比べる（Emergency Revision）",
    "通常時は重みを掛けて加減する"
  ],
  "引数": {
    "candidate": "候補手の入力",
    "params": "重み",
    "emergency": "緊急時ならtrue"
  },
  "戻り値": {
    "score": "候補手のスコア"
  },
  "副作用": [],
  "エラー": [
    "評価値が非有限、または重みが負・非有限なら invalid_argument"
  ]
} */
double candidate_score(const CandidateInput& candidate, const ScoreParams& params, bool emergency) {
    if (!std::isfinite(candidate.board_value))
        throw std::invalid_argument("board_value は有限値が必要です");
    require_finite_nonnegative(params.consistency_weight, "consistency_weight");
    require_finite_nonnegative(params.switch_cost_weight, "switch_cost_weight");
    const double consistency = plan_consistency(candidate.effect);
    const double cost = plan_switch_cost(candidate.switch_cost);
    if (emergency)
        return candidate.board_value;
    return candidate.board_value + params.consistency_weight * consistency - params.switch_cost_weight * cost;
}

/* {
  "責務": {
    "select_plan_candidate": "候補手の中から最大スコアの候補手の添字を返す"
  },
  "処理": [
    "候補が空なら例外を送出する",
    "各候補のスコアを candidate_score で求める",
    "同点なら添字の小さい候補を採る（決定的な選択）"
  ],
  "引数": {
    "candidates": "候補手の入力の列",
    "params": "重み",
    "emergency": "緊急時ならtrue"
  },
  "戻り値": {
    "index": "選んだ候補手の添字"
  },
  "副作用": [],
  "エラー": [
    "候補が空なら invalid_argument",
    "個別の候補が不正なら candidate_score と同じ例外"
  ]
} */
std::size_t select_plan_candidate(std::span<const CandidateInput> candidates, const ScoreParams& params,
                                  bool emergency) {
    if (candidates.empty())
        throw std::invalid_argument("候補手が空です");
    std::size_t best = 0;
    double best_score = candidate_score(candidates[0], params, emergency);
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        const double score = candidate_score(candidates[i], params, emergency);
        if (score > best_score) {
            best = i;
            best_score = score;
        }
    }
    return best;
}

/* {
  "責務": {
    "update_commitment": "1手の観測から Commitment を更新する（0以上1以下に収める）"
  },
  "処理": [
    "入力の範囲を確かめる",
    "進捗・中間目標の達成は増やす",
    "相手の対策・戦術的反証・評価値の低下は減らす",
    "時間経過は小さく増やす",
    "結果を0以上1以下に切り詰める"
  ],
  "引数": {
    "commitment": "現在の Commitment（0以上1以下）",
    "signals": "今回の観測",
    "params": "更新係数"
  },
  "戻り値": {
    "commitment": "更新後の Commitment（0以上1以下）"
  },
  "副作用": [],
  "エラー": [
    "入力が範囲外または非有限なら invalid_argument"
  ]
} */
double update_commitment(double commitment, const CommitmentSignals& signals, const CommitmentParams& params) {
    require_unit(commitment, "commitment");
    require_unit(signals.progress_gain, "progress_gain");
    require_unit(signals.opponent_resistance, "opponent_resistance");
    require_finite_nonnegative(signals.eval_drop_cp, "eval_drop_cp");
    if (signals.successful_subgoals < 0 || signals.plies_elapsed < 0)
        throw std::invalid_argument("successful_subgoals と plies_elapsed は0以上が必要です");
    require_finite_nonnegative(params.progress_weight, "progress_weight");
    require_finite_nonnegative(params.subgoal_weight, "subgoal_weight");
    require_finite_nonnegative(params.resistance_weight, "resistance_weight");
    require_finite_nonnegative(params.refutation_penalty, "refutation_penalty");
    require_finite_nonnegative(params.eval_drop_weight, "eval_drop_weight");
    require_finite_nonnegative(params.time_drift, "time_drift");

    double next = commitment;
    next += params.progress_weight * signals.progress_gain;
    next += params.subgoal_weight * static_cast<double>(signals.successful_subgoals);
    next += params.time_drift * static_cast<double>(signals.plies_elapsed);
    next -= params.resistance_weight * signals.opponent_resistance;
    if (signals.tactical_refutation)
        next -= params.refutation_penalty;
    // 評価値の低下は100センチポーンあたりの係数で減らす
    next -= params.eval_drop_weight * (signals.eval_drop_cp / 100.0);
    return clamp_unit(next);
}

/* {
  "責務": {
    "decide_revision": "反証の積算と、代わりの計画の利得・変更費用から改訂を判定する（Plan Revision と Emergency Revision）"
  },
  "処理": [
    "入力の契約を確かめる",
    "反証の積算が閾値以下なら Continue を返す（緊急時も閾値は適用する）",
    "緊急時は費用を無視して EmergencyRevise を返す",
    "代わりの計画の利得が変更費用（mu を掛けた値）を超える時だけ Revise を返す。超えなければ Continue"
  ],
  "引数": {
    "plan": "現在の計画の状態",
    "alternative_margin": "代わりの計画が現在の計画より盤面で勝る量（評価値の単位。0以上）",
    "switch_cost": "計画変更の費用（plan_switch_cost の値。0以上）",
    "params": "重み",
    "threshold": "反証の閾値（0以上の有限値）",
    "emergency": "緊急時ならtrue"
  },
  "戻り値": {
    "decision": "判定結果"
  },
  "副作用": [],
  "エラー": [
    "計画の状態が契約に反する、または数値が負・非有限なら invalid_argument"
  ],
  "補足": [
    "変更は可能だが無料ではない。反証があっても費用に見合う利得が無ければ計画を続ける"
  ]
} */
RevisionDecision decide_revision(const PlanState& plan, double alternative_margin, double switch_cost,
                                 const ScoreParams& params, double threshold, bool emergency) {
    validate_plan(plan);
    require_finite_nonnegative(alternative_margin, "alternative_margin");
    require_finite_nonnegative(switch_cost, "switch_cost");
    require_finite_nonnegative(params.switch_cost_weight, "switch_cost_weight");
    require_finite_nonnegative(threshold, "threshold");

    if (plan.evidence_against <= threshold)
        return RevisionDecision::Continue;
    if (emergency)
        return RevisionDecision::EmergencyRevise;
    if (alternative_margin > params.switch_cost_weight * switch_cost)
        return RevisionDecision::Revise;
    return RevisionDecision::Continue;
}

/* {
  "責務": {
    "revise_plan": "改訂後の新しい計画の状態を作る（改訂回数を1増やし、証拠の積算を0に戻す）"
  },
  "処理": [
    "改訂前と新しい計画の状態を検証する",
    "改訂回数を1増やす",
    "証拠の積算を0に戻す"
  ],
  "引数": {
    "previous": "改訂前の計画の状態",
    "next": "新しい計画の状態"
  },
  "戻り値": {
    "plan": "改訂後の計画の状態"
  },
  "副作用": [],
  "エラー": [
    "どちらかの状態が契約に反する場合は invalid_argument"
  ]
} */
PlanState revise_plan(const PlanState& previous, PlanState next) {
    validate_plan(previous);
    validate_plan(next);
    next.revision_count = previous.revision_count + 1;
    next.evidence_for = 0.0;
    next.evidence_against = 0.0;
    return next;
}

/* {
  "責務": {
    "summarize_coherence": "着手ごとの tag の列から一貫性を集計する（CoherenceScore）"
  },
  "処理": [
    "tag の件数を数える",
    "一貫性は（前進＋支持−矛盾）を着手数で割る",
    "矛盾率と改訂率を着手数で割る",
    "着手数が0なら全て0の結果を返す"
  ],
  "引数": {
    "tags": "着手ごとの tag の列"
  },
  "戻り値": {
    "summary": "集計結果"
  },
  "副作用": [],
  "エラー": []
} */
CoherenceSummary summarize_coherence(std::span<const MoveTag> tags) {
    CoherenceSummary summary;
    summary.moves = tags.size();
    if (tags.empty())
        return summary;
    double positive = 0.0;
    double contradiction = 0.0;
    double revision = 0.0;
    for (const MoveTag tag : tags) {
        switch (tag) {
        case MoveTag::Progress:
        case MoveTag::Support:
            positive += 1.0;
            break;
        case MoveTag::Contradiction:
            contradiction += 1.0;
            break;
        case MoveTag::Revision:
        case MoveTag::Emergency:
            revision += 1.0;
            break;
        case MoveTag::Neutral:
            break;
        }
    }
    const auto moves = static_cast<double>(tags.size());
    summary.coherence_score = (positive - contradiction) / moves;
    summary.contradiction_rate = contradiction / moves;
    summary.revision_rate = revision / moves;
    return summary;
}

/* {
  "責務": {
    "validate_hierarchy": "階層計画の状態が契約どおりかを検証する"
  },
  "処理": [
    "上位計画の識別子と目的が空でないかを確かめる",
    "計画の列が空でなく、各計画が validate_plan の契約を満たすかを確かめる",
    "計画の識別子が重複しないかを確かめる",
    "active_index が計画の列の範囲内かを確かめる"
  ],
  "引数": {
    "hierarchy": "検証する階層計画の状態"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "契約に反する場合は invalid_argument を送出する"
  ]
} */
void validate_hierarchy(const HierarchicalPlan& hierarchy) {
    if (hierarchy.grand_id.empty())
        throw std::invalid_argument("上位計画の識別子は空にできません");
    if (hierarchy.grand_objective.empty())
        throw std::invalid_argument("上位計画の目的は空にできません");
    if (hierarchy.plans.empty())
        throw std::invalid_argument("下位の計画は1件以上必要です");
    if (hierarchy.active_index >= hierarchy.plans.size())
        throw std::invalid_argument("現在の計画の添字が範囲外です");

    // 計画の識別子の重複を、先頭から順に比べて検出する（件数は少ないため二重走査で足りる）
    for (std::size_t i = 0; i < hierarchy.plans.size(); ++i) {
        validate_plan(hierarchy.plans[i]);
        for (std::size_t j = 0; j < i; ++j) {
            if (hierarchy.plans[i].plan_id == hierarchy.plans[j].plan_id)
                throw std::invalid_argument("計画の識別子が重複しています");
        }
    }
}

/* {
  "責務": {
    "replace_means": "現在の計画の中間目標（下位の手段）を入れ替えた新しい階層計画を返す。上位計画・計画の識別子・目的・改訂回数は変えない"
  },
  "処理": [
    "現在の階層計画を検証する",
    "新しい手段が空でないこと、各中間目標の識別子と重みを確かめる",
    "現在の計画の中間目標だけを new_means に置き換えた複製を作る"
  ],
  "引数": {
    "hierarchy": "現在の階層計画",
    "new_means": "入れ替え後の中間目標の列"
  },
  "戻り値": {
    "updated": "手段だけを入れ替えた階層計画"
  },
  "副作用": [],
  "エラー": [
    "契約に反する場合は invalid_argument を送出する"
  ]
} */
HierarchicalPlan replace_means(const HierarchicalPlan& hierarchy, std::vector<Subgoal> new_means) {
    validate_hierarchy(hierarchy);
    if (new_means.empty())
        throw std::invalid_argument("入れ替え後の手段は1件以上必要です");
    for (const Subgoal& subgoal : new_means) {
        if (subgoal.id.empty())
            throw std::invalid_argument("中間目標の識別子は空にできません");
        require_finite_nonnegative(subgoal.weight, "中間目標の重み");
    }

    // 上位計画と現在の計画の識別子・目的・改訂回数は保ち、中間目標の列だけを差し替える（手段の変更は改訂ではない）
    HierarchicalPlan updated = hierarchy;
    updated.plans[updated.active_index].subgoals = std::move(new_means);
    validate_hierarchy(updated);
    return updated;
}

/* {
  "責務": {
    "keeps_grand_plan": "2つの階層計画が同じ上位計画と同じ現在の計画を指しているかを判定する"
  },
  "処理": [
    "添字が範囲内かを確かめる",
    "上位計画の識別子と目的、現在の計画の識別子が一致するかを比べる"
  ],
  "引数": {
    "before": "変更前の階層計画",
    "after": "変更後の階層計画"
  },
  "戻り値": {
    "kept": "上位計画と現在の計画が同じならtrue"
  },
  "副作用": [],
  "エラー": []
} */
bool keeps_grand_plan(const HierarchicalPlan& before, const HierarchicalPlan& after) {
    if (before.active_index >= before.plans.size() || after.active_index >= after.plans.size())
        return false;
    return before.grand_id == after.grand_id && before.grand_objective == after.grand_objective &&
           before.plans[before.active_index].plan_id == after.plans[after.active_index].plan_id;
}

/* {
  "責務": {
    "is_emergency": "盤面から得た事実が緊急局面（Emergency Revision の対象）に当たるかを判定する"
  },
  "処理": [
    "major_piece_loss_cp と threshold_cp が0以上の有限値かを検証する",
    "王手・詰みの脅威のいずれかがあれば緊急とする",
    "大駒損の量が閾値以上なら緊急とする"
  ],
  "引数": {
    "facts": "盤面から得た事実",
    "threshold_cp": "大駒損とみなす閾値（0以上の有限値）"
  },
  "戻り値": {
    "emergency": "緊急局面ならtrue"
  },
  "副作用": [],
  "エラー": [
    "大駒損の量または閾値が負・非有限なら invalid_argument を送出する"
  ]
} */
bool is_emergency(const EmergencyFacts& facts, double threshold_cp) {
    require_finite_nonnegative(facts.major_piece_loss_cp, "大駒損");
    require_finite_nonnegative(threshold_cp, "大駒損の閾値");
    if (facts.in_check || facts.mate_threat)
        return true;
    return facts.major_piece_loss_cp >= threshold_cp;
}

/* {
  "責務": {
    "segment_by_plan": "手ごとの計画の識別子の列を、同じ計画が連続する区間の列に分ける（計画の区間分割の純粋な部分）"
  },
  "処理": [
    "各手の計画の識別子が空でないかを確かめる",
    "同じ識別子が連続する範囲を1つの区間にまとめ、先頭の手数と長さを求める"
  ],
  "引数": {
    "plan_ids": "手ごとの計画の識別子（先頭の手から順）"
  },
  "戻り値": {
    "segments": "区間の列（手数の昇順）。空の列なら空"
  },
  "副作用": [],
  "エラー": [
    "空の識別子が含まれる場合は invalid_argument を送出する"
  ]
} */
std::vector<PlanSegment> segment_by_plan(const std::vector<std::string>& plan_ids) {
    for (const std::string& id : plan_ids) {
        if (id.empty())
            throw std::invalid_argument("計画の識別子が空です");
    }
    std::vector<PlanSegment> segments;
    for (std::size_t ply = 0; ply < plan_ids.size(); ++ply) {
        if (!segments.empty() && segments.back().plan_id == plan_ids[ply]) {
            ++segments.back().length;
            continue;
        }
        segments.push_back(PlanSegment{plan_ids[ply], ply, 1});
    }
    return segments;
}

/* {
  "責務": {
    "average_plan_duration": "区間の長さの平均（Plan duration の平均）を求める"
  },
  "処理": [
    "区間の列が空なら0を返す（定義上の値）",
    "各区間の長さの総和を区間数で割る"
  ],
  "引数": {
    "segments": "区間の列"
  },
  "戻り値": {
    "average": "区間の長さの平均（手数）"
  },
  "副作用": [],
  "エラー": []
} */
double average_plan_duration(const std::vector<PlanSegment>& segments) {
    if (segments.empty())
        return 0.0;
    double total = 0.0;
    for (const PlanSegment& segment : segments)
        total += static_cast<double>(segment.length);
    return total / static_cast<double>(segments.size());
}

namespace {

/* {
  "責務": {
    "contains_feature": "事実の列に指定の名前が含まれるかを判定する"
  },
  "処理": [
    "事実の列を先頭から比べる"
  ],
  "引数": {
    "features": "成り立っている事実の列",
    "name": "探す事実の名前"
  },
  "戻り値": {
    "found": "含まれればtrue"
  },
  "副作用": [],
  "エラー": []
} */
bool contains_feature(const std::vector<std::string>& features, const std::string& name) {
    return std::find(features.begin(), features.end(), name) != features.end();
}

/* {
  "責務": {
    "present_fraction": "列の事実のうち局面で成り立つものの割合を求める"
  },
  "処理": [
    "列が空なら1を返す（条件が無いことを満たすとみなす）",
    "成り立つ事実の数を列の長さで割る"
  ],
  "引数": {
    "names": "判定する事実の名前の列",
    "facts": "局面で成り立つ事実"
  },
  "戻り値": {
    "fraction": "0以上1以下の割合"
  },
  "副作用": [],
  "エラー": []
} */
double present_fraction(const std::vector<std::string>& names, const PositionFacts& facts) {
    if (names.empty())
        return 1.0;
    std::size_t present = 0;
    for (const std::string& name : names) {
        if (contains_feature(facts.features, name))
            ++present;
    }
    return static_cast<double>(present) / static_cast<double>(names.size());
}

/* {
  "責務": {
    "validate_template": "戦略テンプレート1件の契約を検証する"
  },
  "処理": [
    "計画の識別子が空でないかを確かめる",
    "価値が0以上1以下の有限値かを確かめる",
    "想定寿命が1以上かを確かめる"
  ],
  "引数": {
    "plan_template": "検証するテンプレート"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "契約に反する場合は invalid_argument を送出する"
  ]
} */
void validate_template(const PlanTemplate& plan_template) {
    if (plan_template.plan_id.empty())
        throw std::invalid_argument("plan_id は空にできません");
    require_unit(plan_template.value, "PlanTemplate.value");
    if (plan_template.horizon_plies < 1)
        throw std::invalid_argument("horizon_plies は1以上が必要です");
}

} // namespace

std::vector<PlanCandidate> generate_plan_candidates(std::span<const PlanTemplate> templates, const PositionFacts& facts,
                                                    double risk_weight) {
    require_finite_nonnegative(risk_weight, "risk_weight");

    for (std::size_t i = 0; i < templates.size(); ++i) {
        validate_template(templates[i]);
        for (std::size_t j = 0; j < i; ++j) {
            if (templates[j].plan_id == templates[i].plan_id)
                throw std::invalid_argument("plan_id が重複しています: " + templates[i].plan_id);
        }
    }

    std::vector<PlanCandidate> candidates;
    for (std::size_t i = 0; i < templates.size(); ++i) {
        const PlanTemplate& plan_template = templates[i];

        bool blocked = false;
        for (const std::string& name : plan_template.blocking_features) {
            if (contains_feature(facts.features, name)) {
                blocked = true;
                break;
            }
        }
        if (blocked)
            continue;

        const double feasibility = present_fraction(plan_template.required_features, facts);
        if (feasibility <= 0.0)
            continue;

        // 危険の事実が無いテンプレートは危険度0とする（present_fraction は空の列に1を返すため別扱い）
        const double risk =
            plan_template.risk_features.empty() ? 0.0 : present_fraction(plan_template.risk_features, facts);

        PlanCandidate candidate;
        candidate.template_index = i;
        candidate.plan_id = plan_template.plan_id;
        candidate.feasibility = feasibility;
        candidate.value = plan_template.value;
        candidate.risk = risk;
        candidate.score = feasibility * plan_template.value - risk_weight * risk;
        candidate.horizon_plies = plan_template.horizon_plies;
        candidates.push_back(candidate);
    }

    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const PlanCandidate& lhs, const PlanCandidate& rhs) { return lhs.score > rhs.score; });
    return candidates;
}

PlanState start_plan_state(const PlanTemplate& plan_template, const PlanCandidate& candidate, std::int32_t start_ply) {
    if (candidate.plan_id != plan_template.plan_id)
        throw std::invalid_argument("候補の plan_id がテンプレートと一致しません");

    PlanState plan;
    plan.plan_id = plan_template.plan_id;
    plan.objective = plan_template.objective;
    plan.target_region = plan_template.target_region;
    plan.subgoals.reserve(plan_template.subgoal_ids.size());
    for (const std::string& subgoal_id : plan_template.subgoal_ids) {
        Subgoal subgoal;
        subgoal.id = subgoal_id;
        plan.subgoals.push_back(subgoal);
    }
    plan.start_ply = start_ply;
    plan.progress = 0.0;
    plan.confidence = candidate.feasibility;
    plan.commitment = kReferenceInitialCommitment;
    plan.evidence_for = 0.0;
    plan.evidence_against = 0.0;
    plan.revision_count = 0;
    validate_plan(plan);
    return plan;
}

} // namespace kadoka::plan_consistency
