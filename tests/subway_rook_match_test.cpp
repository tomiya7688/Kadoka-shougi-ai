#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/subway/subway_engine.hpp"
#include "kadoka/subway/subway_league.hpp"

#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::subway;

namespace {

// {
//   責務: [AlphaBetaBaseline: 同じ材料評価の αβ 探索で比べる比較用 Engine（Reference）],
//   補足: [深さ 2 の固定設定。地下鉄の路線評価を持たない]
// }
class AlphaBetaBaseline final : public Engine {
  public:
    // {
    //   責務: [name: 比較用 Engine の名前を返す],
    //   戻り値: [name: baseline_alpha_beta]
    // }
    [[nodiscard]] std::string name() const override {
        return "baseline_alpha_beta";
    }

    // {
    //   責務: [search: 固定の駒価値評価で αβ 探索し、結果を Engine の形式へ詰める],
    //   引数: [position: 探索する局面] [limits: 探索の上限],
    //   戻り値: [result: 最善手・評価値・ノード数]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = 2;
        options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : 100000;
        const kadoka::alpha_beta::SearchResult found = searcher.search(position, options);
        SearchResult result;
        result.best_move = found.best_move.value_or(Move{});
        result.score_cp = found.score;
        result.nodes = found.nodes;
        result.depth = static_cast<unsigned>(found.depth_reached);
        result.info = "baseline_alpha_beta depth=2";
        return result;
    }
};

// {
//   責務: [make_baseline_participant: 比較用 αβ 基準の Registry 個体を作る（地下鉄とは別の ID）],
//   戻り値: [participant: family と設定が αβ 基準を表す個体]
// }
kadoka::best::Participant make_baseline_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "baseline_alpha_beta";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "baseline_alpha_beta";
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "2"}, {"evaluator", "material"}});
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

// {
//   責務: [short_limits: 試験用の対局上限を作る（予算は固定の 4000 ノード、最大 12 手）],
//   戻り値: [limits: 両者 node 上限 4000、最大 12 手]
// }
runtime::MatchLimits short_limits() {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 4000;
    limits.white_search.node_limit = 4000;
    limits.max_plies = 12;
    return limits;
}

// {
//   責務: [test_three_way_registry: 3 版と基準の Registry ID が一意で、登録できることを確かめる],
//   処理: [1: 統合版・Route Planner 版・基準の ID が違う 2: 同じ Registry に登録できる]
// }
void test_three_way_registry() {
    SubwayOptions planner;
    planner.variant = SubwayVariant::RoutePlannerOnly;
    const kadoka::best::Participant territory = make_subway_participant(SubwayOptions{});
    const kadoka::best::Participant route = make_subway_participant(planner);
    const kadoka::best::Participant baseline = make_baseline_participant();
    assert(!(territory.id == route.id));
    assert(!(territory.id == baseline.id));
    assert(!(route.id == baseline.id));

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(territory);
    registry.register_participant(route);
    registry.register_participant(baseline);
    assert(registry.find(route.id) != nullptr);
}

// {
//   責務: [test_league_harness: 統合版と Route Planner 版が対局し、不正手が 0 で手数が正であることを確かめる],
//   処理: [1: 2 版を登録して往復 2 局を対局 2: 不正手 0 と手数 > 0 を確かめる 3: 個体が 1 件なら拒否する]
// }
void test_league_harness() {
    SubwayOptions planner;
    planner.variant = SubwayVariant::RoutePlannerOnly;
    SubwayEngine territory_engine{SubwayOptions{}};
    SubwayEngine planner_engine{planner};
    const std::vector<LeagueEntrant> entrants{{make_subway_participant(SubwayOptions{}), &territory_engine},
                                              {make_subway_participant(planner), &planner_engine}};
    const LeagueRun run =
        run_subway_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_subway_territory_v1") != std::string::npos);
    assert(run.registry_text.find("pure_subway_route_planner_v1") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    bool rejected = false;
    try {
        (void)run_subway_league({entrants.front()}, {}, short_limits(), Position::startpos());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [test_fixed_seed_reproducible: 同じ計画の対局は結果・手数・不正手が一致することを確かめる],
//   処理: [1: 同じ 2 版の計画を 2 回対局する 2: 各局の結果・手数・不正手が一致する]
// }
void test_fixed_seed_reproducible() {
    SubwayOptions planner;
    planner.variant = SubwayVariant::RoutePlannerOnly;
    SubwayEngine territory_engine{SubwayOptions{}};
    SubwayEngine planner_engine{planner};
    const std::vector<LeagueEntrant> entrants{{make_subway_participant(SubwayOptions{}), &territory_engine},
                                              {make_subway_participant(planner), &planner_engine}};
    const LeagueRun a =
        run_subway_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    const LeagueRun b =
        run_subway_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(a.games.size() == b.games.size());
    for (std::size_t index = 0; index < a.games.size(); ++index) {
        assert(a.games[index].result == b.games[index].result);
        assert(a.games[index].plies == b.games[index].plies);
    }
}

// {
//   責務: [test_baseline_match: 統合版と同じ材料評価の αβ 基準の対局で、合法性と結果名を確かめる],
//   処理: [1: 2 個体で往復 2 局 2: 不正手 0 3: 結果名が既知の名前]
// }
void test_baseline_match() {
    SubwayEngine territory_engine{SubwayOptions{}};
    AlphaBetaBaseline baseline;
    const std::vector<LeagueEntrant> entrants{{make_subway_participant(SubwayOptions{}), &territory_engine},
                                              {make_baseline_participant(), &baseline}};
    const LeagueRun run =
        run_subway_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.result == "black_win" || game.result == "white_win" || game.result == "draw" ||
               game.result == "unresolved" || game.result == "replay_required");
    }
}

} // namespace

int main() {
    test_three_way_registry();
    test_league_harness();
    test_fixed_seed_reproducible();
    test_baseline_match();
    return 0;
}
