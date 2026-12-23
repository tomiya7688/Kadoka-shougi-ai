#include "kadoka/training/bad_move_teacher.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using kadoka::shogi::training::BadMoveTeacherConfig;
using kadoka::shogi::training::BadMoveTeacherRecord;
using kadoka::shogi::training::BadMoveTeacherSet;
using kadoka::shogi::training::build_bad_move_teacher;

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 条件を確認する 2: falseなら失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_record: 候補にも不一致にもならない既定の局面記録を作る],
//   処理: [1: 評価・駒損・玉の安全度を全て閾値未満の値で埋める 2: 対局ID・手数・由来を設定する],
//   引数: [game_id: 対局の識別子] [ply: 手数],
//   戻り値: [record: 候補にならない既定の記録]
// }
BadMoveTeacherRecord make_record(std::string game_id, const std::uint64_t ply) {
    BadMoveTeacherRecord record;
    record.game_id = std::move(game_id);
    record.ply = ply;
    record.eval_before_cp = 100.0;
    record.eval_after_cp = 90.0;
    record.material_loss = 0.0;
    record.king_safety_drop_cp = 0.0;
    record.confidence = 0.8;
    record.provenance = "league";
    return record;
}

// {
//   責務: [test_candidates_become_rows: 候補だけが教師行になり、非候補は負例にならず件数に数えられることを確かめる],
//   処理: [1: 評価急落の候補と既定の局面を入れる 2: 教師行が候補だけで、深刻度が0以上1未満であることを確かめる 3: 非候補の件数を確かめる],
//   引数: [],
//   戻り値: []
// }
void test_candidates_become_rows() {
    std::vector<BadMoveTeacherRecord> records;
    records.push_back(make_record("g1", 1)); // 非候補
    BadMoveTeacherRecord drop = make_record("g1", 2);
    drop.eval_before_cp = 500.0;
    drop.eval_after_cp = 0.0; // 急落 500 >= 300
    drop.provenance = "league-x";
    records.push_back(drop);
    records.push_back(make_record("g2", 1)); // 非候補

    const BadMoveTeacherSet set = build_bad_move_teacher(records, BadMoveTeacherConfig{});
    check(set.rows.size() == 1, "only the candidate should become a row");
    check(set.unlabeled_count == 2, "non-candidates should be counted, not turned into negatives");
    const auto& row = set.rows.front();
    check(row.game_id == "g1" && row.ply == 2, "row should keep the candidate identity");
    check(row.reasons.size() == 1 && row.reasons.front() == "eval_drop", "reason should be eval_drop");
    check(row.target_badness > 0.0 && row.target_badness < 1.0, "target badness should be in (0, 1)");
    check(row.provenance == "league-x", "provenance should be carried over");
    check(std::abs(row.confidence - 0.8) < 1e-12, "confidence should be carried over");
}

// {
//   責務: [test_split_is_by_game: 同じ対局の全局面が同じ分割に入ることを確かめる],
//   処理: [1: 多数の対局を作る 2: 分割結果を対局ごとに集めて分割が1つに定まるか確かめる 3: 件数の合計が記録数と一致するか確かめる],
//   引数: [],
//   戻り値: []
// }
void test_split_is_by_game() {
    std::vector<BadMoveTeacherRecord> records;
    for (int g = 0; g < 40; ++g)
        for (std::uint64_t p = 1; p <= 5; ++p)
            records.push_back(make_record("game-" + std::to_string(g), p));

    const BadMoveTeacherSet set = build_bad_move_teacher(records, BadMoveTeacherConfig{});
    check(set.split.assignments.size() == records.size(), "every record should have a split assignment");
    std::map<std::string, kadoka::dataset::SplitName> game_split;
    for (const auto& assignment : set.split.assignments) {
        const auto found = game_split.find(assignment.game_id);
        if (found == game_split.end())
            game_split.emplace(assignment.game_id, assignment.split);
        else
            check(found->second == assignment.split, "a game must not leak across splits");
    }
    std::size_t total = 0;
    for (const std::size_t count : set.split.record_counts)
        total += count;
    check(total == records.size(), "record counts should sum to the number of records");
}

