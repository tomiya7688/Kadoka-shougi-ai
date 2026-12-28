#include "kadoka/plan_consistency/plan_consistency.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::plan_consistency;

/* {
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "期待条件が偽ならruntime_error"
  ]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "near": "2つの浮動小数が許容誤差内で等しいかを判定する"
  },
  "処理": [
    "差の絶対値を許容誤差と比べる"
  ],
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値"
  },
  "戻り値": {
    "same": "許容誤差内ならtrue"
  }
} */
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

/* {
  "責務": {
    "throws_invalid": "処理が invalid_argument を送出するかを判定する"
  },
  "処理": [
    "関数を実行し、invalid_argument を捕まえたら true を返す"
  ],
  "引数": {
    "fn": "実行する処理"
  },
  "戻り値": {
    "thrown": "invalid_argument が送出されたら true"
  },
  "副作用": [
    "fn の副作用を受ける"
  ],
  "エラー": []
} */
template <typename Fn> bool throws_invalid(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {
    "make_plan": "テスト用の妥当な計画の状態を作る"
  },
  "処理": [
    "識別子・目的・中間目標2件を設定する"
  ],
  "戻り値": {
    "plan": "妥当な計画の状態"
  }
} */
PlanState make_plan() {
    PlanState plan;
    plan.plan_id = "P1";
    plan.objective = "右辺から突破する";
    plan.target_region = "右辺";
    plan.subgoals = {Subgoal{"advance_pawn", false, 1.0}, Subgoal{"remove_blocker", false, 3.0}};
    plan.start_ply = 10;
    return plan;
}

