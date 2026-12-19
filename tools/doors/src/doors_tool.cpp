#include "kadoka/doors/state_encoder.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace {

using kadoka::doors::DoorsStateTokens;
using kadoka::doors::encode_state;
using kadoka::doors::move_to_action_index;
using kadoka::shogi::adjudicate_terminal_position;
using kadoka::shogi::Color;
using kadoka::shogi::generate_legal_moves;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::TerminalPositionStatus;

/* {
  "責務": [
    "DoorsStateTokens を JSON の盤・持駒・手番の断片として書く"
  ],
  "処理": [
    "board を配列で書く",
    "hand を配列で書く",
    "side を数値で書く"
  ],
  "引数": [
    "out: 書き込み先",
    "tokens: 書く低水準トークン"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "out へ文字を書く"
  ]
} */
void write_tokens(std::ostream& out, const DoorsStateTokens& tokens) {
    out << "\"board\":[";
    for (std::size_t i = 0; i < tokens.board.size(); ++i) {
        out << (i ? "," : "") << static_cast<int>(tokens.board[i]);
    }
    out << "],\"hand\":[";
    for (std::size_t i = 0; i < tokens.hand.size(); ++i) {
        out << (i ? "," : "") << static_cast<int>(tokens.hand[i]);
    }
    out << "],\"side\":" << static_cast<int>(tokens.side_to_move);
}

/* {
  "責務": [
    "1 行の SFEN を読み、局面・合法手・子局面を 1 行の JSON で書く"
  ],
  "処理": [
    "SFEN を読む",
    "合法手の行動番号を並べる",
    "各合法手の子局面の SFEN とトークンを並べる",
    "終局なら terminal を真にする"
  ],
  "引数": [
    "sfen: 読む局面の SFEN",
    "out: 書き込み先"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "out へ 1 行書く"
  ],
  "エラー": [
    "不正な SFEN は std::invalid_argument（呼び出し側で捕まえる）"
  ]
} */
void encode_line(const std::string& sfen, std::ostream& out) {
    const Position position = Position::from_sfen(sfen);
    const auto moves = generate_legal_moves(position);
    const bool terminal =
        adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing || moves.empty();
    out << "{\"sfen\":\"" << position.to_sfen() << "\",";
    write_tokens(out, encode_state(position));
    out << ",\"terminal\":" << (terminal ? "true" : "false") << ",\"legal\":[";
    for (std::size_t i = 0; i < moves.size(); ++i) {
        out << (i ? "," : "") << move_to_action_index(moves[i]);
    }
    out << "],\"children\":[";
    for (std::size_t i = 0; i < moves.size(); ++i) {
        const Position child = position.after_move(moves[i]);
        // 子局面で相手に合法手が無ければ、この手で詰み（子の手番側の負け）
        const bool child_terminal = generate_legal_moves(child).empty();
        out << (i ? "," : "") << "{\"index\":" << move_to_action_index(moves[i]) << ",\"sfen\":\"" << child.to_sfen()
            << "\",\"terminal\":" << (child_terminal ? "true" : "false") << ",";
        write_tokens(out, encode_state(child));
        out << "}";
    }
    out << "]}\n";
}

/* {
  "責務": [
    "標準入力の SFEN を 1 行ずつ符号化し、結果を標準出力へ JSON Lines で書く"
  ],
  "処理": [
    "空行を飛ばす",
    "各行を encode_line へ渡す"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "0 は成功、1 は不正な SFEN があった"
  ],
  "副作用": [
    "標準入力を読み、標準出力へ書く"
  ]
} */
int run_encode() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            continue;
        }
        try {
            encode_line(line, std::cout);
        } catch (const std::exception& error) {
            std::cerr << "不正な SFEN: " << error.what() << "\n";
            return 1;
        }
    }
    return 0;
}

/* {
  "責務": [
    "ランダム方策で自己対局を行い、各局面の学習レコードを JSON Lines で書く"
  ],
  "処理": [
    "合法手から一様に 1 手選んで指す",
    "終局または最大手数で止める",
    "勝敗を手番側の視点の z（+1、0、-1）にする"
  ],
  "引数": [
    "games: 対局数",
    "seed: 乱数 seed",
    "max_plies: 1 局の最大手数（超えたら引き分け）"
  ],
  "戻り値": [
    "0 は成功、1 は引数エラー"
  ],
  "副作用": [
    "標準出力へ 1 行 1 局面で書く"
  ],
  "補足": [
    "方策は一様ランダム。方策の目標は合法手の一様分布として学習器が作る（#320）"
  ]
} */
int run_selfplay(std::uint64_t games, std::uint64_t seed, std::uint64_t max_plies) {
    std::mt19937_64 rng(seed);
    for (std::uint64_t game = 0; game < games; ++game) {
        Position position = Position::startpos();
        struct Row {
            std::string line;
            Color side;
        };
        std::vector<Row> rows;
        std::optional<Color> winner;
        for (std::uint64_t ply = 0; ply < max_plies; ++ply) {
            const auto moves = generate_legal_moves(position);
            const auto result = adjudicate_terminal_position(position);
            if (moves.empty() || result.status != TerminalPositionStatus::Ongoing) {
                // 終局: 勝者は結果から決める。勝者が無ければ引き分け
                if (result.winner.has_value()) {
                    winner = result.winner;
                } else if (result.loser.has_value()) {
                    winner = kadoka::shogi::opposite(*result.loser);
                } else if (moves.empty()) {
                    winner = kadoka::shogi::opposite(position.side_to_move());
                }
                break;
            }
            std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1);
            const std::size_t chosen = pick(rng);

            std::ostringstream row;
            row << "{";
            write_tokens(row, encode_state(position));
            row << ",\"legal\":[";
            for (std::size_t i = 0; i < moves.size(); ++i) {
                row << (i ? "," : "") << move_to_action_index(moves[i]);
            }
            row << "],\"chosen\":" << move_to_action_index(moves[chosen]) << "}";
            rows.push_back(Row{row.str(), position.side_to_move()});

            position = position.after_move(moves[chosen]);
        }
        for (const Row& row : rows) {
            // z は、その局面の手番側から見た勝敗（+1 勝ち、0 引き分け、-1 負け）
            int z = 0;
            if (winner.has_value()) {
                z = (*winner == row.side) ? 1 : -1;
            }
            // 行末の "}" を外して z を追記する
            std::string body = row.line.substr(0, row.line.size() - 1);
            std::cout << body << ",\"z\":" << z << "}\n";
        }
    }
    return 0;
}

} // namespace

/* {
  "責務": [
    "Doors の符号化・ランダム自己対局を行うコマンドの入口"
  ],
  "処理": [
    "引数の先頭で encode か selfplay を選ぶ",
    "selfplay の引数（games seed max_plies）を読む"
  ],
  "引数": [
    "argc: 引数の数",
    "argv: 引数列（encode / selfplay games seed max_plies）"
  ],
  "戻り値": [
    "0 は成功、1 は不正な SFEN、2 は引数エラー"
  ],
  "副作用": [
    "標準入出力を読み書きする"
  ]
} */
int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "encode") {
        return run_encode();
    }
    if (argc == 5 && std::string(argv[1]) == "selfplay") {
        return run_selfplay(std::strtoull(argv[2], nullptr, 10), std::strtoull(argv[3], nullptr, 10),
                            std::strtoull(argv[4], nullptr, 10));
    }
    std::cerr << "使い方: doors_tool encode < sfen一覧 | doors_tool selfplay <games> <seed> <max_plies>\n";
    return 2;
}
