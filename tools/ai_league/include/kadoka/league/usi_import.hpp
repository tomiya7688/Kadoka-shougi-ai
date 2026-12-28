#pragma once

#include "kadoka/league/rating_store.hpp"

#include <string_view>
#include <vector>

namespace kadoka::league {

// {
//   責務: [UsiGame: usi_match.py の games.jsonl の1局を、エンジンa の先後と結果で保持する],
//   フィールド: [a_is_black: エンジンa が先手か] [result: 先手視点の対局結果]
// }
struct UsiGame {
    bool a_is_black = true;
    GameResult result = GameResult::draw;
};

// {
//   責務: [parse_usi_games: games.jsonl を先手視点の対局結果の一覧に変換する],
//   処理: [1: 空でない行を JSON として読む] [2: game・a_is_black・result を検査する] [3: a_win と b_win を先後から黒勝ち・白勝ちに直す],
//   引数: [document: games.jsonl の内容],
//   戻り値: [記録順の対局結果（1局以上）],
//   エラー: [構文・型・値の不正、局番号の重複、0局は std::invalid_argument]
// }
[[nodiscard]] std::vector<UsiGame> parse_usi_games(std::string_view document);

// {
//   責務: [apply_usi_games: 既存の rating に USI 対局の結果を反映した新しい RatingStore を作る],
//   処理: [1: 既存の参加者と registry の参加者の和集合で初期化する] [2: 既存の履歴を順に再生する] [3: 今回の対局を順に反映する],
//   引数: [previous: 既存の rating。無ければ nullptr] [registry: a と b を含む参加者] [a: エンジンa の個体] [b: エンジンb の個体]
//   [games: 反映する対局],
//   戻り値: [反映後の RatingStore],
//   エラー: [a と b が同じ、または registry に無い場合は std::invalid_argument]
// }
[[nodiscard]] RatingStore apply_usi_games(const RatingStore* previous, const best::ParticipantRegistry& registry,
                                          const best::ParticipantId& a, const best::ParticipantId& b,
                                          const std::vector<UsiGame>& games);

} // namespace kadoka::league
