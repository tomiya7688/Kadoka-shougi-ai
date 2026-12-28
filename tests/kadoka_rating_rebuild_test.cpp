#include "kadoka/league/rating_rebuild.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::best::ParticipantId;
using kadoka::match_result_store::MatchRecord;
using kadoka::match_result_store::MatchResult;
using kadoka::match_result_store::MatchResultStore;

// {
//   責務: [expect: 失敗した契約検証をテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
// }
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_throw: 指定した例外型が送出されることを検証する]
//   引数: [action: 実行する処理] [message: 例外が出なかった時の失敗理由]
// }
template <typename Error, typename Action> void expect_throw(Action&& action, const char* message) {
    try {
        action();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [record: 固定の持ち時間と棋譜参照を持つ対局レコードを作る]
//   引数: [match_id: 対局ID] [sente: 先手] [gote: 後手] [result: 結果]
//   戻り値: [MatchRecord]
// }
MatchRecord record(const std::string& match_id, const ParticipantId& sente, const ParticipantId& gote,
                   MatchResult result) {
    return {match_id, sente.value, gote.value, {60000, 1000, std::nullopt}, result, "01ARZ3NDEKTSV4RRFFQ69G5FAV"};
}

// {
//   責務: [write_document: 破損を注入した内容で対局結果ストアのファイルを置き換える]
//   引数: [path: 保存先] [document: 書き込む内容]
// }
void write_document(const std::filesystem::path& path, const std::string& document) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << document;
}

// {
//   責務: [join_records: レコード一覧を1行1対局の文書にする]
//   引数: [records: 並べるレコード]
//   戻り値: [各行をLFで終えた文書]
// }
std::string join_records(const std::vector<MatchRecord>& records) {
    std::string document;
    for (const MatchRecord& item : records)
        document += kadoka::match_result_store::serialize_match_record(item) + "\n";
    return document;
}

} // namespace

// {
//   責務: [main: 対局結果ストアからの再構築、中断・再開の一致、破損の報告を検証する（#562）]
//   戻り値: [全検証成功時0]
// }
int main() {
    using kadoka::league::rebuild_rating_store;
    using kadoka::league::recover_rating_store;
    using kadoka::league::serialize_rating_store;

    const ParticipantId first{"sha256:" + std::string(64, '1')};
    const ParticipantId second{"sha256:" + std::string(64, '2')};
    const ParticipantId third{"sha256:" + std::string(64, '3')};
    const std::vector<ParticipantId> participants{first, second, third};

    // 対局IDの昇順と一致しない固定ログ。incompleteはratingに反映しない
    const std::vector<MatchRecord> log = {
        record("match-0007", first, second, MatchResult::win_sente),
        record("match-0002", second, third, MatchResult::draw),
        record("match-0004", first, second, MatchResult::incomplete),
        record("match-0005", third, first, MatchResult::win_gote),
        record("match-0001", first, third, MatchResult::win_sente),
    };

    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "kadoka_rating_rebuild_test";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    const std::filesystem::path path = directory / "results.jsonl";
    const MatchResultStore results(path);

    // 正常完走: 1局ごとに正本へ追記してratingへ反映する
    MatchResultStore writer(path);
    kadoka::league::RatingStore live(participants);
    for (const MatchRecord& item : log) {
        writer.append(item);
        recover_rating_store(live, results.load());
    }
    const std::string complete = serialize_rating_store(live);
    expect(live.history().size() == 4, "incomplete games must not be rated");
    expect(live.history().front().match_id == "match-0007" && live.history().back().match_id == "match-0001" &&
               live.history().back().black.value == first.value,
           "history should keep match IDs, log order, and participant versions");
    expect(serialize_rating_store(rebuild_rating_store(participants, results.load())) == complete,
           "rebuilding from the confirmed log should match the live path");

    // 中断・再開: 途中の保存状態から復元し、未反映の末尾だけを適用する
    for (std::size_t kept = 0; kept <= log.size(); ++kept) {
        const std::vector<MatchRecord> head(log.begin(), log.begin() + static_cast<std::ptrdiff_t>(kept));
        auto resumed =
            kadoka::league::deserialize_rating_store(serialize_rating_store(rebuild_rating_store(participants, head)));
        recover_rating_store(resumed, results.load());
        expect(serialize_rating_store(resumed) == complete, "every interruption point should converge");
        expect(recover_rating_store(resumed, results.load()) == 0, "recovering twice should apply nothing");
    }

    // 末尾切断: 行の途中で切れた正本は読み込みで失敗する
    const std::string document = join_records(log);
    write_document(path, document.substr(0, document.size() - 10));
    expect_throw<std::invalid_argument>([&] { (void)results.load(); }, "a truncated last record should be reported");

    // 末尾の行ごとの欠落: 保存済みratingより正本が短いので報告し、状態を変えない
    write_document(path, join_records({log.begin(), log.end() - 1}));
    kadoka::league::RatingStore saved = live;
    expect_throw<std::runtime_error>([&] { recover_rating_store(saved, results.load()); },
                                     "a log shorter than the history should be reported");
    expect(serialize_rating_store(saved) == complete, "a failed recovery must not change the store");

    // 重複と矛盾ID: 同一内容でも結果違いでも拒否する
    for (const MatchResult result : {MatchResult::win_sente, MatchResult::draw}) {
        std::vector<MatchRecord> repeated = log;
        repeated.push_back(record("match-0007", first, second, result));
        write_document(path, join_records(repeated));
        expect_throw<std::invalid_argument>([&] { (void)results.load(); }, "a repeated match ID should be reported");
        expect_throw<std::runtime_error>([&] { (void)rebuild_rating_store(participants, repeated); },
                                         "rebuild should reject a repeated match ID");
    }

    // 順序入替と途中の書き換え: 保存済み履歴との照合で報告する
    std::vector<MatchRecord> swapped = log;
    std::swap(swapped[0], swapped[1]);
    std::vector<MatchRecord> rewritten = log;
    rewritten[1].result = MatchResult::win_gote;
    for (const auto& damaged : {swapped, rewritten}) {
        write_document(path, join_records(damaged));
        expect_throw<std::runtime_error>([&] { recover_rating_store(saved, results.load()); },
                                         "reordered or rewritten history should be reported");
        expect(serialize_rating_store(saved) == complete, "a failed recovery must not change the store");
    }

    // 未反映の末尾に不正がある場合は、有効な分も反映しない
    std::vector<MatchRecord> unknown = log;
    unknown.push_back(record("match-0008", first, second, MatchResult::draw));
    unknown.push_back(record("match-0009", first, {"sha256:" + std::string(64, '9')}, MatchResult::draw));
    expect_throw<std::runtime_error>([&] { recover_rating_store(saved, unknown); },
                                     "an unknown participant should be reported");
    expect(serialize_rating_store(saved) == complete, "a partially valid tail must not be applied");

    std::filesystem::remove_all(directory);
    return 0;
}
