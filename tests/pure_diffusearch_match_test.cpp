#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/diffusearch/diffusearch_engine.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::diffusearch;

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
//   責務: [make_model: 試験用の小さな未学習モデルを作る],
//   引数: [seed: 重みの seed],
//   戻り値: [model: s-asa・horizon 2 のモデル]
// }
std::shared_ptr<const DiffusionModel> make_model(std::uint64_t seed) {
    DiffusionModelConfig config;
    config.layout = FutureLayout{SequenceVariant::StateAction, 2};
    config.hidden = 8;
    config.seed = seed;
    return std::make_shared<const DiffusionModel>(config);
}

// {
//   責務: [test_registry_registration: Registry への登録、ID の安定、重みと設定による ID の変化、重複登録の拒否を確かめる]
// }
void test_registry_registration() {
    const std::shared_ptr<const DiffusionModel> model = make_model(1);
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_diffusearch_participant(registry, *model);
    assert(registered.family == "dare_mo_shiranai_sekai" && registered.model_id == "dare_mo_shiranai_sekai");
    assert(registered.id.value.rfind("sha256:", 0) == 0 && registry.find(registered.id) != nullptr);
    assert(make_diffusearch_participant(*model).id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());
    InferenceConfig other;
    other.passes = 7;
    assert(!(make_diffusearch_participant(*model, other).id == registered.id));
    assert(!(make_diffusearch_participant(*make_model(2)).id == registered.id));
    expect_throws([&] { (void)register_diffusearch_participant(registry, *model); });
    expect_throws([] { DiffuSearchEngine engine(nullptr); });
}

// {
//   責務: [test_engine_contract: Engine が履歴つきで合法手を返し、取消・上限・終局を扱うことを確かめる]
// }
void test_engine_contract() {
    DiffuSearchEngine engine(make_model(1));
    assert(engine.name() == "dare_mo_shiranai_sekai" && engine.history_aware());
    const Position root = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 6;
    const SearchResult result = engine.search(root, limits);
    const std::vector<Move> legal = generate_legal_moves(root);
    bool found = false;
    for (const Move& move : legal) {
        found = found || (move.from == result.best_move.from && move.to == result.best_move.to &&
                          move.drop_piece == result.best_move.drop_piece && move.promote == result.best_move.promote);
    }
    assert(found && result.info.find("stop=completed") != std::string::npos && result.nodes == 4);
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(root, limits);
    assert(cancelled.info.find("stop=cancel") != std::string::npos && cancelled.nodes == 0);
    engine.clear_cancel();
    assert(!engine.cancel_requested());
    const Position mate = Position::from_sfen("k8/GG7/9/9/9/9/9/9/K8 w - 1");
    assert(engine.search(mate, limits).info.find("stop=") != std::string::npos);
}

// {
//   責務: [test_league_and_baseline: 2 個体の往復対局と αβ 基準との対局で不正手が 0 であり、固定 seed で再現することを確かめる]
// }
void test_league_and_baseline() {
    const std::shared_ptr<const DiffusionModel> first_model = make_model(1);
    const std::shared_ptr<const DiffusionModel> second_model = make_model(9);
    DiffuSearchEngine first(first_model);
    DiffuSearchEngine second(second_model);
    AlphaBetaBaseline baseline;
    const std::vector<LeagueEntrant> pair{{make_diffusearch_participant(*first_model), &first},
                                          {make_diffusearch_participant(*second_model), &second}};
    const LeagueRun run =
        run_diffusearch_league(pair, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    const LeagueRun again =
        run_diffusearch_league(pair, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2 && again.games.size() == 2);
    assert(run.registry_text.find("dare_mo_shiranai_sekai") != std::string::npos);
    for (std::size_t index = 0; index < run.games.size(); ++index) {
        assert(run.games[index].black_illegal == 0 && run.games[index].white_illegal == 0 &&
               run.games[index].plies > 0);
        assert(run.games[index].result == again.games[index].result &&
               run.games[index].plies == again.games[index].plies);
    }
    const std::vector<LeagueEntrant> versus{{make_diffusearch_participant(*first_model), &first},
                                            {make_baseline_participant(), &baseline}};
    const LeagueRun against =
        run_diffusearch_league(versus, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(against.games.size() == 2);
    for (const LeagueGameLog& game : against.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0 && game.plies > 0);
    }
    expect_throws([&] { (void)run_diffusearch_league({pair.front()}, {}, short_limits(), Position::startpos()); });
}

} // namespace

int main() {
    test_registry_registration();
    test_engine_contract();
    test_league_and_baseline();
    return 0;
}
