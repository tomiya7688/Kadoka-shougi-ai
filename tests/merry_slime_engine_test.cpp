#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/merry_slime/merry_slime_engine.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka;
using merry_slime::DeterminismLevel;
using merry_slime::MerrySlimeConfig;
using merry_slime::MerrySlimeEngine;

// {
//   責務: [require: 条件が偽なら例外で失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 同じ手ならtrue]
// }
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [FuncScorer: 手の添字から値を決める差替え確認用のRootScorer],
//   フィールド: [fn_: 合法手の列挙順の添字から値を返す関数] [label_: 部品名] [nodes_: 評価ごとに報告する探索ノード数]
// }
class FuncScorer final : public merry_slime::RootScorer {
  public:
    // {
    //   責務: [FuncScorer: 関数と名前を受けて作る],
    //   引数: [label: 部品名] [fn: 添字から値を返す関数] [nodes: 評価ごとに報告するノード数（既定0）]
    // }
    FuncScorer(std::string label, std::function<double(std::size_t)> fn, std::uint64_t nodes = 0)
        : fn_(std::move(fn)), label_(std::move(label)), nodes_(nodes) {}

    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: 作成時の名前]
    // }
    [[nodiscard]] std::string name() const override {
        return label_;
    }

    // {
    //   責務: [score: 候補手の列挙順の添字から値を作る],
    //   引数: [position: 根の局面] [move: 候補手] [depth: 未使用] [node_limit: 未使用],
    //   戻り値: [input: scale=1・weight=1の入力]
    // }
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move, int,
                                                  std::int64_t) const override {
        const auto moves = shogi::generate_legal_moves(position);
        for (std::size_t i = 0; i < moves.size(); ++i)
            if (same_move(moves[i], move)) {
                score_fusion::FusionInput input;
                input.value = fn_(i);
                input.nodes = nodes_;
                return input;
            }
        return {};
    }

  private:
    std::function<double(std::size_t)> fn_;
    std::string label_;
    std::uint64_t nodes_ = 0;
};

// {
//   責務: [make_engine: 1つの関数scorerでEngineを作る],
//   引数: [config: 設定] [label: 部品名] [fn: 添字から値を返す関数],
//   戻り値: [engine: 作ったEngine]
// }
std::unique_ptr<MerrySlimeEngine> make_engine(const MerrySlimeConfig& config, const std::string& label,
                                              std::function<double(std::size_t)> fn) {
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
        std::make_shared<FuncScorer>(label, std::move(fn))};
    return std::make_unique<MerrySlimeEngine>(config, std::move(scorers));
}

// {
//   責務: [test_component_swap: 部品を差し替えると選ぶ手と設定hashが変わることを確かめる]
// }
void test_component_swap() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto a = make_engine({}, "a", [](std::size_t i) { return i == 3 ? 10.0 : 0.0; });
    auto b = make_engine({}, "b", [](std::size_t i) { return i == 5 ? 10.0 : 0.0; });
    require(same_move(a->search(pos, {}).best_move, moves[3]), "scorer a should pick move 3");
    require(same_move(b->search(pos, {}).best_move, moves[5]), "scorer b should pick move 5");
    require(a->config_hash() != b->config_hash(), "swapping a component must change the config hash");
}

// {
//   責務: [test_aggregation: 複数部品がweight付きで統合されることを確かめる]
// }
void test_aggregation() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto make = [](std::size_t i, double w) {
        return std::make_shared<FuncScorer>("s" + std::to_string(i),
                                            [i, w](std::size_t k) { return k == i ? w : 0.0; });
    };
    MerrySlimeEngine engine({}, {make(1, 1.0), make(2, 3.0)});
    const auto result = engine.search(pos, {});
    require(same_move(result.best_move, moves[2]), "aggregated best should be move 2");
    require(engine.telemetry().candidates == moves.size(), "all candidates should be aggregated");
}

