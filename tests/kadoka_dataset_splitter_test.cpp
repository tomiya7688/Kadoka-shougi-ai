#include "kadoka/dataset/dataset_splitter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::dataset::split_by_game;
using kadoka::dataset::SplitAssignment;
using kadoka::dataset::SplitName;
using kadoka::dataset::SplitRatios;
using kadoka::dataset::SplitRecord;
using kadoka::dataset::SplitResult;
using kadoka::dataset::to_manifest_json;
using kadoka::dataset::validate_split_result;
using kadoka::dataset::write_manifest;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_records: ゲームごとに同数のレコードを持つ入力を作る],
//   処理: [1: game-000 から順にゲームを作る] [2: 各ゲームにレコードを割り当てる],
//   引数: [games: ゲーム数] [per_game: ゲームあたりのレコード数],
//   戻り値: [records: 分割対象のレコード]
// }
std::vector<SplitRecord> make_records(const std::size_t games, const std::size_t per_game) {
    std::vector<SplitRecord> records;
    for (std::size_t g = 0; g < games; ++g) {
        for (std::size_t r = 0; r < per_game; ++r) {
            const std::string game = "game-" + std::to_string(g);
            records.push_back(SplitRecord{game + "-rec-" + std::to_string(r), game});
        }
    }
    return records;
}

// {
//   責務: [expect_invalid: 処理が不正入力として拒否されることを確認する],
//   処理: [1: 処理を実行する] [2: invalid_argumentが送出されることを確認する],
//   引数: [action: 検査する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [拒否されない場合はruntime_error]
// }
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [game_splits: 分割結果からゲームIDと分割の対応を取り出す],
//   処理: [1: 各割り当ての分割を記録する] [2: 同じゲームで食い違いがあれば例外にする],
//   引数: [result: 分割結果],
//   戻り値: [splits: ゲームIDから分割への対応]
// }
std::map<std::string, SplitName> game_splits(const SplitResult& result) {
    std::map<std::string, SplitName> splits;
    for (const auto& assignment : result.assignments) {
        const auto [it, inserted] = splits.emplace(assignment.game_id, assignment.split);
        require(inserted || it->second == assignment.split, "game leaked across splits");
    }
    return splits;
}

// {
//   責務: [test_counts_follow_ratios: 比率どおりにゲームとレコードが分かれることを検証する],
//   処理: [1: 10ゲームを0.8/0.1/0.1で分割する] [2: ゲーム数とレコード数を確認する],
//   引数: [],
//   戻り値: []
// }
void test_counts_follow_ratios() {
    const auto records = make_records(10, 2);
    const auto result = split_by_game(records, 1, SplitRatios{0.8, 0.1, 0.1});
    require(result.game_counts == std::array<std::size_t, 3>{8, 1, 1}, "game counts must follow ratios");
    require(result.record_counts == std::array<std::size_t, 3>{16, 2, 2}, "record counts must follow games");
    require(result.assignments.size() == records.size(), "every record must be assigned once");
    validate_split_result(result);
}

// {
//   責務: [test_no_game_leaks: 同じゲームのレコードが1つの分割だけに入ることを検証する],
//   処理: [1: 多数のゲームを分割する] [2: ゲームごとの分割が一意か確認する],
//   引数: [],
//   戻り値: []
// }
void test_no_game_leaks() {
    const auto records = make_records(40, 5);
    const auto result = split_by_game(records, 99, SplitRatios{0.6, 0.2, 0.2});
    const auto splits = game_splits(result);
    require(splits.size() == 40, "each game must appear once");
    for (const auto& record : records) {
        const auto& assigned = std::find_if(result.assignments.begin(), result.assignments.end(),
                                            [&](const SplitAssignment& a) { return a.record_id == record.record_id; });
        require(assigned != result.assignments.end(), "record must be assigned");
        require(assigned->split == splits.at(record.game_id), "record must follow its game");
    }
}

// {
//   責務: [test_input_order_does_not_matter: 入力順を変えても結果とマニフェストが同じになることを検証する],
//   処理: [1: 同じレコードを逆順で与える] [2: 割り当てとマニフェストを比べる],
//   引数: [],
//   戻り値: []
// }
void test_input_order_does_not_matter() {
    auto records = make_records(20, 3);
    const auto first = split_by_game(records, 5, SplitRatios{0.7, 0.15, 0.15});
    std::reverse(records.begin(), records.end());
    const auto second = split_by_game(records, 5, SplitRatios{0.7, 0.15, 0.15});
    require(first.assignments.size() == second.assignments.size(), "sizes must match");
    for (std::size_t i = 0; i < first.assignments.size(); ++i) {
        require(first.assignments[i].record_id == second.assignments[i].record_id, "record order must match");
        require(first.assignments[i].split == second.assignments[i].split, "split must not depend on input order");
    }
    require(to_manifest_json(first) == to_manifest_json(second), "manifest must not depend on input order");
}

