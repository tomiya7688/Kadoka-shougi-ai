#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/flat_monte_carlo/flat_monte_carlo.hpp"
#include "kadoka/flat_monte_carlo/flat_monte_carlo_league.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::flat_monte_carlo;

namespace {

// {
//   責務: [AlphaBetaBaseline: 同系統の標準評価器（固定の駒価値）で αβ 探索する比較用 Engine],
//   フィールド: [searcher_: 固定評価の αβ 探索器] [max_depth_: 探索の深さ上限（比較用の固定値）]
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
    //   処理: [制限の node_limit と time_limit を αβ の上限へ写す],
    //   引数: [position: 探索する局面] [limits: 探索の上限],
    //   戻り値: [result: 最善手・評価値・ノード数]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const kadoka::alpha_beta::AlphaBetaSearch searcher(evaluator);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = 2;
        options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : 100000;
        if (limits.time_limit) {
            options.time_limit_ms = limits.time_limit->count();
        }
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
//   責務: [make_baseline_participant: 比較用 αβ 基準の Registry 個体を作る（Flat Monte Carlo とは別の ID）],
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
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [short_limits: 試験用の短い対局上限を作る],
//   戻り値: [limits: 両者 node 上限 6、最大 12 手]
// }
runtime::MatchLimits short_limits() {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    return limits;
}

// {
//   責務: [test_registry_registration: Registry への登録、ID の安定、重複登録の拒否を確かめる],
//   処理: [1: 登録して ID を検索 2: 同じ設定の ID が一致する 3: 設定を変えると ID が変わる 4: 同じ設定の再登録が例外]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_flat_monte_carlo_participant(registry);
    assert(registered.family == "pure_flat_monte_carlo");
    assert(registered.model_id == "pure_flat_monte_carlo");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_flat_monte_carlo_participant().id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());

    FlatMonteCarloConfig other;
    other.trials = 512;
    const kadoka::best::Participant different = make_flat_monte_carlo_participant(other);
    assert(different.search_config_hash != registered.search_config_hash);
    assert(!(different.id == registered.id));

    expect_throws([&] { (void)register_flat_monte_carlo_participant(registry); });
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる],
//   処理: [1: seed の違う 2 個体を登録 2: 往復 2 局を短い上限で対局 3: ログと不正手 0 を確かめる 4: 個体が 1 件なら拒否する]
// }
void test_league_harness() {
    FlatMonteCarloConfig first_config;
    first_config.rollout_cap = 20;
    FlatMonteCarloConfig second_config = first_config;
    second_config.seed = 7;
    FlatMonteCarloEngine first(first_config);
    FlatMonteCarloEngine second(second_config);
    const std::vector<LeagueEntrant> entrants{{make_flat_monte_carlo_participant(first_config), &first},
                                              {make_flat_monte_carlo_participant(second_config), &second}};
    const LeagueRun run =
        run_flat_monte_carlo_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_flat_monte_carlo") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws(
        [&] { (void)run_flat_monte_carlo_league({entrants.front()}, {}, short_limits(), Position::startpos()); });
}

// {
//   責務: [test_fixed_seed_league_reproducible: 固定 seed の対局は同じ結果と手数になることを確かめる],
//   処理: [1: 同じ設定で同じ計画を 2 回対局する 2: 結果・手数・不正手が一致することを確かめる]
// }
void test_fixed_seed_league_reproducible() {
    FlatMonteCarloConfig config;
    config.rollout_cap = 20;
    FlatMonteCarloConfig second_config = config;
    second_config.seed = 7;
    FlatMonteCarloEngine first(config);
    FlatMonteCarloEngine second(second_config);
    const std::vector<LeagueEntrant> entrants{{make_flat_monte_carlo_participant(config), &first},
                                              {make_flat_monte_carlo_participant(second_config), &second}};
    const LeagueRun a =
        run_flat_monte_carlo_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    const LeagueRun b =
        run_flat_monte_carlo_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(a.games.size() == b.games.size());
    for (std::size_t index = 0; index < a.games.size(); ++index) {
        assert(a.games[index].result == b.games[index].result);
        assert(a.games[index].plies == b.games[index].plies);
        assert(a.games[index].black_illegal == b.games[index].black_illegal);
        assert(a.games[index].white_illegal == b.games[index].white_illegal);
    }
}

// {
//   責務: [test_baseline_match: 同じ予算の固定評価 αβ 基準と対局し、両者の合法性と対局の完了を記録する],
//   処理: [1: 2 個体（Flat Monte Carlo と αβ 基準）で往復 2 局 2: 不正手 0 と手数を確かめる 3: 結果名が既知の名前であることを確かめる]
// }
void test_baseline_match() {
    FlatMonteCarloConfig config;
    config.rollout_cap = 20;
    FlatMonteCarloEngine flat(config);
    AlphaBetaBaseline baseline;
    const std::vector<LeagueEntrant> entrants{{make_flat_monte_carlo_participant(config), &flat},
                                              {make_baseline_participant(), &baseline}};
    const LeagueRun run =
        run_flat_monte_carlo_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
        assert(game.result == "black_win" || game.result == "white_win" || game.result == "draw" ||
               game.result == "unresolved" || game.result == "replay_required");
    }
}

} // namespace

int main() {
    test_registry_registration();
    test_league_harness();
    test_fixed_seed_league_reproducible();
    test_baseline_match();
    return 0;
}
