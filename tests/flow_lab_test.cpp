#include "kadoka/flow_lab/flow_lab.hpp"
#include "kadoka/specialty/flow_decision.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::specialty;
using namespace kadoka::flow_lab;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

// {
//   責務: [require: 条件が偽なら失敗させる],
//   引数: [condition: 条件] [message: 失敗の内容],
//   戻り値: [なし],
//   エラー: [偽なら runtime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2値が許容差内かを返す],
//   引数: [a: 値] [b: 値],
//   戻り値: [near: 差が1e-9未満なら真]
// }
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

// {
//   責務: [require_throws: invalid_argument が出ることを確かめる],
//   引数: [f: 実行する処理] [message: 失敗の内容],
//   戻り値: [なし],
//   エラー: [出なければ runtime_error]
// }
template <typename F> void require_throws(F f, const std::string& message) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [record: テスト用の手の記録を作る],
//   引数: [mover: 手番] [capture: 駒取り] [check: 王手] [delta: 評価変化],
//   戻り値: [record: 記録]
// }
PlyRecord record(Color mover, bool capture, bool check = false, double delta = 0.0) {
    PlyRecord r;
    r.mover = mover;
    r.signals.capture = capture;
    r.signals.check = check;
    r.signals.piece = PieceType::Rook;
    r.eval_delta = delta;
    return r;
}

// {
//   責務: [candidate: テスト用の候補を作る],
//   引数: [value: 評価] [capture: 駒取り] [check: 王手],
//   戻り値: [candidate: 候補]
// }
FlowCandidate candidate(double value, bool capture, bool check = false) {
    FlowCandidate c;
    c.board_value = value;
    c.signals.capture = capture;
    c.signals.check = check;
    c.signals.piece = PieceType::Rook;
    return c;
}

// {
//   責務: [test_state_and_turning: FlowState・転換点・反転対称・履歴と Core の接続・探索状態を検査する],
//   引数: [],
//   戻り値: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_state_and_turning() {
    const FlowParams params;
    const std::vector<PlyRecord> records{record(Color::Black, true), record(Color::White, false),
                                         record(Color::Black, true), record(Color::White, true, true, -0.9)};
    const FlowState black = flow_state_of(records, Color::Black, params);
    const FlowState white = flow_state_of(records, Color::White, params);
    require(black.direction == FlowDirection::Opponent && white.direction == FlowDirection::Ours,
            "perspectives must be opposite");
    require(near(black.value, -white.value) && near(black.initiative, -white.initiative),
            "state must be antisymmetric");
    require(black.streak_length == 1 && near(black.confidence, 3.0 / 8.0), "streak and confidence");
    require(black.collapse_risk > 0.0 && black.persistence == 1 && black.volatility > 0.0, "trend fields");
    require(black.last_turning_point && black.last_turning_point->ply == 3 &&
                black.last_turning_point->cause == "capture",
            "reversal must be a turning point");
    require(black.narrative_tags.front() == "headwind" && black.narrative_tags.back() == "turned", "tags");
    require(flow_state_of({}, Color::Black, params).direction == FlowDirection::Neutral, "empty history is calm");
    const auto blunder = detect_turning_points({record(Color::Black, false, false, -1.0)}, params);
    require(blunder.size() == 1 && blunder[0].cause == "blunder" && near(blunder[0].magnitude, 0.25), "blunder cause");
    FlowParams bad;
    bad.window = 0;
    require_throws([&] { bad.validate(); }, "zero window must throw");

    const Position start = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    const Move take{Square{5, 5}, Square{5, 8}, PieceType::None, false};
    FlowHistory history;
    history.on_game_start(start);
    const DecisionState before = decision_state(start, history);
    history.on_transition(start, take, start.after_move(take));
    require(history.records().size() == 1 && history.records()[0].signals.major_capture, "signals from position");
    require(!(before == decision_state(start, history)), "same position with other history is another state");
    FlowMeterV0 meter;
    meter.on_game_start(start);
    meter.on_transition(start, take, start.after_move(take));
    require(near(flow_timeline(history.records(), params).back(), meter.value), "timeline must match FlowMeterV0");
    require(flow_trajectory_score(history, start, {take}, Color::Black, 0.5, params) > 0.0, "trajectory");
    require(history.records().size() == 1, "trajectory must not mutate history");
    require_throws([&] { (void)flow_trajectory_score(history, start, {}, Color::Black, 2.0, params); }, "gamma");
    require_throws([&] { history.observe(start, take, 2.0); }, "eval out of range");

    // 評価関数は一定値。追い風では駒取りを選ぶ
    const auto [decision, candidates] = choose_flow_move(start, history, [](const Position&) { return 0.0; }, params);
    require(decision.stop_reason == "selected" && decision.mode == FlowMode::Continue, "core adapter");
    require(candidates[*decision.selected].signals.eventful(), "tailwind must prefer forcing move");
    history.on_game_start(start);
    require(history.records().empty() && history.digest() == FlowHistory{}.digest(), "reset at game start");
}

