#include "kadoka/memo/release.hpp"
#include "kadoka/memo/training.hpp"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

using namespace kadoka;
using namespace kadoka::memo;

/* {"責務": "条件が偽なら試験を失敗させる", "引数": {"condition": "条件", "message": "失敗の説明"}} */
void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "例外が投げられることを確かめる", "引数": {"action": "実行する処理", "message": "失敗の説明"}} */
template <class Action> void require_throws(Action action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {"責務": "履歴の復元・照合・粗い鍵の衝突を確かめる"} */
void test_replay_and_keys() {
    const auto start = shogi::Position::startpos().to_sfen();
    const auto a = replay(start, {"7g7f", "3c3d", "2g2f"});
    const auto b = replay(start, {"2g2f", "3c3d", "7g7f"});
    require(verify_snapshot(a.positions.back().to_sfen(), b), "transposition snapshot");
    require(a.exact_history_key != b.exact_history_key, "exact key keeps history");
    require(make_cell_key(a.positions.back()) == make_cell_key(b.positions.back()), "coarse collision");
    require_throws([&] { (void)replay(start, {"7g7e"}); }, "illegal move rejected");
    const std::vector<std::string> cycle{"2h3h", "8b7b", "3h2h", "7b8b"};
    std::vector<std::string> repeated;
    for (int index = 0; index < 3; ++index)
        repeated.insert(repeated.end(), cycle.begin(), cycle.end());
    (void)replay(start, repeated);
    repeated.push_back("2h3h");
    require_throws([&] { (void)replay(start, repeated); }, "no move after repetition");
}

/* {"責務": "容量上限・Pareto置換・外部seedの分離・保存の往復を確かめる"} */
void test_archive() {
    MemoArchive archive({2, 1});
    const auto start = shogi::Position::startpos().to_sfen();
    const auto make = [&](const std::vector<std::string>& moves, int feature, Source source) {
        const auto replayed = replay(start, moves);
        CellRecord record;
        record.coarse_key.features = {feature};
        record.initial_sfen = start;
        record.exact_history_key = replayed.exact_history_key;
        record.snapshot_sfen = replayed.positions.back().to_sfen();
        record.trajectory = moves;
        record.source = source;
        return record;
    };
    require(archive.insert(make({"7g7f", "3c3d", "2g2f"}, 1, Source::self_generated)), "first");
    require(archive.insert(make({"7g7f"}, 1, Source::self_generated)), "shorter replaces");
    require(!archive.insert(make({"2g2f", "3c3d"}, 1, Source::self_generated)), "dominated");
    require(archive.insert(make({"7g7f"}, 1, Source::external_seed)), "external separated");
    require(archive.cells().size() == 2, "two partitions");
    (void)archive.insert(make({"2g2f"}, 2, Source::self_generated));
    require(archive.cells().size() == 2, "cell limit");
    const auto restored = MemoArchive::deserialize(archive.serialize());
    require(restored.serialize() == archive.serialize(), "round trip");
    require_throws([&] { (void)MemoArchive::deserialize("broken"); }, "broken archive");
}

/* {"責務": "探索の再現性とcheckpointからの再開一致を確かめる"} */
void test_explore_and_checkpoint() {
    ExploreConfig config;
    config.step_budget = 120;
    config.explore_length = 6;
    auto straight = make_explorer_state(config);
    explore(straight, config, random_opponent());
    require(straight.stats.steps == 120 && straight.stats.return_successes > 0, "budget and return");
    require(straight.stats.return_successes == straight.stats.return_attempts, "replay return");
    auto first = make_explorer_state(config);
    explore(first, config, random_opponent(), 5);
    const auto path = std::filesystem::path("memo_notebook_test.checkpoint");
    save_explorer(path, first, config);
    auto resumed = load_explorer(path, config);
    explore(resumed, config, random_opponent());
    require(resumed.archive.serialize() == straight.archive.serialize(), "resume equals uninterrupted");
    auto other = config;
    other.seed = 2;
    require_throws([&] { (void)load_explorer(path, other); }, "config mismatch");
    std::filesystem::remove(path);
}

/* {"責務": "相手分岐の到達測定・方策学習・比較実験を確かめる"} */
void test_robustify_and_ablation() {
    ExploreConfig config;
    config.step_budget = 60;
    config.explore_length = 4;
    auto state = make_explorer_state(config);
    explore(state, config, random_opponent());
    std::mt19937_64 random(7);
    const auto& record = state.archive.cells().begin()->second.front();
    const auto none = measure_reach(record, shogi::Color::Black, {random_opponent()}, 0, random);
    require(none[0].lower == 0.0 && none[0].upper == 1.0, "untried is not unreachable");
    const auto rates = measure_reach(record, shogi::Color::Black, {random_opponent(), material_opponent()}, 3, random);
    require(rates.size() == 2 && rates[0].attempts == 3 && rates[0].successes <= 3, "reach per opponent");
    RobustifyConfig robust;
    robust.trials = 1;
    robust.fine_tune_games = 1;
    robust.max_records = 8;
    const auto policy = robustify(state.archive, shogi::Color::Black, {random_opponent()}, robust, random);
    require(MemoPolicy::deserialize(policy.serialize()).serialize() == policy.serialize(), "policy round trip");
    const auto results = run_ablation(config, robust, random_opponent(), 1, 20);
    require(results.size() == 7, "seven variants");
    for (const auto& result : results)
        require(result.stats.steps == 60 && result.tally.wins + result.tally.losses + result.tally.draws == 1,
                "same budget");
}

/* {"責務": "固定方策のUSI・昇格・rollback・package・リーグ登録を確かめる"} */
void test_release() {
    MemoPolicy policy;
    policy.weights[position_key(shogi::Position::startpos())]["7g7f"] = 1.0;
    MemoEngine engine(policy);
    std::istringstream in("usi\nisready\nposition startpos\ngo\nquit\n");
    std::ostringstream out;
    run_usi(in, out, engine);
    require(out.str().find("bestmove 7g7f") != std::string::npos, "usi policy move");
    const best::ArtifactReference first{"kadoka.memo", "1"};
    ChampionSlot slot(first, {});
    best::GateInput input;
    input.champion = {first, 4, 2, 2, 0, 1500.0, {}};
    input.candidate = {{"kadoka.memo.g2", "2"}, 4, 4, 0, 0, 1600.0, {}};
    input.thresholds.min_games_champion = 4;
    input.thresholds.min_games_candidate = 4;
    input.thresholds.min_score_rate = 0.6;
    require(slot.promote(input, policy) && slot.model().version == "2", "promote");
    require_throws([&] { (void)slot.promote(input, policy); }, "stale champion");
    require(slot.rollback() && slot.model().version == "1" && !slot.rollback(), "rollback");
    const auto manifest = make_package_manifest(first, policy, "Apache-2.0");
    require(model_registry::manifest_from_json(model_registry::manifest_to_json(manifest)).artifact_sha256 ==
                manifest.artifact_sha256,
            "package manifest");
    best::ParticipantRegistry registry;
    registry.register_participant(make_participant(first, policy));
    require(registry.participants().size() == 1, "league registration");
}

} // namespace

/* {"責務": "全試験を実行する", "戻り値": "成功は0、失敗は1"} */
int main() {
    try {
        test_replay_and_keys();
        test_archive();
        test_explore_and_checkpoint();
        test_robustify_and_ablation();
        test_release();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
