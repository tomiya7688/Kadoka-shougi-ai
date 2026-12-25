#include "kadoka/league/rating_store.hpp"

#include <cmath>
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
//   責務: [FixedGame: 回帰テスト用に固定順で与える確定対局1件を表す]
//   フィールド: [black: 先手のID一覧内の添字] [white: 後手のID一覧内の添字] [result: 確定した対局結果]
// }
struct FixedGame {
    std::size_t black;
    std::size_t white;
    kadoka::league::GameResult result;
};

// {
//   責務: [make_game_log: 参加者3名の固定対局列を作り、順序依存の更新を含める]
//   戻り値: [再生に使う7局の固定対局列]
// }
std::vector<FixedGame> make_game_log() {
    using kadoka::league::GameResult;
    return {{0, 1, GameResult::black_win}, {1, 2, GameResult::draw}, {2, 0, GameResult::white_win},
            {0, 2, GameResult::black_win}, {1, 0, GameResult::draw}, {2, 1, GameResult::black_win},
            {0, 1, GameResult::white_win}};
}

// {
//   責務: [replay_games: 固定対局列の指定範囲を順にRatingStoreへ反映する]
//   引数: [store: 更新するRatingStore] [ids: 参加者ID一覧] [games: 固定対局列] [begin: 開始位置] [end: 終了位置の直前]
// }
void replay_games(kadoka::league::RatingStore& store, const std::vector<kadoka::best::ParticipantId>& ids,
                  const std::vector<FixedGame>& games, std::size_t begin, std::size_t end) {
    for (std::size_t index = begin; index < end; ++index)
        store.record_result(ids[games[index].black], ids[games[index].white], games[index].result);
}

// {
//   責務: [replace_field: 保存文書の1行にあるtab区切りfieldを1つ差し替える]
//   引数: [line: 改行を含む保存行] [index: 差し替えるfield位置] [value: 新しいfield値]
//   戻り値: [差し替え後の行。末尾の改行は保持する]
// }
std::string replace_field(const std::string& line, std::size_t index, const std::string& value) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    fields.at(index) = value;
    std::string output;
    for (std::size_t position = 0; position < fields.size(); ++position) {
        if (position != 0)
            output.push_back('\t');
        output += fields[position];
    }
    return output;
}

