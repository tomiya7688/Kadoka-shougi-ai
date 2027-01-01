#include "kadoka/merry_slime/nnue_value_prior.hpp"
#include "kadoka/movegen.hpp"

#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka;
using merry_slime::MerrySlimeConfig;
using merry_slime::MerrySlimeEngine;
using merry_slime::NnueValue;
using merry_slime::NnueValuePrior;
using merry_slime::NnueWeights;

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
//   責務: [make_weights: 固定の線形合同法で決定的な小さい重みを作る（テスト用）],
//   引数: [hidden: 隠れ層の幅],
//   戻り値: [weights: 重み]
// }
NnueWeights make_weights(const std::size_t hidden) {
    NnueWeights w;
    w.hidden = hidden;
    std::uint32_t s = 12345U;
    const auto next = [&s]() {
        s = s * 1664525U + 1013904223U;
        return static_cast<float>((s >> 8) & 0xFFFFU) / 65536.0F - 0.5F;
    };
    w.hidden_bias.resize(hidden, 0.25F);
    w.feature_weights.resize(NnueWeights::feature_count() * hidden);
    for (auto& x : w.feature_weights)
        x = next() * 0.2F;
    w.output_weights.resize(hidden);
    for (auto& x : w.output_weights)
        x = next() * 200.0F;
    w.output_bias = 3.0F;
    return w;
}

// {
//   責務: [test_roundtrip_and_invalid: 保存・読込の往復と不正入力の拒否を確かめる]
// }
void test_roundtrip_and_invalid() {
    const auto w = make_weights(4);
    std::stringstream ss;
    w.save(ss);
    const auto loaded = NnueWeights::load(ss);
    const auto pos = shogi::Position::startpos();
    require(NnueValue(w).evaluate(pos) == NnueValue(loaded).evaluate(pos), "roundtrip must keep the value");

    std::istringstream bad_header("BAD 4\n");
    bool threw = false;
    try {
        (void)NnueWeights::load(bad_header);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    require(threw, "bad header must throw");

    std::istringstream truncated("KMNNUE1 2\n0 0\n1 2 3\n");
    threw = false;
    try {
        (void)NnueWeights::load(truncated);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    require(threw, "truncated weights must throw");

    NnueWeights broken = make_weights(2);
    broken.output_weights.pop_back();
    threw = false;
    try {
        NnueValue v(broken);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "size mismatch must throw");
}

// {
//   責務: [test_reproducibility: 評価の再現性と、着手による値の変化を確かめる]
// }
void test_reproducibility() {
    const NnueValue value(make_weights(8));
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    bool any_differs = false;
    for (const auto& m : moves)
        any_differs = any_differs || value.evaluate(pos.after_move(m)) != value.evaluate(pos);
    require(value.evaluate(pos) == value.evaluate(pos), "evaluation must be repeatable");
    require(any_differs, "a move must change the evaluation for at least one candidate");
}

// {
//   責務: [test_determinism: priorとEngine（randomizer=0）が同じ入力で同じ出力になることを確かめる]
// }
void test_determinism() {
    const auto pos = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(pos);
    NnueValuePrior a(NnueValue(make_weights(8)), 100.0, 1.0, 1.0);
    NnueValuePrior b(NnueValue(make_weights(8)), 100.0, 1.0, 1.0);
    for (const auto& m : moves)
        require(*a.prior(pos, m).value == *b.prior(pos, m).value, "prior must be repeatable");

    const auto make_engine = [] {
        auto prior = std::make_shared<NnueValuePrior>(NnueValue(make_weights(8)), 100.0, 1.0, 1.0);
        class Zero final : public merry_slime::RootScorer {
          public:
            // {
            //   責務: [name: 部品名を返す],
            //   戻り値: [name: "zero"]
            // }
            [[nodiscard]] std::string name() const override {
                return "zero";
            }
            // {
            //   責務: [score: 常に0の入力を返す（priorだけで順位が決まることを確かめる用）],
            //   戻り値: [input: 値0の入力]
            // }
            [[nodiscard]] score_fusion::FusionInput score(const shogi::Position&, const shogi::Move&, int,
                                                          std::int64_t) const override {
                score_fusion::FusionInput in;
                in.value = 0.0;
                return in;
            }
        };
        return MerrySlimeEngine(MerrySlimeConfig{}, {std::make_shared<Zero>()}, {prior});
    };
    auto e1 = make_engine();
    auto e2 = make_engine();
    const auto r1 = e1.search(pos, {});
    const auto r2 = e2.search(pos, {});
    require(r1.best_move.to == r2.best_move.to && r1.best_move.from == r2.best_move.from, "engine move must repeat");
    require(r1.score_cp == r2.score_cp, "engine score must repeat");
    require(e1.config_hash() == e2.config_hash(), "config hash must repeat");
}

} // namespace

// {
//   責務: [main: 全テストを実行し、失敗があれば非0で終了する],
//   戻り値: [code: 成功0・失敗1]
// }
int main() {
    try {
        test_roundtrip_and_invalid();
        test_reproducibility();
        test_determinism();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_nnue_prior_test OK\n";
    return 0;
}
