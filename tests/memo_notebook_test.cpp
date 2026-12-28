#include "kadoka/memo/memo_notebook.hpp"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::memo;

/*
{
  "責務": { "check": "条件が偽なら失敗を通知する" },
  "引数": { "condition": "条件", "message": "失敗の説明" },
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "throws": "処理が例外を投げるかを返す" },
  "引数": { "action": "処理" },
  "戻り値": { "thrown": "投げれば true" }
}
*/
template <class Action> bool throws(Action action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_keys_and_restore": "粗い鍵の衝突、履歴の鍵、replay と snapshot の照合を検査する" }
}
*/
void test_keys_and_restore() {
    const auto a = replay_moves("", {"7g7f", "3c3d", "2g2f"});
    const auto b = replay_moves("", {"2g2f", "3c3d", "7g7f"});
    check(a.positions.back().to_sfen() == b.positions.back().to_sfen(), "transposition position");
    check(a.exact_history_key != b.exact_history_key, "history must separate transpositions");
    // 歩を1つ突いた違いは粗い鍵では区別しない（衝突）
    const auto c = replay_moves("", {"7g7f"});
    const auto d = replay_moves("", {"6g6f"});
    check(make_cell_key(c.positions.back()) == make_cell_key(d.positions.back()), "coarse collision");
    check(c.exact_history_key != d.exact_history_key, "exact keys differ on collision");
    check(throws([] { (void)replay_moves("", {"7g7e"}); }), "illegal move must be rejected");

    CellRecord record;
    record.moves_usi = {"7g7f", "3c3d"};
    const auto r = replay_moves("", record.moves_usi);
    record.exact_history_key = r.exact_history_key;
    record.snapshot_sfen = r.positions.back().to_sfen();
    check(restore_record(record).positions.size() == 3, "restore");
    record.snapshot_sfen = c.positions.back().to_sfen();
    check(throws([&] { (void)restore_record(record); }), "snapshot mismatch must be detected");
}

/*
{
  "責務": { "make_record": "archive の検査用の記録を作る" },
  "引数": { "key": "cell", "moves": "経路", "outcome": "結果" },
  "戻り値": { "record": "記録" }
}
*/
CellRecord make_record(const std::string& key, std::vector<std::string> moves, Outcome outcome = Outcome::unknown) {
    CellRecord record;
    record.coarse_key = key;
    for (const auto& move : moves) {
        record.exact_history_key += move + " ";
    }
    record.moves_usi = std::move(moves);
    record.outcome = outcome;
    return record;
}

/*
{
  "責務": { "test_archive": "重複、Pareto 置換、代表と cell の上限、保存の往復を検査する" }
}
*/
void test_archive() {
    MemoArchive branches{{3, 4}};
    check(branches.add(make_record("x", {"a", "b"}, Outcome::win)), "short branch");
    check(branches.add(make_record("x", {"h", "i", "j"})), "longer path on another branch is kept");
    MemoArchive archive{{3, 2}};
    check(archive.add(make_record("root", {})), "root");
    check(archive.add(make_record("x", {"a", "b", "c"})), "first");
    check(!archive.add(make_record("x", {"a", "b", "c"})), "duplicate");
    check(archive.add(make_record("x", {"a", "b"}, Outcome::win)), "dominating");
    check(archive.find("x")->representatives.size() == 1, "dominated removed");
    check(!archive.add(make_record("x", {"a", "b", "d"})), "dominated rejected");
    check(archive.add(make_record("x", {"e", "f"}, Outcome::win)), "second representative");
    archive.add(make_record("x", {"a", "g"}, Outcome::win));
    check(archive.find("x")->representatives.size() == 2, "representative limit");
    archive.add(make_record("y", {"y"}));
    archive.add(make_record("z", {"z"}));
    check(archive.cells().size() == 3 && archive.evicted_cells() == 1, "cell limit");
    check(archive.cells().count("root") == 1, "root is never evicted");
    const std::string bytes = archive.serialize();
    check(MemoArchive::deserialize(bytes).serialize() == bytes, "archive round trip");
    check(throws([&] { (void)MemoArchive::deserialize(bytes.substr(0, bytes.size() - 3)); }), "truncated");
}

/*
{
  "責務": { "test_runner_and_checkpoint": "同じ seed の再現、checkpoint からの再開、外部 seed の分離を検査する" },
  "引数": { "directory": "一時ディレクトリ" }
}
*/
void test_runner_and_checkpoint(const std::filesystem::path& directory) {
    RunnerConfig config;
    config.seed = 7;
    GreedyOpponent opponent;
    MemoRunner first{config, &opponent};
    MemoRunner second{config, &opponent};
    first.run(120);
    second.run(120);
    check(first.stats().env_steps == 120, "budget is exact");
    check(first.archive().serialize() == second.archive().serialize(), "same seed reproduces");
    check(first.stats().restore_attempts > 0 && first.stats().restore_attempts == first.stats().restore_successes,
          "returns are verified");

    const auto path = directory / "memo.ckpt";
    first.save_checkpoint(path, "policy");
    MemoRunner resumed{config, &opponent};
    check(resumed.load_checkpoint(path) == "policy", "policy bytes");
    first.run(80);
    resumed.run(80);
    check(first.archive().serialize() == resumed.archive().serialize(), "resume equals straight run");
    RunnerConfig other = config;
    other.seed = 8;
    MemoRunner mismatch{other};
    check(throws([&] { (void)mismatch.load_checkpoint(path); }), "config mismatch");

    MemoRunner seeded{config};
    check(seeded.add_seed({"7g7f", "3c3d"}, "external:test:g1") > 0, "seed added");
    check(MemoPolicy::clone_from(seeded.archive()).size() == 0, "external seed excluded by default");
    check(MemoPolicy::clone_from(seeded.archive(), true).size() > 0, "external seed recipe");
}