// {
//   責務: [expect_rejected: 保存文書がruntime_errorで明示的に拒否されることを検証する]
//   引数: [serialized: 検証する保存文書] [message: 失敗理由]
// }
void expect_rejected(const std::string& serialized, const char* message) {
    bool rejected = false;
    try {
        (void)kadoka::league::deserialize_rating_store(serialized);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    expect(rejected, message);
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

} // namespace

// {
//   責務: [main: Glicko結果更新、不確実性、履歴、再生復元、入力拒否を検証する]
//   戻り値: [全検証成功時0]
// }
int main() {
    const auto registry = make_registry();
    const auto first = registry.participants().begin()->second.id;
    const auto second = std::next(registry.participants().begin())->second.id;
    const auto third = std::next(std::next(registry.participants().begin()))->second.id;
    kadoka::league::RatingStore store(registry);

    const auto* initial_first = store.find(first);
    const auto* initial_second = store.find(second);
    expect(initial_first != nullptr && initial_second != nullptr,
           "Registry participants should start in the RatingStore");
    expect(initial_first->rating == 1500.0 && initial_first->uncertainty == 350.0 && initial_first->games == 0,
           "new participants should use documented Glicko defaults");

    store.record_result(first, second, kadoka::league::GameResult::black_win);
    const auto* after_first_win = store.find(first);
    const auto* after_second_loss = store.find(second);
    expect(std::abs(after_first_win->rating - 1662.2120014703455) < 1e-8 &&
               std::abs(after_first_win->uncertainty - 290.23050778223865) < 1e-8,
           "single-game update should match independently calculated Glicko-1 values");
    expect(after_first_win->rating > 1500.0, "winner rating should increase");
    expect(after_second_loss->rating < 1500.0, "loser rating should decrease");
    expect(after_first_win->uncertainty < 350.0 && after_second_loss->uncertainty < 350.0,
           "a rated game should reduce both rating deviations");
    expect(after_first_win->games == 1 && after_second_loss->games == 1, "both game counts should advance");
    expect(store.history().size() == 1 && store.history().front().sequence == 1,
           "each result should append a contiguous history entry");

    store.record_result(second, third, kadoka::league::GameResult::draw);
    expect(store.find(second)->games == 2 && store.find(third)->games == 1,
           "later results should update only the participating players' game counts");
    const std::string serialized = kadoka::league::serialize_rating_store(store);
    const auto restored = kadoka::league::deserialize_rating_store(serialized);
    expect(kadoka::league::serialize_rating_store(restored) == serialized, "rating history replay should be stable");
    expect(restored.history().size() == 2, "rating history should survive serialization");
    expect(restored.find(first)->rating == store.find(first)->rating, "replay should reproduce the current rating");
    expect(restored.find(second)->uncertainty == store.find(second)->uncertainty,
           "replay should reproduce rating uncertainty");

    kadoka::league::RatingStore white_win_store(registry);
    white_win_store.record_result(first, second, kadoka::league::GameResult::white_win);
    expect(std::abs(white_win_store.find(second)->rating - 1662.2120014703455) < 1e-8 &&
               std::abs(white_win_store.find(first)->rating - (3000.0 - 1662.2120014703455)) < 1e-8,
           "white win should increase white rating and decrease black rating");

    kadoka::league::RatingStore draw_store(registry);
    draw_store.record_result(first, second, kadoka::league::GameResult::draw);
    expect(draw_store.find(first)->rating == 1500.0 && draw_store.find(second)->rating == 1500.0,
           "equal initial ratings should remain equal after a draw");

    bool unknown_rejected = false;
    try {
        draw_store.record_result(first, {"sha256:0000000000000000000000000000000000000000000000000000000000000000"},
                                 kadoka::league::GameResult::black_win);
    } catch (const std::invalid_argument&) {
        unknown_rejected = true;
    }
    expect(unknown_rejected, "unknown participants should be rejected");

    bool self_match_rejected = false;
    try {
        draw_store.record_result(first, first, kadoka::league::GameResult::draw);
    } catch (const std::invalid_argument&) {
        self_match_rejected = true;
    }
    expect(self_match_rejected, "self-play rating updates should be rejected");

    bool bad_result_rejected = false;
    try {
        draw_store.record_result(first, second, static_cast<kadoka::league::GameResult>(99));
    } catch (const std::invalid_argument&) {
        bad_result_rejected = true;
    }
    expect(bad_result_rejected, "unknown result values should be rejected");

    std::string corrupted = serialized;
    const std::size_t result_position = corrupted.find("black_win");
    expect(result_position != std::string::npos, "serialized winner result should be present");
    corrupted.replace(result_position, std::string("black_win").size(), "unknown");
    bool corruption_rejected = false;
    try {
        (void)kadoka::league::deserialize_rating_store(corrupted);
    } catch (const std::runtime_error&) {
        corruption_rejected = true;
    }
    expect(corruption_rejected, "unknown persisted results should be rejected");

    bool extra_fields_rejected = false;
    try {
        (void)kadoka::league::deserialize_rating_store(serialized + "G\t1\t2\t3\t4\t5\t6\t7\t8\t9\n");
    } catch (const std::runtime_error&) {
        extra_fields_rejected = true;
    }
    expect(extra_fields_rejected, "excessive fields should be rejected");

    const std::string header = "kadoka.rating_store.v1\n";
    const std::string first_record = "P\t" + first.value + "\n";
    const std::string second_record = "P\t" + second.value + "\n";
    const std::string unknown_id = "sha256:" + std::string(64, '0');
    for (const auto& invalid :
         {header + first_record + first_record,
          header + first_record + second_record + "G\t1\t" + first.value + "\t" + unknown_id +
              "\tdraw\t1500\t350\t1500\t350\n",
          header + first_record + "G\t1\t" + first.value + "\t" + first.value + "\tdraw\t1500\t350\t1500\t350\n"}) {
        bool rejected = false;
        try {
            (void)kadoka::league::deserialize_rating_store(invalid);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        expect(rejected, "invalid stored participants or games should throw runtime_error");
    }

    std::string record_crlf = serialized;
    const std::size_t first_record_end = record_crlf.find('\n', record_crlf.find('\n') + 1);
    record_crlf.insert(first_record_end, 1, '\r');
    expect(kadoka::league::deserialize_rating_store(record_crlf).history().size() == 2,
           "record CRLF should be accepted");
    for (const auto& invalid :
         {serialized.substr(0, serialized.size() - 1), serialized + "\n", std::string("kadoka.rating_store.v1\r\n")}) {
        bool rejected = false;
        try {
            (void)kadoka::league::deserialize_rating_store(invalid);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        expect(rejected, "invalid line endings or empty records should be rejected");
    }

    // 固定対局列の正常完走と、途中保存からの再開が同じ最終状態・履歴になることを検証する。
    const std::vector<kadoka::best::ParticipantId> ids{first, second, third};
    const auto game_log = make_game_log();
    kadoka::league::RatingStore uninterrupted(ids);
    replay_games(uninterrupted, ids, game_log, 0, game_log.size());
    const std::string complete = kadoka::league::serialize_rating_store(uninterrupted);

    kadoka::league::RatingStore interrupted(ids);
    replay_games(interrupted, ids, game_log, 0, 3);
    const std::string checkpoint = kadoka::league::serialize_rating_store(interrupted);
    auto resumed = kadoka::league::deserialize_rating_store(checkpoint);
    replay_games(resumed, ids, game_log, 3, game_log.size());
    expect(kadoka::league::serialize_rating_store(resumed) == complete,
           "resumed replay should match the uninterrupted log");
    expect(resumed.history().size() == game_log.size(), "resumed history should contain every game");
    for (const auto& id : ids) {
        const auto* expected = uninterrupted.find(id);
        const auto* actual = resumed.find(id);
        expect(actual->rating == expected->rating && actual->uncertainty == expected->uncertainty &&
                   actual->games == expected->games,
               "resumed ratings and game counts should match the uninterrupted log");
    }
    const auto rebuilt = kadoka::league::deserialize_rating_store(complete);
    expect(kadoka::league::serialize_rating_store(rebuilt) == complete && rebuilt.history().size() == game_log.size(),
           "complete stored log should rebuild the same history");

    // 行境界での末尾切断は欠けた局までの状態へ復旧し、途中切断・重複・順序入替・矛盾値は明示的に拒否する。
    const std::size_t last_game = complete.rfind("G\t");
    expect(last_game != std::string::npos, "complete log should contain game records");
    kadoka::league::RatingStore prefix(ids);
    replay_games(prefix, ids, game_log, 0, game_log.size() - 1);
    const auto recovered = kadoka::league::deserialize_rating_store(complete.substr(0, last_game));
    expect(kadoka::league::serialize_rating_store(recovered) == kadoka::league::serialize_rating_store(prefix),
           "line-boundary truncation should recover the prefix state");

    expect_rejected(complete.substr(0, complete.size() - 5), "mid-record truncation should be rejected");
    expect_rejected(complete + complete.substr(last_game), "duplicated game record should be rejected");

    const std::size_t previous_game = complete.rfind("G\t", last_game - 1);
    const std::string previous_line = complete.substr(previous_game, last_game - previous_game);
    const std::string last_line = complete.substr(last_game);
    expect_rejected(complete.substr(0, previous_game) + last_line + previous_line,
                    "reordered game records should be rejected");

    const std::string prefix_text = complete.substr(0, last_game);
    expect_rejected(prefix_text + replace_field(last_line, 5, "1500"), "tampered stored rating should be rejected");
    expect_rejected(prefix_text + replace_field(last_line, 2, ids[2].value),
                    "conflicting black participant should be rejected");
    expect_rejected(prefix_text + replace_field(last_line, 3, ids[game_log.back().black].value),
                    "self-play stored game should be rejected");
}
