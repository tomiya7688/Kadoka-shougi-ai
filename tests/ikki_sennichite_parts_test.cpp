#undef NDEBUG
#include "kadoka/refusal_model.hpp"
#include "kadoka/repetition_graph.hpp"
#include "kadoka/sennichite_split_metrics.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;

namespace {

bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

template <typename Fn> bool throws_invalid_argument(Fn fn) {
    try {
        static_cast<void>(fn());
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 先手の節点 1、後手の節点 2、先手の節点 3、後手の節点 4 からなる 4 節点のサイクルを作る。
RepetitionGraph make_four_cycle() {
    RepetitionGraph graph;
    graph.add_node(1, Color::Black);
    graph.add_node(2, Color::White);
    graph.add_node(3, Color::Black);
    graph.add_node(4, Color::White);
    graph.add_edge(1, 2, 10);
    graph.add_edge(2, 3, 11);
    graph.add_edge(3, 4, 12);
    graph.add_edge(4, 1, 13);
    return graph;
}

} // namespace

int main() {
    // 代償は成分の重み付き和になる。既定の重みは 1 とする。
    {
        RefusalComponents components;
        components.eval_loss = 0.5;
        components.time_cost = 0.25;
        assert(near(refusal_cost(RefusalComponents{}), 0.0));
        assert(near(refusal_cost(components), 0.75));

        RefusalWeights weights;
        weights.eval_loss = 2.0;
        weights.time_cost = 0.0;
        assert(near(refusal_cost(components, weights), 1.0));
    }

    // 負、または非有限の成分と重みは拒否される。
    {
        RefusalComponents negative;
        negative.complexity = -0.1;
        assert(throws_invalid_argument([&] { return refusal_cost(negative); }));

        RefusalComponents nan;
        nan.king_safety_loss = std::numeric_limits<double>::quiet_NaN();
        assert(throws_invalid_argument([&] { return refusal_cost(nan); }));

        RefusalWeights bad_weights;
        bad_weights.pawn_weakness = std::numeric_limits<double>::infinity();
        assert(throws_invalid_argument([&] { return refusal_cost(RefusalComponents{}, bad_weights); }));
    }

    // 閉じた 4 節点のサイクルを認める。節点の重複や欠けた辺は認めない。
    {
        const RepetitionGraph graph = make_four_cycle();
        const std::vector<std::uint64_t> cycle{1, 2, 3, 4};
        assert(graph.node_count() == 4);
        assert(graph.edge_count() == 4);
        assert(graph.is_closed_cycle(cycle));

        const std::vector<std::uint64_t> reversed{1, 4, 3, 2};
        assert(!graph.is_closed_cycle(reversed));
        const std::vector<std::uint64_t> duplicated{1, 2, 1, 2};
        assert(!graph.is_closed_cycle(duplicated));
        const std::vector<std::uint64_t> single{1};
        assert(!graph.is_closed_cycle(single));
        const std::vector<std::uint64_t> unknown{1, 9};
        assert(!graph.is_closed_cycle(unknown));
    }

    // 後手（keeper）が維持するサイクルから、先手が抜ける辺だけを脱出辺として数える。
    {
        RepetitionGraph graph = make_four_cycle();
        const std::vector<std::uint64_t> cycle{1, 2, 3, 4};
        // 先手の節点 1 から外の節点 5 へ抜ける辺を追加する。
        graph.add_node(5, Color::White);
        graph.add_edge(1, 5, 20);
        // 後手の節点 2 から外へ出る辺は、後手が抜けるので脱出辺に数えない。
        graph.add_edge(2, 5, 21);

        const auto escapes = graph.escape_edges(cycle, Color::White);
        assert(escapes.size() == 1);
        assert(escapes[0].from == 1 && escapes[0].to == 5 && escapes[0].move == 20);
        assert(!graph.escape_edges(cycle, Color::Black).empty());

        // 外から入る辺は入口辺として数える。サイクル内の辺は数えない。
        graph.add_edge(5, 3, 22);
        const auto entries = graph.entry_edges(cycle);
        assert(entries.size() == 1);
        assert(entries[0].from == 5 && entries[0].to == 3);
    }

    // 脱出辺が無いサイクルでは、相手は抜けられない。
    {
        const RepetitionGraph graph = make_four_cycle();
        const std::vector<std::uint64_t> cycle{1, 2, 3, 4};
        assert(graph.escape_edges(cycle, Color::White).empty());
        assert(graph.entry_edges(cycle).empty());
    }

    // 閉じていないサイクルの脱出辺・入口辺は拒否される。
    {
        const RepetitionGraph graph = make_four_cycle();
        const std::vector<std::uint64_t> open{1, 3, 4};
        assert(throws_invalid_argument([&] { return graph.escape_edges(open, Color::White); }));
        assert(throws_invalid_argument([&] { return graph.entry_edges(open); }));
    }

    // 登録の不整合（未登録の端点、手番の食い違い、重複する辺）は拒否される。
    {
        RepetitionGraph graph = make_four_cycle();
        assert(throws_invalid_argument([&] { graph.add_edge(1, 99, 1); }));
        assert(throws_invalid_argument([&] { graph.add_node(1, Color::White); }));
        assert(throws_invalid_argument([&] { graph.add_edge(1, 2, 10); }));
        // 同じ鍵で同じ手番の再登録は無視され、節点数は変わらない。
        graph.add_node(1, Color::Black);
        assert(graph.node_count() == 4);
        assert(graph.contains(1) && !graph.contains(99));
    }

    // 先後別の集計は、手番ごとの局だけを数える。
    {
        const std::vector<GameRecord> records{
            {Color::Black, GameResult::Win},
            {Color::Black, GameResult::Win},
            {Color::Black, GameResult::Loss},
            {Color::Black, GameResult::RepetitionDraw},
            {Color::White, GameResult::RepetitionDraw},
            {Color::White, GameResult::RepetitionDraw},
            {Color::White, GameResult::OtherDraw},
            {Color::White, GameResult::Loss},
        };
        const SplitMetrics split = split_metrics(records);

        assert(split.sente.games == 4);
        assert(split.sente.wins == 2);
        assert(split.sente.losses == 1);
        assert(split.sente.repetition_draws == 1);
        assert(split.sente.other_draws == 0);
        assert(near(split.sente.win_rate, 0.5));
        assert(near(split.sente.repetition_draw_rate, 0.25));

        assert(split.gote.games == 4);
        assert(split.gote.repetition_draws == 2);
        assert(split.gote.other_draws == 1);
        assert(near(split.gote.repetition_draw_rate, 0.5));
        assert(near(split.gote.win_rate, 0.0));
        assert(near(split.gote.loss_rate, 0.25));

        // 局数は勝ち・負け・千日手・その他の和に一致する。
        const SideMetrics sente = summarize_side(records, Color::Black);
        assert(sente.games == sente.wins + sente.losses + sente.repetition_draws + sente.other_draws);
    }

    // 局がない手番の率は 0 とする。
    {
        const std::vector<GameRecord> none;
        const SplitMetrics split = split_metrics(none);
        assert(split.sente.games == 0 && split.gote.games == 0);
        assert(near(split.sente.win_rate, 0.0));
        assert(near(split.gote.repetition_draw_rate, 0.0));
    }

    return 0;
}
