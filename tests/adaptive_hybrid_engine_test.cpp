#include "kadoka/adaptive_hybrid/adaptive_hybrid_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/match_clock.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <string>

using namespace kadoka::adaptive_hybrid;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
namespace ai = kadoka::shogi::ai_package;
using std::chrono::milliseconds;

namespace {

int g_failures = 0;

/*
{
  "責務": {"expect": "失敗した条件を行番号つきで出して数える"},
  "引数": {"condition": "条件", "text": "条件の文字列", "line": "行"}
}
*/
void expect(bool condition, const char* text, int line) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << text << "\n";
    }
}

#define EXPECT(condition) expect((condition), #condition, __LINE__)

/*
{
  "責務": {"FixedSource": "固定の評価または欠損を返すテスト用の評価元"},
  "フィールド": {"sample": "返す評価"}
}
*/
struct FixedSource final : EvaluationSource {
    std::optional<EvaluationSample> sample;

    /* {"責務": {"FixedSource()": "返す評価を受け取る"}, "引数": {"value": "評価"}} */
    explicit FixedSource(std::optional<EvaluationSample> value) : sample(value) {}

    /* {"責務": {"evaluate": "固定の評価を返す"}, "戻り値": {"sample": "評価"}} */
    [[nodiscard]] std::optional<EvaluationSample> evaluate(const Position&) const override {
        return sample;
    }
};

/* {"責務": {"fixed": "固定の評価元を作る"}, "引数": {"cp": "評価値"}, "戻り値": {"source": "評価元"}} */
std::shared_ptr<const EvaluationSource> fixed(int cp) {
    return std::make_shared<FixedSource>(EvaluationSample{cp, 1.0, std::nullopt});
}

/* {"責務": {"missing": "常に欠損する評価元を作る"}, "戻り値": {"source": "評価元"}} */
std::shared_ptr<const EvaluationSource> missing() {
    return std::make_shared<FixedSource>(std::nullopt);
}

/* {"責務": {"material": "駒得の評価元を作る"}, "戻り値": {"source": "評価元"}} */
std::shared_ptr<const EvaluationSource> material() {
    return std::make_shared<EvaluatorSource>(std::make_shared<MaterialEvaluator>());
}

/* {"責務": {"config_for": "モードごとの設定を作る"}, "引数": {"mode": "停止モード", "stable": "収束の連続回数"},
   "戻り値": {"config": "設定"}} */
EngineConfig config_for(ai::SearchStopMode mode, unsigned stable) {
    EngineConfig config;
    config.policy.mode = mode;
    config.policy.convergence = {0.0, 1000000, stable};
    if (mode == ai::SearchStopMode::Time) {
        config.policy.time_limit = milliseconds{60000};
    }
    return config;
}

