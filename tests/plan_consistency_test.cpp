#include "kadoka/plan_consistency/plan_consistency.hpp"

#include <cmath>
#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

using namespace kadoka::plan_consistency;

/* {
  "責務": {
    "require": "Releaseでも条件を評価し、失敗時に理由を報告する"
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
    "期待条件が偽なら runtime_error"
  ]
} */
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": {
    "near": "2つの実数が許容誤差内で一致するかを判定する"
  },
  "処理": [
    "差の絶対値が 1e-9 以下なら一致とする"
  ],
  "引数": {
    "lhs": "一方の値",
    "rhs": "もう一方の値"
  },
  "戻り値": {
    "same": "一致なら true"
  }
} */
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

/* {
  "責務": {
    "expect_throw": "関数が std::invalid_argument を投げることを確かめる"
  },
  "処理": [
    "関数を実行し、invalid_argument なら成功とする"
  ],
  "引数": {
    "function": "実行する処理"
  },
  "戻り値": {
    "thrown": "invalid_argument を投げたら true"
  }
} */
template <typename Function> bool expect_throw(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {
    "make_state": "テスト用の計画の状態を作る"
  },
  "処理": [
    "下位目標を3つ、コミットメントを既定値、投資を0にする"
  ],
  "引数": {
    "parameters": "初期コミットメントを決めるパラメータ"
  },
  "戻り値": {
    "state": "作った計画の状態"
  }
} */
PlanState make_state(const PlanParameters& parameters) {
    PlanState state;
    state.plan_id = "right_file_break";
    state.objective = "右辺を開く";
    state.subgoal_total = 3;
    state.commitment = parameters.commitment_initial;
    return state;
}

/* {
  "責務": {
    "test_parameters": "既定値と範囲外の検査を確かめる"
  },
  "処理": [
    "既定値は検査を通る",
    "負の重みと範囲外のコミットメントを拒否する"
  ],
  "引数": [],
  "戻り値": []
} */
void test_parameters() {
    PlanParameters parameters;
    validate(parameters);
    PlanParameters negative;
    negative.lambda = -0.1;
    require(expect_throw([&] { validate(negative); }), "negative weight must be rejected");
    PlanParameters bad_commitment;
    bad_commitment.commitment_initial = 1.5;
    require(expect_throw([&] { validate(bad_commitment); }), "commitment outside [0,1] must be rejected");
}

/* {
  "責務": {
    "test_consistency_and_classify": "計画一貫性の式と、着手の分類を確かめる"
  },
  "処理": [
    "目標・下位目標・構造・将来の和から矛盾を引く式を確かめる",
    "矛盾が閾値以上なら Contradiction、前進があれば Progress、支持なら Support、それ以外は Neutral"
  ],
  "引数": [],
  "戻り値": []
} */
void test_consistency_and_classify() {
    const PlanParameters parameters;
    MoveFeatures progress;
    progress.goal_progress = 0.6;
    progress.subgoal_progress = 0.2;
    progress.structural_alignment = 0.1;
    progress.future_enablement = 0.1;
    require(near(plan_consistency(progress), 1.0), "consistency must add the plan terms");
    require(classify_move(progress, parameters) == PlanEvent::Progress, "subgoal progress must classify as Progress");

    MoveFeatures contradiction;
    contradiction.goal_progress = 0.9;
    contradiction.contradiction = 0.8;
    require(near(plan_consistency(contradiction), 0.1), "consistency must subtract contradiction");
    require(classify_move(contradiction, parameters) == PlanEvent::Contradiction,
            "contradiction above threshold must classify as Contradiction");

    MoveFeatures support;
    support.structural_alignment = 0.3;
    require(classify_move(support, parameters) == PlanEvent::Support, "positive alignment must be Support");

    MoveFeatures neutral;
    require(classify_move(neutral, parameters) == PlanEvent::Neutral, "empty features must be Neutral");
}

/* {
  "責務": {
    "test_commit": "実際に指した手の反映（コミットメント・証拠・投資）と、元の状態が変わらないことを確かめる"
  },
  "処理": [
    "Progress で下位目標と投資が増え、コミットメントが上がる",
    "Contradiction で反証が増え、コミットメントが下がり、0 未満にならない",
    "Revision を直接反映すると拒否する"
  ],
  "引数": [],
  "戻り値": []
} */
void test_commit() {
    const PlanParameters parameters;
    const PlanState before = make_state(parameters);
    MoveFeatures progress;
    progress.goal_progress = 0.4;
    progress.subgoal_progress = 0.2;
    const PlanState after = commit_move(before, PlanEvent::Progress, progress, parameters);
    require(after.subgoal_done == 1, "progress must complete one subgoal");
    require(near(after.commitment, 0.6), "progress must raise commitment by the step");
    require(near(after.investment, 0.6), "progress must add the invested value");
    require(before.subgoal_done == 0 && near(before.commitment, 0.5), "commit must not change the original state");

    PlanState low = before;
    low.commitment = 0.05;
    MoveFeatures contradiction;
    contradiction.contradiction = 1.0;
    const PlanState pushed = commit_move(low, PlanEvent::Contradiction, contradiction, parameters);
    require(near(pushed.commitment, 0.0), "commitment must clamp at zero");
    require(near(pushed.evidence_against, 1.0), "contradiction must add evidence against");

    require(expect_throw([&] { static_cast<void>(commit_move(before, PlanEvent::Revision, progress, parameters)); }),
            "Revision must be rejected by commit_move");
}