/* {
  "責務": {
    "test_plan_contract": "計画の状態の契約（識別子・範囲・重み）を検証する"
  },
  "処理": [
    "妥当な計画を受け入れる",
    "識別子が空、進捗が範囲外、重みが負、Commitment が非有限の計画を拒否する",
    "手の型の列に空の要素がある計画を拒否し、対象の駒と手の型を持つ妥当な計画を受け入れる"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_plan_contract() {
    require(!throws_invalid([] { validate_plan(make_plan()); }), "妥当な計画を拒否した");

    PlanState empty_id = make_plan();
    empty_id.plan_id.clear();
    require(throws_invalid([&] { validate_plan(empty_id); }), "空の識別子を受理した");

    PlanState over = make_plan();
    over.progress = 1.5;
    require(throws_invalid([&] { validate_plan(over); }), "進捗の範囲外を受理した");

    PlanState negative_weight = make_plan();
    negative_weight.subgoals[0].weight = -1.0;
    require(throws_invalid([&] { validate_plan(negative_weight); }), "負の重みを受理した");

    PlanState nan_commitment = make_plan();
    nan_commitment.commitment = std::nan("");
    require(throws_invalid([&] { validate_plan(nan_commitment); }), "非有限の Commitment を受理した");

    PlanState empty_preferred = make_plan();
    empty_preferred.preferred_patterns = {"歩の前進", ""};
    require(throws_invalid([&] { validate_plan(empty_preferred); }), "空の preferred_patterns の要素を受理した");

    PlanState empty_avoid = make_plan();
    empty_avoid.forbidden_or_avoid_patterns = {""};
    require(throws_invalid([&] { validate_plan(empty_avoid); }), "空の forbidden_or_avoid_patterns の要素を受理した");

    PlanState with_patterns = make_plan();
    with_patterns.target_piece_or_structure = "飛車";
    with_patterns.preferred_patterns = {"歩の前進"};
    with_patterns.forbidden_or_avoid_patterns = {"角の交換"};
    require(!throws_invalid([&] { validate_plan(with_patterns); }), "手の型と対象の駒を持つ妥当な計画を拒否した");

    require(near(make_plan().commitment, kReferenceInitialCommitment), "初期 Commitment が中立の値でない");
}

/* {
  "責務": {
    "test_subgoal_progress": "中間目標の重み付き達成率を検証する"
  },
  "処理": [
    "達成済みの重みの割合を求める",
    "中間目標が無い、または重みの合計が0なら0を返す"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_subgoal_progress() {
    PlanState plan = make_plan();
    require(near(subgoal_progress(plan), 0.0), "未達成の中間目標の達成率が0でない");
    plan.subgoals[1].achieved = true;
    require(near(subgoal_progress(plan), 3.0 / 4.0), "重み付き達成率が違う");
    plan.subgoals.clear();
    require(near(subgoal_progress(plan), 0.0), "中間目標が無い時の達成率が0でない");
    plan.subgoals = {Subgoal{"zero", true, 0.0}};
    require(near(subgoal_progress(plan), 0.0), "重みの合計が0の時の達成率が0でない");
}

/* {
  "責務": {
    "test_consistency_and_cost": "PlanConsistency と PlanSwitchCost の式と入力契約を検証する"
  },
  "処理": [
    "前進の和から矛盾を引く式を確かめる",
    "範囲外の成分を拒否する",
    "費用の4成分の和を確かめ、負の成分を拒否する"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_consistency_and_cost() {
    CandidateEffect effect;
    effect.goal_progress = 0.5;
    effect.subgoal_progress = 0.25;
    effect.structural_alignment = 0.25;
    effect.future_plan_enablement = 0.5;
    effect.contradiction = 0.5;
    require(near(plan_consistency(effect), 1.0), "PlanConsistency の式が違う");

    CandidateEffect bad = effect;
    bad.contradiction = 1.5;
    require(throws_invalid([&] { (void)plan_consistency(bad); }), "矛盾の範囲外を受理した");

    SwitchCostParts parts;
    parts.abandoned_investment = 0.2;
    parts.structural_incompatibility = 0.1;
    parts.lost_tempo = 0.1;
    parts.commitment_cost = 0.04;
    require(near(plan_switch_cost(parts), 0.44), "PlanSwitchCost の和が違う");
    parts.lost_tempo = -0.1;
    require(throws_invalid([&] { (void)plan_switch_cost(parts); }), "負の費用を受理した");
}

/* {
  "責務": {
    "test_candidate_selection": "Score(a) による選択、Emergency Revision による無効化、同点、空候補を検証する"
  },
  "処理": [
    "Issue #375 の例の桁（評価差が小さく計画に沿う手を選ぶ）を確かめる",
    "緊急時は盤面の評価値だけで選ぶ",
    "同点は添字の小さい候補を選ぶ",
    "空の候補を拒否する"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_candidate_selection() {
    CandidateInput a;
    a.board_value = 34.0;
    a.effect.goal_progress = 0.82;
    CandidateInput b;
    b.board_value = 51.0;
    b.effect.contradiction = 0.31;
    b.switch_cost.lost_tempo = 0.44;
    const std::vector<CandidateInput> candidates{a, b};
    const ScoreParams params;

    require(near(candidate_score(a, params, false), 34.0 + 30.0 * 0.82), "通常時の Score が違う");
    require(select_plan_candidate(candidates, params, false) == 0, "計画に沿う手を選ばなかった");
    require(select_plan_candidate(candidates, params, true) == 1, "緊急時に盤面の評価値だけで選ばなかった");

    const std::vector<CandidateInput> tie{a, a};
    require(select_plan_candidate(tie, params, false) == 0, "同点で添字の小さい候補を選ばなかった");

    const std::span<const CandidateInput> empty;
    require(throws_invalid([&] { (void)select_plan_candidate(empty, params, false); }), "空の候補を受理した");
}

/* {
  "責務": {
    "test_commitment": "Commitment の更新と範囲の切り詰めを検証する"
  },
  "処理": [
    "進捗と中間目標の達成で増え、反証で減ることを確かめる",
    "結果が0以上1以下に収まることを確かめる",
    "範囲外の入力を拒否する"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_commitment() {
    const CommitmentParams params;
    CommitmentSignals progress;
    progress.progress_gain = 0.5;
    progress.successful_subgoals = 1;
    const double up = update_commitment(0.5, progress, params);
    require(up > 0.5, "進捗で Commitment が増えなかった");

    CommitmentSignals refuted;
    refuted.tactical_refutation = true;
    const double down = update_commitment(0.5, refuted, params);
    require(down < 0.5, "反証で Commitment が減らなかった");

    CommitmentSignals drop;
    drop.eval_drop_cp = 1000.0;
    require(near(update_commitment(0.5, drop, params), 0.0), "評価低下で下限に切り詰められない");
    require(near(update_commitment(0.0, drop, params), 0.0), "下限で切り詰められない");

    CommitmentSignals strong;
    strong.progress_gain = 1.0;
    strong.successful_subgoals = 100;
    require(near(update_commitment(0.9, strong, params), 1.0), "上限で切り詰められない");

    require(throws_invalid([&] { (void)update_commitment(1.5, progress, params); }), "範囲外の Commitment を受理した");
    CommitmentSignals negative = progress;
    negative.plies_elapsed = -1;
    require(throws_invalid([&] { (void)update_commitment(0.5, negative, params); }), "負の手数を受理した");
}

/* {
  "責務": {
    "test_revision": "改訂の判定（閾値・費用・緊急時）と改訂後の状態を検証する"
  },
  "処理": [
    "反証が閾値以下なら続ける",
    "費用に見合う利得が無ければ続ける（無料ではない）",
    "費用を超える利得があれば改訂する",
    "緊急時は費用を無視して改訂する",
    "改訂で改訂回数を増やし証拠を0に戻す"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_revision() {
    PlanState plan = make_plan();
    const ScoreParams params;
    const double threshold = kReferenceRevisionThreshold;

    require(decide_revision(plan, 100.0, 0.0, params, threshold, false) == RevisionDecision::Continue,
            "反証が閾値以下で続けなかった");

    plan.evidence_against = threshold + 1.0;
    require(decide_revision(plan, 0.5, 1.0, params, threshold, false) == RevisionDecision::Continue,
            "費用に見合わない改訂をした");
    require(decide_revision(plan, 40.0, 1.0, params, threshold, false) == RevisionDecision::Revise,
            "費用を超える利得で改訂しなかった");
    require(decide_revision(plan, 0.0, 1000.0, params, threshold, true) == RevisionDecision::EmergencyRevise,
            "緊急時に改訂しなかった");

    PlanState next = make_plan();
    next.plan_id = "P2";
    next.evidence_against = 2.0;
    const PlanState revised = revise_plan(plan, next);
    require(revised.revision_count == plan.revision_count + 1, "改訂回数が増えていない");
    require(near(revised.evidence_against, 0.0), "改訂後に証拠が0に戻っていない");
    require(revised.plan_id == "P2", "改訂後の計画が反映されていない");
}

/* {
  "責務": {
    "test_coherence": "CoherenceScore・矛盾率・改訂率の集計を検証する"
  },
  "処理": [
    "tag の件数から式どおりに集計する",
    "着手が無い時は全て0を返す"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_coherence() {
    const std::vector<MoveTag> tags{MoveTag::Progress, MoveTag::Support, MoveTag::Neutral, MoveTag::Contradiction,
                                    MoveTag::Revision};
    const CoherenceSummary summary = summarize_coherence(tags);
    require(summary.moves == 5, "着手数が違う");
    require(near(summary.coherence_score, (2.0 - 1.0) / 5.0), "CoherenceScore が違う");
    require(near(summary.contradiction_rate, 1.0 / 5.0), "矛盾率が違う");
    require(near(summary.revision_rate, 1.0 / 5.0), "改訂率が違う");

    const CoherenceSummary none = summarize_coherence(std::span<const MoveTag>{});
    require(none.moves == 0 && near(none.coherence_score, 0.0), "着手が無い時の集計が0でない");
}

/* {
  "責務": {
    "make_hierarchy": "テスト用の妥当な階層計画（上位計画と2つの下位の計画）を作る"
  },
  "処理": [
    "上位計画の識別子と目的を設定し、make_plan の計画を2件並べる"
  ],
  "戻り値": {
    "hierarchy": "妥当な階層計画"
  }
} */
HierarchicalPlan make_hierarchy() {
    HierarchicalPlan hierarchy;
    hierarchy.grand_id = "grand_attack";
    hierarchy.grand_objective = "相手の玉を攻める";
    PlanState second = make_plan();
    second.plan_id = "plan_center";
    hierarchy.plans = {make_plan(), second};
    hierarchy.active_index = 0;
    return hierarchy;
}

