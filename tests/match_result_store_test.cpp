#include "kadoka/match_result_store/match_result_store.hpp"
#include "kadoka/runtime/game_history.hpp"

#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace mrs = kadoka::match_result_store;

// GameRecord の game_id として有効な固定 ULID（26文字の canonical 形式）
const std::string kValidGameId = "01ARZ3NDEKTSV4RRFFQ69G5FAV";

// テスト用の一時ファイルを置く場所
const std::filesystem::path kScratchDir = std::filesystem::temp_directory_path() / "kadoka_match_result_store_test";

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
//   戻り値: [なし]
//   副作用: [条件が偽なら例外を投げる]
//   エラー: [std::runtime_error: 条件が偽のとき]
// }
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_invalid: 処理がstd::invalid_argumentを投げることを確かめる]
//   処理: [1: 処理を実行する] [2: invalid_argumentなら成功とする]
//   引数: [action: 実行する処理] [message: 失敗理由]
//   戻り値: [なし]
//   副作用: [処理を1回実行する]
//   エラー: [std::runtime_error: invalid_argumentが投げられなかったとき]
// }
void expect_invalid(const std::function<void()>& action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, message);
}

// {
//   責務: [make_record: 検証の通る基準の対局レコードを作る]
//   処理: [1: 秒読み設定の対局を組み立てる] [2: record_referenceに有効なGameRecord game_idを入れる]
//   引数: [match_id: 対局ID]
//   戻り値: [有効な対局レコード]
//   副作用: [なし]
//   エラー: [なし]
// }
mrs::MatchRecord make_record(const std::string& match_id) {
    mrs::MatchRecord record;
    record.match_id = match_id;
    record.sente = "alpha";
    record.gote = "beta";
    record.time_config.main_ms = 600000;
    record.time_config.byoyomi_ms = 1000;
    record.result = mrs::MatchResult::win_sente;
    record.record_reference = kValidGameId;
    return record;
}

// {
//   責務: [same_record: 2つの対局レコードが全項目で一致するか調べる]
//   引数: [left: 比較元] [right: 比較先]
//   戻り値: [全項目が一致すればtrue]
//   副作用: [なし]
//   エラー: [なし]
// }
bool same_record(const mrs::MatchRecord& left, const mrs::MatchRecord& right) {
    return left.match_id == right.match_id && left.sente == right.sente && left.gote == right.gote &&
           left.time_config.main_ms == right.time_config.main_ms &&
           left.time_config.byoyomi_ms == right.time_config.byoyomi_ms &&
           left.time_config.per_move_ms == right.time_config.per_move_ms && left.result == right.result &&
           left.record_reference == right.record_reference;
}

} // namespace

