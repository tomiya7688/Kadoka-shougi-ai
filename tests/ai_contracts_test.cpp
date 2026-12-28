#include "kadoka/ai_contracts/candidate_selector.hpp"
#include "kadoka/ai_contracts/context_lifecycle.hpp"
#include "kadoka/ai_contracts/league_db_snapshot.hpp"
#include "kadoka/ai_contracts/search_evidence.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/pure_best_first/core_engine.hpp"
#include "kadoka/pure_cma_es/cma_engine.hpp"
#include "kadoka/representative_ai/representative_engines.hpp"
#include "kadoka/rom/rom_engine.hpp"
#include "kadoka/specialty/flow_state.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka;
using namespace kadoka::ai_contracts;

namespace {

int failures = 0;

// {"責務": "check: 条件が偽なら失敗を記録する", "引数": {"ok": "条件", "what": "内容"}}
void check(bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

// {"責務": "throws: 指定の例外が出るかを返す", "引数": {"body": "実行する処理"}, "戻り値": "出れば true"}
template <class Error, class Body> bool throws(Body body) {
    try {
        body();
    } catch (const Error&) {
        return true;
    }
    return false;
}

// {"責務": "IndexEvaluation: 呼ばれた順を点にし、回数を数える評価"}
struct IndexEvaluation final : EvaluationProvider {
    int calls = 0;
    // {"責務": "evaluate: 呼び出し順を返す", "戻り値": "順番"}
    double evaluate(const shogi::Position&, const shogi::Move&) override {
        return ++calls;
    }
};

// {"責務": "CountProfile: 対局数を保存する試験用 Profile"}
struct CountProfile final : PersistentProfile {
    int games = 0;
    // {"責務": "load: 対局数を読む", "引数": {"store": "保存先"}}
    void load(const PersistentStore& store) override {
        games = std::stoi(store.load("games").value_or("0"));
    }
    // {"責務": "on_game_end: 対局数を増やす"}
    void on_game_end(GameOutcome) override {
        ++games;
    }
    // {"責務": "save: 対局数を書く", "引数": {"store": "保存先"}}
    void save(PersistentStore& store) const override {
        store.save("games", std::to_string(games));
    }
};

// {"責務": "test_selector: 上限内だけ評価することを確かめる"}
void test_selector() {
    const auto start = shogi::Position::startpos();
    ScoredSelectorAdapter selector{std::make_unique<move_selector::ArgmaxSelector>()};
    IndexEvaluation evaluation;
    std::mt19937_64 rng{1};
    const auto picked = selector.select(start, LegalMoveProvider{}, evaluation, rng, {3});
    const auto moves = shogi::generate_legal_moves(start);
    check(evaluation.calls == 3 && picked.evaluations == 3, "limit evaluations");
    check(picked.move && shogi::move_to_usi(*picked.move) == shogi::move_to_usi(moves[2]), "argmax of limited");
    check(
        throws<std::invalid_argument>([&] { (void)selector.select(start, LegalMoveProvider{}, evaluation, rng, {0}); }),
        "zero limit");
}

// {"責務": "test_lifecycle: Episode は局ごとに初期化し Profile は局をまたぐことを確かめる"}
void test_lifecycle() {
    specialty::FlowStateV0 episode;
    CountProfile profile;
    InMemoryPersistentStore store;
    ContextLifecycle lifecycle{episode, &profile, &store};
    check(throws<std::logic_error>([&] { (void)lifecycle.begin_turn(); }), "turn outside game");
    for (int game = 0; game < 2; ++game) {
        lifecycle.begin_game(shogi::Position::startpos());
        check(episode.ply == 0, "episode reset");
        lifecycle.commit(lifecycle.begin_turn().legal_moves.front());
        check(episode.ply == 1, "episode commit");
        check(throws<std::invalid_argument>([&] { lifecycle.commit(shogi::Move{}); }), "illegal commit");
        lifecycle.end_game(GameOutcome::Draw);
    }
    check(store.load("games") == "2", "profile persists");
}

// {"責務": "test_evidence: αβ の結果の写像を確かめる"}
void test_evidence() {
    const alpha_beta::MaterialEvaluator material;
    const auto result = alpha_beta::AlphaBetaSearch{material}.search(shogi::Position::startpos(), {.max_depth = 2});
    const auto evidence = evidence_from(result, 2);
    check(evidence.complete && evidence.depth == 2 && evidence.pv.size() == 1 && !evidence.uncertainty, "evidence");
    check(!evidence_from(result, 3).complete, "incomplete evidence");
}

// {"責務": "test_snapshot_and_classes: 集計の除外・cutoff・決定性と、各分類の代表 AI が同じ Engine I/F で合法手を返すことを確かめる"}
void test_snapshot_and_classes() {
    const auto start = shogi::Position::startpos();
    const std::string sfen = start.to_sfen();
    const std::vector<LeagueGame> games{
        {"01", 10, "std", sfen, {"7g7f"}, LeagueGameResult::BlackWin},
        {"02", 20, "std", sfen, {"2g2f"}, LeagueGameResult::WhiteWin},
        {"03", 30, "std", sfen, {"2g2f"}, LeagueGameResult::Draw},
        {"04", 40, "std", sfen, {"9i9a"}, LeagueGameResult::Draw},
        {"05", 999, "std", sfen, {"7g7f"}, LeagueGameResult::Draw},
        {"06", 10, "other", sfen, {"7g7f"}, LeagueGameResult::Draw},
    };
    const auto snapshot = std::make_shared<const LeagueDBSnapshot>(LeagueDBSnapshot::build(games, {"std", 100}));
    check(snapshot->game_count() == 3 && snapshot->rejected_count() == 1, "eligible games");
    check(snapshot->max_game_id() == "03" && snapshot->max_timestamp_ms() == 30, "cutoff");
    const auto* stats = snapshot->find(start);
    check(stats != nullptr && stats->moves.at("2g2f").count == 2 && stats->moves.at("2g2f").losses == 1 &&
              stats->moves.at("7g7f").wins == 1,
          "stats");
    const std::vector<LeagueGame> reversed{games.rbegin(), games.rend()};
    check(LeagueDBSnapshot::build(reversed, {"std", 100}).identity() == snapshot->identity(), "order independent");

    std::vector<std::unique_ptr<shogi::Engine>> engines;
    engines.push_back(std::make_unique<rom::RomEngine>(std::make_unique<pure_best_first::PureBestFirstSearchEngine>(),
                                                       rom::RomConfig{}));
    engines.push_back(std::make_unique<representative_ai::FlowEpisodeEngine>());
    engines.push_back(std::make_unique<pure_best_first::PureBestFirstSearchEngine>());
    engines.push_back(
        std::make_unique<pure_cma_es::PureCmaEsEngine>(std::vector<double>(pure_cma_es::kFeatureCount, 1.0)));
    engines.push_back(std::make_unique<representative_ai::LeagueFrequencyEngine>(
        snapshot, std::make_unique<representative_ai::FlowEpisodeEngine>()));
    shogi::SearchLimits limits;
    limits.depth_limit = 1;
    limits.node_limit = 200;
    for (const auto& engine : engines) {
        const auto result = engine->search(start, limits);
        check(shogi::move_from_usi(start, shogi::move_to_usi(result.best_move)).has_value(), engine->name().c_str());
    }
    check(shogi::move_to_usi(engines.back()->search(start, limits).best_move) == "2g2f", "most frequent move");

    const auto next = start.after_move(*shogi::move_from_usi(start, "7g7f"));
    const std::vector<shogi::Position> history{start, next};
    const auto replayed = engines[1]->search(shogi::SearchRequest{next, limits, {history}});
    check(shogi::move_from_usi(next, shogi::move_to_usi(replayed.best_move)).has_value(), "history replay");
    const std::vector<shogi::Position> broken{next, start};
    check(
        throws<std::invalid_argument>([&] { (void)engines[1]->search(shogi::SearchRequest{start, limits, {broken}}); }),
        "broken history");
}

} // namespace

// {"責務": "main: 全試験を実行する", "戻り値": "失敗があれば1"}
int main() {
    test_selector();
    test_lifecycle();
    test_evidence();
    test_snapshot_and_classes();
    return failures == 0 ? 0 : 1;
}