// {
//   責務: [test_selection_and_lab: 維持と切断・迷信・取消と予算・ablation・参照実装・指標・JSON を検査する],
//   引数: [],
//   戻り値: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_selection_and_lab() {
    const FlowParams params;
    const std::vector<PlyRecord> tail(3, record(Color::Black, true));
    const std::vector<PlyRecord> head(3, record(Color::White, true));
    const std::vector<FlowCandidate> candidates{candidate(0.05, false), candidate(-0.01, false, true),
                                                candidate(0.0, true)};
    const auto keep = decide_variant(FlowVariant::On, candidates, tail, Color::Black, params, 1);
    require(keep.mode == FlowMode::Continue && *keep.selected == 2 && *keep.off_selected == 0, "continuation");
    const auto cut = decide_variant(FlowVariant::On, candidates, head, Color::Black, params, 1);
    require(cut.mode == FlowMode::Reset && *cut.selected == 2 && cut.scores[1].compatibility < 0.0, "reset");
    require(*decide_variant(FlowVariant::Off, candidates, tail, Color::Black, params, 1).selected == 0, "off");
    require(decide_variant(FlowVariant::Inverted, candidates, tail, Color::Black, params, 1).mode == FlowMode::Reset,
            "inverted");
    const Superstition belief = superstition_of(tail, Color::Black, candidates[2].signals);
    require(near(belief.score, pure_superstition_bias_v1({true, true, true, false})), "superstition");

    const FlowState state = flow_state_of(tail, Color::Black, params);
    require(select_flow_move({}, state, tail, Color::Black, params).stop_reason == "no_candidates", "empty");
    FlowLimits limits;
    limits.max_candidates = 1;
    require(select_flow_move(candidates, state, tail, Color::Black, params, limits).stop_reason == "budget", "budget");
    limits.cancelled = [] { return true; };
    const auto cancelled = select_flow_move(candidates, state, tail, Color::Black, params, limits);
    require(cancelled.stop_reason == "cancelled" && !cancelled.selected, "cancel");
    const std::vector<FlowCandidate> tied{candidate(0.0, true), candidate(0.0, true)};
    require(*select_flow_move(tied, state, tail, Color::Black, params).selected == 0, "tie picks first");

    // 参照実装との一致
    require(near(pure_flow_meter_v1({0.2, 0.2, 0.2}, 0.8), flow_timeline(tail, params).back()), "pure meter");
    for (int bits = 0; bits < 8; ++bits) {
        MoveSignals s;
        s.check = (bits & 1) != 0;
        s.capture = (bits & 2) != 0;
        s.promote = (bits & 4) != 0;
        require(near(flow_compatibility(state, s),
                     pure_flow_continuation_v1(state.magnitude, s.check, s.capture, s.promote)),
                "pure continuation");
        const FlowState against = flow_state_of(head, Color::Black, params);
        require(
            near(flow_compatibility(against, s), pure_flow_reset_v1(against.magnitude, s.check, s.capture, s.promote)),
            "pure reset");
    }
    std::vector<double> fits;
    std::vector<double> values;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        fits.push_back(keep.scores[i].compatibility);
        values.push_back(candidates[i].board_value);
    }
    require(pure_momentum_policy_v1(values, fits, params.lambda) == 2, "pure policy");
    require_throws([] { (void)pure_momentum_policy_v1({}, {}, 0.2); }, "empty policy input");
    std::vector<PlyRecord> swing = tail;
    swing.insert(swing.end(), head.begin(), head.end());
    const auto points = detect_turning_points(swing, params);
    const auto pure = pure_turning_point_detector_v1(flow_timeline(swing, params), params.neutral_band, params.surge);
    require(!points.empty() && points.size() == pure.size() && points[0].ply == pure[0], "pure turning point");
    require(pure_manifest_names().size() == 6, "manifest");

    // ablation と指標
    const BenchmarkCase good{tail, Color::Black, candidates, {0.0, 0.0, 1.0}};
    const BenchmarkCase bad{head, Color::Black, candidates, {0.0, 0.0, -1.0}};
    const auto metrics = run_ablation({good, bad}, params, 0.0, 7);
    require(metrics[0].name == "flow_off" && near(metrics[0].off_divergence_rate, 0.0), "off metrics");
    require(metrics[1].continuation_count == 1 && near(metrics[1].continuation_success_rate, 1.0), "continue rate");
    require(metrics[1].reset_count == 1 && near(metrics[1].reset_success_rate, 0.0), "reset rate");
    const auto again = run_ablation({good, bad}, params, 0.0, 7);
    require(near(again[2].mean_realized_value, metrics[2].mean_realized_value), "shuffled is deterministic");
    require(shuffled_records(swing, 3).size() == swing.size(), "shuffle keeps records");
    require_throws([&] { (void)run_ablation({{tail, Color::Black, candidates, {}}}, params, 0.0, 0); }, "bad case");
    const BenchmarkCase calm{{}, Color::Black, candidates, {0.0, 0.0, 0.0}};
    require(near(history_divergence_rate({{good, calm}}, params), 1.0), "history divergence");
    const GameMetrics games = game_metrics({{{-0.5, 0.6}, 1, "a"}, {{0.6}, -1, "a"}}, 0.5);
    require(near(games.comeback_rate, 1.0) && near(games.lead_conversion_rate, 0.5) && near(games.collapse_rate, 0.5) &&
                near(games.trajectory_diversity, 0.5),
            "game metrics");
    const TurningPrediction prediction = turning_prediction({3, 10}, {4}, 1);
    require(near(prediction.precision, 0.5) && near(prediction.recall, 1.0), "turning prediction");
    const std::string json = flow_meter_json(tail, candidates, keep, params);
    require(json.find("\"schema_version\":1") != std::string::npos &&
                json.find("\"mode\":\"continue\"") != std::string::npos &&
                json.find("\"off_selected\":0") != std::string::npos,
            "meter json");
}

} // namespace

// {
//   責務: [main: 流砂の番人の検査を実行する],
//   戻り値: [code: 成功は0、失敗は1]
// }
int main() {
    try {
        test_state_and_turning();
        test_selection_and_lab();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
