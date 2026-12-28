#include "kadoka/memo/memo_archive.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::memo::CellKey;
using kadoka::memo::CellRecord;
using kadoka::memo::CellSource;
using kadoka::memo::InsertStatus;
using kadoka::memo::make_cell_key;
using kadoka::memo::MemoArchive;
using kadoka::memo::Outcome;

/* {
  "責務": { "require": "Release でも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "エラー": { "runtime_error": "期待条件が偽のとき" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "expect_invalid": "処理が std::invalid_argument で拒否されることを確認する" },
  "処理": ["処理を実行する", "invalid_argument が送出されることを確認する"],
  "引数": {
    "action": "検査する処理",
    "message": "失敗理由"
  },
  "エラー": { "runtime_error": "拒否されなかったとき" }
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message + ": invalid_argument が送出されませんでした");
}

/* {
  "責務": { "make_record": "試験用の記録を作る。粗い鍵は版と特徴列から作る" },
  "処理": ["粗い鍵を作る", "固定の既定値を使わず、引数で指定された値だけを入れる"],
  "引数": {
    "version": "抽象化の版",
    "features": "粗い特徴列",
    "exact": "完全な局面と履歴の鍵",
    "cost": "到達費用",
    "novelty": "新規性",
    "outcome": "経路の結果",
    "source": "自己生成か外部seedか"
  },
  "戻り値": { "record": "試験用の記録" }
} */
CellRecord make_record(const std::uint32_t version, const std::vector<std::uint32_t>& features,
                       const std::string& exact, const std::uint64_t cost, const double novelty, const Outcome outcome,
                       const CellSource source) {
    CellRecord record{};
    record.coarse_key = make_cell_key(version, features);
    record.exact_history_key = exact;
    record.trajectory = {"7g7f", "3c3d"};
    record.parent_key = std::nullopt;
    record.visits = 1;
    record.novelty = novelty;
    record.return_attempts = 1;
    record.return_successes = 1;
    record.cost = cost;
    record.source = source;
    record.outcome = outcome;
    record.opponent_policy_version = "opp-v1";
    record.frontier_count = 1;
    record.provenance = "test";
    return record;
}

/* {
  "責務": { "test_hash_is_deterministic": "同じ版と特徴列は同じハッシュになり、版が違えば別のハッシュになる" },
  "処理": ["同じ入力で2回作って比べる", "版だけを変えて比べる"]
} */
void test_hash_is_deterministic() {
    const CellKey first = make_cell_key(1, {3, 5, 8});
    const CellKey second = make_cell_key(1, {3, 5, 8});
    require(first.hash == second.hash, "同じ入力のハッシュが一致しません");
    require(first == second, "同じ入力の鍵が等しくありません");
    const CellKey other_version = make_cell_key(2, {3, 5, 8});
    require(first.hash != other_version.hash, "版が違うのにハッシュが一致しました");
    require(!(first == other_version), "版が違う鍵を同じと判定しました");
}

/* {
  "責務": { "test_coarse_collision_keeps_distinct_exact_keys": "粗い鍵が一致する別の局面は、同じ cell の別の代表として残り、複数代表 cell として監視される" },
  "処理": ["同じ粗い鍵で完全な鍵が違う2件を入れる", "同じ cell に2代表が残ることを確かめる", "複数代表の cell 数を確かめる"]
} */
void test_coarse_collision_keeps_distinct_exact_keys() {
    MemoArchive archive(4, 4);
    const auto a = make_record(1, {1, 2}, "exact-a", 10, 1.0, Outcome::Draw, CellSource::SelfPlay);
    const auto b = make_record(1, {1, 2}, "exact-b", 20, 2.0, Outcome::Draw, CellSource::SelfPlay);
    require(archive.insert(a) == InsertStatus::AddedCell, "最初の記録は新しい cell になるべきです");
    // a と b は互いに支配しない（a は費用が小さく、b は新規性が大きい）
    const InsertStatus second = archive.insert(b);
    require(second == InsertStatus::AddedRepresentative, "支配しない別の局面は代表として加わるべきです");
    const auto* reps = archive.find(CellSource::SelfPlay, a.coarse_key);
    require(reps != nullptr && reps->size() == 2, "同じ cell に2代表が残るべきです");
    require(archive.stats().multi_representative_cells == 1, "複数代表の cell 数が1になるべきです");
}