/* {
  "責務": {
    "test_hierarchy": "階層計画の契約・手段の入れ替え・上位計画の維持・改訂との区別を検証する"
  },
  "処理": [
    "妥当な階層計画を受け入れる",
    "上位計画の識別子・目的が空、計画の列が空、添字が範囲外、計画の識別子が重複の場合を拒否する",
    "手段の入れ替えで上位計画・現在の計画・改訂回数・元の階層が変わらないことを確かめる",
    "空の手段や空の中間目標の識別子を拒否する"
  ],
  "副作用": [],
  "エラー": [
    "期待と異なる結果なら runtime_error"
  ]
} */
void test_hierarchy() {
    const HierarchicalPlan base = make_hierarchy();
    require(!throws_invalid([&] { validate_hierarchy(base); }), "妥当な階層計画を拒否した");

    HierarchicalPlan no_grand = base;
    no_grand.grand_id.clear();
    require(throws_invalid([&] { validate_hierarchy(no_grand); }), "空の上位計画の識別子を受理した");

    HierarchicalPlan no_objective = base;
    no_objective.grand_objective.clear();
    require(throws_invalid([&] { validate_hierarchy(no_objective); }), "空の上位計画の目的を受理した");

    HierarchicalPlan no_plans = base;
    no_plans.plans.clear();
    require(throws_invalid([&] { validate_hierarchy(no_plans); }), "計画の無い階層を受理した");

    HierarchicalPlan out_of_range = base;
    out_of_range.active_index = 2;
    require(throws_invalid([&] { validate_hierarchy(out_of_range); }), "範囲外の添字を受理した");

    HierarchicalPlan duplicated = base;
    duplicated.plans[1].plan_id = base.plans[0].plan_id;
    require(throws_invalid([&] { validate_hierarchy(duplicated); }), "重複した計画の識別子を受理した");

    // 手段（現在の計画の中間目標）だけを入れ替える
    const std::vector<Subgoal> new_means{Subgoal{"open_file", false, 2.0}};
    const HierarchicalPlan updated = replace_means(base, new_means);
    require(updated.grand_id == base.grand_id && updated.grand_objective == base.grand_objective,
            "手段の入れ替えで上位計画が変わった");
    require(updated.active_index == base.active_index, "手段の入れ替えで現在の計画が変わった");
    require(updated.plans[updated.active_index].plan_id == base.plans[base.active_index].plan_id,
            "手段の入れ替えで計画の識別子が変わった");
    require(updated.plans[updated.active_index].subgoals.size() == 1 &&
                updated.plans[updated.active_index].subgoals[0].id == "open_file",
            "中間目標が入れ替わっていない");
    require(updated.plans[updated.active_index].revision_count == base.plans[base.active_index].revision_count,
            "手段の入れ替えが改訂回数を増やした");
    require(updated.plans[1].subgoals.size() == base.plans[1].subgoals.size(), "使わない計画が変わった");
    require(base.plans[0].subgoals.size() == 2, "元の階層計画が書き換わった");
    require(keeps_grand_plan(base, updated), "上位計画の維持を判定できない");

    // 上位計画または現在の計画が変わった場合は維持されないと判定する
    HierarchicalPlan other_grand = updated;
    other_grand.grand_objective = "守りを固める";
    require(!keeps_grand_plan(base, other_grand), "上位計画の変更を見逃した");

    HierarchicalPlan switched = updated;
    switched.active_index = 1;
    require(!keeps_grand_plan(base, switched), "現在の計画の変更を見逃した");

    require(throws_invalid([&] { static_cast<void>(replace_means(base, std::vector<Subgoal>{})); }),
            "空の手段を受理した");
    require(
        throws_invalid([&] { static_cast<void>(replace_means(base, std::vector<Subgoal>{Subgoal{"", false, 1.0}})); }),
        "空の中間目標の識別子を受理した");
    require(throws_invalid(
                [&] { static_cast<void>(replace_means(base, std::vector<Subgoal>{Subgoal{"x", false, -1.0}})); }),
            "負の重みを受理した");
}

