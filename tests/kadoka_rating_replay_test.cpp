#include "kadoka/league/rating_store.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/*
{
  "責務": { "GameRecord": "固定対局ログの1局を参加者添字と先手視点の結果で表す" },
  "フィールド": {
    "black": "先手の参加者添字",
    "white": "後手の参加者添字",
    "result": "確定した対局結果"
  }
}
*/
struct GameRecord {
    std::size_t black = 0;
    std::size_t white = 0;
    kadoka::league::GameResult result = kadoka::league::GameResult::draw;
};

/*
{
  "責務": { "expect": "失敗した契約検証を理由付きでテスト失敗へ変換する" },
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗理由"
  },
  "エラー": { "std::runtime_error": "conditionが偽の時" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "expect_rejected": "破損した保存文書の読込が例外で明示的に拒否されることを検証する" },
  "引数": {
    "corrupted": "破損させた保存文書",
    "message": "拒否されなかった時の失敗理由"
  },
  "エラー": { "std::runtime_error": "破損文書が拒否されなかった時" }
}
*/
void expect_rejected(const std::string& corrupted, const char* message) {
    try {
        (void)kadoka::league::deserialize_rating_store(corrupted);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "make_registry": "3参加者を持つ再構築検証用Registryを作る" },
  "戻り値": { "registry": "有効な参加者3名のRegistry" }
}
*/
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

/*
{
  "責務": { "fixed_games": "再構築検証に使う固定対局ログを順序付きで返す" },
  "戻り値": { "games": "全参加者が先後を入れ替えて対局する6局のログ" }
}
*/
std::vector<GameRecord> fixed_games() {
    using kadoka::league::GameResult;
    return {{0, 1, GameResult::black_win}, {1, 2, GameResult::draw}, {2, 0, GameResult::white_win},
            {0, 2, GameResult::black_win}, {1, 0, GameResult::draw}, {2, 1, GameResult::black_win}};
}

/*
{
  "責務": { "replay_from": "保存文書から復元し、指定位置以降の固定対局を順に記録して保存文書を作る" },
  "処理": [
    "保存文書からRatingStoreを復元する",
    "from以降の対局を順に記録する",
    "全対局を記録したRatingStoreを保存文書へ変換する"
  ],
  "引数": {
    "persisted": "途中まで記録した保存文書",
    "ids": "登録済み参加者ID",
    "games": "固定対局ログ",
    "from": "未記録の先頭添字"
  },
  "戻り値": { "document": "全対局を記録した後のRatingStore保存文書" },
  "エラー": {
    "std::runtime_error": "保存文書が破損している時",
    "std::invalid_argument": "登録されていない参加者IDや不正な対局が含まれる時"
  }
}
*/
std::string replay_from(const std::string& persisted, const std::vector<kadoka::best::ParticipantId>& ids,
                        const std::vector<GameRecord>& games, std::size_t from) {
    kadoka::league::RatingStore store = kadoka::league::deserialize_rating_store(persisted);
    for (std::size_t index = from; index < games.size(); ++index) {
        store.record_result(ids[games[index].black], ids[games[index].white], games[index].result);
    }
    return kadoka::league::serialize_rating_store(store);
}

/*
{
  "責務": { "split_lines": "保存文書を改行付きの行へ分割し、末尾の改行欠落も保持する" },
  "引数": { "text": "分割する保存文書" },
  "戻り値": { "lines": "改行を含む行の一覧" }
}
*/
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, end - start + 1));
        start = end + 1;
    }
    return lines;
}

/*
{
  "責務": { "join_lines": "行の一覧を1つの保存文書へ連結する" },
  "引数": { "lines": "改行を含む行の一覧" },
  "戻り値": { "text": "連結した保存文書" }
}
*/
std::string join_lines(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines)
        text += line;
    return text;
}

/*
{
  "責務": { "game_line_indices": "保存文書内の対局行（G）の添字を出現順に集める" },
  "引数": { "lines": "保存文書の行一覧" },
  "戻り値": { "indices": "G行の添字一覧" }
}
*/
std::vector<std::size_t> game_line_indices(const std::vector<std::string>& lines) {
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (lines[index].rfind("G\t", 0) == 0)
            indices.push_back(index);
    }
    return indices;
}

} // namespace