/* {
  "責務": { "test_same_exact_key_is_merged": "同じ完全な鍵の記録は代表を増やさず、訪問と戻りの回数を合算する" },
  "処理": ["同じ完全な鍵の記録を2件入れる", "代表が1件のままで回数が合算されることを確かめる"]
} */
void test_same_exact_key_is_merged() {
    MemoArchive archive(4, 4);
    const auto first = make_record(1, {7}, "same", 10, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    auto again = make_record(1, {7}, "same", 10, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    again.visits = 3;
    again.return_attempts = 4;
    again.return_successes = 2;
    require(archive.insert(first) == InsertStatus::AddedCell, "最初の記録は新しい cell になるべきです");
    require(archive.insert(again) == InsertStatus::Merged, "同じ完全な鍵は合算されるべきです");
    const auto* reps = archive.find(CellSource::SelfPlay, first.coarse_key);
    require(reps != nullptr && reps->size() == 1, "同じ完全な鍵の代表は1件のままであるべきです");
    require((*reps)[0].visits == 4, "訪問回数が合算されるべきです");
    require((*reps)[0].return_attempts == 5, "戻りの試行回数が合算されるべきです");
    require((*reps)[0].return_successes == 3, "戻りの成功回数が合算されるべきです");
}

/* {
  "責務": { "test_version_and_source_separate_cells": "版が違う鍵や、外部seedと自己生成の記録は別の cell に分けられる" },
  "処理": ["同じ特徴列で版を変えて入れる", "同じ粗い鍵でソースを変えて入れる", "cell が別々になることを確かめる"]
} */
void test_version_and_source_separate_cells() {
    MemoArchive archive(4, 4);
    const auto v1 = make_record(1, {4}, "e1", 5, 1.0, Outcome::Win, CellSource::SelfPlay);
    const auto v2 = make_record(2, {4}, "e2", 5, 1.0, Outcome::Win, CellSource::SelfPlay);
    const auto seed = make_record(1, {4}, "e3", 5, 1.0, Outcome::Win, CellSource::ExternalSeed);
    require(archive.insert(v1) == InsertStatus::AddedCell, "版1の記録は新しい cell になるべきです");
    require(archive.insert(v2) == InsertStatus::AddedCell, "版2の記録は版1と別の cell になるべきです");
    require(archive.insert(seed) == InsertStatus::AddedCell, "外部seedは自己生成と別の cell になるべきです");
    require(archive.stats().cells == 3, "cell は3つあるべきです");
    require(archive.find(CellSource::ExternalSeed, v1.coarse_key) != nullptr, "外部seedの cell を検索できるべきです");
    require(archive.find(CellSource::SelfPlay, make_cell_key(3, {4})) == nullptr,
            "存在しない版の cell は nullptr であるべきです");
}

/* {
  "責務": { "test_dominated_candidate_is_rejected": "既存の代表に支配される記録は拒否され、記録が支配する代表は取り除かれる" },
  "処理": [
    "代表 A（費用が大きく新規性が小さい）を入れる",
    "A を支配する B（費用が小さく新規性が大きい）を入れると A が取り除かれる",
    "B に支配される C を入れると拒否される"
  ]
} */
void test_dominated_candidate_is_rejected() {
    MemoArchive archive(4, 2);
    const auto a = make_record(1, {9}, "a", 10, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    const auto b = make_record(1, {9}, "b", 5, 2.0, Outcome::Unknown, CellSource::SelfPlay);
    const auto c = make_record(1, {9}, "c", 12, 0.5, Outcome::Loss, CellSource::SelfPlay);
    require(archive.insert(a) == InsertStatus::AddedCell, "最初の記録は新しい cell になるべきです");
    require(archive.insert(b) == InsertStatus::AddedRepresentative, "支配する記録は代表として加わるべきです");
    const auto* reps = archive.find(CellSource::SelfPlay, a.coarse_key);
    require(reps != nullptr && reps->size() == 1, "支配された代表 A は取り除かれるべきです");
    require((*reps)[0].exact_history_key == "b", "残る代表は B であるべきです");
    require(archive.insert(c) == InsertStatus::Rejected, "B に支配される C は拒否されるべきです");
    require(archive.find(CellSource::SelfPlay, a.coarse_key)->size() == 1, "拒否後も代表は1件のままであるべきです");
}

/* {
  "責務": { "test_full_cell_replaces_least_favorable": "容量が一杯のとき、最も不利な代表より勝る記録だけが置き換える" },
  "処理": [
    "上限2の cell に、費用が小さく新規性が小さい代表と、費用が大きく新規性が大きい代表を入れる",
    "中間の記録で、費用が最も大きい代表を置き換えることを確かめる",
    "最も不利な代表より悪い記録は拒否されることを確かめる"
  ]
} */
void test_full_cell_replaces_least_favorable() {
    MemoArchive archive(4, 2);
    const auto low = make_record(1, {6}, "low", 1, 0.1, Outcome::Unknown, CellSource::SelfPlay);
    const auto high = make_record(1, {6}, "high", 50, 5.0, Outcome::Unknown, CellSource::SelfPlay);
    const auto middle = make_record(1, {6}, "middle", 20, 3.0, Outcome::Unknown, CellSource::SelfPlay);
    const auto worst = make_record(1, {6}, "worst", 60, 0.2, Outcome::Unknown, CellSource::SelfPlay);
    require(archive.insert(low) == InsertStatus::AddedCell, "最初の記録は新しい cell になるべきです");
    require(archive.insert(high) == InsertStatus::AddedRepresentative, "2件目は容量内で加わるべきです");
    require(archive.insert(middle) == InsertStatus::AddedRepresentative,
            "容量が一杯でも、最も不利な high より勝る middle は置き換えるべきです");
    const auto* reps = archive.find(CellSource::SelfPlay, low.coarse_key);
    require(reps != nullptr && reps->size() == 2, "代表は上限の2件であるべきです");
    for (const auto& rep : *reps) {
        require(rep.exact_history_key != "high", "最も不利だった high は外されるべきです");
    }
    require(archive.insert(worst) == InsertStatus::Rejected, "どの代表よりも不利な worst は拒否されるべきです");
}

/* {
  "責務": { "test_cell_capacity_limits_new_cells": "cell の数の上限を超える新しい cell は拒否され、既存の cell への追加は続けられる" },
  "処理": ["上限1の archive に2つ目の粗い鍵を入れて拒否されることを確かめる", "既存の cell への追加は許されることを確かめる"]
} */
void test_cell_capacity_limits_new_cells() {
    MemoArchive archive(1, 3);
    const auto first = make_record(1, {1}, "first", 1, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    const auto other = make_record(1, {2}, "other", 1, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    // first（費用1・新規性1.0）に支配されないよう、新規性を大きくする
    const auto same_cell = make_record(1, {1}, "second", 3, 2.0, Outcome::Unknown, CellSource::SelfPlay);
    require(archive.insert(first) == InsertStatus::AddedCell, "最初の cell は作られるべきです");
    require(archive.insert(other) == InsertStatus::Rejected, "cell の上限を超える新しい cell は拒否されるべきです");
    require(archive.insert(same_cell) == InsertStatus::AddedRepresentative, "既存の cell への追加は許されるべきです");
    require(archive.stats().cells == 1, "cell は1つのままであるべきです");
}

/* {
  "責務": { "test_invalid_inputs_are_rejected": "不正な入力と上限0を invalid_argument で拒否する" },
  "処理": [
    "上限0の archive を作ろうとする",
    "特徴列が空の鍵を作ろうとする",
    "exact_history_key が空の記録を入れようとする",
    "novelty が負の記録を入れようとする",
    "ハッシュを改ざんした記録を入れようとする",
    "戻りの成功数が試行数を超える記録を入れようとする"
  ]
} */
void test_invalid_inputs_are_rejected() {
    expect_invalid([] { MemoArchive archive(0, 1); }, "上限0の archive");
    expect_invalid([] { MemoArchive archive(1, 0); }, "代表の上限0の archive");
    expect_invalid([] { make_cell_key(1, {}); }, "特徴列が空の鍵");

    MemoArchive archive(4, 4);
    auto empty_exact = make_record(1, {1}, "", 1, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    expect_invalid([&] { archive.insert(empty_exact); }, "完全な鍵が空の記録");

    auto negative = make_record(1, {1}, "neg", 1, -1.0, Outcome::Unknown, CellSource::SelfPlay);
    expect_invalid([&] { archive.insert(negative); }, "novelty が負の記録");

    auto tampered = make_record(1, {1}, "tampered", 1, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    tampered.coarse_key.hash += 1;
    expect_invalid([&] { archive.insert(tampered); }, "ハッシュが改ざんされた記録");

    auto too_many = make_record(1, {1}, "too-many", 1, 1.0, Outcome::Unknown, CellSource::SelfPlay);
    too_many.return_successes = 2;
    too_many.return_attempts = 1;
    expect_invalid([&] { archive.insert(too_many); }, "戻りの成功数が試行数を超える記録");
    require(archive.stats().cells == 0, "拒否された記録は archive を変更しないべきです");
}

} // namespace

int main() {
    try {
        test_hash_is_deterministic();
        test_coarse_collision_keeps_distinct_exact_keys();
        test_same_exact_key_is_merged();
        test_version_and_source_separate_cells();
        test_dominated_candidate_is_rejected();
        test_full_cell_replaces_least_favorable();
        test_cell_capacity_limits_new_cells();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_memo_archive_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_memo_archive_test passed\n";
    return 0;
}