// {
//   責務: [test_deterministic_zero: randomizer=0で同じ入力から同じ出力になることを確かめる]
// }
void test_randomizer_zero() {
    const auto pos = shogi::Position::startpos();
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    std::vector<shogi::Move> picked;
    for (int run = 0; run < 3; ++run) {
        std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
            std::make_shared<merry_slime::AlphaBetaScorer>(evaluator, 100.0, 1.0)};
        MerrySlimeConfig config;
        config.seed = 100 + run; // seedを変えてもrandomizer=0なら結果は同じ
        MerrySlimeEngine engine(config, std::move(scorers));
        const auto result = engine.search(pos, {});
        picked.push_back(result.best_move);
        require(!engine.telemetry().randomized, "randomizer=0 must never randomize");
        if (run > 0)
            require(result.info.find("randomized=0") != std::string::npos, "info should record no randomization");
    }
    require(same_move(picked[0], picked[1]) && same_move(picked[1], picked[2]), "randomizer=0 must be reproducible");
}

// {
//   責務: [test_fixed_seed: randomizer>0でも固定seedなら再現し、同等候補内だけで選ぶことを確かめる]
// }
void test_fixed_seed() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    MerrySlimeConfig config;
    config.randomizer = 1.0;
    config.near_best_threshold = 0.5;
    config.seed = 42;
    // 添字0〜3が同等（差0.1以内）、残りは明確に劣る。
    auto fn = [](std::size_t i) { return i < 4 ? 1.0 - 0.1 * static_cast<double>(i) : -5.0; };
    auto first = make_engine(config, "x", fn)->search(pos, {});
    auto second = make_engine(config, "x", fn)->search(pos, {});
    require(same_move(first.best_move, second.best_move), "fixed seed must reproduce");
    bool inside = false;
    for (std::size_t i = 0; i < 4; ++i)
        inside = inside || same_move(first.best_move, moves[i]);
    require(inside, "randomizer must stay within the near-best set");
    // seedを振ると同等集合内で複数の手が現れる。
    std::vector<bool> seen(4, false);
    for (std::uint64_t s = 1; s <= 64; ++s) {
        config.seed = s;
        const auto r = make_engine(config, "x", fn)->search(pos, {});
        for (std::size_t i = 0; i < 4; ++i)
            if (same_move(r.best_move, moves[i]))
                seen[i] = true;
    }
    int distinct = 0;
    for (const bool s : seen)
        distinct += s ? 1 : 0;
    require(distinct >= 2, "different seeds should spread across the near-best set");
}

// {
//   責務: [test_clear_gap: 明確な評価差ではrandomizerが不発になることを確かめる]
// }
void test_clear_gap() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    MerrySlimeConfig config;
    config.randomizer = 1.0;
    config.near_best_threshold = 0.3;
    for (std::uint64_t s = 1; s <= 32; ++s) {
        config.seed = s;
        auto engine = make_engine(config, "gap", [](std::size_t i) { return i == 7 ? 5.0 : 0.0; });
        const auto r = engine->search(pos, {});
        require(same_move(r.best_move, moves[7]), "clear gap must keep the best move");
        require(!engine->telemetry().randomized, "randomizer must not fire on a clear gap");
    }
}

// {
//   責務: [test_cancel_and_strict: 中断・時間上限・Strictでの時間上限の無視・合法手先頭への戻りを確かめる]
// }
void test_cancel_and_strict() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto engine = make_engine({}, "c", [](std::size_t) { return 1.0; });
    engine->request_cancel();
    const auto cancelled = engine->search(pos, {});
    require(engine->telemetry().stop_reason == "cancel", "cancel should be recorded");
    require(same_move(cancelled.best_move, moves.front()), "cancel before any candidate falls back to first legal");
    engine->clear_cancel();
    shogi::SearchLimits zero;
    zero.time_limit = std::chrono::milliseconds{0};
    (void)engine->search(pos, zero);
    require(engine->telemetry().stop_reason == "time_limit", "logical mode honors the time limit");
    MerrySlimeConfig strict;
    strict.determinism = DeterminismLevel::Strict;
    auto strict_engine = make_engine(strict, "c", [](std::size_t) { return 1.0; });
    (void)strict_engine->search(pos, zero);
    require(strict_engine->telemetry().stop_reason == "complete", "strict mode ignores the time limit");
}

