#include "kadoka/human_policy/engine.hpp"
#include "kadoka/human_policy/fetcher.hpp"
#include "kadoka/human_policy/policy.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace {

using namespace kadoka::human_policy;
using kadoka::dataset::SplitName;
using std::chrono::milliseconds;

static_assert(!std::is_default_constructible_v<FilteredGames>, "抽出を飛ばして作れない");

// { "責務": "条件が偽なら失敗理由を例外にする", "引数": { "condition": "期待条件", "message": "理由" } }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// { "責務": "指定の例外が出ることを確かめる", "引数": { "action": "処理", "message": "理由" } }
template <typename Exception, typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// { "責務": "台本どおりに応答する偽の取得元", "フィールド": { "responses": "順に返す応答", "cursors": "受けたカーソル" } }
struct ScriptedTransport final : FetchTransport {
    std::deque<FetchResponse> responses;
    std::vector<std::string> cursors;

    // { "責務": "次の応答を返す", "引数": { "cursor": "カーソル" }, "戻り値": "台本の応答" }
    FetchResponse get(const std::string& cursor) override {
        cursors.push_back(cursor);
        require(!responses.empty(), "unexpected request");
        auto response = responses.front();
        responses.pop_front();
        return response;
    }
};

// { "責務": "版 v1 の成功応答を作る", "引数": { "ids": "棋譜ID", "next": "次のカーソル", "end": "終端" }, "戻り値": "応答" }
FetchResponse page(const std::vector<std::string>& ids, const std::string& next, const bool end) {
    FetchResponse response;
    response.status = 200;
    response.policy_version = "v1";
    for (const auto& id : ids)
        response.records.push_back({id, "body-" + id});
    response.next_cursor = next;
    response.end = end;
    return response;
}

// { "責務": "間隔・backoff・Retry-After・再開・重複排除・停止条件を検証する" }
void test_fetcher() {
    const auto directory = std::filesystem::current_path() / "human_policy_fetch_test";
    std::filesystem::remove_all(directory);
    const FileFetchStore store(directory);
    std::vector<milliseconds> waits;
    const auto sleep = [&waits](const milliseconds wait) { waits.push_back(wait); };
    const auto running = [] { return false; };
    FetcherConfig config;
    ScriptedTransport transport;
    expect_throw<std::invalid_argument>([&] { run_fetch(transport, store, config, 1, sleep, running); },
                                        "unconfirmed terms must not fetch");
    config.terms_confirmed = true;
    config.policy_version = "v1";

    FetchResponse busy;
    busy.status = 429;
    busy.retry_after = milliseconds{7200000};
    FetchResponse broken;
    broken.status = 503;
    transport.responses = {busy, broken, page({"a", "b"}, "c1", false)};
    auto summary = run_fetch(transport, store, config, 1, sleep, running);
    require(summary.stop == FetchStop::page_limit && summary.stored == 2 && summary.requests == 3, "first page");
    require(waits.size() == 3 && waits[0] >= config.min_interval && waits[1] >= busy.retry_after.value() &&
                waits[2] >= config.initial_backoff * 2,
            "interval, Retry-After and exponential backoff");

    transport.responses = {page({"b", "c"}, "c2", true)};
    summary = run_fetch(transport, store, config, 5, sleep, running);
    require(transport.cursors.back() == "c1" && summary.stored == 1 && summary.duplicates == 1 &&
                summary.stop == FetchStop::end_of_data,
            "resume and dedupe");
    require(store.load().seen_ids.size() == 3, "checkpoint");

    auto changed = page({"d"}, "c3", false);
    changed.policy_version = "v2";
    transport.responses = {changed};
    summary = run_fetch(transport, store, config, 5, sleep, running);
    require(summary.stop == FetchStop::policy_changed && store.load().seen_ids.size() == 3, "policy change stops");

    FetchResponse forbidden;
    forbidden.status = 403;
    transport.responses = {forbidden};
    require(run_fetch(transport, store, config, 5, sleep, running).stop == FetchStop::request_rejected, "403");
    config.max_attempts = 2;
    transport.responses = {broken, broken};
    require(run_fetch(transport, store, config, 5, sleep, running).stop == FetchStop::retries_exhausted, "retries");
    transport.responses = {page({}, "c2", false)};
    require(run_fetch(transport, store, config, 5, sleep, running).stop == FetchStop::stalled, "stalled");
    summary = run_fetch(transport, store, config, 5, sleep, [] { return true; });
    require(summary.stop == FetchStop::kill_switch && summary.requests == 0, "kill switch");

    std::ofstream(directory / "checkpoint") << "broken";
    expect_throw<std::runtime_error>([&store] { static_cast<void>(store.load()); }, "corrupted checkpoint");
    std::filesystem::remove_all(directory);
}

