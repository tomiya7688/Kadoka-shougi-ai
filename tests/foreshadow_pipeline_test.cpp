#include "kadoka/foreshadow/report.hpp"
#include "kadoka/foreshadow/search.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::foreshadow;

/*
{ "責務": { "expect": "条件が偽なら失敗として終了する" }, "引数": { "condition": "条件", "message": "説明" } }
*/
void expect(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

/*
{
  "責務": { "FakeReplay": "10手の棋譜で、事象は手数8の1件。指定の手だけが事象に効き、手0から手1へ依存がある固定の接続口" },
  "フィールド": { "winner_ply": "事象に効く手数", "immediate": "先手視点の直後の効果" }
}
*/
class FakeReplay final : public ReanalysisPort {
  public:
    std::size_t winner_ply = 0;
    double immediate = 0.0;

    /*
    { "責務": { "detect_events": "手数8の詰みを返す" } }
    */
    std::vector<FutureEvent> detect_events(const GameRecord&) override {
        return {FutureEvent{8, FutureEventKind::mate, 1.0}};
    }
    /*
    { "責務": { "alternative_moves": "代替手を2件返す" } }
    */
    std::vector<std::string> alternative_moves(const GameRecord&, std::size_t) override {
        return {"x", "y"};
    }
    /*
    { "責務": { "immediate_effect": "固定の効果を返す" } }
    */
    double immediate_effect(const GameRecord&, std::size_t) override {
        return immediate;
    }
    /*
    {
      "責務": { "replay": "winner_ply の手だけ、着手側に価値が生まれる比較を返す" },
      "補足": [ "代替 y は x より着手側に良く、因果は小さい方が採用される" ]
    }
    */
    std::optional<CounterfactualSample> replay(const GameRecord&, const std::size_t ply, const std::string& alternative,
                                               const FutureEvent&, std::uint64_t) override {
        const double sign = ply % 2 == 0 ? 1.0 : -1.0;
        if (ply != winner_ply) {
            return CounterfactualSample{sign, sign};
        }
        return CounterfactualSample{sign * 100.0, sign * (alternative == "x" ? 0.0 : 40.0)};
    }
    /*
    { "責務": { "move_dependency": "手0から手2への依存だけを返す" } }
    */
    double move_dependency(const GameRecord&, const std::size_t from, const std::size_t to) override {
        return from == 0 && to == 2 ? 0.5 : 0.0;
    }
};

/*
{ "責務": { "test_reanalysis": "再解析の因果・状態・ラベル・連鎖・予算・取消・先後反転・出力・指標を確認する" } }
*/
void test_reanalysis() {
    const GameRecord game{"g\"1", {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j"}};
    ReanalysisConfig config;
    config.scoring.min_delay = 2;
    config.scoring.max_delay = 8;
    FakeReplay port;
    auto result = reanalyze_game(game, port, config);
    expect(result.stop_reason == StopReason::completed && result.moves.size() == 10, "all moves analyzed");
    const MoveAnalysis& first = result.moves[0];
    expect(first.label == ExampleLabel::positive && first.status == PayoffStatus::realized, "move 0 is positive");
    expect(std::fabs(first.breakdown.counterfactual_gap - 60.0) < 1e-9, "strictest alternative is used");
    expect(result.moves[1].status == PayoffStatus::unrealized, "deadline passed without payoff");
    expect(result.moves[1].label == ExampleLabel::same_without, "same value without the move");
    expect(result.moves[9].status == PayoffStatus::pending && result.moves[9].label == ExampleLabel::never_used,
           "last move is censored");
    expect(result.graph.chain_edges.size() == 1 && result.graph.chain_edges[0].to_index == 2, "chain edge");
    expect(foreshadow_ranking(result) == std::vector<std::size_t>{0}, "ranking");
    expect(explain_move(result, 0).find("9手目の mate") != std::string::npos, "explanation names the event");
    const std::string json = to_visualization_json(result);
    expect(json.find("\"g\\\"1\"") != std::string::npos &&
               json.find("\"chain_edges\":[{\"from\":0,\"to\":2") != std::string::npos,
           "json escapes and exports the chain");

    const std::vector<ReanalysisResult> results{result};
    const std::vector<GroundTruth> truths{{"g\"1", {0}}};
    const BenchmarkReport report = run_benchmark(results, truths, 8);
    expect(report.moves == 10 && report.long_horizon_discoveries == 1, "benchmark counts");
    expect(report.causal_precision == 1.0 && report.false_foreshadow_rate == 0.0, "benchmark rates");
    expect(report.mean_first_effective_delay == 8.0 && report.replays == result.replays, "benchmark delay and cost");
    expect(mark_opponent_dependent(result, 0), "mark dependent");
    const BenchmarkReport marked = run_benchmark(std::vector<ReanalysisResult>{result}, {});
    expect(marked.robust_rate == 0.0 && !marked.causal_precision.has_value(), "dependent payoff is not robust");

    FakeReplay gote;
    gote.winner_ply = 1;
    gote.immediate = -5.0; // 先手視点の損は後手の得になる。
    const auto flipped = reanalyze_game(game, gote, config);
    expect(std::fabs(flipped.moves[1].breakdown.counterfactual_gap - 60.0) < 1e-9 &&
               flipped.moves[1].trace.immediate_effect == 5.0,
           "gote values are flipped to the mover");

    ReanalysisConfig small = config;
    small.max_replays = 8;
    const auto cut = reanalyze_game(game, port, small);
    expect(cut.stop_reason == StopReason::budget_exhausted && cut.moves.size() == 1 && cut.replays == 8,
           "budget drops the incomplete move");
    expect(reanalyze_game(game, port, config, [] { return true; }).stop_reason == StopReason::cancelled, "cancel");

    const auto examples = make_training_examples(
        result, [](const std::size_t ply) { return std::vector<double>{ply == 0 ? 1.0 : 0.0}; }, config.scoring);
    expect(examples[0].positive_delays.empty(), "opponent dependent move is a negative example");
}

/*
{ "責務": { "test_predictor": "正例の特徴の確率が高くなること、打ち切りと校正を確認する" } }
*/
void test_predictor() {
    ForeshadowConfig scoring;
    ForeshadowPredictor predictor(1, scoring, PredictorConfig{});
    const std::vector<TrainingExample> examples{{{1.0}, {40}, 100}, {{0.0}, {}, 100}};
    predictor.train(examples);
    expect(predictor.predict(std::vector<double>{1.0}).back() > 0.8, "positive feature");
    expect(predictor.predict(std::vector<double>{0.0}).back() < 0.2, "negative feature");
    expect(predictor.priority(std::vector<double>{1.0}) > predictor.priority(std::vector<double>{0.0}), "priority");
    const std::vector<TrainingExample> censored{{{1.0}, {}, 0}};
    for (const auto& score : predictor.brier_by_bucket(censored)) {
        expect(!score.has_value(), "censored examples are not scored");
    }
    bool rejected = false;
    try {
        (void)predictor.predict(std::vector<double>{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "dimension mismatch");
}

/*
{
  "責務": { "make_response": "因果 credit を持つ応手1件の記録を作る" },
  "引数": { "credit": "因果" },
  "戻り値": { "trace": "記録" }
}
*/
MoveCreditTrace make_response(const double credit) {
    return MoveCreditTrace{"m", 0, 0.0, {CounterfactualObservation{{40, FutureEventKind::mate, 1.0}, credit, 0.0, 2}}};
}

/*
{ "責務": { "FakeSearch": "trap は1つの応手だけで大きく効き、solid は全応手で効く固定の接続口" }, "フィールド": { "terminal": "終局", "empty": "空候補" } }
*/
class FakeSearch final : public SearchPort {
  public:
    bool terminal = false;
    bool empty = false;

    /*
    { "責務": { "is_terminal": "設定値を返す" } }
    */
    bool is_terminal(const std::string&) override {
        return terminal;
    }
    /*
    { "責務": { "candidates": "trap・solid・弱い手を返す" } }
    */
    std::vector<SearchCandidate> candidates(const std::string&) override {
        if (empty) {
            return {};
        }
        return {{"trap", 100.0, {}}, {"solid", 90.0, {}}, {"weak", -500.0, {}}};
    }
    /*
    { "責務": { "analyze": "手ごとの応手の記録を返す" } }
    */
    std::vector<MoveCreditTrace> analyze(const std::string&, const std::string& move, std::uint64_t) override {
        if (move == "trap") {
            return {make_response(100.0), make_response(0.0), make_response(0.0)};
        }
        const double credit = move == "solid" ? 10.0 : 1000.0;
        return {make_response(credit), make_response(credit), make_response(credit)};
    }
};

/*
{ "責務": { "test_search": "安全下限・頑健性・罠型・予算・取消・終局・空候補・参照実装を確認する" } }
*/
void test_search() {
    FakeSearch port;
    SearchRequest request;
    const auto official = foreshadow_search(request, port, nullptr);
    expect(official.move_id == "solid" && official.analyzed == 2 && official.candidates[2].excluded_by_floor,
           "official search prefers robust payoff inside the floor");
    expect(official.candidates[0].robust->opponent_dependent, "trap is opponent dependent");

    SearchRequest trap = request;
    trap.robust.mode = RobustMode::trap;
    expect(foreshadow_search(trap, port, nullptr).move_id == "trap", "trap mode allows traps");
    expect(pure_foreshadow_search_v1(request, port).move_id == "weak", "pure has no floor");

    SearchRequest none = request;
    none.analysis_budget = 0;
    const auto fallback = foreshadow_search(none, port, nullptr);
    expect(fallback.fallback_to_strong && fallback.move_id == "trap" &&
               fallback.stop_reason == StopReason::budget_exhausted,
           "fallback to strongest");
    expect(!foreshadow_search(request, port, nullptr, [] { return true; }).move_id.has_value(), "cancel");
    port.terminal = true;
    expect(foreshadow_search(request, port, nullptr).stop_reason == StopReason::terminal_position, "terminal");
    port.terminal = false;
    port.empty = true;
    expect(foreshadow_search(request, port, nullptr).stop_reason == StopReason::no_candidates, "no candidates");

    expect(pure_references().size() == 6, "six references");
    const std::vector<MoveCreditTrace> responses{make_response(2.0), make_response(1.0)};
    expect(pure_robust_foreshadow_v1(responses, ForeshadowConfig{}).score == 1.0, "pure robust is the worst");
    expect(pure_delayed_credit_v1(responses[0], ForeshadowConfig{}) == 2.0 &&
               pure_foreshadow_score_v1(responses[0], ForeshadowConfig{}) == 2.0 &&
               pure_counterfactual_move_credit_v1(responses[0].observations[0]) == 2.0,
           "pure values");
}

} // namespace

/*
{ "責務": { "main": "再解析・予測器・探索の試験を実行する" }, "戻り値": { "status": "全て通れば 0" } }
*/
int main() {
    test_reanalysis();
    test_predictor();
    test_search();
    std::cout << "kadoka_foreshadow_pipeline_test: ok\n";
    return 0;
}
