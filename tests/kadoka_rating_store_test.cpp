#include "kadoka/league/rating_store.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する]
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
//   責務: [make_registry: 3参加者を持つRatingテスト用Registryを作る]
//   戻り値: [有効な参加者3名のRegistry]
// }
kadoka::best::ParticipantRegistry make_registry() {
    kadoka::best::ParticipantRegistry registry;
    for (const std::string& family : {"alpha", "beta", "gamma"}) {
        kadoka::best::Participant participant;
        participant.family = family;
        participant.model_id = family + ".model";
        participant.model_version = "1.0.0";
        participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "8"}});
        participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "usi"}});
        participant.time_control_config_hash = kadoka::best::compute_config_hash({{"byoyomi_ms", "1000"}});
        participant.id = kadoka::best::participant_id(participant);
        registry.register_participant(std::move(participant));
    }
    return registry;
}

// {
//   責務: [outcome: 対局IDと確定結果からテスト用の結果を作る]
//   引数: [match_id: 対局ID] [black: 先手ID] [white: 後手ID] [result: 結果]
//   戻り値: [GameOutcome]
// }
kadoka::league::GameOutcome outcome(const std::string& match_id, const kadoka::best::ParticipantId& black,
                                    const kadoka::best::ParticipantId& white, kadoka::league::GameResult result) {
    return kadoka::league::GameOutcome{match_id, black, white, result};
}

// {
//   責務: [to_legacy_v1: v2文書をv1形式（対局IDの列なし）へ変換する]
//   引数: [v2: 変換元のv2文書]
//   戻り値: [v1文書]
//   補足: [G行の3番目のfield（対局ID）を取り除き、headerをv1に書き換える]
// }
std::string to_legacy_v1(const std::string& v2) {
    std::string output = "kadoka.rating_store.v1\n";
    std::size_t start = v2.find('\n') + 1;
    while (start < v2.size()) {
        const std::size_t end = v2.find('\n', start);
        const std::string line = v2.substr(start, end - start);
        start = end + 1;
        if (line.rfind("G\t", 0) != 0) {
            output += line + "\n";
            continue;
        }
        std::vector<std::string> fields;
        std::size_t field_start = 0;
        while (true) {
            const std::size_t tab = line.find('\t', field_start);
            fields.push_back(
                line.substr(field_start, tab == std::string::npos ? std::string::npos : tab - field_start));
            if (tab == std::string::npos)
                break;
            field_start = tab + 1;
        }
        fields.erase(fields.begin() + 2);
        std::string rebuilt;
        for (const std::string& field : fields)
            rebuilt += field + "\t";
        rebuilt.pop_back();
        output += rebuilt + "\n";
    }
    return output;
}

