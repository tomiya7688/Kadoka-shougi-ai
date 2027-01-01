// 誰かのメモ帳（#441）の archive 契約の試験。粗い鍵の衝突、相手応手による再訪の失敗、容量上限、Pareto 保持、seed の再現、外部seed の分離を確かめる。

#include "kadoka/memo/memo_archive.hpp"

#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::memo::Archive;
using kadoka::memo::ArchiveOptions;
using kadoka::memo::CellRecord;
using kadoka::memo::CoarseCellKey;
using kadoka::memo::ExactHistoryKey;
using kadoka::memo::InsertStatus;
using kadoka::memo::Outcome;
using kadoka::memo::RecordSource;

int failures = 0;

/* {"責務": "check: 条件が偽なら失敗を数えて表示する", "引数": {"condition": "検査する条件", "message": "失敗時の説明"}, "戻り値": "なし", "副作用": "failures を増やし、標準エラーへ表示する"} */
void check(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", message);
    }
}

/* {"責務": "makeKey: 版と特徴列から粗い鍵を作る", "引数": {"version": "抽象化の版", "features": "固定順の特徴列"}, "戻り値": "粗い鍵", "副作用": "なし"} */
CoarseCellKey makeKey(std::uint32_t version, std::vector<std::uint32_t> features) {
    return CoarseCellKey{version, std::move(features)};
}

/* {"責務": "makeRecord: 試験用の代表を作る。既定の由来は自己生成", "引数": {"key": "粗い鍵", "identity": "完全な履歴鍵の文字列", "novelty": "新規性", "cost": "費用", "outcome": "終局結果", "source": "由来"}, "戻り値": "代表", "副作用": "なし"} */
CellRecord makeRecord(CoarseCellKey key, const std::string& identity, double novelty, double cost,
                      Outcome outcome = Outcome::Unknown, RecordSource source = RecordSource::SelfGenerated) {
    CellRecord record;
    record.coarse_key = std::move(key);
    record.exact_history_key = ExactHistoryKey{identity};
    record.trajectory = {"7g7f"};
    record.visits = 1;
    record.novelty = novelty;
    record.cost = cost;
    record.outcome = outcome;
    record.frontier_count = 2;
    record.source = source;
    record.provenance = "test";
    return record;
}