/* {"責務": {"test_hybrid_evaluator": "融合・欠損時の代替・不一致を確かめる"}} */
void test_hybrid_evaluator() {
    const Position position = Position::startpos();
    const auto both = HybridEvaluator(fixed(100), fixed(300)).breakdown(position);
    EXPECT(both.fused_cp == 200);
    EXPECT(both.disagreement && *both.disagreement == 0.5);
    EXPECT(HybridEvaluator(fixed(100), missing()).evaluate(position) == 100);
    EXPECT(HybridEvaluator(missing(), fixed(300)).evaluate(position) == 300);
    EXPECT(HybridEvaluator(material(), nullptr).evaluate(position) == 0);
    const auto unsure = std::make_shared<FixedSource>(EvaluationSample{900, 0.0, std::nullopt});
    EXPECT(HybridEvaluator(fixed(100), unsure).evaluate(position) == 100);
    bool threw = false;
    try {
        (void)HybridEvaluator(missing(), missing()).evaluate(position);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT(threw);
}

/* {"責務": {"test_confidence_adapter": "不一致・候補差・最善手の変化が確信度を下げることを確かめる"}} */
void test_confidence_adapter() {
    const kadoka::confidence::DefaultConfidenceScorer scorer;
    const auto score = [&](const IterationSample& sample) {
        return scorer.score(make_confidence_inputs(sample)).confidence;
    };
    IterationSample base{4, 1000, std::nullopt, 100, 0, 100, true, 0.1, std::nullopt};
    IterationSample disagreeing = base;
    disagreeing.disagreement = 0.9;
    IterationSample close = base;
    close.second_score_cp = 99;
    IterationSample changed = base;
    changed.same_move = false;
    EXPECT(score(disagreeing) < score(base));
    EXPECT(score(close) < score(base));
    EXPECT(score(changed) < score(base));
}

/* {"責務": {"test_convergence_and_full": "conは連続安定で止まり、infは止まらないことと決定性を確かめる"}} */
void test_convergence_and_full() {
    const Position position = Position::startpos();
    AdaptiveHybridEngine con(material(), config_for(ai::SearchStopMode::Convergence, 1));
    const auto first = con.search(position, {});
    EXPECT(con.diagnostics().reason == StopCause::Converged);
    EXPECT(con.diagnostics().stable_count == 1);
    /* 深い反復は試験時間が大きいので、最短の2反復で収束させる（連続回数の詳細は判定器の試験で確かめる） */
    EXPECT(first.depth == 2);
    const auto second = con.search(position, {});
    EXPECT(first.nodes == second.nodes && first.depth == second.depth && first.score_cp == second.score_cp);
    EXPECT(first.best_move.to.file == second.best_move.to.file && first.best_move.to.rank == second.best_move.to.rank);

    AdaptiveHybridEngine full(material(), config_for(ai::SearchStopMode::Full, 1));
    EXPECT(AdaptiveHybridEngine(material()).diagnostics().mode == ai::SearchStopMode::Full);
    bool stop = false;
    full.set_cancel([&] { return stop; });
    full.set_iteration_listener([&](const SearchDiagnostics& d) { stop = d.completed_depth >= 3; });
    const auto result = full.search(position, {});
    EXPECT(result.depth == 3);
    EXPECT(full.diagnostics().reason == StopCause::Cancelled);
    EXPECT(result.info.find("mode=inf reason=cancelled") == 0);

    for (const SearchLimits limits :
         {SearchLimits{std::nullopt, 10, std::nullopt}, SearchLimits{std::nullopt, std::nullopt, 1U}}) {
        bool rejected = false;
        try {
            (void)full.search(position, limits);
        } catch (const ai::AdaptiveSearchPolicyError&) {
            rejected = true;
        }
        EXPECT(rejected);
    }
}

/* {"責務": {"test_time_and_limits": "時間・早期終了・対局時計・ノードと深さの上限を確かめる"}} */
void test_time_and_limits() {
    const Position position = Position::startpos();
    AdaptiveHybridEngine early(material(), config_for(ai::SearchStopMode::Time, 1));
    (void)early.search(position, {});
    EXPECT(early.diagnostics().reason == StopCause::Converged);
    EXPECT(early.diagnostics().elapsed < milliseconds{60000});

    /* 収束しない条件では、時間上限の直前まで探索する */
    AdaptiveHybridEngine timed(material(), config_for(ai::SearchStopMode::Time, 1000));
    (void)timed.search(position, SearchLimits{milliseconds{200}, std::nullopt, std::nullopt});
    EXPECT(timed.diagnostics().reason == StopCause::TimeLimit);

    kadoka::shogi::runtime::PlayerTimeControl control{milliseconds{0}, milliseconds{200}};
    kadoka::shogi::runtime::MatchClock clock(control, control);
    AdaptiveHybridEngine full(material(), config_for(ai::SearchStopMode::Full, 1));
    clock.begin_turn(position.side_to_move());
    const auto limits = clock.effective_search_limits(position.side_to_move(), {});
    (void)full.search(position, limits);
    EXPECT(full.diagnostics().reason == StopCause::TimeLimit);
    EXPECT(full.diagnostics().mode == ai::SearchStopMode::Full);

    AdaptiveHybridEngine con(material(), config_for(ai::SearchStopMode::Convergence, 1000));
    (void)con.search(position, SearchLimits{std::nullopt, std::nullopt, 2U});
    EXPECT(con.diagnostics().reason == StopCause::DepthLimit);
    (void)con.search(position, SearchLimits{std::nullopt, 500, std::nullopt});
    EXPECT(con.diagnostics().reason == StopCause::NodeLimit);
}

/* {"責務": {"test_terminal_and_model": "詰みの確定・合法手なし・モデル版の診断を確かめる"}} */
void test_terminal_and_model() {
    AdaptiveHybridEngine engine(material());
    /* 詰みの判定が壊れた時に無限に探索せず失敗させるため、深さ3で中断する */
    bool stop = false;
    engine.set_cancel([&] { return stop; });
    engine.set_iteration_listener([&](const SearchDiagnostics& d) { stop = d.completed_depth >= 3; });
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const auto resigned = engine.search(mated, {});
    EXPECT(resigned.action == kadoka::shogi::EngineAction::Resign);
    EXPECT(engine.diagnostics().reason == StopCause::NoLegalMoves);

    engine.set_learned(fixed(50), "model-1");
    const Position mate_in_one = Position::from_sfen("8k/9/7GP/9/9/9/9/9/K8 b G 1");
    const auto mate = engine.search(mate_in_one, {});
    EXPECT(engine.diagnostics().reason == StopCause::ProvenMate);
    EXPECT(mate.depth == 1);
    EXPECT(engine.diagnostics().model_version == "model-1");
    EXPECT(engine.diagnostics().root.learned_cp == 50);
}

/* clang-format off */
}
/* clang-format on */

/* {"責務": {"main": "全テストを実行する"}, "戻り値": {"code": "失敗があれば1"}} */
int main() {
    std::cerr << "run test_hybrid_evaluator\n";
    test_hybrid_evaluator();
    std::cerr << "run test_confidence_adapter\n";
    test_confidence_adapter();
    std::cerr << "run test_convergence_and_full\n";
    test_convergence_and_full();
    std::cerr << "run test_time_and_limits\n";
    test_time_and_limits();
    std::cerr << "run test_terminal_and_model\n";
    test_terminal_and_model();
    std::cout << "failures: " << g_failures << "\n";
    return g_failures == 0 ? 0 : 1;
}
