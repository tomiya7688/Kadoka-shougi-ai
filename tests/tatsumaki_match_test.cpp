#undef NDEBUG
#include "kadoka/tatsumaki/tatsumaki_league.hpp"

#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tatsumaki;

namespace {

// {
//   責務: [short_limits: 試験用の短い対局上限を作る],
//   戻り値: [limits: 両者 node 上限 60、最大 12 手]
// }
runtime::MatchLimits short_limits() {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 60;
    limits.white_search.node_limit = 60;
    limits.max_plies = 12;
    return limits;
}

// {
//   責務: [test_league_territory_vs_generic: 親和度つき個体と generic 基準が往復 2 局で対局し、不正手 0・既知の結果名であることを確かめる],
//   処理: [1: 2 個体を登録して対局 2: 2 局の記録、不正手 0、結果名、個体 ID を確かめる 3: 個体が 1 件なら拒否する]
// }
void test_league_territory_vs_generic() {
    TatsumakiConfig territory;
    TatsumakiConfig generic;
    generic.territory_enabled = false;
    TatsumakiEngine territory_engine(territory);
    TatsumakiEngine generic_engine(generic);
    const std::vector<LeagueEntrant> entrants{{make_tatsumaki_participant(territory), &territory_engine},
                                              {make_tatsumaki_participant(generic), &generic_engine}};
    const LeagueRun run =
        run_tatsumaki_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("tatsumaki") != std::string::npos);
    assert(run.registry_text.find("tatsumaki_generic_base") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
        assert(game.result == "black_win" || game.result == "white_win" || game.result == "draw" ||
               game.result == "unresolved" || game.result == "replay_required");
    }

    bool rejected = false;
    try {
        (void)run_tatsumaki_league({entrants.front()}, {}, short_limits(), Position::startpos());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

} // namespace

int main() {
    test_league_territory_vs_generic();
    return 0;
}
