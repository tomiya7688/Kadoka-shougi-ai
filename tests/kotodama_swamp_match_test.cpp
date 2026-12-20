#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/flat_monte_carlo/flat_monte_carlo_league.hpp"
#include "kadoka/kotodama_swamp/engine.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::kotodama;
using kadoka::shogi::flat_monte_carlo::LeagueEntrant;
using kadoka::shogi::flat_monte_carlo::LeagueGameLog;
using kadoka::shogi::flat_monte_carlo::LeagueRun;

namespace {

/*
{
  "責務": "AlphaBetaBaseline: 固定の駒価値評価で深さ2のαβ探索をする比較用 Engine",
  "フィールド": "なし"
}
*/
class AlphaBetaBaseline final : public Engine {
  public:
    /*
    {
      "責務": "name: 比較用 Engine の名前を返す",
      "戻り値": "baseline_alpha_beta"
    }
    */
    [[nodiscard]] std::string name() const override {
        return "baseline_alpha_beta";
    }

    /*
    {
      "責務": "search: 固定の駒価値評価で αβ 探索し、結果を Engine の形式へ詰める",
      "引数": { "position": "局面", "limits": "上限" },
      "戻り値": "最善手・評価値・ノード数"
    }
    */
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

/*
{
  "責務": "make_baseline_participant: 比較用 αβ 基準の Registry 個体を作る",
  "戻り値": "αβ 基準を表す個体"
}
*/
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

/*
{
  "責務": "short_limits: 試験用の短い対局上限を作る",
  "戻り値": "両者 node 上限 200、最大 16 手"
}
*/
kadoka::shogi::runtime::MatchLimits short_limits() {
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 200;
    limits.white_search.node_limit = 200;
    limits.max_plies = 16;
    return limits;
}

/*
{
  "責務": "test_league_and_replay: Registry 登録・リーグ対局・不正手0・全着手の trace 再生・固定条件の再現を確かめる"
}
*/
void test_league_and_replay() {
    auto bundle = std::make_shared<const RuleBundle>(default_bundle());
    KotodamaConfig config;
    KotodamaConfig other_config;
    other_config.seed = 7;
    KotodamaEngine first(bundle, config);
    KotodamaEngine second(bundle, other_config);
    const std::vector<LeagueEntrant> entrants{{make_kotodama_participant(*bundle, config), &first},
                                              {make_kotodama_participant(*bundle, other_config), &second}};
    const LeagueRun run = kadoka::shogi::flat_monte_carlo::run_flat_monte_carlo_league(
        entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("kotodama_poison_swamp") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0 && game.plies > 0);
    }
    // 全着手に trace があり、独立 replay checker で再現できる
    assert(first.decisions() > 0 && second.decisions() > 0);
    assert(first.replay_failures() == 0 && second.replay_failures() == 0);
    // 固定条件(同じ規則版・seed・予算)の対局は同じ結果になる
    KotodamaEngine again_first(bundle, config);
    KotodamaEngine again_second(bundle, other_config);
    const std::vector<LeagueEntrant> again_entrants{{entrants[0].participant, &again_first},
                                                    {entrants[1].participant, &again_second}};
    const LeagueRun again = kadoka::shogi::flat_monte_carlo::run_flat_monte_carlo_league(
        again_entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(again.games.size() == run.games.size());
    for (std::size_t index = 0; index < run.games.size(); ++index) {
        assert(again.games[index].result == run.games[index].result &&
               again.games[index].plies == run.games[index].plies);
    }
}

/*
{
  "責務": "test_baseline_match: 同じ予算の αβ 基準と対局し、両者の合法性と trace の再生を確かめる"
}
*/
void test_baseline_match() {
    auto bundle = std::make_shared<const RuleBundle>(default_bundle());
    KotodamaEngine swamp(bundle);
    AlphaBetaBaseline baseline;
    const std::vector<LeagueEntrant> entrants{{make_kotodama_participant(*bundle), &swamp},
                                              {make_baseline_participant(), &baseline}};
    const LeagueRun run = kadoka::shogi::flat_monte_carlo::run_flat_monte_carlo_league(
        entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0 && game.plies > 0);
        assert(game.result == "black_win" || game.result == "white_win" || game.result == "draw" ||
               game.result == "unresolved" || game.result == "replay_required");
    }
    assert(swamp.replay_failures() == 0 && swamp.decisions() > 0);
}

} // namespace

int main() {
    test_league_and_replay();
    test_baseline_match();
    std::cout << "kotodama_swamp_match_test ok\n";
    return 0;
}