// { "責務": "合成の棋譜を1局作る", "引数": { "id": "番号", "rating": "両者の Rating", "first": "初手" }, "戻り値": "棋譜" }
HumanGame make_game(const std::size_t id, const double rating, const std::string& first) {
    HumanGame game;
    game.source = "fixture";
    game.game_id_hash = "g" + std::to_string(id);
    game.strength_sente = rating;
    game.strength_gote = rating;
    game.strength_system = "fixture-rating";
    game.moves = {first, "3c3d"};
    game.human_verified = true;
    game.sente_player_hash = "p" + std::to_string(id) + "s";
    game.gote_player_hash = "p" + std::to_string(id) + "g";
    return game;
}

// {
//   "責務": "対局用 Engine の着手・投了・再現性・競技個体の登録・先後を入れ替えた固定条件の対局を検証する",
//   "引数": { "low": "Lv1 の方策", "high": "Lv4 の方策" }
// }
void test_engine(const HumanPolicy& low, const HumanPolicy& high) {
    namespace shogi = kadoka::shogi;
    const auto start = shogi::Position::startpos();
    const auto usi = [](const shogi::Move& move) { return shogi::move_to_usi(move); };

    const auto moves = shogi::generate_legal_moves(start);
    const auto probabilities = low.probabilities(start);
    const auto best =
        static_cast<std::size_t>(std::max_element(probabilities.begin(), probabilities.end()) - probabilities.begin());
    HumanPolicyEngine argmax(low, {MoveChoice::argmax});
    require(argmax.name() == "shougi_man_lv1", "engine name");
    require(usi(argmax.search(start, {}).best_move) == usi(moves[best]), "argmax plays the most likely move");
    HumanPolicyEngine top_one(low, {MoveChoice::top_k, 1.0, 1, 9});
    require(usi(top_one.search(start, {}).best_move) == usi(moves[best]), "top-1 equals argmax");

    HumanPolicyEngine first(low, {MoveChoice::temperature, 1.0, 5, 7});
    HumanPolicyEngine second(low, {MoveChoice::temperature, 1.0, 5, 7});
    for (int i = 0; i < 20; ++i)
        require(usi(first.search(start, {}).best_move) == usi(second.search(start, {}).best_move), "seeded sampling");

    // 後手番で詰んでいる局面は投了を返す。
    const auto mated = shogi::Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    require(argmax.search(mated, {}).action == shogi::EngineAction::Resign, "no legal move resigns");

    expect_throw<std::invalid_argument>([&low] { HumanPolicyEngine engine(low, {MoveChoice::temperature, 0.0}); },
                                        "zero temperature");
    expect_throw<std::invalid_argument>([&low] { HumanPolicyEngine engine(low, {MoveChoice::top_k, 1.0, 0}); },
                                        "zero k");

    kadoka::best::ParticipantRegistry registry;
    const auto participant = make_human_policy_participant(low, {});
    registry.register_participant(participant);
    registry.register_participant(make_human_policy_participant(high, {}));
    registry.register_participant(make_human_policy_participant(low, {MoveChoice::argmax}));
    require(registry.participants().size() == 3, "participants");
    require(make_human_policy_participant(low, {}).id == participant.id, "reproducible id");
    require(make_human_policy_participant(low, {MoveChoice::argmax, 2.0, 3, 4}).id ==
                make_human_policy_participant(low, {MoveChoice::argmax}).id,
            "unused settings do not change the id");

    shogi::runtime::MatchLimits limits;
    limits.max_plies = 16;
    for (const bool swapped : {false, true}) {
        HumanPolicyEngine black(swapped ? high : low, {});
        HumanPolicyEngine white(swapped ? low : high, {});
        const auto played = shogi::runtime::run_headless_match(black, white, start, limits);
        require(played.black_illegal_outputs == 0 && played.white_illegal_outputs == 0 &&
                    !played.accepted_moves.empty(),
                "legal game on both colors");
    }
}