// {
//   責務: [test_seed_controls_assignment: 同じseedは同じ結果、違うseedは別の結果になることを検証する],
//   処理: [1: 同じseedを2回使い一致を確認する] [2: 別のseedで結果が変わることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_seed_controls_assignment() {
    const auto records = make_records(50, 1);
    const auto a = split_by_game(records, 1234, SplitRatios{0.8, 0.1, 0.1});
    const auto b = split_by_game(records, 1234, SplitRatios{0.8, 0.1, 0.1});
    require(to_manifest_json(a) == to_manifest_json(b), "same seed must reproduce the split");
    const auto c = split_by_game(records, 1235, SplitRatios{0.8, 0.1, 0.1});
    require(to_manifest_json(a) != to_manifest_json(c), "different seed must change the split");
}

// {
//   責務: [test_zero_ratio_gives_empty_split: 比率0の分割が空になることを検証する],
//   処理: [1: テスト比率を0にして分割する] [2: テストが空で検証へ流れないことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_zero_ratio_gives_empty_split() {
    const auto records = make_records(6, 2);
    const auto all_train = split_by_game(records, 3, SplitRatios{1.0, 0.0, 0.0});
    require(all_train.game_counts == std::array<std::size_t, 3>{6, 0, 0}, "all games must be training");
    const auto no_validation = split_by_game(records, 3, SplitRatios{0.5, 0.0, 0.5});
    require(no_validation.game_counts[1] == 0, "validation ratio 0 must receive no games");
    require(no_validation.game_counts[0] + no_validation.game_counts[2] == 6, "all games must be assigned");
    validate_split_result(no_validation);
}

// {
//   責務: [test_invalid_inputs_are_rejected: 不正な比率と識別子を拒否することを検証する],
//   処理: [1: 合計が1でない比率を拒否する] [2: 負・NaNの比率を拒否する] [3: 空や重複のIDを拒否する],
//   引数: [],
//   戻り値: []
// }
void test_invalid_inputs_are_rejected() {
    const auto records = make_records(3, 1);
    expect_invalid([&] { split_by_game(records, 1, SplitRatios{0.9, 0.0, 0.0}); }, "sum must be 1");
    expect_invalid([&] { split_by_game(records, 1, SplitRatios{-0.5, 1.0, 0.5}); }, "negative ratio");
    expect_invalid([&] { split_by_game(records, 1, SplitRatios{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0}); },
                   "NaN ratio");

    std::vector<SplitRecord> empty_id{{"", "game-a"}};
    expect_invalid([&] { split_by_game(empty_id, 1, SplitRatios{}); }, "empty record_id");
    std::vector<SplitRecord> empty_game{{"rec-1", ""}};
    expect_invalid([&] { split_by_game(empty_game, 1, SplitRatios{}); }, "empty game_id");
    std::vector<SplitRecord> duplicate{{"rec-1", "game-a"}, {"rec-1", "game-b"}};
    expect_invalid([&] { split_by_game(duplicate, 1, SplitRatios{}); }, "duplicate record_id");
}

// {
//   責務: [test_empty_input_gives_empty_result: 空入力で空の結果とマニフェストになることを検証する],
//   処理: [1: 空入力を分割する] [2: 件数が0で検証も通ることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_empty_input_gives_empty_result() {
    const auto result = split_by_game({}, 1, SplitRatios{});
    require(result.assignments.empty(), "empty input must give no assignments");
    require(result.game_counts == std::array<std::size_t, 3>{0, 0, 0}, "empty input must give zero games");
    validate_split_result(result);
}