// {
//   責務: [test_inference_limit: 推論回数上限が候補の評価試行数の停止として働き、設定hashへ反映されることを確かめる],
//   処理: [1: 上限3の設定で平初期局面（合法手多数）を探索する] [2: 停止理由がinference_limitで、評価候補が3件であることを確かめる] [3: 上限なしとhashが異なることを確かめる]
// }
void test_inference_limit() {
    const auto pos = shogi::Position::startpos();
    MerrySlimeConfig limited;
    limited.inference_limit = 3;
    auto engine = make_engine(limited, "limit", [](std::size_t i) { return static_cast<double>(i); });
    const auto result = engine->search(pos, {});
    require(engine->telemetry().stop_reason == "inference_limit", "inference limit should stop the search");
    require(engine->telemetry().candidates == 3, "exactly three candidates should be evaluated");
    auto unlimited = make_engine({}, "limit", [](std::size_t i) { return static_cast<double>(i); });
    (void)unlimited->search(pos, {});
    require(unlimited->telemetry().stop_reason == "complete", "without a limit the search should complete");
    require(engine->config_hash() != unlimited->config_hash(), "the inference limit must change the config hash");
}

// {
//   責務: [test_confidence_stop: 確信度停止が評価済み候補から計算した確信度で働くことを確かめる],
//   処理: [1: 深さ2の確信度0.2を閾値0.19で超え、候補評価前に停止することを確かめる] [2: 閾値1.0では停止しないことを確かめる]
// }
void test_confidence_stop() {
    const auto pos = shogi::Position::startpos();
    MerrySlimeConfig stop;
    stop.confidence_stop = shogi::ai_package::ConfidenceStopConfig{0.19, 1};
    auto engine = make_engine(stop, "conf", [](std::size_t i) { return static_cast<double>(i); });
    const auto result = engine->search(pos, {});
    require(engine->telemetry().stop_reason == "confidence", "confidence above threshold should stop the search");
    require(engine->telemetry().candidates == 0, "depth-only confidence should stop before any candidate");
    require(same_move(result.best_move, shogi::generate_legal_moves(pos).front()),
            "a search stopped before any candidate should fall back to the first legal move");

    MerrySlimeConfig strict_threshold;
    strict_threshold.confidence_stop = shogi::ai_package::ConfidenceStopConfig{1.0, 1};
    auto never = make_engine(strict_threshold, "conf", [](std::size_t i) { return static_cast<double>(i); });
    (void)never->search(pos, {});
    require(never->telemetry().stop_reason == "complete", "threshold 1.0 should not stop the search");
    require(never->config_hash() != engine->config_hash(), "the confidence rule must change the config hash");
}

// {
//   責務: [expected_confidence: 検証用に、同じ根拠を既定scorerへ直接渡して期待する確信度を作る],
//   引数: [inputs: 期待する根拠],
//   戻り値: [confidence: 既定scorerの確信度],
//   副作用: [なし]
// }
double expected_confidence(const confidence::ConfidenceInputs& inputs) {
    return confidence::DefaultConfidenceScorer{}.score(inputs).confidence;
}

// {
//   責務: [test_confidence_nodes_evidence: 評価済み候補のノード数が確信度の根拠として合計されることを確かめる],
//   処理: [1: 深さ2・ノード1000・値0と1の2候補を推論回数2で止める] [2: 直近の確信度が深さ・gap100・ノード2000の期待値と一致することを確かめる] [3: ノード数を外した値とは異なることを確かめる]
// }
void test_confidence_nodes_evidence() {
    const auto pos = shogi::Position::startpos();
    MerrySlimeConfig config;
    config.depth = 2;
    config.inference_limit = 2;
    config.confidence_stop = shogi::ai_package::ConfidenceStopConfig{1.0, 1};
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{std::make_shared<FuncScorer>(
        "nodes", [](std::size_t i) { return static_cast<double>(i); }, 1000)};
    auto engine = std::make_unique<MerrySlimeEngine>(config, std::move(scorers));
    (void)engine->search(pos, {});
    require(engine->telemetry().stop_reason == "inference_limit", "two candidates should stop at the limit");
    require(engine->telemetry().last_confidence.has_value(), "confidence stop should record the confidence");

    confidence::ConfidenceInputs inputs;
    inputs.search_depth = 2;
    inputs.candidate_gap_cp = 100.0;
    inputs.search_nodes = 2000;
    const double expected = expected_confidence(inputs);
    require(std::fabs(*engine->telemetry().last_confidence - expected) < 1e-12,
            "nodes evidence must be the sum over evaluated candidates");

    confidence::ConfidenceInputs without_nodes = inputs;
    without_nodes.search_nodes.reset();
    require(std::fabs(expected - expected_confidence(without_nodes)) > 1e-9,
            "the nodes evidence must change the confidence");
}

