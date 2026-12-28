#include "kadoka/league/rating_rebuild.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::league::RatingStore;
using kadoka::league::recover_rating_store;
using kadoka::league::serialize_rating_store;
using kadoka::match_result_store::MatchRecord;
using kadoka::match_result_store::MatchResult;
using kadoka::match_result_store::MatchResultStore;

// {
//   責務: [expect: 成立しない条件をテスト失敗にする]
//   引数: [condition: 期待する条件] [message: 失敗理由]
// }
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_rejected: 正本との照合がruntime_errorで拒否されることを検証する]
//   引数: [current: 照合するRatingStore] [records: 正本] [message: 例外が出なかった時の失敗理由]
// }
void expect_rejected(const RatingStore& current, const std::vector<MatchRecord>& records, const char* message) {
    try {
        (void)recover_rating_store(current, records);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [participant: テスト用の固定ParticipantIdを作る]
//   引数: [digit: 64桁を埋める小文字hex1文字]
//   戻り値: [sha256形式のID]
// }
std::string participant(char digit) {
    return "sha256:" + std::string(64, digit);
}

// {
//   責務: [record: 固定の対局レコードを作る]
//   引数: [match_id: 対局ID] [sente: 先手ID] [gote: 後手ID] [result: 結果]
//   戻り値: [検証を通るMatchRecord]
// }
MatchRecord record(const std::string& match_id, const std::string& sente, const std::string& gote, MatchResult result) {
    return {match_id, sente, gote, {60000, 1000, std::nullopt}, result, "01ARZ3NDEKTSV4RRFFQ69G5FAV"};
}

} // namespace

// {
//   責務: [main: 正本の固定ログからの再構築、末尾復旧、破損の拒否を検証する]
//   戻り値: [全検証成功時0]
// }
int main() {
    const std::string a = participant('a');
    const std::string b = participant('b');
    const std::string c = participant('c');
    const std::vector<kadoka::best::ParticipantId> ids = {{a}, {b}, {c}};
    // 対局IDの昇順と一致しない並びと、Ratingに反映しない未完了の対局を含む固定ログ
    const std::vector<MatchRecord> log = {
        record("match-0007", a, b, MatchResult::win_sente),  record("match-0002", b, c, MatchResult::draw),
        record("match-0009", a, c, MatchResult::incomplete), record("match-0005", c, a, MatchResult::win_gote),
        record("match-0001", a, c, MatchResult::win_sente),
    };

    const std::filesystem::path path = "kadoka_rating_rebuild_test.jsonl";
    std::filesystem::remove(path);
    MatchResultStore results(path);
    for (const MatchRecord& entry : log)
        results.append(entry);
    const std::vector<MatchRecord> loaded = results.load();

    // 正常経路: 確定した4局を到着順にcommitする
    RatingStore normal(ids);
    normal.record_result({"match-0007", {a}, {b}, kadoka::league::GameResult::black_win});
    normal.record_result({"match-0002", {b}, {c}, kadoka::league::GameResult::draw});
    const RatingStore half = normal;
    normal.record_result({"match-0005", {c}, {a}, kadoka::league::GameResult::white_win});
    normal.record_result({"match-0001", {a}, {c}, kadoka::league::GameResult::black_win});
    const std::string expected = serialize_rating_store(normal);

    const auto rebuilt = recover_rating_store(RatingStore(ids), loaded);
    expect(rebuilt.recovered == 4 && serialize_rating_store(rebuilt.store) == expected,
           "rebuilding from confirmed records should match the normal path");

    // 中断・再開: 保存済みの前半を復元し、未反映の末尾だけを適用する
    const RatingStore restarted = kadoka::league::deserialize_rating_store(serialize_rating_store(half));
    const auto resumed = recover_rating_store(restarted, loaded);
    expect(resumed.recovered == 2 && serialize_rating_store(resumed.store) == expected,
           "resume should apply only the missing tail");
    const auto unchanged = recover_rating_store(resumed.store, loaded);
    expect(unchanged.recovered == 0 && serialize_rating_store(unchanged.store) == expected,
           "a fully applied store should stay unchanged");

    // Rating保存文書が行の境界で切れた場合は文書だけでは検出できないが、正本との照合で末尾を復旧する
    const std::string cut = expected.substr(0, expected.rfind('\n', expected.size() - 2) + 1);
    const auto repaired = recover_rating_store(kadoka::league::deserialize_rating_store(cut), loaded);
    expect(repaired.recovered == 1 && serialize_rating_store(repaired.store) == expected,
           "a rating document cut at a row boundary should be recovered from confirmed records");

    // 正本の破損: 末尾の欠落、順序入替、同じ対局IDの重複と矛盾、結果の改変、未知の参加者、不正な対局ID
    std::vector<MatchRecord> broken = loaded;
    broken.pop_back();
    expect_rejected(normal, broken, "missing confirmed games should be rejected");
    broken = loaded;
    std::swap(broken[0], broken[1]);
    expect_rejected(normal, broken, "reordered confirmed games should be rejected");
    broken = loaded;
    broken.push_back(loaded.front());
    expect_rejected(normal, broken, "a repeated match ID should be rejected");
    broken.back().result = MatchResult::draw;
    expect_rejected(RatingStore(ids), broken, "a conflicting match ID should be rejected");
    broken = loaded;
    broken[1].result = MatchResult::win_sente;
    expect_rejected(normal, broken, "a changed result in the middle should be rejected");
    broken = loaded;
    broken.back().gote = participant('d');
    expect_rejected(RatingStore(ids), broken, "an unknown participant version should be rejected");
    broken = loaded;
    broken.back().match_id = "bad id";
    expect_rejected(RatingStore(ids), broken, "an invalid match ID should be rejected");

    // 正本ファイルの末尾が行の途中で切れた場合は、読み込みの時点で失敗する
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 10);
    bool load_failed = false;
    try {
        (void)results.load();
    } catch (const std::invalid_argument&) {
        load_failed = true;
    }
    expect(load_failed, "a truncated confirmed log should fail to load");
    std::filesystem::remove(path);
    return 0;
}