/*
{
  "責務": { "test_robustness_and_policy": "相手の応手による到達の失敗、相手依存の分類、方策の蒸留と対局を検査する" }
}
*/
void test_robustness_and_policy() {
    RunnerConfig config;
    config.seed = 3;
    MemoRunner runner{config};
    check(runner.add_seed({"7g7f", "3c3d", "8h2b+"}, "external:test:g1") > 0, "seed");
    CellRecord target;
    target.moves_usi = {"7g7f", "3c3d", "8h2b+"};
    const auto replay = replay_moves("", target.moves_usi);
    target.exact_history_key = replay.exact_history_key;
    target.snapshot_sfen = replay.positions.back().to_sfen();
    RandomOpponent random;
    const auto report = measure_reach(target, random, 40, 1);
    check(report.trials == 40 && report.successes < report.trials, "opponent replies can break the return");
    check(report.deviated > 0 && report.wilson_low <= report.wilson_high, "deviation and interval");

    runner.run(40);
    GreedyOpponent greedy;
    const auto totals = robustify(runner.archive(), {&random, &greedy}, 4, 1);
    check(totals.size() == 2, "per opponent totals");
    for (const auto& [key, cell] : runner.archive().cells()) {
        for (const auto& record : cell.representatives) {
            check(record.reach_class != ReachClass::untested, "all records classified");
        }
    }
    check(throws([&] { (void)robustify(runner.archive(), {}, 1, 1); }), "no opponent");

    MemoPolicy policy = MemoPolicy::clone_from(runner.archive(), true);
    check(MemoPolicy::deserialize(policy.serialize()).serialize() == policy.serialize(), "policy round trip");
    policy.finetune(random, 2, 1, 40);
    const auto tally = play_match(policy, random, 4, 1, 40);
    check(tally.games == 4 && tally.wins + tally.losses + tally.draws == 4, "match tally");
}

/*
{
  "責務": { "test_ablation": "全構成が同じ探索予算で指標を出すことを検査する" }
}
*/
void test_ablation() {
    RunnerConfig config;
    GreedyOpponent opponent;
    const auto rows = run_ablation(config, 64, opponent, 2, 2);
    check(rows.size() == 6, "six variants");
    for (const auto& row : rows) {
        check(row.exploration_steps == 64 && row.evaluation_games == 2 && row.cells > 1 && row.bytes > 0,
              std::string(variant_name(row.variant)));
    }
}

/*
{
  "責務": { "test_delivery": "USI、リーグ登録、model manifest、昇格と rollback を検査する" }
}
*/
void test_delivery() {
    std::istringstream in("usi\nisready\nposition startpos moves 7g7f\ngo\nposition startpos moves 1a1a\ngo\nquit\n");
    std::ostringstream out;
    std::ostringstream error;
    run_usi(in, out, error);
    check(out.str().find("usiok") != std::string::npos && out.str().find("bestmove ") != std::string::npos,
          "usi replies");
    check(!error.str().empty(), "illegal position is reported");

    kadoka::best::ParticipantRegistry registry;
    const auto id = register_memo_participant(registry, "1", RunnerConfig{});
    check(registry.find(id) != nullptr, "registered");

    const auto manifest = make_model_manifest("0.1.0", std::string(64, 'a'), "Apache-2.0", "local-training");
    check(kadoka::model_registry::manifest_from_json(kadoka::model_registry::manifest_to_json(manifest)).model_id ==
              manifest.model_id,
          "manifest round trip");

    ChampionSlot slot{{"dareka-no-memo.g1", "1"}};
    kadoka::best::GateInput input;
    input.champion.model = slot.current();
    input.champion.games = 10;
    input.champion.draws = 10;
    input.candidate.model = {"dareka-no-memo.g2", "2"};
    input.candidate.games = 10;
    input.candidate.wins = 10;
    input.candidate.rating = 1700.0;
    input.thresholds.min_games_champion = 10;
    input.thresholds.min_games_candidate = 10;
    input.policy.require_safety_metrics = false;
    check(!slot.rollback(), "nothing to roll back");
    check(slot.apply(input) == kadoka::best::GateDecisionKind::promote, "promote");
    check(slot.current().version == "2" && slot.history().entries().size() == 1, "promoted");
    check(throws([&] { (void)slot.apply(input); }), "stale champion rejected");
    check(slot.rollback() && slot.current().version == "1", "rollback");
}

} // namespace

/*
{
  "責務": { "main": "誰かのメモ帳の検査をまとめて実行する" },
  "戻り値": { "code": "すべて通れば0" }
}
*/
int main() {
    const auto directory = std::filesystem::current_path() / "memo_notebook_test_tmp";
    try {
        std::filesystem::remove_all(directory);
        std::filesystem::create_directories(directory);
        test_keys_and_restore();
        test_archive();
        test_runner_and_checkpoint(directory);
        test_robustness_and_policy();
        test_ablation();
        test_delivery();
        std::filesystem::remove_all(directory);
    } catch (const std::exception& error) {
        std::cerr << "memo_notebook_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "memo_notebook_test: ok\n";
    return 0;
}