/* {
  "責務": {
    "test_emergency": "緊急局面の判定（王手・詰みの脅威・大駒損の閾値）と不正な入力の拒否を検証する"
  },
  "処理": [
    "王手・詰みの脅威は閾値に関係なく緊急とする",
    "大駒損が閾値未満なら緊急でなく、閾値以上なら緊急とする",
    "負・非有限の値は invalid_argument で拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる場合は runtime_error"
  ]
} */
void test_emergency() {
    const double threshold = kReferenceMajorLossThresholdCp;
    require(threshold == 500.0, "仮の閾値が想定と異なる（#375）");

    require(!is_emergency(EmergencyFacts{false, false, 0.0}, threshold), "平穏な局面を緊急と判定した");
    require(is_emergency(EmergencyFacts{true, false, 0.0}, threshold), "王手を緊急と判定しなかった");
    require(is_emergency(EmergencyFacts{false, true, 0.0}, threshold), "詰みの脅威を緊急と判定しなかった");
    require(!is_emergency(EmergencyFacts{false, false, threshold - 1.0}, threshold),
            "閾値未満の大駒損を緊急と判定した");
    require(is_emergency(EmergencyFacts{false, false, threshold}, threshold),
            "閾値ちょうどの大駒損を緊急と判定しなかった");
    require(is_emergency(EmergencyFacts{false, false, threshold + 1.0}, threshold),
            "閾値超の大駒損を緊急と判定しなかった");

    require(throws_invalid([&] { static_cast<void>(is_emergency(EmergencyFacts{false, false, -1.0}, threshold)); }),
            "負の大駒損を受理した");
    require(throws_invalid([&] { static_cast<void>(is_emergency(EmergencyFacts{false, false, 0.0}, -1.0)); }),
            "負の閾値を受理した");
    require(
        throws_invalid([&] { static_cast<void>(is_emergency(EmergencyFacts{false, false, std::nan("")}, threshold)); }),
        "非有限の大駒損を受理した");
}