/*
{
  "責務": { "main": "固定対局ログの中断・再開一致、破損注入の明示的拒否を検証する" },
  "戻り値": { "終了コード": "全検証成功時0、失敗時1" },
  "副作用": { "標準エラー": "失敗した検証の理由を出力する" }
}
*/
int main() {
    try {
        const auto registry = make_registry();
        std::vector<kadoka::best::ParticipantId> ids;
        for (const auto& [id, participant] : registry.participants()) {
            (void)id;
            ids.push_back(participant.id);
        }
        expect(ids.size() == 3, "registry should provide three fixed participants");

        const std::vector<GameRecord> games = fixed_games();
        const std::string empty_store = kadoka::league::serialize_rating_store(kadoka::league::RatingStore(ids));
        const std::string uninterrupted = replay_from(empty_store, ids, games, 0);

        const auto restored = kadoka::league::deserialize_rating_store(uninterrupted);
        expect(restored.history().size() == games.size(), "fixed log should produce one history entry per game");
        std::uint64_t total_games = 0;
        for (const auto& [id, snapshot] : restored.participants()) {
            (void)id;
            total_games += snapshot.games;
        }
        expect(total_games == 2 * games.size(), "each game should count for exactly two participants");

        // 中断位置を0局から全局まで変えても、保存・復元を挟んだ最終状態が正常完走と一致することを確認する。
        for (std::size_t cut = 0; cut <= games.size(); ++cut) {
            const std::string persisted = replay_from(
                empty_store, ids,
                std::vector<GameRecord>(games.begin(), games.begin() + static_cast<std::ptrdiff_t>(cut)), 0);
            const std::string resumed = replay_from(persisted, ids, games, cut);
            expect(resumed == uninterrupted, "interrupted and resumed replay should match the uninterrupted run");
        }

        const std::vector<std::string> lines = split_lines(uninterrupted);
        const std::vector<std::size_t> game_lines = game_line_indices(lines);
        expect(game_lines.size() == games.size(), "serialized log should contain one G line per game");

        // 末尾切断: 改行のない不完全な行は、正常な前半があっても拒否する。
        expect_rejected(uninterrupted.substr(0, uninterrupted.size() - 3),
                        "truncated tail should be rejected explicitly");

        // 末尾行の重複: 同じ順序番号の対局が二重に現れるため拒否する。
        std::vector<std::string> duplicated = lines;
        duplicated.push_back(lines[game_lines.back()]);
        expect_rejected(join_lines(duplicated), "duplicated final game line should be rejected");

        // 順序入替: 連番が飛ぶため拒否する。
        std::vector<std::string> swapped = lines;
        std::swap(swapped[game_lines[game_lines.size() - 2]], swapped[game_lines.back()]);
        expect_rejected(join_lines(swapped), "reordered game lines should be rejected");

        // 順序番号を変えた重複: 既存の結果と食い違う再計算が起き、保存値との照合で拒否する。
        std::vector<std::string> renumbered = lines;
        renumbered.push_back(lines[game_lines.back()]);
        renumbered.back().replace(2, 2, std::to_string(games.size() + 1) + "\t");
        expect_rejected(join_lines(renumbered), "renumbered duplicate game should be rejected by value mismatch");

        // 矛盾したID: 登録されていない参加者IDを先手に含む対局行は拒否する。
        std::vector<std::string> unknown_id = lines;
        const std::string black_id = ids[games.front().black].value;
        const std::string unknown = "sha256:" + std::string(64, '0');
        const std::size_t id_position = unknown_id[game_lines.front()].find(black_id);
        expect(id_position != std::string::npos, "first game line should contain the black participant ID");
        unknown_id[game_lines.front()].replace(id_position, black_id.size(), unknown);
        expect_rejected(join_lines(unknown_id), "unknown participant ID in a game line should be rejected");

        // 矛盾した結果: 保存された勝敗だけを変えると、再計算した値と一致せず拒否する。
        std::vector<std::string> contradictory = lines;
        const std::size_t result_position = contradictory[game_lines.back()].find("black_win");
        expect(result_position != std::string::npos, "last game line should contain the black_win result");
        contradictory[game_lines.back()].replace(result_position, std::string("black_win").size(), "white_win");
        expect_rejected(join_lines(contradictory), "contradictory stored result should be rejected");

        // 途中の行の矛盾も無視せず拒否する。2局目は引分けなので先手勝ちへ改変する。
        std::vector<std::string> middle = lines;
        const std::size_t middle_result = middle[game_lines[1]].find("draw");
        expect(middle_result != std::string::npos, "second game line should contain the draw result");
        middle[game_lines[1]].replace(middle_result, std::string("draw").size(), "black_win");
        expect_rejected(join_lines(middle), "corrupted middle game line should be rejected");
    } catch (const std::exception& error) {
        std::cerr << "kadoka_rating_replay_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