int main() {
    std::filesystem::create_directories(kScratchDir);
    const std::filesystem::path store_path = kScratchDir / "match_result_store_test.jsonl";
    std::filesystem::remove(store_path);

    // 持ち時間の設定（秒読み・一手時間）を両方通す
    {
        mrs::MatchRecord byoyomi = make_record("match-1");
        mrs::MatchRecord per_move = make_record("match-2");
        per_move.time_config.byoyomi_ms.reset();
        per_move.time_config.per_move_ms = 5000;
        per_move.result = mrs::MatchResult::draw;
        mrs::MatchRecord escaped = make_record("match-\"3\"\n");
        escaped.result = mrs::MatchResult::incomplete;

        mrs::MatchResultStore store(store_path);
        store.append(byoyomi);
        store.append(per_move);
        store.append(escaped);

        const std::vector<mrs::MatchRecord> loaded = store.load();
        expect(loaded.size() == 3, "round-trip should load every appended record");
        expect(same_record(loaded[0], byoyomi), "byoyomi record should round-trip");
        expect(same_record(loaded[1], per_move), "per_move record should round-trip");
        expect(same_record(loaded[2], escaped), "escaped match_id should round-trip");
    }

    // 同じ match_id の二重 append は拒否し、保存内容は変えない
    {
        mrs::MatchResultStore store(store_path);
        expect_invalid([&] { store.append(make_record("match-1")); }, "duplicate match_id should be rejected");
        expect(store.load().size() == 3, "rejected append should not change the store");
    }

    // 検証違反は書き込みも解析も invalid_argument になる
    {
        mrs::MatchRecord same_side = make_record("match-same");
        same_side.gote = same_side.sente;
        expect_invalid([&] { mrs::validate_match_record(same_side); }, "sente equal to gote should be rejected");

        mrs::MatchRecord empty_id = make_record("");
        expect_invalid([&] { mrs::validate_match_record(empty_id); }, "empty match_id should be rejected");

        mrs::MatchRecord both_time = make_record("match-both");
        both_time.time_config.per_move_ms = 1000;
        expect_invalid([&] { mrs::validate_match_record(both_time); }, "both time kinds should be rejected");

        mrs::MatchRecord no_time = make_record("match-none");
        no_time.time_config.byoyomi_ms.reset();
        expect_invalid([&] { mrs::validate_match_record(no_time); }, "no time kind should be rejected");

        mrs::MatchResultStore store(store_path);
        expect_invalid([&] { store.append(same_side); }, "append should reject invalid records");
    }

    // record_reference は GameRecord の game_id（canonical ULID）だけを受け付ける
    {
        expect(kadoka::shogi::runtime::is_valid_ulid(kValidGameId), "fixed test game_id should be a valid ULID");
        mrs::validate_match_record(make_record("match-ref-ok"));

        mrs::MatchRecord path_ref = make_record("match-ref-path");
        path_ref.record_reference = "records/x.json";
        expect_invalid([&] { mrs::validate_match_record(path_ref); }, "path-like record_reference should be rejected");

        mrs::MatchRecord empty_ref = make_record("match-ref-empty");
        empty_ref.record_reference = "";
        expect_invalid([&] { mrs::validate_match_record(empty_ref); }, "empty record_reference should be rejected");

        mrs::MatchRecord lower_ref = make_record("match-ref-lower");
        lower_ref.record_reference = "01arz3ndektsv4rrffq69g5fav";
        expect_invalid([&] { mrs::validate_match_record(lower_ref); }, "lowercase ULID should be rejected");

        mrs::MatchResultStore store(store_path);
        const std::size_t before = store.load().size();
        expect_invalid([&] { store.append(path_ref); }, "append should reject a path-like record_reference");
        expect_invalid([&] { store.append(empty_ref); }, "append should reject an empty record_reference");
        expect_invalid([&] { store.append(lower_ref); }, "append should reject a lowercase ULID");
        expect(store.load().size() == before, "rejected record_reference should not change the store");
    }

    // 形式が違う行は解析で拒否する
    {
        const std::string unknown_result =
            R"({"match_id":"x","sente":"a","gote":"b","time_config":{"main_ms":1,"byoyomi_ms":1},)"
            R"("result":"lose_sente","record_reference":"01ARZ3NDEKTSV4RRFFQ69G5FAV"})";
        expect_invalid([&] { (void)mrs::parse_match_record(unknown_result); }, "unknown result should be rejected");

        const std::string missing_key = R"({"match_id":"x","sente":"a","time_config":{"main_ms":1,"byoyomi_ms":1},)"
                                        R"("result":"draw","record_reference":"01ARZ3NDEKTSV4RRFFQ69G5FAV"})";
        expect_invalid([&] { (void)mrs::parse_match_record(missing_key); }, "missing key should be rejected");

        const std::string wrong_type =
            R"({"match_id":"x","sente":"a","gote":"b","time_config":{"main_ms":"1","byoyomi_ms":1},)"
            R"("result":"draw","record_reference":"01ARZ3NDEKTSV4RRFFQ69G5FAV"})";
        expect_invalid([&] { (void)mrs::parse_match_record(wrong_type); }, "wrong value type should be rejected");
    }

    // キー欠落の行を含むファイルの load は invalid_argument になる
    {
        const std::filesystem::path broken_path = kScratchDir / "match_result_store_broken.jsonl";
        {
            std::ofstream out(broken_path);
            out << R"({"match_id":"x","sente":"a","gote":"b","time_config":{"main_ms":1,"byoyomi_ms":1},)"
                << R"("record_reference":"01ARZ3NDEKTSV4RRFFQ69G5FAV"})" << '\n';
        }
        mrs::MatchResultStore broken(broken_path);
        expect_invalid([&] { (void)broken.load(); }, "load should reject a line with a missing key");
        std::filesystem::remove(broken_path);
    }

    // 末尾改行のない1行のファイルへ追記しても、既存行と新行は連結されない
    {
        const std::filesystem::path no_newline_path = kScratchDir / "match_result_store_no_newline.jsonl";
        {
            std::ofstream out(no_newline_path, std::ios::binary);
            out << mrs::serialize_match_record(make_record("match-no-newline"));
        }
        mrs::MatchResultStore no_newline(no_newline_path);
        no_newline.append(make_record("match-appended"));
        const std::vector<mrs::MatchRecord> loaded = no_newline.load();
        expect(loaded.size() == 2, "append after a line without trailing newline should load two records");
        expect(loaded[0].match_id == "match-no-newline", "the existing record should be kept first");
        expect(loaded[1].match_id == "match-appended", "the appended record should follow");
        std::filesystem::remove(no_newline_path);
    }

    // 同じ match_id の行が2行あるファイルの load は invalid_argument になる
    {
        const std::filesystem::path dup_path = kScratchDir / "match_result_store_duplicate.jsonl";
        {
            std::ofstream out(dup_path);
            const std::string line = mrs::serialize_match_record(make_record("match-dup"));
            out << line << '\n' << line << '\n';
        }
        mrs::MatchResultStore dup(dup_path);
        expect_invalid([&] { (void)dup.load(); }, "load should reject duplicate match_id lines");
        std::filesystem::remove(dup_path);
    }

    // 秒読みと一手時間を両方持つ行は解析で拒否する
    {
        const std::string both_kinds =
            R"({"match_id":"x","sente":"a","gote":"b","time_config":{"main_ms":1,"byoyomi_ms":1,"per_move_ms":1},)"
            R"("result":"draw","record_reference":"01ARZ3NDEKTSV4RRFFQ69G5FAV"})";
        expect_invalid([&] { (void)mrs::parse_match_record(both_kinds); },
                       "both time kinds should be rejected on parse");
    }

    // 時間の値は10進の非負整数だけを受け、数値リテラルとして拒否する
    {
        const std::vector<std::string> bad_numbers = {"1.5", "1e3", "-1", "01"};
        for (const std::string& number : bad_numbers) {
            const std::string bad_main =
                R"({"match_id":"x","sente":"a","gote":"b","time_config":{"main_ms":)" + number +
                R"(,"byoyomi_ms":1},"result":"draw","record_reference":"01ARZ3NDEKTSV4RRFFQ69G5FAV"})";
            expect_invalid([&] { (void)mrs::parse_match_record(bad_main); }, "non-integer main_ms should be rejected");

            const std::string bad_byoyomi =
                R"({"match_id":"x","sente":"a","gote":"b","time_config":{"main_ms":1,"byoyomi_ms":)" + number +
                R"(},"result":"draw","record_reference":"01ARZ3NDEKTSV4RRFFQ69G5FAV"})";
            expect_invalid([&] { (void)mrs::parse_match_record(bad_byoyomi); },
                           "non-integer byoyomi_ms should be rejected");
        }
    }

    std::filesystem::remove(store_path);
    return 0;
}