/* {
  "責務": {
    "test_segmentation": "計画の区間分割と区間の平均長（Plan duration）を検証する"
  },
  "処理": [
    "同じ計画が連続する範囲を1区間にまとめ、先頭の手数と長さを求める",
    "空の列は空の区間列になり、平均長は0になる",
    "空の識別子は invalid_argument で拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる場合は runtime_error"
  ]
} */
void test_segmentation() {
    const std::vector<PlanSegment> segments = segment_by_plan({"a", "a", "b", "a"});
    require(segments.size() == 3, "区間の数が想定と異なる");
    require(segments[0].plan_id == "a" && segments[0].start_ply == 0 && segments[0].length == 2,
            "先頭の区間が想定と異なる");
    require(segments[1].plan_id == "b" && segments[1].start_ply == 2 && segments[1].length == 1,
            "中間の区間が想定と異なる");
    require(segments[2].plan_id == "a" && segments[2].start_ply == 3 && segments[2].length == 1,
            "末尾の区間が想定と異なる");

    require(segment_by_plan({}).empty(), "空の列が空の区間列にならない");
    require(average_plan_duration({}) == 0.0, "区間が無い時の平均長が0にならない");
    require(std::abs(average_plan_duration(segments) - 4.0 / 3.0) < 1e-12, "区間の平均長が想定と異なる");

    require(throws_invalid([&] { static_cast<void>(segment_by_plan({"a", ""})); }), "空の識別子を受理した");
}

