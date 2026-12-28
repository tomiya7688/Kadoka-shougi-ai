// 誰かのメモ帳（#441）の局面復元、探索循環、ablation、頑健化、固定方策、容量退避、checkpoint の試験。

#include "kadoka/memo/memo_checkpoint.hpp"
#include "kadoka/memo/memo_explorer.hpp"
#include "kadoka/memo/memo_robust.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::memo;
using kadoka::shogi::Position;

int failures = 0;

/* {"責務": "check: 条件が偽なら失敗を数えて表示する", "引数": {"condition": "条件", "message": "説明"}, "戻り値": "なし", "副作用": "failures を増やす"} */
void check(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", message);
    }
}

/* {"責務": "startSfen: 平手の初期局面の SFEN を返す", "引数": {}, "戻り値": "SFEN", "副作用": "なし"} */
std::string startSfen() {
    return Position::startpos().to_sfen();
}

/* {"責務": "options: 試験用の容量を返す", "引数": {}, "戻り値": "容量の設定", "副作用": "なし"} */
ArchiveOptions options() {
    ArchiveOptions value;
    value.max_cells = 512;
    return value;
}

/* {"責務": "config: 試験用の小さい予算の設定を返す", "引数": {"mode": "方式"}, "戻り値": "設定", "副作用": "なし"} */
ExplorationConfig config(ExplorationMode mode) {
    ExplorationConfig value;
    value.initial_sfen = startSfen();
    value.mode = mode;
    value.seed = 11;
    value.move_budget = 150;
    value.rollout_depth = 4;
    return value;
}

/* {"責務": "testReplay: 再生と照合、不正な着手、改変した記録、スナップショット、先後の区別を確かめる", "引数": {}, "戻り値": "なし", "副作用": "check で記録する"} */
void testReplay() {
    const std::vector<std::string> moves{"7g7f", "3c3d"};
    const ReplayedState state = replayTrajectory(startSfen(), moves);
    CellRecord record;
    record.coarse_key = coarseKeyOf(state.history.back());
    record.exact_history_key = state.key;
    record.trajectory = moves;
    check(verifyReplay(startSfen(), record), "再生した記録は照合に成功する");
    record.trajectory = {"2g2f", "3c3d"};
    check(!verifyReplay(startSfen(), record), "経路を変えた記録は照合に失敗する");
    record.trajectory = {"7g7e"};
    check(!verifyReplay(startSfen(), record), "非合法な着手は照合に失敗する");
    const Snapshot snapshot = snapshotOf(state);
    check(verifySnapshot(startSfen(), moves, snapshot), "スナップショットが一致する");
    check(!verifySnapshot(startSfen(), {"7g7f"}, snapshot), "手番の違う経路は一致しない");
    check(!sameCoarseCell(coarseKeyOf(state.history[0]), coarseKeyOf(state.history[1])), "手番が違えば別の cell");
}

/* {"責務": "testRunner: 予算・seed の再現・取消・再訪成功・未踏の判定・方式の比較を確かめる", "引数": {}, "戻り値": "なし", "副作用": "check で記録する"} */
void testRunner() {
    Archive a(options());
    Archive b(options());
    ExplorationLedger la;
    ExplorationLedger lb;
    const auto ra = runExploration(a, la, config(ExplorationMode::Full), uniformPolicy(), uniformPolicy());
    const auto rb = runExploration(b, lb, config(ExplorationMode::Full), uniformPolicy(), uniformPolicy());
    check(ra.stop_reason == StopReason::BudgetExhausted, "予算で停止する");
    check(ra.replay_moves + ra.explore_moves <= 150, "再生を含めて予算内");
    check(ra.return_attempts > 0 && ra.return_attempts == ra.return_successes, "再訪は照合に成功する");
    check(ra.new_cells > 0, "未踏の cell を発見する");
    check(serializeCheckpoint(a, la) == serializeCheckpoint(b, lb) && ra.trace == rb.trace, "同じ seed で再現する");
    check(a.cellCount(RecordSource::ExternalSeed) == 0, "外部seed の分割は空のまま");

    const auto records = a.allRecords(RecordSource::SelfGenerated);
    check(countReachable(startSfen(), records) == records.size(), "固定の再訪セットを全て再現できる");
    bool partly_tried = false;
    for (const auto& record : records) {
        partly_tried = partly_tried || (record.trajectory.empty() && record.frontier_count < 30);
    }
    check(partly_tried, "起点の未試行の応答数が減る");

    for (const auto mode : {ExplorationMode::UniformReturn, ExplorationMode::NoveltyOnly, ExplorationMode::NoArchive,
                            ExplorationMode::NoReturn}) {
        Archive archive(options());
        ExplorationLedger ledger;
        const auto report = runExploration(archive, ledger, config(mode), uniformPolicy(), capturePolicy());
        check(report.replay_moves + report.explore_moves <= 150 && report.discovered_cells > 1,
              "各方式が同じ予算内で cell を通る");
        if (mode == ExplorationMode::NoArchive) {
            check(archive.cellCount(RecordSource::SelfGenerated) == 1 && report.return_attempts == 0,
                  "archive なしは起点だけを持つ");
        }
        if (mode == ExplorationMode::NoReturn) {
            check(report.return_attempts == 0 && report.replay_moves == 0, "return なしは再生しない");
        }
    }

    Archive archive(options());
    ExplorationLedger ledger;
    const auto cancelled = runExploration(archive, ledger, config(ExplorationMode::Full), uniformPolicy(),
                                          uniformPolicy(), [] { return true; });
    check(cancelled.stop_reason == StopReason::Cancelled && cancelled.rollouts == 0, "取消で停止する");

    auto white = config(ExplorationMode::Full);
    white.initial_sfen = replayTrajectory(startSfen(), {"7g7f"}).history.back().to_sfen();
    white.source = RecordSource::ExternalSeed;
    Archive seeded(options());
    ExplorationLedger seeded_ledger;
    runExploration(seeded, seeded_ledger, white, uniformPolicy(), uniformPolicy());
    check(seeded.cellCount(RecordSource::ExternalSeed) > 1 && seeded.cellCount(RecordSource::SelfGenerated) == 0,
          "後手番の起点と外部seed の分離");
}

