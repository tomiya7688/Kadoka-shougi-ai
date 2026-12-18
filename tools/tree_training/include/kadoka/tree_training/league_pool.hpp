#pragma once

// {
//   責務: [league_pool: リーグの棋譜フォルダ（usi_match が出す games.jsonl の形式）を読み、ネガイの学習に入れる GameRecord の列にする（#323）],
//   依存: [kadoka_shogi_tree_training の GameRecord、kadoka_shogi_json の解析器]
// }

#include "kadoka/tree_training/tree_training_base.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::tree_training {

// {
//   責務: [LeaguePoolLoad: リーグの棋譜フォルダの読み込み結果（局の列・読めなかった行数・読んだファイル数）を保持する],
//   フィールド: [games: 学習に使える棋譜（source は League）] [skipped_rows: 形式が合わず対象外にした行数] [files: 読んだ .jsonl ファイル数]
// }
struct LeaguePoolLoad {
    std::vector<GameRecord> games{};
    std::uint64_t skipped_rows{0};
    std::uint64_t files{0};
};

// {
//   責務: [parse_usi_match_row: games.jsonl の1行（usi_match の1局）を GameRecord にする],
//   処理: [1: JSON として解析し、オブジェクトでなければ対象外にする] [2: moves（USI の文字列配列）と result（a_win・b_win・draw）と a_is_black を読む] [3: a_win・b_win を、a が先手かで先後の勝ちに直す] [4: 必要な項目が無い・型が違う・結果が不明なら対象外にする],
//   引数: [line: 1行の JSON 文字列] [dataset_id: 由来の識別子] [game_id: 対局の識別子（dataset_id と組で一意にする）],
//   戻り値: [game: 棋譜。対象外なら nullopt],
//   副作用: [なし],
//   エラー: [解析に失敗した行は例外にせず nullopt（対象外）として扱う]
//   補足: [usi_match の moves は開始局面からの全手（開始の無作為手を含む）なので、そのまま使う]
// }
[[nodiscard]] std::optional<GameRecord> parse_usi_match_row(const std::string& line, const std::string& dataset_id,
                                                            const std::string& game_id);

// {
//   責務: [load_league_pool: リーグの棋譜フォルダ内の .jsonl を、ファイル名の順に読んで学習用の棋譜の列にする],
//   処理: [1: フォルダが存在するか確かめる] [2: .jsonl のファイルを名前順に並べる] [3: 空でない行を順に parse_usi_match_row で読む] [4: game_id をファイル名と行番号から作る（ファイル名の使えない文字は _ にする）] [5: 対象外の行を数える],
//   引数: [directory: リーグの棋譜フォルダ],
//   戻り値: [load: 棋譜の列と対象外の行数、読んだファイル数],
//   副作用: [フォルダ内のファイルを読む（書き込みはしない）],
//   エラー: [フォルダが無い・読めない時は invalid_argument]
//   補足: [dataset_id は league_pool に固定する。同じ棋譜を二重に学習しないよう、game_id は読んだ順に一意になる]
// }
[[nodiscard]] LeaguePoolLoad load_league_pool(const std::filesystem::path& directory);

} // namespace kadoka::tree_training