/* {
  "責務": {
    "test_plan_generator": "局面の事実と戦略テンプレートから計画の候補を作る純粋な部分（PlanGenerator）を検証する"
  },
  "処理": [
    "阻害の事実が成り立つテンプレートと、必要な事実が欠けるテンプレートが除かれることを確かめる",
    "実現度の割合、危険度、スコアの式、降順と同点の順を確かめる",
    "候補が無い時は空を返すことを確かめる",
    "契約違反（識別子の重複・空、価値の範囲外、負の危険の重み）を拒否することを確かめる",
    "採用した候補から、検証を通る計画の状態を作ることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる場合は runtime_error を送出する"
  ]
} */
void test_plan_generator() {
    PlanTemplate rook_attack;
    rook_attack.plan_id = "rook_file";
    rook_attack.objective = "飛車を筋に通す";
    rook_attack.target_region = "右辺";
    rook_attack.subgoal_ids = {"open_file", "advance_rook"};
    rook_attack.required_features = {"file_open"};
    rook_attack.risk_features = {"king_exposed"};
    rook_attack.value = 0.8;
    rook_attack.horizon_plies = 10;

    PlanTemplate half_break;
    half_break.plan_id = "half_break";
    half_break.objective = "歩で突破する";
    half_break.target_region = "右辺";
    half_break.required_features = {"pawn_ready", "file_open"};
    half_break.value = 0.6;
    half_break.horizon_plies = 5;

    PlanTemplate blocked;
    blocked.plan_id = "blocked";
    blocked.objective = "角を封じる";
    blocked.required_features = {};
    blocked.blocking_features = {"file_open"};
    blocked.value = 0.9;
    blocked.horizon_plies = 5;

    PlanTemplate quiet;
    quiet.plan_id = "quiet";
    quiet.objective = "陣形を整える";
    quiet.subgoal_ids = {"castle"};
    quiet.value = 0.4;
    quiet.horizon_plies = 20;

    const std::vector<PlanTemplate> templates = {rook_attack, half_break, blocked, quiet};

    // 事実: file_open と king_exposed が成り立つ。pawn_ready は成り立たない
    // blocked は file_open で除外される。half_break は必要な2件のうち1件だけ成り立つため実現度0.5
    // 候補のスコア: quiet = 1 * 0.4 = 0.4、rook_file = 1 * 0.8 - 0.5 * 1 = 0.3、half_break = 0.5 * 0.5 = 0.25
    const PositionFacts facts{{"file_open", "king_exposed"}};
    const std::vector<PlanCandidate> candidates = generate_plan_candidates(templates, facts, 0.5);
    require(candidates.size() == 3, "実行可能な候補の数が想定と異なる");
    require(candidates[0].plan_id == "quiet" && near(candidates[0].score, 0.4), "スコアの高い候補が先頭でない");
    require(candidates[1].plan_id == "rook_file" && near(candidates[1].score, 0.3), "2番目の候補が想定と異なる");
    require(near(candidates[1].feasibility, 1.0), "実現度が想定と異なる");
    require(near(candidates[1].risk, 1.0), "危険度が想定と異なる");
    require(candidates[1].template_index == 0 && candidates[1].horizon_plies == 10, "添字や想定寿命が想定と異なる");
    require(candidates[2].plan_id == "half_break" && near(candidates[2].feasibility, 0.5),
            "部分的な実現度が想定と異なる");
    require(near(candidates[0].risk, 0.0), "危険の事実が無い候補の危険度が0にならない");

    // 必要な事実が1つも成り立たない候補は除かれる
    PlanTemplate needs_pawn;
    needs_pawn.plan_id = "needs_pawn";
    needs_pawn.objective = "歩を進める";
    needs_pawn.required_features = {"pawn_ready"};
    needs_pawn.value = 0.7;
    needs_pawn.horizon_plies = 5;
    const std::vector<PlanTemplate> needs = {needs_pawn};
    require(generate_plan_candidates(needs, PositionFacts{{"file_open"}}, 0.5).empty(), "実現度0の候補が除かれない");
    const std::vector<PlanCandidate> with_pawn = generate_plan_candidates(
        std::vector<PlanTemplate>{half_break}, PositionFacts{{"file_open", "pawn_ready"}}, 0.5);
    require(with_pawn.size() == 1 && near(with_pawn[0].feasibility, 1.0),
            "必要な事実が揃った候補の実現度が想定と異なる");

    // 同点は添字の小さい方を先にする
    PlanTemplate tie_a = quiet;
    tie_a.plan_id = "tie_a";
    PlanTemplate tie_b = quiet;
    tie_b.plan_id = "tie_b";
    const std::vector<PlanTemplate> ties = {tie_a, tie_b};
    const std::vector<PlanCandidate> tied = generate_plan_candidates(ties, PositionFacts{}, 0.5);
    require(tied.size() == 2 && tied[0].plan_id == "tie_a" && tied[1].plan_id == "tie_b",
            "同点の候補の順序が決定的でない");

    // 候補が無ければ空
    require(generate_plan_candidates(std::vector<PlanTemplate>{}, facts, 0.5).empty(),
            "テンプレートが無い時に空にならない");

    // 契約違反は拒否する
    require(throws_invalid([&] {
                static_cast<void>(generate_plan_candidates(std::vector<PlanTemplate>{quiet, quiet}, facts, 0.5));
            }),
            "識別子の重複を受理した");
    PlanTemplate empty_id = quiet;
    empty_id.plan_id = "";
    require(throws_invalid(
                [&] { static_cast<void>(generate_plan_candidates(std::vector<PlanTemplate>{empty_id}, facts, 0.5)); }),
            "空の識別子を受理した");
    PlanTemplate over_value = quiet;
    over_value.value = 1.5;
    require(throws_invalid([&] {
                static_cast<void>(generate_plan_candidates(std::vector<PlanTemplate>{over_value}, facts, 0.5));
            }),
            "価値の範囲外を受理した");
    require(throws_invalid([&] { static_cast<void>(generate_plan_candidates(templates, facts, -0.1)); }),
            "負の危険の重みを受理した");

    // 採用した候補から計画の状態を作る
    const PlanState plan = start_plan_state(rook_attack, candidates[1], 12);
    require(plan.plan_id == "rook_file" && plan.start_ply == 12, "計画の状態の識別子や手数が想定と異なる");
    require(plan.subgoals.size() == 2 && plan.subgoals[0].id == "open_file" && !plan.subgoals[0].achieved,
            "中間目標が想定と異なる");
    require(near(plan.commitment, kReferenceInitialCommitment) && near(plan.confidence, 1.0),
            "Commitment や確信度が想定と異なる");
    require(throws_invalid([&] { static_cast<void>(start_plan_state(half_break, candidates[1], 0)); }),
            "識別子の違う候補を受理した");
}

} // namespace

int main() {
    try {
        test_plan_contract();
        test_subgoal_progress();
        test_consistency_and_cost();
        test_candidate_selection();
        test_commitment();
        test_revision();
        test_coherence();
        test_hierarchy();
        test_emergency();
        test_segmentation();
        test_plan_generator();
    } catch (const std::exception& error) {
        std::cerr << "plan_consistency_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "plan_consistency_test passed\n";
    return 0;
}
