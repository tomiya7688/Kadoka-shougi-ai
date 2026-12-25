// 誰かのメモ帳（#441）の完全な履歴鍵の試験。同じ局面でも経路が違えば別の鍵になること、同じ経路なら同じ鍵になること、archive の再訪の照合に使えることを確かめる。

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/memo/memo_archive.hpp"
#include "kadoka/memo/memo_history_key.hpp"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::memo::Archive;
using kadoka::memo::ArchiveOptions;
using kadoka::memo::CellRecord;
using kadoka::memo::CoarseCellKey;
using kadoka::memo::ExactHistoryKey;
using kadoka::memo::exactHistoryKeyOf;
using kadoka::memo::InsertStatus;
using kadoka::memo::RecordSource;
using kadoka::shogi::ai_package::FullMovePathHistory;

const char* const kInitialSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

int failures = 0;

/* {"責務": "check: 条件が偽なら失敗を数えて表示する", "引数": {"condition": "検査する条件", "message": "失敗時の説明"}, "戻り値": "なし", "副作用": "failures を増やし、標準エラーへ表示する"} */
void check(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", message);
    }
}

/* {"責務": "playMoves: 初期局面の履歴へ着手列を順に記録する（局面の正しさは試験の対象外で、同じ入力は同じ履歴になることだけを使う）", "引数": {"history": "記録先", "moves": "USI 着手と着手後の局面の組の列"}, "戻り値": "なし", "副作用": "history を更新する"} */
void playMoves(FullMovePathHistory& history, const std::vector<std::pair<std::string, std::string>>& moves) {
    for (const auto& [move, resulting_sfen] : moves) {
        history.record(move, resulting_sfen);
    }
}

/* {"責務": "testSamePathSameKey: 同じ初期局面と同じ着手列からは同じ履歴鍵ができる", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testSamePathSameKey() {
    const std::vector<std::pair<std::string, std::string>> path = {{"7g7f", "sfen_after_1"}, {"3c3d", "sfen_after_2"}};
    FullMovePathHistory first(kInitialSfen);
    FullMovePathHistory second(kInitialSfen);
    playMoves(first, path);
    playMoves(second, path);
    check(exactHistoryKeyOf(kInitialSfen, first).identity == exactHistoryKeyOf(kInitialSfen, second).identity,
          "同じ経路は同じ履歴鍵になる");
    check(!exactHistoryKeyOf(kInitialSfen, first).identity.empty(), "履歴鍵は空ではない");
}

/* {"責務": "testDifferentPathDifferentKey: 最後の局面が同じでも着手列が違えば別の履歴鍵になり、初期局面が違っても別の鍵になる", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testDifferentPathDifferentKey() {
    // 最後の局面は同じ "same_final" だが、経路（途中の着手）が違う。
    FullMovePathHistory direct(kInitialSfen);
    playMoves(direct, {{"7g7f", "same_final"}});
    FullMovePathHistory detour(kInitialSfen);
    playMoves(detour, {{"2g2f", "mid"}, {"2f2e", "same_final"}});
    check(exactHistoryKeyOf(kInitialSfen, direct).identity != exactHistoryKeyOf(kInitialSfen, detour).identity,
          "同じ局面でも経路が違えば別の履歴鍵になる");

    // 初期局面だけが違う（identity は初期局面を含まないため、鍵で区別されることを確かめる）。
    FullMovePathHistory other_start("9/9/9/9/9/9/9/9/9 b - 1");
    playMoves(other_start, {{"7g7f", "same_final"}});
    check(exactHistoryKeyOf(kInitialSfen, direct).identity !=
              exactHistoryKeyOf("9/9/9/9/9/9/9/9/9 b - 1", other_start).identity,
          "初期局面が違えば別の履歴鍵になる");
}

/* {"責務": "testArchiveRoundTrip: 履歴鍵で登録した代表は、同じ経路の鍵で再訪の成否を記録でき、別の経路の鍵では記録できない", "引数": {}, "戻り値": "なし", "副作用": "check で結果を記録する"} */
void testArchiveRoundTrip() {
    FullMovePathHistory history(kInitialSfen);
    playMoves(history, {{"7g7f", "after_1"}});
    const ExactHistoryKey key = exactHistoryKeyOf(kInitialSfen, history);

    CoarseCellKey coarse{1, {42}};
    CellRecord record;
    record.coarse_key = coarse;
    record.exact_history_key = key;
    record.trajectory = {"7g7f"};
    record.novelty = 0.5;
    record.cost = 1.0;
    record.provenance = "memo_history_key_test";
    record.source = RecordSource::SelfGenerated;

    Archive archive(ArchiveOptions{});
    check(archive.insert(record) == InsertStatus::Added, "履歴鍵つきの代表を追加できる");
    check(archive.recordReturn(RecordSource::SelfGenerated, coarse, key, true), "同じ経路の鍵で再訪を記録できる");

    FullMovePathHistory other(kInitialSfen);
    playMoves(other, {{"2g2f", "after_1"}});
    check(!archive.recordReturn(RecordSource::SelfGenerated, coarse, exactHistoryKeyOf(kInitialSfen, other), true),
          "別の経路の鍵では再訪を記録できない");
}

} // namespace

int main() {
    testSamePathSameKey();
    testDifferentPathDifferentKey();
    testArchiveRoundTrip();
    if (failures != 0) {
        std::fprintf(stderr, "%d 件の検査が失敗しました\n", failures);
        return 1;
    }
    std::printf("memo history key tests passed\n");
    return 0;
}