// { "責務": "抽出・分布・境界案・分割・学習・評価・表示・登録を通しで検証する（合成データ）" }
void test_pipeline() {
    const std::vector<std::string> openings{"7g7f", "2g2f", "5g5f", "9g9f"};
    std::vector<HumanGame> games;
    for (std::size_t i = 0; i < 200; ++i)
        games.push_back(make_game(i, 1000.0 + 500.0 * static_cast<double>(i % 4), openings[i % 4]));

    auto bot = make_game(1000, 1000.0, "7g7f");
    bot.human_verified = false;
    auto engine = make_game(1001, 1000.0, "7g7f");
    engine.source = "floodgate";
    auto illegal = make_game(1002, 1000.0, "7g7e");
    auto anonymous = make_game(1003, 1000.0, "7g7f");
    anonymous.gote_player_hash.clear();
    auto empty = make_game(1004, 1000.0, "7g7f");
    empty.moves.clear();
    auto mixed = games;
    mixed.insert(mixed.end(), {bot, engine, illegal, anonymous, empty, games.front()});
    const auto filtered = filter_human_games(mixed, {"fixture", "floodgate"});
    require(filtered.games().size() == games.size() && filtered.rejected().size() == 6, "human filter");
    require(filter_human_games(games, {}).games().empty(), "no source is allowed by default");

    const auto distribution = summarize_ratings(filtered).at("fixture-rating");
    require(distribution.count == 400 && distribution.min == 1000.0 && distribution.max == 2500.0, "distribution");
    const auto proposal = propose_boundaries(filtered, "fixture-rating", 100);
    require(proposal && proposal->boundaries == std::vector<double>{1500.0, 2000.0, 2500.0}, "quartiles");
    require(!propose_boundaries(filtered, "fixture-rating", 101), "too few games");

    DatasetSpec spec{"fixture-rating", proposal->boundaries, 3, {0.6, 0.2, 0.2}};
    const auto build = build_level_datasets(filtered, spec);
    require(build.cross_split_games > 0 && build.levels[0].level() == 0, "cross split games are dropped");
    require(build.levels[0].version() == build_level_datasets(filtered, spec).levels[0].version(), "stable version");
    require(build.levels[0].version() != build.levels[1].version(), "independent datasets");

    std::vector<HumanPolicy> policies;
    for (const auto& data : build.levels)
        policies.push_back(train_human_policy(data, TrainConfig{}));
    const auto report = evaluate_levels(policies, build, SplitName::test);
    for (std::size_t level = 0; level < kLevelCount; ++level) {
        require(report.own_level_is_best(level) == true, "own level predicts its data best");
        require(*report.policy_distance[level][level] == 0.0, "own distance is zero");
    }

    const auto start = kadoka::shogi::Position::startpos();
    const auto probabilities = policies[0].probabilities(start);
    require(probabilities.size() == kadoka::shogi::generate_legal_moves(start).size(), "legal mask");
    const auto restored = HumanPolicy::deserialize(policies[0].serialize());
    require(restored.probabilities(start) == probabilities, "checkpoint round trip");
    auto truncated = policies[0].serialize();
    truncated.resize(truncated.size() - 4);
    expect_throw<std::invalid_argument>([&truncated] { HumanPolicy::deserialize(truncated); }, "truncated");

    const auto distance = move_distribution_distance(policies[0], build.levels[0], SplitName::test, 1);
    require(distance && *distance < 0.5, "opening distribution");
    const auto view = make_view_json(policies[0], start, "7g7f", report.cells[0][0], 3);
    require(view.find("\"level\":1") != std::string::npos && view.find("\"playing_rating\":null") != std::string::npos,
            "view json");

    SelfEvaluationLog log;
    log.add({0, policies[0].dataset_version(), {"7g7f"}, 1.0});
    log.add({0, policies[0].dataset_version(), {"7g7f"}, 0.0});
    require(log.mean_score(0, policies[0].dataset_version()) == 0.5, "self evaluation");
    require(policies[0].probabilities(start) == probabilities, "self evaluation never changes the policy");

    test_engine(policies[0], policies[3]);

    kadoka::shogi::preset_catalog::PresetCatalog catalog;
    register_human_policy_presets(catalog);
    require(catalog.list().size() == 5 && catalog.find("pure_human_move_policy_lv4_v1") != nullptr, "presets");
}

} // namespace

// { "責務": "全試験を実行する", "戻り値": "成功0、失敗1" }
int main() {
    try {
        test_fetcher();
        test_pipeline();
    } catch (const std::exception& error) {
        std::cerr << "human_policy_pipeline_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "human_policy_pipeline_test passed\n";
    return 0;
}
