#include "kadoka/merry_slime/root_searcher.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka;
using merry_slime::RootBound;
using merry_slime::RootSearchRequest;
using merry_slime::RootSearchStatus;
using merry_slime::ScorerRootSearcher;
using ScorerList = std::vector<std::shared_ptr<const merry_slime::RootScorer>>;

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
//   責務: [FuncScorer: 合法手の列挙順の添字から統合入力を作る試験用のRootScorer],
//   フィールド: [fn_: 添字から入力を返す関数（例外を投げてもよい）]
// }
class FuncScorer final : public merry_slime::RootScorer {
  public:
    // {
    //   責務: [FuncScorer: 関数を受けて作る],
    //   引数: [fn: 添字から入力を返す関数]
    // }
    explicit FuncScorer(std::function<score_fusion::FusionInput(std::size_t)> fn) : fn_(std::move(fn)) {}

    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: "func"]
    // }
    [[nodiscard]] std::string name() const override {
        return "func";
    }

    // {
    //   責務: [score: 候補手の添字を関数へ渡す],
    //   引数: [position: 根の局面] [move: 候補手] [depth: 未使用] [node_limit: 未使用],
    //   戻り値: [input: 関数の返す入力]
    // }
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move, int,
                                                  std::int64_t) const override {
        const auto moves = shogi::generate_legal_moves(position);
        for (std::size_t i = 0; i < moves.size(); ++i)
            if (same_move(moves[i], move))
                return fn_(i);
        return {};
    }

  private:
    std::function<score_fusion::FusionInput(std::size_t)> fn_;
};

// {
//   責務: [input_of: 値・scale・weightから統合入力を作る],
//   引数: [value: 値] [scale: 尺度] [weight: 重み],
//   戻り値: [input: 統合入力]
// }
score_fusion::FusionInput input_of(const double value, const double scale = 1.0, const double weight = 1.0) {
    score_fusion::FusionInput input;
    input.value = value;
    input.scale = scale;
    input.weight = weight;
    return input;
}

// {
//   責務: [test_order_and_single_passthrough: 候補が入力順に並び、値の無い手を除き、1部品の入力がそのまま返ることを確かめる]
// }
void test_order_and_single_passthrough() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    auto scorer = std::make_shared<FuncScorer>([](std::size_t i) {
        return i == 1 ? score_fusion::FusionInput{} : input_of(static_cast<double>(i), 2.0, 3.0);
    });
    ScorerRootSearcher searcher(ScorerList{scorer}, 2, 100);
    const auto result = searcher.search(RootSearchRequest{pos, {}, {}, moves, nullptr});
    require(result.status == RootSearchStatus::Complete, "the search must complete");
    require(result.candidates.size() == moves.size() - 1, "a move without a value must be omitted");
    std::size_t index = 0;
    for (const auto& c : result.candidates) {
        if (index == 1)
            ++index;
        require(same_move(c.move, moves[index]), "candidates must keep the input order");
        require(c.input.value == static_cast<double>(index) && c.input.scale == 2.0 && c.input.weight == 3.0,
                "a single input must pass through unchanged");
        require(c.bound == RootBound::Estimate && c.completed_depth == 2 && !c.nodes, "unexpected metadata");
        require(c.pv.size() == 1 && same_move(c.pv.front(), c.move), "PV must start with the root move");
        ++index;
    }
    shogi::SearchLimits shallow;
    shallow.depth_limit = 1;
    const auto limited = searcher.search(RootSearchRequest{pos, shallow, {}, moves, nullptr});
    require(limited.candidates.front().completed_depth == 1, "the depth limit must lower the depth");
}

