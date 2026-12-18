// ユナの合法手照合用ツール: 標準入力の SFEN 1 行ごとに Kadoka の合法手を USI で出力する（Issue #316）。

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

/*
{
  "責務": { "main": "SFEN を 1 行ずつ読み、各局面の合法手を昇順の USI 文字列として 1 行に出す" },
  "処理": [
    "空行は空行のまま返す",
    "SFEN を Position に読む。失敗した行は ERROR を返す",
    "generate_legal_moves の結果を move_to_usi で文字列にし、ソートして空白区切りで出す"
  ],
  "引数": {},
  "戻り値": { "exit": "常に 0。読めない局面は行ごとに ERROR と出す" }
}
*/
int main() {
    using kadoka::shogi::generate_legal_moves;
    using kadoka::shogi::move_to_usi;
    using kadoka::shogi::Position;

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            std::cout << '\n';
            continue;
        }
        try {
            const Position position = Position::from_sfen(line);
            std::vector<std::string> moves;
            for (const auto& move : generate_legal_moves(position)) {
                moves.push_back(move_to_usi(move));
            }
            std::sort(moves.begin(), moves.end());
            for (std::size_t i = 0; i < moves.size(); ++i) {
                if (i > 0) {
                    std::cout << ' ';
                }
                std::cout << moves[i];
            }
            std::cout << '\n';
        } catch (const std::exception& error) {
            std::cout << "ERROR " << error.what() << '\n';
        }
    }
    return 0;
}