// {
//   責務: [test_confidence_disagreement_evidence: 成分の食い違いが0から1へ正規化されて確信度の根拠になることを確かめる],
//   処理: [1: 成分Aを3×添字・成分Bを0とし、2候補を評価する] [2: 食い違いは0と1（1へ丸め）の平均0.5になることを確かめる] [3: 直近の確信度が期待値と一致することを確かめる]
// }
void test_confidence_disagreement_evidence() {
    const auto pos = shogi::Position::startpos();
    MerrySlimeConfig config;
    config.depth = 2;
    config.inference_limit = 2;
    config.confidence_stop = shogi::ai_package::ConfidenceStopConfig{1.0, 1};
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> scorers{
        std::make_shared<FuncScorer>("a", [](std::size_t i) { return 3.0 * static_cast<double>(i); }),
        std::make_shared<FuncScorer>("b", [](std::size_t) { return 0.0; })};
    auto engine = std::make_unique<MerrySlimeEngine>(config, std::move(scorers));
    (void)engine->search(pos, {});
    require(engine->telemetry().last_confidence.has_value(), "confidence stop should record the confidence");

    // 候補0の食い違いは0、候補1は差3.0（300cp相当）を1へ丸めて1。平均は0.5。融合値は0と1.5で、gapは150cp。
    confidence::ConfidenceInputs inputs;
    inputs.search_depth = 2;
    inputs.candidate_gap_cp = 150.0;
    inputs.search_nodes = 0;
    inputs.engine_disagreement = 0.5;
    require(std::fabs(*engine->telemetry().last_confidence - expected_confidence(inputs)) < 1e-12,
            "disagreement evidence must be the mean of the clamped per-candidate spreads");
}

// {
//   責務: [test_invalid: 不正設定とSearchLimitsの予算反映を確かめる]
// }
void test_invalid() {
    MerrySlimeConfig bad_inference;
    bad_inference.inference_limit = 0;
    bool inference_thrown = false;
    try {
        make_engine(bad_inference, "x", [](std::size_t) { return 0.0; });
    } catch (const std::invalid_argument&) {
        inference_thrown = true;
    }
    require(inference_thrown, "inference limit 0 must throw");
    MerrySlimeConfig bad_threshold;
    bad_threshold.confidence_stop = shogi::ai_package::ConfidenceStopConfig{1.5, 1};
    bool threshold_thrown = false;
    try {
        make_engine(bad_threshold, "x", [](std::size_t) { return 0.0; });
    } catch (const std::invalid_argument&) {
        threshold_thrown = true;
    }
    require(threshold_thrown, "confidence threshold above 1 must throw");
    MerrySlimeConfig bad;
    bad.randomizer = 1.5;
    bool thrown = false;
    try {
        make_engine(bad, "x", [](std::size_t) { return 0.0; });
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "randomizer out of range must throw");
    thrown = false;
    try {
        MerrySlimeEngine({}, {});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty scorers must throw");
    shogi::SearchLimits limits;
    limits.depth_limit = 1;
    auto engine = make_engine({}, "d", [](std::size_t) { return 0.0; });
    require(engine->search(shogi::Position::startpos(), limits).depth == 1, "depth_limit should cap depth");
}

} // namespace

// {
//   責務: [main: 全テストを実行し、失敗があれば非0で終了する],
//   戻り値: [code: 成功0・失敗1]
// }
int main() {
    try {
        test_component_swap();
        test_aggregation();
        test_randomizer_zero();
        test_fixed_seed();
        test_clear_gap();
        test_cancel_and_strict();
        test_inference_limit();
        test_confidence_stop();
        test_confidence_nodes_evidence();
        test_confidence_disagreement_evidence();
        test_invalid();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_engine_test OK\n";
    return 0;
}