// {
//   責務: [test_validator_detects_leakage: 手で壊した結果をリークとして検出することを検証する],
//   処理: [1: 同じゲームを2つの分割に入れた結果を作る] [2: 例外になることを確認する] [3: 重複record_idも検出する],
//   引数: [],
//   戻り値: []
// }
void test_validator_detects_leakage() {
    SplitResult leaked;
    leaked.assignments = {{"rec-1", "game-a", SplitName::training}, {"rec-2", "game-a", SplitName::test}};
    leaked.game_counts = {1, 0, 1};
    leaked.record_counts = {1, 0, 1};
    bool threw = false;
    try {
        validate_split_result(leaked);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    require(threw, "validator must detect a game leaking across splits");

    SplitResult duplicated;
    duplicated.assignments = {{"rec-1", "game-a", SplitName::training}, {"rec-1", "game-b", SplitName::training}};
    duplicated.game_counts = {2, 0, 0};
    duplicated.record_counts = {2, 0, 0};
    threw = false;
    try {
        validate_split_result(duplicated);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    require(threw, "validator must detect a duplicate record_id");

    SplitResult out_of_range;
    out_of_range.assignments = {{"rec-1", "game-a", static_cast<SplitName>(7)}};
    threw = false;
    try {
        validate_split_result(out_of_range);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    require(threw, "validator must reject an out-of-range split value");
}

// {
//   責務: [test_coverage_detects_missing_records: 入力と分割結果の過不足・重複・ゲームIDの不一致を検出することを検証する（#42）],
//   処理: [1: 正しい結果が通ることを確認する] [2: 結果から1件欠けた場合を検出する] [3: 入力に無いレコードが結果にある場合を検出する]
//        [4: 入力にrecord_idの重複がある場合を検出する] [5: ゲームIDが入力と異なる場合を検出する],
//   引数: [],
//   戻り値: []
// }
void test_coverage_detects_missing_records() {
    const std::vector<SplitRecord> records = {{"rec-1", "game-a"}, {"rec-2", "game-a"}, {"rec-3", "game-b"}};
    const SplitResult result = split_by_game(records, 7, SplitRatios{0.5, 0.25, 0.25});
    // 正しい結果は例外を出さない（例外が出ればmainが失敗を返す）
    validate_split_coverage(records, result);

    auto throws = [](const std::vector<SplitRecord>& input, const SplitResult& split_result) {
        try {
            validate_split_coverage(input, split_result);
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };

    SplitResult missing = result;
    missing.assignments.pop_back();
    require(throws(records, missing), "coverage must detect a record missing from the result");

    const std::vector<SplitRecord> extra_input = {{"rec-1", "game-a"}, {"rec-2", "game-a"}, {"rec-3", "game-b"}, {"rec-4", "game-c"}};
    require(throws(extra_input, result), "coverage must detect an input record absent from the result");

    SplitResult wrong_game = result;
    wrong_game.assignments[0].game_id = "game-z";
    require(throws(records, wrong_game), "coverage must detect a game_id that differs from the input");

    const std::vector<SplitRecord> duplicated_input = {{"rec-1", "game-a"}, {"rec-1", "game-a"}};
    SplitResult two = {};
    two.assignments = {{"rec-1", "game-a", SplitName::training}, {"rec-2", "game-a", SplitName::training}};
    require(throws(duplicated_input, two), "coverage must detect a duplicate record_id in the input");
}

// {
//   責務: [test_manifest_escapes_strings: マニフェストのゲームIDが安全にエスケープされることを検証する],
//   処理: [1: 引用符・円記号・制御文字を含むゲームIDで分割する] [2: エスケープ済みの表記と改行なしを確認する],
//   引数: [],
//   戻り値: []
// }
void test_manifest_escapes_strings() {
    const std::vector<SplitRecord> records{{"rec-1", "game\"quote\\slash\n"}};
    const auto json = to_manifest_json(split_by_game(records, 1, SplitRatios{1.0, 0.0, 0.0}));
    require(json.find("game\\\"quote\\\\slash\\u000a") != std::string::npos, "game id must be escaped");
    require(json.find('\n') == std::string::npos, "manifest must be one line");
}

// {
//   責務: [test_manifest_contains_settings: マニフェストにseed・比率・件数が含まれることを検証する],
//   処理: [1: 分割結果のマニフェストを作る] [2: 主要な値が含まれることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_manifest_contains_settings() {
    const auto records = make_records(10, 1);
    const auto json = to_manifest_json(split_by_game(records, 42, SplitRatios{0.8, 0.1, 0.1}));
    require(json.find("\"seed\":42") != std::string::npos, "manifest must contain seed");
    require(json.find("\"training\":8") != std::string::npos, "manifest must contain game counts");
    require(json.find("\"games\":{") != std::string::npos, "manifest must contain game lists");
}

// {
//   責務: [test_write_manifest_matches_json: マニフェストの出力が1行のJSONと改行1つになり、同じ入力で同じ内容になることを検証する（#42）],
//   処理: [1: 分割結果を出力ストリームへ書く] [2: 出力がto_manifest_jsonと改行1つの組み合わせであることを確認する]
//        [3: 同じ分割結果を2回書いて内容が一致することを確認する],
//   引数: [],
//   戻り値: []
// }
void test_write_manifest_matches_json() {
    const auto records = make_records(10, 1);
    const auto result = split_by_game(records, 42, SplitRatios{0.8, 0.1, 0.1});

    std::ostringstream first;
    write_manifest(first, result);
    require(first.str() == to_manifest_json(result) + "\n", "write_manifest must write the manifest JSON followed by one newline");

    std::ostringstream second;
    write_manifest(second, result);
    require(first.str() == second.str(), "write_manifest must produce the same output for the same result");
}

} // namespace

int main() {
    try {
        test_counts_follow_ratios();
        test_no_game_leaks();
        test_input_order_does_not_matter();
        test_seed_controls_assignment();
        test_zero_ratio_gives_empty_split();
        test_invalid_inputs_are_rejected();
        test_empty_input_gives_empty_result();
        test_validator_detects_leakage();
        test_coverage_detects_missing_records();
        test_manifest_escapes_strings();
        test_manifest_contains_settings();
        test_write_manifest_matches_json();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_dataset_splitter_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
