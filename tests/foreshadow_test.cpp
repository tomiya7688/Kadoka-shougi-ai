#include "kadoka/foreshadow/foreshadow.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::foreshadow::build_foreshadow_graph;
using kadoka::foreshadow::CandidateEvaluation;
using kadoka::foreshadow::CounterfactualObservation;
using kadoka::foreshadow::delay_preference;
using kadoka::foreshadow::ForeshadowConfig;
using kadoka::foreshadow::ForeshadowPreset;
using kadoka::foreshadow::FutureEvent;
using kadoka::foreshadow::FutureEventKind;
using kadoka::foreshadow::MoveCreditTrace;
using kadoka::foreshadow::score_move;
using kadoka::foreshadow::select_foreshadow_move;

/*
{
  "責務": { "expect": "条件が偽なら失敗として終了する" },
  "処理": [ "1: 条件を確認する", "2: 偽なら標準エラーへ出して終了する" ],
  "引数": { "condition": "確認する条件", "message": "失敗時の説明" },
  "戻り値": {}
}
*/
void expect(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

/*
{
  "責務": { "near": "二つの実数がほぼ等しいかを確認する" },
  "引数": { "a": "比較する値", "b": "比較する値", "tolerance": "許容誤差" },
  "戻り値": { "same": "許容誤差以内なら true" }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": { "make_trace": "1つの事象との比較を持つ着手の記録を作る" },
  "引数": {
    "move_id": "着手の識別子", "ply": "着手の手数", "immediate": "即効果",
    "event_ply": "事象の手数", "importance": "重要度", "actual": "実際の価値",
    "counterfactual": "反事実の価値", "samples": "標本数"
  },
  "戻り値": { "trace": "作成した記録" }
}
*/
MoveCreditTrace make_trace(const std::string& move_id, const std::size_t ply, const double immediate,
                           const std::size_t event_ply, const double importance, const double actual,
                           const double counterfactual, const std::size_t samples = 2) {
    MoveCreditTrace trace;
    trace.move_id = move_id;
    trace.ply = ply;
    trace.immediate_effect = immediate;
    CounterfactualObservation observation;
    observation.event = FutureEvent{event_ply, FutureEventKind::mate, importance};
    observation.actual_value = actual;
    observation.counterfactual_value = counterfactual;
    observation.samples = samples;
    trace.observations.push_back(observation);
    return trace;
}

/*
{
  "責務": { "test_delay_preference": "遅延の係数が区間の内側で増え、区間の外で0になることを確認する" },
  "処理": [ "1: 区間の下限未満と上限超えが0になることを見る", "2: 区間内が (delay - min + 1) / (max - min + 1) になることを見る", "3: 0 の遅延が拒否されることを見る" ]
}
*/
void test_delay_preference() {
    const ForeshadowConfig config;
    expect(near(delay_preference(3, config), 0.0), "delay below min_delay must give 0");
    expect(near(delay_preference(4, config), 1.0 / 37.0), "min_delay must give 1/37");
    expect(near(delay_preference(40, config), 1.0), "max_delay must give 1");
    expect(near(delay_preference(41, config), 0.0), "delay above max_delay must give 0");
    bool rejected = false;
    try {
        (void)delay_preference(0, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "delay 0 must be rejected");
}

/*
{
  "責務": { "test_delayed_credit_and_separation": "遅延寄与・先後の手数・即効性の分離・標本数の拒否を確認する" },
  "処理": [ "1: 遅延寄与が重要度・因果・係数の積になることを見る", "2: 即効果の罰則が遅延寄与と分かれて残ることを見る", "3: 標本数不足の比較が除かれることを見る" ]
}
*/
void test_delayed_credit_and_separation() {
    const ForeshadowConfig config;
    const double preference = 17.0 / 37.0; // delay 20 の係数

    const auto plain = score_move(make_trace("m1", 10, 0.0, 30, 1.0, 1.0, 0.0), 0.0, config, 1.0);
    expect(near(plain.delayed_contribution, preference), "delayed contribution must be importance*credit*preference");
    expect(near(plain.foreshadowness, preference), "foreshadowness must equal delayed when immediate is 0");
    expect(plain.first_effective_ply.has_value() && *plain.first_effective_ply == 30, "first effective ply must be 30");
    expect(plain.peak_effective_ply.has_value() && *plain.peak_effective_ply == 30, "peak effective ply must be 30");
    expect(near(plain.counterfactual_gap, 1.0), "counterfactual gap must be the credit");

    const auto obvious = score_move(make_trace("m2", 10, 0.5, 30, 1.0, 1.0, 0.0), 0.0, config, 1.0);
    expect(near(obvious.immediate_penalty, 0.5), "positive immediate effect must be penalized by lambda");
    expect(near(obvious.foreshadowness, preference - 0.5), "immediate penalty must be subtracted from delayed");

    const auto sparse = score_move(make_trace("m3", 10, 0.0, 30, 1.0, 1.0, 0.0, 1), 0.0, config, 1.0);
    expect(sparse.rejected_observations == 1, "one observation with too few samples must be rejected");
    expect(near(sparse.delayed_contribution, 0.0), "rejected observation must not add credit");
    expect(!sparse.first_effective_ply.has_value(), "rejected observation must not set first effective ply");

    const auto late = score_move(make_trace("m4", 10, 0.0, 60, 1.0, 1.0, 0.0), 0.0, config, 1.0);
    expect(near(late.delayed_contribution, 0.0), "delay beyond max_delay must not add credit");
}

/*
{
  "責務": { "test_invalid_inputs": "不正な事象・値域外の重要度・空の着手識別子が拒否されることを確認する" },
  "処理": [ "1: 事象が着手より前や同じ手数なら拒否する", "2: 重要度が範囲外なら拒否する", "3: 空の着手識別子なら拒否する" ]
}
*/
void test_invalid_inputs() {
    const ForeshadowConfig config;
    const auto rejects = [&](const MoveCreditTrace& trace) {
        try {
            (void)score_move(trace, 0.0, config, 1.0);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    expect(rejects(make_trace("m", 10, 0.0, 10, 1.0, 1.0, 0.0)), "event at the move ply must be rejected");
    expect(rejects(make_trace("m", 10, 0.0, 20, 1.5, 1.0, 0.0)), "importance above 1 must be rejected");
    expect(rejects(make_trace("", 10, 0.0, 20, 1.0, 1.0, 0.0)), "empty move_id must be rejected");

    ForeshadowConfig bad;
    bad.min_delay = 0;
    bool rejected = false;
    try {
        (void)delay_preference(5, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "min_delay 0 must be rejected");
}

/*
{
  "責務": { "test_soundness_floor_and_presets": "安全下限・近似最善・pure の選択の違いを確認する" },
  "処理": [ "1: sound では下限外の高スコア手が除かれることを見る", "2: pure では下限がなく大きな伏線が選ばれることを見る", "3: near_equal では狭い幅で除かれることを見る", "4: 同点は先の候補が選ばれることを見る", "5: 強さの差が正の候補で罰則が重み×差になり、スコアがその分下がることを見る" ]
}
*/
void test_soundness_floor_and_presets() {
    const ForeshadowConfig config;
    // 最善より弱い候補（強さの差 0.5）の罰則が重み×差と一致し、伏線スコアがその分下がること。
    const auto strong_best =
        score_move(make_trace("w", 10, 0.0, 30, 1.0, 1.0, 0.0), 0.0, config, config.unsoundness_weight);
    const auto weaker = score_move(make_trace("w", 10, 0.0, 30, 1.0, 1.0, 0.0), 0.5, config, config.unsoundness_weight);
    expect(near(strong_best.unsoundness_penalty, 0.0), "best candidate must have no unsoundness penalty");
    expect(near(weaker.unsoundness_penalty, config.unsoundness_weight * 0.5),
           "unsoundness penalty must equal weight times strength_gap");
    expect(near(strong_best.foreshadow_score - weaker.foreshadow_score, config.unsoundness_weight * 0.5),
           "foreshadow score must drop by the unsoundness penalty");

    const std::vector<CandidateEvaluation> candidates = {
        {100.0, make_trace("a", 10, 0.0, 30, 1.0, 1.0, 0.0)},
        {40.0, make_trace("b", 10, 0.0, 30, 1.0, 6.0, 0.0)},
        {90.0, make_trace("c", 10, 0.0, 30, 1.0, 1.0, 0.0)},
    };

    const auto sound = select_foreshadow_move(candidates, ForeshadowPreset::sound, config);
    expect(sound.found && sound.chosen.move_id == "a", "sound must choose a inside the floor");
    expect(sound.excluded_by_floor == 1, "sound must exclude b below best - 50");

    const auto pure = select_foreshadow_move(candidates, ForeshadowPreset::pure, config);
    expect(pure.chosen.move_id == "b", "pure must choose the largest foreshadow without a floor");
    expect(pure.excluded_by_floor == 0, "pure must not exclude by floor");

    const auto near_equal = select_foreshadow_move(candidates, ForeshadowPreset::near_equal, config);
    expect(near_equal.chosen.move_id == "a", "near_equal must choose a inside best - 20");
    expect(near_equal.excluded_by_floor == 1, "near_equal must exclude b and keep c");

    const std::vector<CandidateEvaluation> ties = {
        {100.0, make_trace("first", 10, 0.0, 30, 1.0, 1.0, 0.0)},
        {100.0, make_trace("second", 10, 0.0, 30, 1.0, 1.0, 0.0)},
    };
    const auto tie = select_foreshadow_move(ties, ForeshadowPreset::sound, config);
    expect(tie.chosen.move_id == "first", "tie must choose the earlier candidate");
}

/*
{
  "責務": { "test_negative_counterfactual_gap": "すべての採用比較の因果が負のとき、反事実の最大因果が負の最大値のまま返ることを確認する" },
  "処理": [ "1: 実際の価値0・反事実の価値0.3の比較を1件与える", "2: 反事実の最大因果が -0.3 付近になることを見る" ]
}
*/
void test_negative_counterfactual_gap() {
    const ForeshadowConfig config;
    const auto negative = score_move(make_trace("neg", 10, 0.0, 30, 1.0, 0.0, 0.3), 0.0, config, 1.0);
    expect(near(negative.counterfactual_gap, -0.3),
           "all-negative counterfactual gap must stay the negative maximum (-0.3)");
}

/*
{
  "責務": { "test_empty_candidates": "候補が空の選択を拒否することを確認する" },
  "処理": [ "1: 空の候補で選択を呼ぶ", "2: std::invalid_argument が出ることを見る" ]
}
*/
void test_empty_candidates() {
    bool rejected = false;
    try {
        (void)select_foreshadow_move({}, ForeshadowPreset::pure, ForeshadowConfig{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "empty candidates must be rejected");
}

/*
{
  "責務": { "test_foreshadow_graph": "二部グラフが正の遅延寄与だけを辺にし、同じ事象を一度だけ節点にすることを確認する" },
  "処理": [
    "1: 寄与が正の二つの着手が、同じ事象の一つの節点へ辺で結ばれることを見る",
    "2: 因果が0の比較と標本数不足の比較が辺にならないことを見る",
    "3: 同じ事象で重要度が食い違う入力が拒否されることを見る",
    "4: 空の入力が空のグラフになることを見る"
  ]
}
*/
void test_foreshadow_graph() {
    // 着手 A(ply 10) と C(ply 14) は事象 ply 20 へ寄与し、B(ply 12) は因果 0 と標本不足で辺にならない。
    std::vector<MoveCreditTrace> traces;
    traces.push_back(make_trace("A", 10, 0.0, 20, 1.0, 3.0, 1.0, 2));
    traces.push_back(make_trace("B", 12, 0.0, 20, 1.0, 1.0, 1.0, 2));
    traces.push_back(make_trace("B2", 12, 0.0, 20, 1.0, 5.0, 0.0, 1));
    traces.push_back(make_trace("C", 14, 0.0, 20, 1.0, 2.0, 0.0, 3));

    const auto graph = build_foreshadow_graph(traces, ForeshadowConfig{});
    expect(graph.move_ids.size() == 4, "every trace must become a move node");
    expect(graph.events.size() == 1, "the same future event must be one node");
    expect(graph.edges.size() == 2, "only positive delayed contributions with enough samples become edges");
    expect(graph.edges[0].move_index == 0 && graph.edges[1].move_index == 3, "edges must keep the input order");
    expect(graph.edges[0].event_index == 0 && graph.edges[1].event_index == 0, "both edges must reach the event node");
    expect(near(graph.edges[0].contribution, 1.0 * 2.0 * delay_preference(10, ForeshadowConfig{})),
           "edge contribution must match importance * credit * delay_preference");
    expect(near(graph.edges[1].contribution, 1.0 * 2.0 * delay_preference(6, ForeshadowConfig{})),
           "edge contribution must use the delay of its own move");

    bool rejected = false;
    std::vector<MoveCreditTrace> conflict;
    conflict.push_back(make_trace("X", 10, 0.0, 20, 1.0, 2.0, 0.0, 2));
    conflict.push_back(make_trace("Y", 11, 0.0, 20, 0.5, 2.0, 0.0, 2));
    try {
        (void)build_foreshadow_graph(conflict, ForeshadowConfig{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "the same event with different importance must be rejected");

    const auto empty = build_foreshadow_graph(std::vector<MoveCreditTrace>{}, ForeshadowConfig{});
    expect(empty.move_ids.empty() && empty.events.empty() && empty.edges.empty(),
           "empty input must give an empty graph");
}

} // namespace

/*
{
  "責務": { "main": "伏線評価の遅延寄与・分離・安全下限・プリセット・不正入力の拒否を検証する" },
  "戻り値": { "status": "全て通れば 0" }
}
*/
int main() {
    test_delay_preference();
    test_delayed_credit_and_separation();
    test_invalid_inputs();
    test_soundness_floor_and_presets();
    test_negative_counterfactual_gap();
    test_empty_candidates();
    test_foreshadow_graph();
    std::cout << "kadoka_foreshadow_test: ok\n";
    return 0;
}