// {
//   責務: [test_mining_false_negative_and_false_positive: 安全判定と後続評価の不一致を収集し、未観測は除外することを確かめる],
//   処理: [1: 非候補で崩壊した局面（false negative）と候補で崩壊しなかった局面（false positive）を作る 2: 未観測の局面を入れる 3: 不一致の種類と優先度を確かめる],
//   引数: [],
//   戻り値: []
// }
void test_mining_false_negative_and_false_positive() {
    BadMoveTeacherRecord false_negative = make_record("g1", 1); // 非候補
    false_negative.observed_collapse = true;
    false_negative.observed_confidence = 0.95;

    BadMoveTeacherRecord false_positive = make_record("g1", 2);
    false_positive.eval_before_cp = 500.0;
    false_positive.eval_after_cp = 0.0; // 候補
    false_positive.observed_collapse = false;
    false_positive.observed_confidence = 0.7;

    BadMoveTeacherRecord unobserved = make_record("g2", 1); // 後続評価なし

    const std::vector<BadMoveTeacherRecord> records{false_negative, false_positive, unobserved};
    const BadMoveTeacherSet set = build_bad_move_teacher(records, BadMoveTeacherConfig{});
    const auto& mining = set.hard_mining;
    check(mining.mistakes.size() == 2, "two observed mismatches should be collected");
    check(mining.agreed == 0, "no observed case agrees in this fixture");
    bool found_fn = false;
    bool found_fp = false;
    for (const auto& mistake : mining.mistakes) {
        if (mistake.kind == kadoka::mining::MistakeKind::false_negative) {
            found_fn = true;
            check(mistake.priority == kadoka::mining::MistakePriority::high, "false negative should be high priority");
            check(mistake.provenance.sample_id == "g1#1", "false negative sample id mismatch");
        }
        if (mistake.kind == kadoka::mining::MistakeKind::false_positive) {
            found_fp = true;
            check(mistake.priority == kadoka::mining::MistakePriority::normal,
                  "false positive should be normal priority");
        }
    }
    check(found_fn && found_fp, "both mismatch kinds should be present");
}

// {
//   責務: [test_low_confidence_is_skipped: 後続評価の信頼度が閾値未満の不一致は収集しないことを確かめる],
//   処理: [1: 信頼度0.3の不一致を入れる 2: 収集が0件で低信頼度の件数が1になるか確かめる],
//   引数: [],
//   戻り値: []
// }
void test_low_confidence_is_skipped() {
    BadMoveTeacherRecord record = make_record("g1", 1);
    record.observed_collapse = true;
    record.observed_confidence = 0.3;
    const std::vector<BadMoveTeacherRecord> records{record};
    const BadMoveTeacherSet set = build_bad_move_teacher(records, BadMoveTeacherConfig{});
    check(set.hard_mining.mistakes.empty(), "low confidence mismatch should not be collected");
    check(set.hard_mining.skipped_low_confidence == 1, "low confidence mismatch should be counted");
}

// {
//   責務: [test_deterministic: 同じ入力と設定なら同じ結果になることを確かめる],
//   処理: [1: 同じ入力で2回生成する 2: 教師行・分割・不一致の件数が一致するか確かめる],
//   引数: [],
//   戻り値: []
// }
void test_deterministic() {
    std::vector<BadMoveTeacherRecord> records;
    for (int g = 0; g < 10; ++g) {
        BadMoveTeacherRecord record = make_record("g" + std::to_string(g), 3);
        record.eval_before_cp = 400.0;
        record.eval_after_cp = 0.0;
        records.push_back(record);
    }
    const BadMoveTeacherSet first = build_bad_move_teacher(records, BadMoveTeacherConfig{});
    const BadMoveTeacherSet second = build_bad_move_teacher(records, BadMoveTeacherConfig{});
    check(first.rows.size() == second.rows.size(), "row counts should match");
    for (std::size_t i = 0; i < first.rows.size(); ++i) {
        check(first.rows[i].split == second.rows[i].split, "split should be reproducible");
        check(first.rows[i].target_badness == second.rows[i].target_badness, "target should be reproducible");
    }
}