/* {"責務": "testCoarseCollision: ハッシュが衝突しても版と特徴列が違えば同じ cell にしない", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testCoarseCollision() {
    ArchiveOptions options;
    options.hash_fn = [](const CoarseCellKey&) { return std::uint64_t{7}; }; // 全てのキーを衝突させる
    Archive archive(options);

    const CoarseCellKey a = makeKey(1, {1, 2, 3});
    const CoarseCellKey b = makeKey(1, {1, 2, 4});
    const CoarseCellKey c = makeKey(2, {1, 2, 3});

    check(archive.insert(makeRecord(a, "A", 0.5, 1.0)) == InsertStatus::Added, "衝突する鍵の1件目は追加される");
    check(archive.insert(makeRecord(b, "B", 0.5, 1.0)) == InsertStatus::Added,
          "特徴列が違う鍵は別 cell として追加される");
    check(archive.insert(makeRecord(c, "C", 0.5, 1.0)) == InsertStatus::Added, "版が違う鍵は別 cell として追加される");
    check(archive.cellCount(RecordSource::SelfGenerated) == 3, "衝突していても cell は3つ");
    check(archive.collisionCount() == 2, "衝突の回数が記録される");
    check(archive.representatives(RecordSource::SelfGenerated, a).size() == 1, "鍵 a の代表は a だけ");
    check(archive.representatives(RecordSource::SelfGenerated, a).front().exact_history_key.identity == "A",
          "鍵 a の代表の履歴は A");
    check(!kadoka::memo::sameCoarseCell(a, c), "版が違う鍵は同じ cell ではない");
}

/* {"責務": "testReturnFailureAgainstOpponent: 相手の応手で再訪が失敗した時は試行だけが増え、成功は増えない", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testReturnFailureAgainstOpponent() {
    Archive archive(ArchiveOptions{});
    const CoarseCellKey key = makeKey(1, {5});
    archive.insert(makeRecord(key, "H1", 0.4, 1.0));

    check(archive.recordReturn(RecordSource::SelfGenerated, key, ExactHistoryKey{"H1"}, false),
          "代表が見つかれば記録できる");
    check(archive.recordReturn(RecordSource::SelfGenerated, key, ExactHistoryKey{"H1"}, true), "2回目の記録もできる");
    const auto after = archive.representatives(RecordSource::SelfGenerated, key);
    check(after.size() == 1 && after.front().return_attempts == 2, "試行は2回");
    check(after.size() == 1 && after.front().return_success == 1, "成功は1回だけ");
    check(!archive.recordReturn(RecordSource::SelfGenerated, key, ExactHistoryKey{"H2"}, true),
          "履歴鍵が違えば記録できない");
}

/* {"責務": "testCapacity: cell 数の上限と代表数の上限を守り、上限を超える新規 cell は退避せず拒否する", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testCapacity() {
    ArchiveOptions cell_limit;
    cell_limit.max_cells = 2;
    Archive limited(cell_limit);
    check(limited.insert(makeRecord(makeKey(1, {1}), "X1", 0.1, 1.0)) == InsertStatus::Added, "1つ目の cell は追加");
    check(limited.insert(makeRecord(makeKey(1, {2}), "X2", 0.1, 1.0)) == InsertStatus::Added, "2つ目の cell は追加");
    check(limited.insert(makeRecord(makeKey(1, {3}), "X3", 0.1, 1.0)) == InsertStatus::RejectedCapacity,
          "3つ目の cell は上限で拒否");
    check(limited.cellCount(RecordSource::SelfGenerated) == 2, "cell 数は上限の2のまま");

    ArchiveOptions rep_limit;
    rep_limit.capacity_per_cell = 1;
    Archive one(rep_limit);
    const CoarseCellKey key = makeKey(1, {9});
    check(one.insert(makeRecord(key, "P1", 0.5, 1.0)) == InsertStatus::Added, "代表1件目は追加");
    // 費用は高いが新規性が高いので、互いに支配されず、容量超過時に新規性で勝つ。
    check(one.insert(makeRecord(key, "P2", 0.9, 2.0)) == InsertStatus::Replaced, "容量一杯で新規性が勝れば置き換え");
    check(one.representatives(RecordSource::SelfGenerated, key).size() == 1, "代表数は容量の1");
    check(one.representatives(RecordSource::SelfGenerated, key).front().exact_history_key.identity == "P2",
          "残るのは新規性の高い P2");
    check(one.insert(makeRecord(key, "P3", 0.1, 3.0)) == InsertStatus::RejectedDominated,
          "P2 に支配される代表は保存しない");
}

/* {"責務": "testParetoKeepsNonDominated: 同じ cell で互いに支配されない代表は残し、支配される代表は保存しない", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testParetoKeepsNonDominated() {
    Archive archive(ArchiveOptions{});
    const CoarseCellKey key = makeKey(1, {4});
    check(archive.insert(makeRecord(key, "cheap", 0.2, 1.0, Outcome::Win)) == InsertStatus::Added, "A を追加");
    check(archive.insert(makeRecord(key, "novel", 0.9, 5.0, Outcome::Win)) == InsertStatus::Added,
          "費用は高いが新規性が高い B は残る");
    check(archive.insert(makeRecord(key, "worse", 0.1, 6.0, Outcome::Loss)) == InsertStatus::RejectedDominated,
          "全ての基準で劣る C は保存しない");
    check(archive.insert(makeRecord(key, "better", 0.9, 1.0, Outcome::Win)) == InsertStatus::Replaced,
          "全ての基準で勝る D は A と B を置き換える");
    check(archive.representatives(RecordSource::SelfGenerated, key).size() == 1, "置き換え後の代表は D だけ");
}

/* {"責務": "testSeedReproduction: 同じ archive と同じ seed なら同じ再訪代表を選び、seed を変えると別の代表も選ばれる", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testSeedReproduction() {
    Archive archive(ArchiveOptions{});
    for (std::uint32_t i = 0; i < 3; ++i) {
        CellRecord record = makeRecord(makeKey(1, {100 + i}), "S" + std::to_string(i), 0.1 * (i + 1), 1.0);
        record.frontier_count = i + 1;
        archive.insert(record);
    }
    const auto first = archive.selectRevisit(RecordSource::SelfGenerated, 42);
    const auto second = archive.selectRevisit(RecordSource::SelfGenerated, 42);
    check(first.has_value() && second.has_value(), "代表が無いことはない");
    check(first.has_value() && second.has_value() &&
              first->exact_history_key.identity == second->exact_history_key.identity,
          "同じ seed は同じ代表を選ぶ");

    bool seen_other = false;
    for (std::uint64_t seed = 0; seed < 64 && first.has_value(); ++seed) {
        const auto picked = archive.selectRevisit(RecordSource::SelfGenerated, seed);
        if (picked.has_value() && picked->exact_history_key.identity != first->exact_history_key.identity) {
            seen_other = true;
        }
    }
    check(seen_other, "seed を変えると別の代表も選ばれる");
}

/* {"責務": "testExternalSeedSeparation: 外部seedの代表は自己生成の分割に入らず、再訪の選択も由来ごとに分かれる", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testExternalSeedSeparation() {
    Archive archive(ArchiveOptions{});
    const CoarseCellKey key = makeKey(1, {77});
    archive.insert(makeRecord(key, "EXT", 0.5, 1.0, Outcome::Win, RecordSource::ExternalSeed));

    check(archive.cellCount(RecordSource::SelfGenerated) == 0, "外部seedは自己生成の cell を増やさない");
    check(archive.cellCount(RecordSource::ExternalSeed) == 1, "外部seedの cell は外部側に1つ");
    check(!archive.selectRevisit(RecordSource::SelfGenerated, 1).has_value(), "自己生成の再訪対象に外部seedは出ない");
    const auto external = archive.selectRevisit(RecordSource::ExternalSeed, 1);
    check(external.has_value() && external->source == RecordSource::ExternalSeed, "外部seedの再訪は外部seedから選ぶ");
    check(!archive.recordReturn(RecordSource::SelfGenerated, key, ExactHistoryKey{"EXT"}, true),
          "自己生成側からは外部seedの代表を更新できない");
}

/* {"責務": "testInvalidInputs: 不正な設定と代表を例外として拒否する", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testInvalidInputs() {
    ArchiveOptions zero_capacity;
    zero_capacity.capacity_per_cell = 0;
    bool threw = false;
    try {
        Archive bad(zero_capacity);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "capacity_per_cell が 0 なら例外");

    Archive archive(ArchiveOptions{});
    CellRecord empty_identity = makeRecord(makeKey(1, {1}), "", 0.1, 1.0);
    threw = false;
    try {
        archive.insert(empty_identity);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "空の identity は例外");

    CellRecord bad_return = makeRecord(makeKey(1, {1}), "R", 0.1, 1.0);
    bad_return.return_attempts = 1;
    bad_return.return_success = 2;
    threw = false;
    try {
        archive.insert(bad_return);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "return_success が return_attempts を超えると例外");
}

/* {"責務": "testRevisitCycle: 再訪の循環は空の archive では何もせず、復元の失敗では探索しない、復元の成功では候補を挿入し、由来の違う候補は拒否する", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testRevisitCycle() {
    // 空の archive では選択されず、復元も探索も呼ばれない。
    Archive empty(ArchiveOptions{});
    bool replay_called = false;
    const auto none = kadoka::memo::runRevisitCycle(
        empty, RecordSource::SelfGenerated, 1,
        [&replay_called](const CellRecord&) {
            replay_called = true;
            return true;
        },
        [](const CellRecord&) { return std::optional<CellRecord>{}; });
    check(!none.selected && !replay_called, "空の archive では循環が何もしない");

    // 復元に失敗した再訪は試行として記録され、探索は呼ばれず候補も挿入されない。
    Archive archive(ArchiveOptions{});
    const CoarseCellKey key = makeKey(1, {9});
    archive.insert(makeRecord(key, "R1", 0.3, 1.0));
    bool explore_called = false;
    const auto failed = kadoka::memo::runRevisitCycle(
        archive, RecordSource::SelfGenerated, 3, [](const CellRecord&) { return false; },
        [&explore_called](const CellRecord&) {
            explore_called = true;
            return std::optional<CellRecord>{};
        });
    check(failed.selected && !failed.replay_verified && !failed.inserted.has_value(),
          "復元に失敗した循環は挿入を行わない");
    check(!explore_called, "復元に失敗したら探索は呼ばれない");
    const auto after_fail = archive.representatives(RecordSource::SelfGenerated, key);
    check(after_fail.size() == 1 && after_fail.front().visits == 2, "選択で訪問回数が増える");
    check(after_fail.size() == 1 && after_fail.front().return_attempts == 1 && after_fail.front().return_success == 0,
          "復元の失敗は試行だけ増える");

    // 復元に成功すると、探索の候補が同じ由来の cell へ挿入される。
    const auto done = kadoka::memo::runRevisitCycle(
        archive, RecordSource::SelfGenerated, 3, [](const CellRecord&) { return true; },
        [](const CellRecord&) { return std::optional<CellRecord>(makeRecord(makeKey(1, {10}), "N1", 0.7, 0.5)); });
    check(done.replay_verified && done.inserted == InsertStatus::Added, "候補は新しい cell として挿入される");
    check(archive.cellCount(RecordSource::SelfGenerated) == 2, "循環の後は cell が2つ");

    // 由来の違う候補は例外にする（外部seed と自己生成を混ぜない）。
    bool threw = false;
    try {
        kadoka::memo::runRevisitCycle(
            archive, RecordSource::SelfGenerated, 3, [](const CellRecord&) { return true; },
            [](const CellRecord&) {
                return std::optional<CellRecord>(
                    makeRecord(makeKey(1, {11}), "X1", 0.7, 0.5, Outcome::Unknown, RecordSource::ExternalSeed));
            });
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "由来の違う候補は例外");
}

} // namespace

int main() {
    testCoarseCollision();
    testReturnFailureAgainstOpponent();
    testCapacity();
    testParetoKeepsNonDominated();
    testSeedReproduction();
    testExternalSeedSeparation();
    testInvalidInputs();
    testRevisitCycle();
    if (failures != 0) {
        std::fprintf(stderr, "%d 件の検査が失敗しました\n", failures);
        return 1;
    }
    std::printf("memo archive tests passed\n");
    return 0;
}
