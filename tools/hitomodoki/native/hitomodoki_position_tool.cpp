// ヒトモドキの自己対局用の局面ツール（Issue #315）。C++ の核で合法手・終局・盤面を求める。
// 標準入力の 1 行に 1 つのコマンド（reset・move・query）を読み、1 行の JSON を標準出力へ返す。

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/types.hpp"
#include "kadoka/usi.hpp"

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Position;
using kadoka::shogi::PieceType;

/*
{
  "責務": {"piece_code": "駒の種類と先後を 1〜28 の符号にする（空は 0）"},
  "処理": ["先後 × 14 + 駒種（1〜14）にする"],
  "引数": {"piece": "駒"},
  "戻り値": {"code": "0〜28"}
}
*/
int piece_code(const kadoka::shogi::Piece& piece) {
    if (piece.type == PieceType::None) return 0;
    int color = piece.color == Color::Black ? 0 : 1;
    return color * 14 + static_cast<int>(piece.type);
}

/*
{
  "責務": {"describe": "局面の合法手・終局・盤面を 1 行の JSON にする"},
  "処理": ["合法手を USI にする", "終局の状態と勝者・敗者を入れる", "盤面の 81 マスと持ち駒を並べる"],
  "引数": {"position": "局面"},
  "戻り値": {"json": "1 行の JSON 文字列"}
}
*/
std::string describe(const Position& position) {
    std::ostringstream out;
    out << "{\"side\":\"" << (position.side_to_move() == Color::Black ? "black" : "white") << "\"";
    out << ",\"legal\":[";
    bool first = true;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        if (!first) out << ",";
        first = false;
        out << "\"" << kadoka::shogi::move_to_usi(move) << "\"";
    }
    out << "]";
    auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
    out << ",\"status\":" << static_cast<int>(terminal.status);
    out << ",\"winner\":" << (terminal.winner ? (*terminal.winner == Color::Black ? 1 : 2) : 0);
    out << ",\"loser\":" << (terminal.loser ? (*terminal.loser == Color::Black ? 1 : 2) : 0);
    out << ",\"board\":[";
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            kadoka::shogi::Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            if (file > 1 || rank > 1) out << ",";
            out << piece_code(position.at(square));
        }
    }
    out << "],\"hands\":[";
    const PieceType hand_types[] = {PieceType::Pawn, PieceType::Lance, PieceType::Knight, PieceType::Silver,
                                    PieceType::Gold, PieceType::Bishop, PieceType::Rook};
    bool first_hand = true;
    for (Color color : {Color::Black, Color::White}) {
        for (PieceType type : hand_types) {
            if (!first_hand) out << ",";
            first_hand = false;
            out << static_cast<int>(position.hand_count(color, type));
        }
    }
    out << "]}";
    return out.str();
}

}  // namespace

int main() {
    // 標準入力のコマンド: "reset"（平手に戻す）、"move <USI>"（1 手進める）、"undo"（1 手戻す）、"query"（現在の局面を出す）。
    // 不正な着手や不明なコマンドは {"error": ...} を 1 行返し、局面は変えない。
    Position position = Position::startpos();
    std::vector<Position> history;  // undo 用。move の前の局面を積む
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream tokens(line);
        std::string command;
        tokens >> command;
        if (command == "reset") {
            position = Position::startpos();
            history.clear();
            std::cout << describe(position) << std::endl;
        } else if (command == "move") {
            std::string usi;
            tokens >> usi;
            auto move = kadoka::shogi::move_from_usi(position, usi);
            if (!move) {
                std::cout << "{\"error\":\"不正な着手: " << usi << "\"}" << std::endl;
                continue;
            }
            history.push_back(position);
            position = position.after_move(*move);
            std::cout << describe(position) << std::endl;
        } else if (command == "undo") {
            if (history.empty()) {
                std::cout << "{\"error\":\"戻す手がありません\"}" << std::endl;
                continue;
            }
            position = history.back();
            history.pop_back();
            std::cout << describe(position) << std::endl;
        } else if (command == "query") {
            std::cout << describe(position) << std::endl;
        } else {
            std::cout << "{\"error\":\"不明なコマンド\"}" << std::endl;
        }
    }
    return 0;
}