// {
//   責務: [split_document_lines: 保存文書をLF区切りの行一覧へ分割する（#562）]
//   引数: [document: 分割する保存文書（各行はLFで終わる）]
//   戻り値: [改行を除いた行の一覧]
// }
std::vector<std::string> split_document_lines(const std::string& document) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < document.size()) {
        const std::size_t end = document.find('\n', start);
        lines.push_back(document.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

// {
//   責務: [join_document_lines: 行一覧を各行LF終わりの保存文書へ戻す（#562）]
//   引数: [rows: 改行を除いた行の一覧]
//   戻り値: [各行をLFで終えた保存文書]
// }
std::string join_document_lines(const std::vector<std::string>& rows) {
    std::string document;
    for (const std::string& row : rows)
        document += row + "\n";
    return document;
}

// {
//   責務: [fixed_match_log: 再構築試験に使う固定の対局ログをcommit順で作る（#562）]
//   引数: [first: 1番目の参加者ID] [second: 2番目の参加者ID] [third: 3番目の参加者ID]
//   戻り値: [対局IDの昇順と一致しない並びを含む6局の確定結果]
//   補足: [乱数や時刻を使わず、同じ入力から常に同じ一覧を返す]
// }
std::vector<kadoka::league::GameOutcome> fixed_match_log(const kadoka::best::ParticipantId& first,
                                                         const kadoka::best::ParticipantId& second,
                                                         const kadoka::best::ParticipantId& third) {
    using kadoka::league::GameResult;
    return {
        outcome("match-0007", first, second, GameResult::black_win),
        outcome("match-0002", second, third, GameResult::draw),
        outcome("match-0005", third, first, GameResult::white_win),
        outcome("match-0001", first, third, GameResult::black_win),
        outcome("match-0006", second, first, GameResult::white_win),
        outcome("match-0003", third, second, GameResult::draw),
    };
}

} // namespace

// {
//   責務: [main: 対局IDの冪等commit、競合拒否、並列結果の決定的順序、クラッシュ後の再送、v1移行、入力拒否、固定ログの再構築と破損検出、行境界の末尾切断からの復旧、参加者版の保持を検証する]
//   戻り値: [全検証成功時0]
// }
int main() {
    using kadoka::league::CommitStatus;
    using kadoka::league::GameResult;
    using kadoka::league::RatingStore;

    const auto registry = make_registry();
    const auto first = registry.participants().begin()->second.id;
    const auto second = std::next(registry.participants().begin())->second.id;
    const auto third = std::next(std::next(registry.participants().begin()))->second.id;

    // 単局の更新値（Glicko-1）と対局IDの記録
    RatingStore store(registry);
    expect(store.record_result(outcome("game-0001", first, second, GameResult::black_win)) == CommitStatus::applied,
           "a new match ID should be applied");
    const auto* after_first_win = store.find(first);
    const auto* after_second_loss = store.find(second);
    expect(std::abs(after_first_win->rating - 1662.2120014703455) < 1e-8 &&
               std::abs(after_first_win->uncertainty - 290.23050778223865) < 1e-8,
           "single-game update should match independently calculated Glicko-1 values");
    expect(after_second_loss->rating < 1500.0 && after_first_win->games == 1 && after_second_loss->games == 1,
           "loser rating should decrease and both game counts should advance");
    expect(store.history().size() == 1 && store.history().front().sequence == 1 &&
               store.history().front().match_id == "game-0001",
           "history should record the match ID with a contiguous sequence");

    // 同じ対局IDの同一結果は冪等に無視する（二重適用しない）
    const std::string before_duplicate = kadoka::league::serialize_rating_store(store);
    expect(store.record_result(outcome("game-0001", first, second, GameResult::black_win)) == CommitStatus::duplicate,
           "re-sending the same committed result should be reported as duplicate");
    expect(kadoka::league::serialize_rating_store(store) == before_duplicate,
           "a duplicate commit must not change ratings, games, or history");
    expect(store.find(first)->games == 1 && store.history().size() == 1,
           "a duplicate commit must not double-apply the game");

    // 同じ対局IDで結果や対局者が違うものは競合として拒否し、状態を変えない
    expect_throw<std::invalid_argument>(
        [&] { store.record_result(outcome("game-0001", first, second, GameResult::draw)); },
        "a different result for a committed match ID should be rejected");
    expect_throw<std::invalid_argument>(
        [&] { store.record_result(outcome("game-0001", second, first, GameResult::black_win)); },
        "swapped players for a committed match ID should be rejected");
    expect(kadoka::league::serialize_rating_store(store) == before_duplicate,
           "rejected conflicting commits must leave the store unchanged");

    // 対局IDの形式が不正なものは拒否する
    for (const std::string& bad_id : {std::string(""), std::string("a b"), std::string("a\tb"), std::string("a\nb"),
                                      std::string(129, 'a'), std::string("対局")}) {
        expect_throw<std::invalid_argument>(
            [&] { store.record_result(outcome(bad_id, first, second, GameResult::draw)); },
            "invalid match IDs should be rejected");
    }

    // 並列に完了した結果は、到着順に依らず対局ID順に適用されて同じ状態になる
    const std::vector<kadoka::league::GameOutcome> batch = {
        outcome("game-0003", second, third, GameResult::draw),
        outcome("game-0002", third, first, GameResult::white_win),
        outcome("game-0004", first, third, GameResult::black_win),
        outcome("game-0005", second, first, GameResult::white_win),
    };
    std::vector<std::size_t> order = {0, 1, 2, 3};
    RatingStore reference(registry);
    expect(reference.record_results({batch[0], batch[1], batch[2], batch[3]}) == 4,
           "a batch of new matches should apply every match");
    const std::string expected_state = kadoka::league::serialize_rating_store(reference);
    std::size_t permutations = 0;
    do {
        std::vector<kadoka::league::GameOutcome> arrival;
        for (const std::size_t index : order)
            arrival.push_back(batch[index]);
        RatingStore arrived(registry);
        expect(arrived.record_results(arrival) == 4, "every arrival order should apply every match once");
        expect(kadoka::league::serialize_rating_store(arrived) == expected_state,
               "parallel results must yield the same state for every arrival order");
        ++permutations;
    } while (std::next_permutation(order.begin(), order.end()));
    expect(permutations == 24, "all arrival orders of four results should be tested");
    expect(reference.history().front().match_id == "game-0002" && reference.history().back().match_id == "game-0005",
           "batch history should be ordered by match ID");

    // クラッシュ後の再送: 永続化した後に同じ一覧を再投入しても二重適用しない
    const std::string persisted = kadoka::league::serialize_rating_store(reference);
    RatingStore restored = kadoka::league::deserialize_rating_store(persisted);
    expect(restored.record_results(batch) == 0, "re-sending a persisted batch after a crash should apply nothing");
    expect(kadoka::league::serialize_rating_store(restored) == persisted,
           "crash retry must keep the persisted state unchanged");

    // 途中まで保存されたあとの再送: 既存分は無視し、未保存分だけが適用される
    RatingStore partial(registry);
    partial.record_results({batch[0], batch[1]});
    RatingStore resumed = kadoka::league::deserialize_rating_store(kadoka::league::serialize_rating_store(partial));
    expect(resumed.record_results(batch) == 2, "a resumed batch should apply only the unsaved matches");
    expect(kadoka::league::serialize_rating_store(resumed) == expected_state,
           "a resumed batch should converge to the same state as a single batch");

    // 1件でも競合する一覧は全体を拒否し、途中の結果を残さない
    RatingStore atomic(registry);
    atomic.record_result(outcome("game-0001", first, second, GameResult::black_win));
    const std::string before_batch = kadoka::league::serialize_rating_store(atomic);
    expect_throw<std::invalid_argument>(
        [&] {
            atomic.record_results({outcome("game-0000", second, third, GameResult::draw),
                                   outcome("game-0001", first, second, GameResult::draw)});
        },
        "a batch containing a conflicting match ID should be rejected");
    expect(kadoka::league::serialize_rating_store(atomic) == before_batch,
           "a rejected batch must not apply its valid members");

    // 一覧内の同一内容の重複は1回だけ適用する
    RatingStore duplicate_in_batch(registry);
    expect(duplicate_in_batch.record_results({outcome("game-0009", first, second, GameResult::draw),
                                              outcome("game-0009", first, second, GameResult::draw)}) == 1,
           "identical duplicates inside one batch should apply once");
    expect(duplicate_in_batch.history().size() == 1, "identical duplicates should not add history");

    // 保存と復元の往復
    const std::string serialized = kadoka::league::serialize_rating_store(store);
    expect(serialized.rfind("kadoka.rating_store.v2\n", 0) == 0, "serialization should write the v2 format");
    const auto roundtrip = kadoka::league::deserialize_rating_store(serialized);
    expect(kadoka::league::serialize_rating_store(roundtrip) == serialized, "rating history replay should be stable");
    expect(roundtrip.find(first)->rating == store.find(first)->rating, "replay should reproduce the current rating");

    // v1からの移行: 対局IDは連番から決まる移行用IDになり、更新値は一致する（#546）
    const std::string legacy = to_legacy_v1(serialized);
    expect(legacy.rfind("kadoka.rating_store.v1\n", 0) == 0, "the legacy fixture should be a v1 document");
    const auto migrated = kadoka::league::deserialize_rating_store(legacy);
    expect(migrated.history().size() == 1 && migrated.history().front().match_id == "legacy-v1-1",
           "v1 history should receive deterministic migration match IDs");
    expect(std::abs(migrated.find(first)->rating - store.find(first)->rating) < 1e-9,
           "v1 migration should reproduce the rating");
    expect(kadoka::league::serialize_rating_store(migrated).rfind("kadoka.rating_store.v2\n", 0) == 0,
           "a migrated store should be written in v2");

    // 保存内容の不正: 結果の改ざん、重複する対局ID、余分なfield
    std::string corrupted = serialized;
    const std::size_t result_position = corrupted.find("black_win");
    expect(result_position != std::string::npos, "serialized winner result should be present");
    corrupted.replace(result_position, std::string("black_win").size(), "unknown");
    expect_throw<std::runtime_error>([&] { (void)kadoka::league::deserialize_rating_store(corrupted); },
                                     "unknown persisted results should be rejected");

    const std::size_t game_line = serialized.find("G\t");
    const std::string duplicate_game = serialized.substr(game_line);
    std::string same_match_again = serialized + duplicate_game;
    same_match_again.replace(same_match_again.size() - duplicate_game.size() + 2, 1, "2");
    expect_throw<std::runtime_error>([&] { (void)kadoka::league::deserialize_rating_store(same_match_again); },
                                     "a stored document repeating a match ID should be rejected");

    expect_throw<std::runtime_error>(
        [&] { (void)kadoka::league::deserialize_rating_store(serialized + "G\t2\tx\t1\t2\t3\t4\t5\t6\t7\t8\n"); },
        "excessive fields should be rejected");

    const std::string header = "kadoka.rating_store.v2\n";
    const std::string first_record = "P\t" + first.value + "\n";
    const std::string second_record = "P\t" + second.value + "\n";
    const std::string unknown_id = "sha256:" + std::string(64, '0');
    for (const auto& invalid : {header + first_record + first_record,
                                header + first_record + second_record + "G\t1\tgame-0001\t" + first.value + "\t" +
                                    unknown_id + "\tdraw\t1500\t350\t1500\t350\n",
                                header + first_record + "G\t1\tgame-0001\t" + first.value + "\t" + first.value +
                                    "\tdraw\t1500\t350\t1500\t350\n",
                                header + first_record + second_record + "G\t1\tbad id\t" + first.value + "\t" +
                                    second.value + "\tdraw\t1500\t350\t1500\t350\n"}) {
        expect_throw<std::runtime_error>([&] { (void)kadoka::league::deserialize_rating_store(invalid); },
                                         "invalid stored participants or games should throw runtime_error");
    }

    // 改行の扱い: CRLFは受理し、末尾改行の欠落・空行・未知のheaderは拒否する
    std::string record_crlf = serialized;
    const std::size_t first_record_end = record_crlf.find('\n', record_crlf.find('\n') + 1);
    record_crlf.insert(first_record_end, 1, '\r');
    expect(kadoka::league::deserialize_rating_store(record_crlf).history().size() == 1,
           "record CRLF should be accepted");
    for (const auto& invalid : {serialized.substr(0, serialized.size() - 1), serialized + "\n",
                                std::string("kadoka.rating_store.v2\r\n"), std::string("kadoka.rating_store.v3\n")}) {
        expect_throw<std::runtime_error>([&] { (void)kadoka::league::deserialize_rating_store(invalid); },
                                         "invalid line endings, empty records, or unknown versions should be rejected");
    }

    // 固定対局ログの再構築（#562）: 正常完走と中断・再開の最終状態と履歴が一致する
    const auto log = fixed_match_log(first, second, third);
    RatingStore uninterrupted(registry);
    for (const auto& game : log)
        expect(uninterrupted.record_result(game) == CommitStatus::applied, "each fixed game should be applied once");
    const std::string complete_document = kadoka::league::serialize_rating_store(uninterrupted);

    // 途中（前半3局）で保存し、再開して全件を再送する。保存済みの前半は重複として無視される
    RatingStore before_interruption(registry);
    for (std::size_t index = 0; index < 3; ++index)
        expect(before_interruption.record_result(log[index]) == CommitStatus::applied,
               "the first half of the fixed log should be applied");
    RatingStore after_restart =
        kadoka::league::deserialize_rating_store(kadoka::league::serialize_rating_store(before_interruption));
    for (std::size_t index = 0; index < log.size(); ++index) {
        const CommitStatus expected = index < 3 ? CommitStatus::duplicate : CommitStatus::applied;
        expect(after_restart.record_result(log[index]) == expected,
               "a resumed log should skip saved games and apply only the rest");
    }
    expect(kadoka::league::serialize_rating_store(after_restart) == complete_document,
           "an interrupted and resumed log should match the uninterrupted document exactly");

    // 保存文書からの再構築: ratingと対局数が正常経路と一致し、履歴はcommit順を保つ
    const RatingStore rebuilt = kadoka::league::deserialize_rating_store(complete_document);
    expect(kadoka::league::serialize_rating_store(rebuilt) == complete_document,
           "rebuilding from the saved document should reproduce it exactly");
    expect(rebuilt.history().size() == log.size() && rebuilt.history().front().match_id == "match-0007" &&
               rebuilt.history().back().match_id == "match-0003",
           "the rebuilt history should keep the commit order of the fixed log");
    for (const auto& [id, expected_snapshot] : uninterrupted.participants()) {
        (void)id;
        const auto* actual = rebuilt.find(expected_snapshot.participant);
        expect(actual != nullptr && std::abs(actual->rating - expected_snapshot.rating) < 1e-9 &&
                   std::abs(actual->uncertainty - expected_snapshot.uncertainty) < 1e-9 &&
                   actual->games == expected_snapshot.games,
               "rebuilt ratings, RD, and game counts should match the uninterrupted run");
    }

    // 破損の注入（#562）: 行順の入替、同じ対局IDの競合、末尾の途中切断は黙って無視せず拒否する
    std::vector<std::string> swapped_rows = split_document_lines(complete_document);
    std::size_t first_game_row = 0;
    while (swapped_rows[first_game_row].rfind("G\t", 0) != 0)
        ++first_game_row;
    std::swap(swapped_rows[first_game_row], swapped_rows[first_game_row + 1]);
    expect_throw<std::runtime_error>(
        [&] { (void)kadoka::league::deserialize_rating_store(join_document_lines(swapped_rows)); },
        "swapped game rows should be rejected as a non-contiguous history");

    std::string conflicting = complete_document;
    conflicting += "G\t7\tmatch-0007\t" + first.value + "\t" + second.value + "\tdraw\t1500\t350\t1500\t350\n";
    expect_throw<std::runtime_error>([&] { (void)kadoka::league::deserialize_rating_store(conflicting); },
                                     "a stored row reusing a match ID with a different result should be rejected");

    expect_throw<std::runtime_error>(
        [&] {
            (void)kadoka::league::deserialize_rating_store(complete_document.substr(0, complete_document.size() - 10));
        },
        "a document truncated in the middle of its last record should be rejected");

    // 連番を振り直した順序の入替も、保存済みの更新値と再計算値の不一致で拒否する（#562）
    std::vector<std::string> renumbered_rows = swapped_rows;
    renumbered_rows[first_game_row].replace(2, 1, "1");
    renumbered_rows[first_game_row + 1].replace(2, 1, "2");
    expect_throw<std::runtime_error>(
        [&] { (void)kadoka::league::deserialize_rating_store(join_document_lines(renumbered_rows)); },
        "swapped and renumbered game rows should be rejected by the replayed values");

    // 行境界の末尾切断は正しい前半部分と区別できない。正本の再送で欠けた1局だけを適用して復旧する（#562）
    std::vector<std::string> shortened_rows = split_document_lines(complete_document);
    shortened_rows.pop_back();
    RatingStore recovered = kadoka::league::deserialize_rating_store(join_document_lines(shortened_rows));
    expect(recovered.history().size() == log.size() - 1, "a line boundary truncation should load as a prefix");
    std::size_t reapplied = 0;
    for (const auto& game : log)
        reapplied += recovered.record_result(game) == CommitStatus::applied ? 1 : 0;
    expect(reapplied == 1, "re-sending the source log should apply only the lost game");
    expect(kadoka::league::serialize_rating_store(recovered) == complete_document,
           "tail recovery from the source log should match the uninterrupted document");

    // 参加者版の保持（#562）: 版だけが違う参加者は別のIDとして再構築後も区別される
    auto versioned_registry = make_registry();
    kadoka::best::Participant next_version = versioned_registry.participants().begin()->second;
    const auto old_id = next_version.id;
    next_version.model_version = "2.0.0";
    next_version.id = kadoka::best::participant_id(next_version);
    const auto new_id = next_version.id;
    versioned_registry.register_participant(std::move(next_version));
    RatingStore versioned(versioned_registry);
    expect(versioned.record_result(outcome("version-0001", old_id, new_id, GameResult::white_win)) ==
               CommitStatus::applied,
           "two versions of one model should be rated as different participants");
    const RatingStore versioned_rebuilt =
        kadoka::league::deserialize_rating_store(kadoka::league::serialize_rating_store(versioned));
    expect(versioned_rebuilt.participants().size() == 4 &&
               versioned_rebuilt.history().front().black.value == old_id.value &&
               versioned_rebuilt.history().front().white.value == new_id.value &&
               versioned_rebuilt.find(new_id)->rating > versioned_rebuilt.find(old_id)->rating,
           "rebuilding should keep each participant version separately");
    return 0;
}
