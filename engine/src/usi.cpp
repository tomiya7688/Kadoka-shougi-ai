#include "kadoka/usi.hpp"

#include "kadoka/movegen.hpp"

#include <sstream>
#include <stdexcept>
#include <string>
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
  "責務": { "history_from_usi_position": "USI の position コマンドから、初期局面と各合法手の後の局面を時系列で復元する" },
  "処理": [
    "空白で区切ってトークンにし、先頭が position かを確かめる",
    "startpos なら標準の初期局面、sfen なら後ろの4トークンを Position::from_sfen で読む",
    "moves があれば、その後ろの各指し手を現在局面の合法手と照合する",
    "一致した手で after_move を呼び、得た局面を履歴の末尾へ追加する"
  ],
  "引数": { "command": "position で始まる USI コマンド全体" },
  "戻り値": { "history": "初期局面から最後の局面までの時系列の局面列" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "position で始まらない、局面の指定が不正、moves の前に不明な語がある、または指し手が合法手に無い" },
  "補足": [
    "指し手の照合は move_from_usi と同じく、形式の完全一致で行う",
    "history は初期局面を含むため、指し手が n 手なら n+1 個の局面になる"
  ]
}
*/
std::vector<Position> history_from_usi_position(std::string_view command) {
    // 空白で区切って、語の列として読む
    std::istringstream input{std::string(command)};
    std::vector<std::string> tokens;
    for (std::string token; input >> token;) {
        tokens.push_back(token);
    }
    if (tokens.size() < 2 || tokens[0] != "position") {
        throw std::invalid_argument("USI position command must start with 'position'");
    }

    // 初期局面を読む。startpos は標準の局面、sfen は後ろの4語（盤面・手番・持ち駒・手数）
    std::size_t index = 1;
    Position current;
    if (tokens[index] == "startpos") {
        current = Position::startpos();
        ++index;
    } else if (tokens[index] == "sfen") {
        if (tokens.size() < index + 5) {
            throw std::invalid_argument("USI position sfen must contain four SFEN fields");
        }
        current = Position::from_sfen(tokens[index + 1] + " " + tokens[index + 2] + " " + tokens[index + 3] + " " +
                                      tokens[index + 4]);
        index += 5;
    } else {
        throw std::invalid_argument("USI position must specify startpos or sfen");
    }

    // moves の後ろの指し手を順に適用し、各局面を履歴へ積む
    if (index < tokens.size()) {
        if (tokens[index] != "moves") {
            throw std::invalid_argument("USI position must use 'moves' before move list");
        }
        ++index;
    }

    std::vector<Position> history;
    history.reserve(tokens.size() - index + 1);
    history.push_back(current);
    for (; index < tokens.size(); ++index) {
        const std::optional<Move> move = move_from_usi(current, tokens[index]);
        if (!move) {
            throw std::invalid_argument("USI move is not legal in the current position");
        }
        current = current.after_move(*move);
        history.push_back(current);
    }
    return history;
}

} // namespace kadoka::shogi