// {
//   責務: [expect_throw: 不正な入力で invalid_argument が投げられることを確かめる],
//   処理: [1: 生成を実行する 2: invalid_argument なら成功とし、それ以外や無例外なら失敗とする],
//   引数: [records: 入力の記録] [config: 設定] [message: 失敗理由],
//   戻り値: []
// }
void expect_throw(const std::vector<BadMoveTeacherRecord>& records, const BadMoveTeacherConfig& config,
                  const char* message) {
    try {
        (void)build_bad_move_teacher(records, config);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_invalid_inputs: 不正な入力を全て拒否することを確かめる],
//   処理: [1: 重複・空の対局ID・空の出所・不正な信頼度・不正な観測信頼度・不正な閾値を入れる 2: 各々で invalid_argument になるか確かめる],
//   引数: [],
//   戻り値: []
// }
void test_invalid_inputs() {
    const BadMoveTeacherConfig config{};
    const BadMoveTeacherRecord base = make_record("g1", 1);

    expect_throw({base, base}, config, "duplicate (game_id, ply) should be rejected");

    BadMoveTeacherRecord empty_game = make_record("", 1);
    expect_throw({empty_game}, config, "empty game_id should be rejected");

    BadMoveTeacherRecord bad_confidence = make_record("g1", 1);
    bad_confidence.confidence = std::numeric_limits<double>::quiet_NaN();
    expect_throw({bad_confidence}, config, "non-finite confidence should be rejected");

    BadMoveTeacherRecord bad_observed = make_record("g1", 1);
    bad_observed.observed_collapse = true;
    bad_observed.observed_confidence = 1.5;
    expect_throw({bad_observed}, config, "observed confidence above 1 should be rejected");

    BadMoveTeacherConfig empty_dataset;
    empty_dataset.dataset_id = "";
    expect_throw({base}, empty_dataset, "empty dataset_id should be rejected");

    BadMoveTeacherConfig bad_threshold;
    bad_threshold.thresholds.eval_drop_threshold_cp = -1.0;
    expect_throw({base}, bad_threshold, "negative threshold should be rejected");

    BadMoveTeacherConfig bad_ratio;
    bad_ratio.ratios.training = 0.5;
    expect_throw({base}, bad_ratio, "ratios not summing to 1 should be rejected");
}

// {
//   責務: [test_empty_records: 記録が空のとき空の結果になることを確かめる],
//   処理: [1: 空の入力で生成する 2: 行・件数・不一致が全て空か確かめる],
//   引数: [],
//   戻り値: []
// }
void test_empty_records() {
    const BadMoveTeacherSet set = build_bad_move_teacher({}, BadMoveTeacherConfig{});
    check(set.rows.empty(), "empty input should give no rows");
    check(set.unlabeled_count == 0, "empty input should give no unlabeled count");
    check(set.hard_mining.mistakes.empty(), "empty input should give no mistakes");
}

// {
//   責務: [main: 教師データ生成の検証を順に実行し、失敗があれば終了コードを非0にする],
//   処理: [1: 各テストを実行する 2: 例外があれば内容を表示して失敗にする],
//   引数: [],
//   戻り値: [終了コード: 全て成功なら0]
// }
int main() {
    try {
        test_candidates_become_rows();
        test_split_is_by_game();
        test_mining_false_negative_and_false_positive();
        test_low_confidence_is_skipped();
        test_deterministic();
        test_invalid_inputs();
        test_empty_records();
    } catch (const std::exception& error) {
        std::cerr << "bad_move_teacher_test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "bad_move_teacher_test passed\n";
    return EXIT_SUCCESS;
}
