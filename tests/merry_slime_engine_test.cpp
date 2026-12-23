#include "kadoka/merry_slime/merry_slime_engine.hpp"
#include "kadoka/movegen.hpp"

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
//   フィールド: [fn_: 合法手の列挙順の添字から値を返す関数] [label_: 部品名]
// }
class FuncScorer final : public merry_slime::RootScorer {
  public:
    // {
    //   責務: [FuncScorer: 関数と名前を受けて作る],
    //   引数: [label: 部品名] [fn: 添字から値を返す関数]
    // }
    FuncScorer(std::string label, std::function<double(std::size_t)> fn)
        : fn_(std::move(fn)), label_(std::move(label)) {}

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
                return input;
            }
        return {};
    }

  private:
    std::function<double(std::size_t)> fn_;
    std::string label_;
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
//   責務: [test_invalid: 不正設定とSearchLimitsの予算反映を確かめる]
// }
void test_invalid() {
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

/* {
  "責務": "ThrowingScorer: 評価時に必ず例外を投げる障害再現用のRootScorer",
  "フィールド": ["name_: 部品名"]
} */
class ThrowingScorer final : public merry_slime::RootScorer {
  public:
    /* {
      "責務": "ThrowingScorer: 部品名を受けて作る",
      "引数": ["label: 部品名"]
    } */
    explicit ThrowingScorer(std::string label) : name_(std::move(label)) {}

    /* {
      "責務": "name: 部品名を返す",
      "戻り値": "name: 作成時の名前"
    } */
    [[nodiscard]] std::string name() const override {
        return name_;
    }

    /* {
      "責務": "score: 必ず runtime_error を投げる",
      "エラー": "std::runtime_error: 常に送出する"
    } */
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position&, const shogi::Move&, int,
                                                  std::int64_t) const override {
        throw std::runtime_error("injected failure");
    }

  private:
    std::string name_;
};

/* {
  "責務": "test_component_failure: 1つの部品が例外を投げても探索が続き、失敗が記録され、全部品が失敗しても合法手先頭へ戻ることを確かめる"
} */
void test_component_failure() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    std::vector<std::shared_ptr<const merry_slime::RootScorer>> mixed{
        std::make_shared<ThrowingScorer>("thrower"),
        std::make_shared<FuncScorer>("ok", [](std::size_t i) { return i == 3 ? 10.0 : 0.0; })};
    MerrySlimeEngine engine({}, mixed);
    const auto result = engine.search(pos, {});
    require(same_move(result.best_move, moves[3]), "the healthy component should still decide the move");
    require(engine.telemetry().component_failures.size() == moves.size(), "each failed call should be recorded once");
    require(engine.telemetry().component_failures.front() == "thrower", "failure should name the component");
    require(result.info.find("component_failures=") != std::string::npos, "info should report the failure count");

    std::vector<std::shared_ptr<const merry_slime::RootScorer>> only{std::make_shared<ThrowingScorer>("thrower")};
    MerrySlimeEngine all_failed({}, only);
    const auto fallback = all_failed.search(pos, {});
    require(same_move(fallback.best_move, moves.front()), "all failures must fall back to the first legal move");
    require(all_failed.telemetry().candidates == 0, "no candidate should be scored");
    require(all_failed.telemetry().component_failures.size() == moves.size(), "fallback failures should be recorded");
}

} // namespace

/* {
  "責務": "main: 全テストを実行し、失敗があれば非0で終了する",
  "戻り値": "code: 成功0・失敗1"
} */
int main() {
    try {
        test_component_swap();
        test_aggregation();
        test_randomizer_zero();
        test_fixed_seed();
        test_clear_gap();
        test_cancel_and_strict();
        test_invalid();
        test_component_failure();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_engine_test OK\n";
    return 0;
}
