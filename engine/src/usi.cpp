#include "kadoka/usi.hpp"

#include "kadoka/movegen.hpp"

#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi {
namespace {

/*
{
  "責務": { "drop_piece_letter": "打ちに使う駒種を USI の駒文字へ変換する" },
  "処理": ["駒種ごとの USI 文字（P L N S G B R）を返す", "打てない駒種は NUL 文字を返す"],
  "引数": { "type": "打つ駒の種類" },
  "戻り値": { "letter": "USI の駒文字。打てない駒種なら '\\0'" }
}
*/
char drop_piece_letter(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 'P';
    case PieceType::Lance:
        return 'L';
    case PieceType::Knight:
        return 'N';
    case PieceType::Silver:
        return 'S';
    case PieceType::Gold:
        return 'G';
    case PieceType::Bishop:
        return 'B';
    case PieceType::Rook:
        return 'R';
    default:
        return '\0';
    }
}

/*
{
  "責務": { "square_to_usi": "1 つの升を USI の表記（筋の数字と段の英字）へ変換する" },
  "処理": ["升が盤内か確かめる", "筋を数字に、段を 1 = a の英字にする"],
  "引数": { "square": "変換する升" },
  "戻り値": { "text": "7g の形式の文字列。盤外なら空文字列" }
}
*/
std::string square_to_usi(Square square) {
    if (!square.valid()) {
        return "";
    }
    // 段は 1 = a の対応で英字にする。
    std::string text;
    text += static_cast<char>('0' + square.file);
    text += static_cast<char>('a' + square.rank - 1);
    return text;
}

} // namespace

// 指し手を USI 文字列へ変換する（打ち・通常手・成りの各形式）。
std::string move_to_usi(const Move& move) {
    const std::string to = square_to_usi(move.to);
    if (to.empty()) {
        return "";
    }

    // 打ちは「駒文字 * 打つ升」の形式にする。
    if (move.is_drop()) {
        const char letter = drop_piece_letter(move.drop_piece);
        if (letter == '\0') {
            return "";
        }
        return std::string(1, letter) + "*" + to;
    }

    // 通常手は「元の升 + 移動先の升」、成る場合は末尾に + を付ける。
    const std::string from = square_to_usi(*move.from);
    if (from.empty()) {
        return "";
    }
    std::string text = from + to;
    if (move.promote) {
        text += "+";
    }
    return text;
}

// USI 文字列に一致する合法手を探す。
std::optional<Move> move_from_usi(const Position& position, std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }

    // 合法手ごとに USI 文字列を作り、完全一致したものを返す。
    const std::vector<Move> legal = generate_legal_moves(position);
    for (const Move& move : legal) {
        if (move_to_usi(move) == text) {
            return move;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "history_from_usi_moves": "開始局面に USI の指し手列を順に適用し、対局の局面履歴（canonical history）を作る（#217）" },
  "処理": [
    "開始局面を履歴の先頭に入れる",
    "各指し手を move_from_usi で現在局面の合法手から探す",
    "見つからなければ、指し手の位置を含めて std::invalid_argument を投げる",
    "見つかった手で after_move して次の局面を履歴の末尾に追加する"
  ],
  "引数": {
    "initial": "指し手列を適用する開始局面",
    "moves": "USI の指し手文字列の列"
  },
  "戻り値": { "history": "開始局面から最後の指し手を適用した局面までの時系列" },
  "副作用": { "履歴": "initial と moves は変更しない" },
  "エラー": { "std::invalid_argument": "合法手に無い、または形式が不正な指し手があった場合" },
  "補足": ["moves が空なら開始局面だけを含む履歴を返す"]
}
*/
std::vector<Position> history_from_usi_moves(const Position& initial, std::span<const std::string_view> moves) {
    std::vector<Position> history;
    history.reserve(moves.size() + 1);
    history.push_back(initial);

    for (std::size_t index = 0; index < moves.size(); ++index) {
        const std::optional<Move> move = move_from_usi(history.back(), moves[index]);
        if (!move) {
            throw std::invalid_argument("指し手が合法手にありません（" + std::to_string(index + 1) +
                                        "手目: " + std::string(moves[index]) + "）");
        }
        // 次の局面は作ってから追加する（末尾の参照を push_back の前に使わない）
        Position next = history.back().after_move(*move);
        history.push_back(std::move(next));
    }
    return history;
}

} // namespace kadoka::shogi