/* {
  "責務": {
    "test_choice": "候補手の選択（一貫性・変更コスト・緊急時・同点・空候補）を確かめる"
  },
  "処理": [
    "盤面差が小さく計画に沿う手を選ぶ",
    "盤面差が大きければ計画を捨てる手を選ぶ",
    "緊急時は盤面評価だけで選ぶ",
    "同点は添字が小さい候補、空候補は停止理由を返す"
  ],
  "引数": [],
  "戻り値": []
} */
void test_choice() {
    const PlanParameters parameters;
    PlanState state = make_state(parameters);
    state.investment = 2.0;

    MoveFeatures abandon;
    abandon.board_value = 0.5;
    abandon.contradiction = 1.0;
    MoveFeatures follow;
    follow.board_value = 0.45;
    follow.goal_progress = 1.0;
    std::vector<MoveFeatures> close{abandon, follow};
    const ChoiceResult near_result = choose_move(state, std::span<const MoveFeatures>(close), false, parameters);
    require(near_result.index.has_value() && *near_result.index == 1,
            "close values must prefer the plan-consistent move");

    MoveFeatures big_abandon = abandon;
    big_abandon.board_value = 3.0;
    std::vector<MoveFeatures> large{big_abandon, follow};
    const ChoiceResult large_result = choose_move(state, std::span<const MoveFeatures>(large), false, parameters);
    require(large_result.index.has_value() && *large_result.index == 0, "a large gain must beat the switch cost");

    const ChoiceResult emergency_result = choose_move(state, std::span<const MoveFeatures>(close), true, parameters);
    require(emergency_result.index.has_value() && *emergency_result.index == 0,
            "emergency must ignore plan terms and choose by board value");

    MoveFeatures tie_a;
    tie_a.board_value = 0.3;
    MoveFeatures tie_b = tie_a;
    std::vector<MoveFeatures> tie{tie_a, tie_b};
    const ChoiceResult tie_result = choose_move(state, std::span<const MoveFeatures>(tie), false, parameters);
    require(tie_result.index.has_value() && *tie_result.index == 0, "ties must keep the smaller index");

    const ChoiceResult empty_result = choose_move(state, std::span<const MoveFeatures>(), false, parameters);
    require(!empty_result.index.has_value() && empty_result.stop_reason == "no_candidates",
            "empty candidates must stop with no_candidates");

    MoveFeatures broken;
    broken.goal_progress = 2.0;
    std::vector<MoveFeatures> invalid{broken};
    require(expect_throw([&] {
                static_cast<void>(choose_move(state, std::span<const MoveFeatures>(invalid), false, parameters));
            }),
            "out-of-range features must be rejected");
}

/* {
  "責務": {
    "test_revision": "改訂の判定（続行・改訂・緊急改訂）と、改訂後の初期化を確かめる"
  },
  "処理": [
    "反証が閾値以下なら続ける",
    "利得がコスト以下なら続ける",
    "両方を超えたら改訂し、緊急時はコストを無視する",
    "改訂後は進みと証拠を初期化し、回数を増やす"
  ],
  "引数": [],
  "戻り値": []
} */
void test_revision() {
    const PlanParameters parameters;
    PlanState state = make_state(parameters);
    state.evidence_against = 0.5;
    require(decide_revision(state, 5.0, 0.1, false, parameters).action == RevisionAction::Continue,
            "evidence below threshold must continue");

    state.evidence_against = 2.0;
    const RevisionDecision blocked = decide_revision(state, 0.2, 0.5, false, parameters);
    require(blocked.action == RevisionAction::Continue && blocked.reason == "gain_not_above_cost",
            "gain not above cost must continue with a reason");

    require(decide_revision(state, 0.9, 0.5, false, parameters).action == RevisionAction::Revise,
            "evidence and gain above limits must revise");
    require(decide_revision(state, 0.0, 9.0, true, parameters).action == RevisionAction::EmergencyRevise,
            "emergency must revise regardless of cost");

    PlanState next = revise_plan(state, "left_file", "左辺を開く", 24, "evidence_and_gain_exceed_cost", parameters);
    require(next.plan_id == "left_file" && next.revision_count == 1, "revision must change the plan and count it");
    require(near(next.evidence_against, 0.0) && next.subgoal_done == 0, "revision must reset progress and evidence");
    require(near(next.commitment, parameters.commitment_initial),
            "revision must reset commitment to the initial value");
}

/* {
  "責務": {
    "test_coherence_and_emergency": "一貫性の集計と緊急判定を確かめる"
  },
  "処理": [
    "Progress と Support を正、Contradiction を負として割合を求める",
    "Revision と Emergency は数えない",
    "緊急判定は3条件のいずれかで真になる"
  ],
  "引数": [],
  "戻り値": []
} */
void test_coherence_and_emergency() {
    const std::vector<PlanEvent> events{PlanEvent::Progress, PlanEvent::Support, PlanEvent::Contradiction,
                                        PlanEvent::Neutral, PlanEvent::Revision};
    require(near(coherence_score(std::span<const PlanEvent>(events)), 1.0 / 4.0),
            "coherence must ignore revision events and divide by counted events");
    require(near(coherence_score(std::span<const PlanEvent>()), 0.0), "empty coherence must be zero");
    require(is_emergency(true, false, false) && is_emergency(false, true, false) && is_emergency(false, false, true),
            "any emergency condition must be detected");
    require(!is_emergency(false, false, false), "no condition must not be an emergency");
}

} // namespace

int main() {
    try {
        test_parameters();
        test_consistency_and_classify();
        test_commit();
        test_choice();
        test_revision();
        test_coherence_and_emergency();
    } catch (const std::exception& error) {
        std::cerr << "plan_consistency_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "plan_consistency_test passed\n";
    return 0;
}
