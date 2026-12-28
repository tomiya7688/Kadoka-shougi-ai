#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/merry_slime/composite_evaluator.hpp"
#include "kadoka/merry_slime/root_searcher.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace ab = kadoka::alpha_beta;
namespace ms = kadoka::merry_slime;
using kadoka::shogi::Position;

// {
//   責務: [require: 条件が偽なら失敗理由つきで例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [std::runtime_error: 条件が偽]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [test_conformance: 合成評価が、同じ入力の WeightedFusion の結果（×100）と丸め誤差内で一致することを確かめる],
//   処理: [1: 3成分を作る] [2: 開始局面とその子・孫の局面で両者を比べる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 差が0.5cpを超える]
// }
void test_conformance() {
    const std::vector<ms::EvaluatorComponent> components{
        {std::make_shared<ab::MaterialTerm>(), 100.0, 1.0, 1.0},
        {std::make_shared<ab::KingSafetyTerm>(), 50.0, 0.7, 0.5},
        {std::make_shared<ab::MobilityTerm>(), 10.0, 0.3, 0.9},
    };
    const ms::CompositeEvaluator composite(components);
    std::vector<Position> positions{Position::startpos(), Position::from_sfen("4k4/9/4g4/4p4/9/9/9/4R4/K8 b P 1")};
    for (std::size_t index = 0; index < 2; ++index) {
        const Position root = positions[index];
        for (const auto& move : kadoka::shogi::generate_legal_moves(root))
            positions.push_back(root.after_move(move));
    }
    const kadoka::score_fusion::WeightedFusion fusion;
    for (const auto& position : positions) {
        std::vector<kadoka::score_fusion::FusionInput> inputs;
        for (const auto& component : components)
            inputs.push_back({static_cast<double>(component.evaluator->evaluate(position)), component.scale,
                              component.weight, component.confidence});
        const auto fused = fusion.fuse(inputs);
        require(fused.has_value(), "fusion must produce a value");
        require(std::abs(composite.evaluate(position) - *fused * 100.0) <= 0.5 + 1e-9,
                "composite must match the score fusion");
    }
}

// {
//   責務: [test_invalid: 不正な成分と有効重み0を拒否することを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 拒否されない]
// }
void test_invalid() {
    const auto material = std::make_shared<ab::MaterialTerm>();
    const std::vector<std::vector<ms::EvaluatorComponent>> cases{{},
                                                                 {{nullptr}},
                                                                 {{material, 0.0}},
                                                                 {{material, 100.0, -1.0}},
                                                                 {{material, 100.0, 1.0, 1.5}},
                                                                 {{material, 100.0, 0.0}}};
    for (const auto& components : cases) {
        bool rejected = false;
        try {
            const ms::CompositeEvaluator composite(components);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid components must be rejected");
    }
}

// {
//   責務: [test_root_searcher: αβの RootSearcher が全候補を降順・読み筋つきで返し、中断旗で Aborted になり、手法の切り替えが名前に出ることを確かめる],
//   処理: [1: 開始局面の全合法手を渡して探索する] [2: 候補の数・順序・境界・PVを確かめる] [3: 中断旗を立てて確かめる]
//   [4: AlphaBetaScorer と探索器の名前を確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 条件が崩れた]
// }
void test_root_searcher() {
    const Position root = Position::startpos();
    const auto moves = kadoka::shogi::generate_legal_moves(root);
    const ab::MaterialEvaluator material;
    ab::SearchOptions options;
    options.max_depth = 2;
    options.pvs = true;
    ms::AlphaBetaRootSearcher searcher(material, options);
    const ms::RootSearchRequest request{root, {}, {}, moves, nullptr};
    const auto result = searcher.search(request);
    require(result.status == ms::RootSearchStatus::Complete, "search must complete");
    require(result.candidates.size() == moves.size(), "every legal move must be a candidate");
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        const auto& candidate = result.candidates[i];
        require(candidate.bound == ms::RootBound::Exact && candidate.completed_depth == 2, "bound and depth");
        require(!candidate.pv.empty() && candidate.pv.front().to == candidate.move.to, "pv starts with the move");
        require(i == 0 || *result.candidates[i - 1].input.value >= *candidate.input.value, "descending order");
    }

    const std::atomic<bool> cancel{true};
    const auto aborted = searcher.search(ms::RootSearchRequest{root, {}, {}, moves, &cancel});
    require(aborted.status == ms::RootSearchStatus::Aborted && aborted.candidates.empty(), "cancel must abort");

    ab::SearchOptions flags;
    flags.pvs = true;
    flags.quiescence = true;
    require(ms::AlphaBetaScorer(material, 100.0, 1.0).name() == "alpha_beta_scorer", "default scorer name");
    require(ms::AlphaBetaScorer(material, 100.0, 1.0, flags).name() == "alpha_beta_scorer+pvs+qs4",
            "flagged scorer name");
    require(searcher.name() == "alpha_beta_root_v2(pvs=1,qs=0)", "searcher name");
}

} // namespace

// {
//   責務: [main: 合成評価と根の探索器の試験を順に実行して成否を返す],
//   引数: [],
//   戻り値: [code: 全て成功なら0、失敗があれば1]
// }
int main() {
    try {
        test_conformance();
        test_invalid();
        test_root_searcher();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_composite_evaluator_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_composite_evaluator_test passed\n";
    return 0;
}
