#include "kadoka/plan_consistency/plan_reference.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::plan_consistency;

/* {"責務": {"require": "Releaseでも条件を評価する"}, "引数": {"condition": "期待条件", "message": "失敗理由"}, "エラー": ["偽なら runtime_error"]} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": {"sample_plan": "中間目標1件の試験用の計画を作る"}, "引数": {"id": "識別子"}, "戻り値": {"plan": "計画"}} */
PlanState sample_plan(const std::string& id) {
    PlanState plan;
    plan.plan_id = id;
    plan.subgoals = {{"goal", false, 1.0}};
    return plan;
}

/* {"責務": {"sample_turn": "計画の手と盤面の手の2候補を作る"}, "戻り値": {"turn": "手番の入力"}} */
Turn sample_turn() {
    Turn turn;
    turn.candidates = {{"plan", 34.0, {0.82, 0.0, 0.0, 0.0, 0.0}, {0.0, 0.0, 0.0, 0.0, 0.31}, {}},
                       {"board", 51.0, {0.0, 0.0, 0.0, 0.0, 0.31}, {0.82, 0.0, 0.0, 0.0, 0.0}, {0.44, 0.0, 0.0, 0.0}}};
    return turn;
}

/* {"責務": {"test_session": "状態の隔離・取消・終局・同点・緊急・改訂の理由・古い判断の拒否を検証する"}} */
void test_session() {
    PlanSession session({}, sample_plan("a"));
    Turn turn = sample_turn();
    const Decision first = session.decide(turn);
    require(first.move == "plan" && first.tag == MoveTag::Progress, "計画の手");
    require(session.records().empty() && session.plan().commitment == 0.5, "decide は状態を変えない");

    turn.cancelled = true;
    require(session.decide(turn).stop == StopReason::Cancelled, "取消");
    require(session.decide(Turn{}).stop == StopReason::NoCandidates, "終局");

    Turn tie;
    tie.candidates = {{"x", 1.0, {}, {}, {}}, {"y", 1.0, {}, {}, {}}};
    require(session.decide(tie).move == "x", "同点は先の候補");

    Turn emergency = sample_turn();
    emergency.emergency.in_check = true;
    require(session.decide(emergency).move == "board", "緊急は盤面だけ");

    session.commit(first, {});
    bool rejected = false;
    try {
        session.commit(first, {});
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected, "古い判断は拒否");

    // 継続不能の観測後は閾値に関係なく代わりの計画へ移る
    Outcome broken;
    broken.infeasible = true;
    session.commit(session.decide(sample_turn()), broken);
    Turn alternative = sample_turn();
    alternative.alternative = Alternative{sample_plan("b"), 0.0, {0.2, 0.0, 0.0, 0.0}};
    const Decision revised = session.decide(alternative);
    require(revised.reason == RevisionReason::Infeasible && revised.move == "board", "継続不能の改訂");
    Outcome done;
    done.achieved_subgoals = {"goal"};
    session.commit(revised, done);
    require(session.plan().plan_id == "b" && session.plan().progress == 1.0, "進捗");

    alternative.alternative->plan = sample_plan("a");
    const Decision completed = session.decide(alternative);
    require(completed.reason == RevisionReason::Completed && completed.abandoned_investment == 0.0, "達成の改訂");
    session.commit(completed, {});

    const TrajectoryMetrics metrics = measure_trajectory(session.records());
    require(metrics.justified_revision_rate == 1.0 && metrics.unnecessary_switch_rate == 0.5, "切り替えの指標");
    require(metrics.abandoned_investment == 0.2, "放棄した準備");
    const std::string timeline = render_timeline(session.records());
    require(timeline.find("== a\n") == 0 && timeline.find("= b [revision: infeasible]") != std::string::npos,
            "timeline");
    const std::string dataset = plan_segment_dataset("g\"1", session.records());
    require(dataset.find("\"game_id\":\"g\\\"1\",\"ply\":0,\"segment\":0,\"plan_id\":\"a\"") != std::string::npos,
            "dataset");
}

/* {"責務": {"test_library": "テンプレート・GrandPlan の作成と進行を検証する"}} */
void test_library() {
    const auto templates = handcrafted_templates();
    require(templates.size() == 7, "テンプレート数");
    const std::vector<std::string> order{"push_target_pawn", "king_head_attack"};
    const PositionFacts facts{{"pawn_can_advance"}};
    auto grand = build_grand_plan("attack", "相手玉を攻める", order, templates, facts, 0);
    require(grand && grand->active_index == 0 && grand->plans[1].confidence == 0.0, "GrandPlan");
    require(advance_grand_plan(*grand).active_index == 0, "未達は進まない");
    for (Subgoal& goal : grand->plans[0].subgoals)
        goal.achieved = true;
    require(advance_grand_plan(*grand).active_index == 1, "達成で次へ");
    require(!build_grand_plan("attack", "相手玉を攻める", order, templates, {}, 0), "実行不能");
}

/* {"責務": {"test_references": "Pure/Reference の6件と方針固定を突く場面を検証する"}} */
void test_references() {
    const auto references = pure_references();
    require(references[0].name == "pure_plan_consistency_v1" && references[3].hierarchical, "Pure/Reference");
    for (const PureReference& reference : references)
        static_cast<void>(run_anti_commitment(reference.config, {}));
    const auto stubborn = run_anti_commitment(references[1].config, {});
    const auto revising = run_anti_commitment(references[4].config, {});
    const auto plan_off = run_anti_commitment(references[5].config, {});
    require(plan_off.exploited_plies == 0, "盤面だけなら突かれない");
    require(revising.stubbornness_loss_cp <= stubborn.stubbornness_loss_cp, "改訂は固執の損失を増やさない");
    AntiCommitmentScenario mild;
    mild.counter_loss_cp = 20.0; // 仮の値 #375
    const auto held = run_anti_commitment(references[1].config, mild);
    const auto switched = run_anti_commitment(references[4].config, mild);
    require(held.exploited_plies == 8, "固執は対策後も計画の手を続ける");
    require(switched.exploited_plies < held.exploited_plies, "改訂で突かれる回数が減る");
}

} // namespace

/* {"責務": {"main": "全試験を実行する"}, "戻り値": {"code": "成功0、失敗1"}} */
int main() {
    try {
        test_session();
        test_library();
        test_references();
    } catch (const std::exception& error) {
        std::cerr << "plan_session_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "plan_session_test passed\n";
    return 0;
}
