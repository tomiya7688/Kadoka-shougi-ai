// おばけ まるの判定器（Core の代わり）。Python 側から行単位の命令で呼ばれる。
// まる自身は合法手生成器を持たず、この判定器だけが authoritative な Core の合法性を返す（Issue #203）。
//
// 命令（1 行 1 命令、応答も 1 行）:
//   judge <sfen> <usi>  -> "legal" または "illegal"（形式不正も illegal）。SFEN は空白を含み、指し手は末尾の 1 語
//   legal <sfen>        -> 合法手を空白区切りの USI で返す（合法手が無ければ空行）
//   apply <sfen> <usi>  -> 合法手を適用した後の SFEN。合法でなければ "illegal"
//   quit                -> 終了する
// 解析できない SFEN や未知の命令には "error <理由>" を返す。

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Position;

// {
//   "責務": "残りの入力を、SFEN（空白を含む）と末尾の USI の指し手に分ける",
//   "処理": ["残りを読み、末尾の空白区切りの語を指し手とする", "それより前を SFEN とする"],
//   "引数": {
//     "in": "命令語の後ろが残っている入力ストリーム",
//     "sfen": "分けた SFEN を入れる",
//     "usi": "分けた指し手の文字列を入れる"
//   },
//   "戻り値": { "found": "指し手と SFEN の両方が得られたら true" }
// }
bool split_sfen_and_move(std::istringstream& in, std::string& sfen, std::string& usi) {
    std::string rest;
    std::getline(in >> std::ws, rest);
    const auto cut = rest.find_last_of(' ');
    if (cut == std::string::npos)
        return false;
    sfen = rest.substr(0, cut);
    usi = rest.substr(cut + 1);
    return true;
}

// {
//   "責務": "1 行の命令を解釈し、応答の 1 行を返す",
//   "処理": [
//     "命令語を読む",
//     "judge・legal・apply は SFEN を解析して Core の関数を呼ぶ",
//     "SFEN が不正なら error を返す"
//   ],
//   "引数": { "line": "標準入力の 1 行" },
//   "戻り値": { "reply": "応答の 1 行。quit のときは空文字列で終了を示す" }
// }
std::string handle_line(const std::string& line, bool& keep_running) {
    std::istringstream in(line);
    std::string command;
    in >> command;
    if (command == "quit") {
        keep_running = false;
        return "";
    }
    try {
        if (command == "judge") {
            std::string sfen;
            std::string usi;
            split_sfen_and_move(in, sfen, usi);
            const Position position = Position::from_sfen(sfen);
            return kadoka::shogi::move_from_usi(position, usi).has_value() ? "legal" : "illegal";
        }
        if (command == "legal") {
            std::string sfen;
            std::getline(in >> std::ws, sfen);
            const Position position = Position::from_sfen(sfen);
            std::string reply;
            for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
                if (!reply.empty())
                    reply += ' ';
                reply += kadoka::shogi::move_to_usi(move);
            }
            return reply;
        }
        if (command == "apply") {
            std::string sfen;
            std::string usi;
            split_sfen_and_move(in, sfen, usi);
            const Position position = Position::from_sfen(sfen);
            const auto move = kadoka::shogi::move_from_usi(position, usi);
            if (!move.has_value())
                return "illegal";
            return position.after_move(*move).to_sfen();
        }
    } catch (const std::exception& error) {
        return std::string("error ") + error.what();
    }
    return "error unknown command";
}

} // namespace

// {
//   "責務": "標準入力の命令を 1 行ずつ処理し、応答を標準出力へ書く",
//   "処理": ["quit が来るまで 1 行読み、応答を 1 行書いて flush する"],
//   "引数": { "argc": "未使用", "argv": "未使用" },
//   "戻り値": { "status": "正常終了なら 0" }
// }
int main() {
    std::ios::sync_with_stdio(false);
    std::string line;
    bool keep_running = true;
    while (keep_running && std::getline(std::cin, line)) {
        const std::string reply = handle_line(line, keep_running);
        if (keep_running) {
            std::cout << reply << '\n' << std::flush;
        }
    }
    return 0;
}