// {
//   責務: [test_stop: 中断旗と時間上限で Aborted と空の候補が返ることを確かめる],
//   処理: [1: 開始前の中断旗] [2: 途中で立つ中断旗] [3: 注入時計で超える時間上限]
// }
void test_stop() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    std::atomic<bool> cancel{true};
    std::size_t calls = 0;
    auto scorer = std::make_shared<FuncScorer>([&](std::size_t) {
        if (++calls == 2)
            cancel = true;
        return input_of(1.0);
    });
    ScorerRootSearcher searcher(ScorerList{scorer}, 1, 100);
    auto result = searcher.search(RootSearchRequest{pos, {}, {}, moves, &cancel});
    require(result.status == RootSearchStatus::Aborted && result.candidates.empty() && calls == 0,
            "a raised flag must stop before any evaluation");
    cancel = false;
    result = searcher.search(RootSearchRequest{pos, {}, {}, moves, &cancel});
    require(result.status == RootSearchStatus::Aborted && result.candidates.empty() && calls == 2,
            "an interrupted iteration must not return partial candidates");

    auto now = std::make_shared<std::int64_t>(0);
    ScorerRootSearcher timed(ScorerList{scorer}, 1, 100, [now] { return std::chrono::milliseconds((*now)++); });
    shogi::SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    result = timed.search(RootSearchRequest{pos, limits, {}, moves, nullptr});
    require(result.status == RootSearchStatus::Aborted && result.candidates.empty(),
            "an exceeded time limit must abort");
}

// {
//   責務: [test_adapter_matches_engine: 2部品と例外部品のアダプタ出力が、Engineの選ぶ手・スコア・失敗数と一致することを確かめる]
// }
void test_adapter_matches_engine() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    const ScorerList scorers{
        std::make_shared<FuncScorer>([](std::size_t i) { return input_of(static_cast<double>(i % 5), 1.0, 1.0); }),
        std::make_shared<FuncScorer>([](std::size_t i) { return input_of(static_cast<double>(i % 3), 2.0, 3.0); }),
        std::make_shared<FuncScorer>([](std::size_t i) -> score_fusion::FusionInput {
            if (i == 0)
                throw std::runtime_error("broken");
            return {};
        })};
    ScorerRootSearcher searcher(scorers, 1, 100);
    const auto result = searcher.search(RootSearchRequest{pos, {}, {}, moves, nullptr});
    require(result.candidates.size() == moves.size(), "every move has a value");
    require(result.provider_failures == 1, "a provider failure must be counted");
    require(searcher.name() == "root_scorer_adapter_v1(func,func,func)", "name must list the scorers");

    const score_fusion::WeightedFusion fusion;
    double best_value = 0.0;
    std::size_t best = 0;
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        const double value = *fusion.fuse(std::span<const score_fusion::FusionInput>(&result.candidates[i].input, 1));
        const std::vector<score_fusion::FusionInput> direct{input_of(static_cast<double>(i % 5), 1.0, 1.0),
                                                            input_of(static_cast<double>(i % 3), 2.0, 3.0)};
        require(std::abs(value - *fusion.fuse(direct)) < 1e-12, "the combined input must keep the fused value");
        require(result.candidates[i].input.weight == 4.0, "the combined weight must be the effective weight sum");
        if (i == 0 || value > best_value) {
            best_value = value;
            best = i;
        }
    }
    merry_slime::MerrySlimeEngine engine({}, scorers);
    const auto chosen = engine.search(pos, {});
    require(same_move(chosen.best_move, result.candidates[best].move), "the best move must match the engine");
    require(chosen.score_cp == static_cast<int>(std::llround(best_value * 100.0)), "the score must match the engine");
    require(engine.telemetry().provider_failures == result.provider_failures, "failure counts must match");
}

// {
//   責務: [test_invalid: 不正な構築引数が拒否されることを確かめる]
// }
void test_invalid() {
    const auto scorer = std::make_shared<FuncScorer>([](std::size_t) { return input_of(0.0); });
    const std::vector<std::function<void()>> cases{
        [] { ScorerRootSearcher(ScorerList{}, 1, 1); }, [] { ScorerRootSearcher(ScorerList{nullptr}, 1, 1); },
        [&] { ScorerRootSearcher(ScorerList{scorer}, 0, 1); }, [&] { ScorerRootSearcher(ScorerList{scorer}, 1, 0); }};
    for (const auto& build : cases) {
        bool threw = false;
        try {
            build();
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        require(threw, "an invalid argument must be rejected");
    }
}

} // namespace

// {
//   責務: [main: 全テストを実行し、失敗があれば非0で終了する],
//   戻り値: [code: 成功0・失敗1]
// }
int main() {
    try {
        test_order_and_single_passthrough();
        test_stop();
        test_adapter_matches_engine();
        test_invalid();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_root_searcher_test OK\n";
    return 0;
}