/* {"責務": "testRobust: 相手の分岐で到達率が変わること、分類、蒸留、固定方策と Engine を確かめる", "引数": {}, "戻り値": "なし", "副作用": "check で記録する"} */
void testRobust() {
    const std::vector<std::string> path{"7g7f", "3c3d", "2g2f"};
    const Policy cooperative = [](const Position&, const std::vector<std::string>& moves, Rng&) {
        for (std::size_t i = 0; i < moves.size(); ++i) {
            if (moves[i] == "3c3d") {
                return i;
            }
        }
        return std::size_t{0};
    };
    const std::vector<NamedPolicy> opponents{{"cooperative", cooperative}, {"uniform", uniformPolicy()}};
    const PathRobustness measured = measureRobustness(startSfen(), path, opponents, 20, 3);
    check(measured.stats[0].reached == 20 && measured.stats[0].deviated == 0, "協力する相手には必ず到達する");
    check(measured.stats[1].reached < 20 && measured.stats[1].deviated > 0, "別の応答をする相手では落ちる");
    check(classifyPath(measured, 0.8) == PathClass::SpecificOpponent, "特定の相手だけに依存する");
    check(classifyPath({path, {}}, 0.8) == PathClass::Cooperative, "未試行は共同到達で、到達不能としない");

    check(distillPaths(startSfen(), {{path, {}}}, 1, true).table.empty(), "未検証の経路は頑健化ありでは使わない");
    const TablePolicy policy = distillPaths(startSfen(), {{path, {}}}, 2, false);
    const MoveDecision decision = decideMove(policy, Position::startpos(), 1);
    check(decision.move == "7g7f" && decision.stop_reason == "table", "表の手を返す");
    TablePolicy tie = policy;
    tie.table[positionKeyOf(Position::startpos())]["2g2f"] = 1.0;
    check(decideMove(tie, Position::startpos(), 1).move == "2g2f", "同点は USI の昇順");
    const Position white = replayTrajectory(startSfen(), {"7g7f"}).history.back();
    check(decideMove(policy, white, 1).stop_reason == "fallback", "表に無い後手番は予備の選択");
    MemoEngine engine(policy, 1);
    const auto result = engine.search(Position::startpos(), {});
    check(kadoka::shogi::move_to_usi(result.best_move) == "7g7f", "Core の Engine として着手する");
}

/* {"責務": "testCapacityAndCheckpoint: 退避、checkpoint の往復、世代の保持と rollback、破損の拒否を確かめる", "引数": {}, "戻り値": "なし", "副作用": "check で記録し、一時ディレクトリを作って消す"} */
void testCapacityAndCheckpoint() {
    ArchiveOptions small = options();
    small.max_cells = 4;
    small.evict_when_full = true;
    Archive archive(small);
    ExplorationLedger ledger;
    runExploration(archive, ledger, config(ExplorationMode::Full), uniformPolicy(), uniformPolicy());
    check(archive.cellCount(RecordSource::SelfGenerated) <= 4 && archive.evictionCount() > 0, "上限内で退避する");
    bool has_root = false;
    for (const auto& record : archive.allRecords(RecordSource::SelfGenerated)) {
        has_root = has_root || record.trajectory.empty();
    }
    check(has_root, "起点は退避しない");

    const std::string data = serializeCheckpoint(archive, ledger);
    Archive restored(small);
    ExplorationLedger restored_ledger;
    restoreCheckpoint(data, small, restored, restored_ledger);
    check(serializeCheckpoint(restored, restored_ledger) == data, "保存と読込で内容が一致する");
    for (const std::string& broken : {data.substr(0, data.size() / 2), data + "x", std::string("3:abc")}) {
        bool rejected = false;
        try {
            restoreCheckpoint(broken, small, restored, restored_ledger);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && serializeCheckpoint(restored, restored_ledger) == data, "破損は拒否し出力を保つ");
    }

    const auto directory = std::filesystem::current_path() / "memo_checkpoint_test_dir";
    std::filesystem::remove_all(directory);
    check(saveCheckpoint(directory, archive, ledger, 2) == 1, "第1世代");
    check(saveCheckpoint(directory, Archive(small), {}, 2) == 2, "第2世代");
    check(saveCheckpoint(directory, Archive(small), {}, 2) == 3, "第3世代");
    check(listGenerations(directory) == std::vector<std::uint64_t>{2, 3}, "古い世代を消す");
    loadCheckpoint(directory, 2, small, restored, restored_ledger);
    check(restored.cellCount(RecordSource::SelfGenerated) == 0, "指定した世代へ戻せる");
    std::filesystem::remove_all(directory);
}

} // namespace

/* {"責務": "main: 全試験を実行する", "引数": {}, "戻り値": "失敗が無ければ 0", "副作用": "結果を表示する"} */
int main() {
    testReplay();
    testRunner();
    testRobust();
    testCapacityAndCheckpoint();
    if (failures != 0) {
        std::fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    return 0;
}
