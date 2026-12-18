/* {
  "責務": { "kadoka_tsumeru_fixture_gen（#191・#195）": "乱数で局面を作り、王手限定の詰み手数や循環を確かめ、fixture と固定 SFEN 集合の候補を標準出力に書く" },
  "依存": ["kadoka/tsumeru/mate_proof.hpp（prove_mate_in・verify_mate_proof）", "kadoka/movegen.hpp（合法手）"],
  "使い方": [
    "fixture_gen mate <N> <試行数> <seed>: 王手限定で最短 N 手詰みの局面を出す（N-1 手以内は詰まないことを確かめる）",
    "fixture_gen cycle <N> <上限数>: 後手玉を9a、先手玉を1iに置き、先手の2駒の全配置を列挙して、N 手以内で循環により Unknown になる局面を出す",
    "fixture_gen playout <手数> <本数> <seed>: 平手から合法手をランダムに指した局面を出す（重みの比較の固定 SFEN 集合の候補）"
  ],
  "出力": "1行に 種別 SFEN [探索ノード数] の形式（SFEN は手数の欄まで）",
  "補足": ["乱数の列は std::mt19937 と seed で決まるため、同じ引数なら同じ出力になる", "#195 の固定 SFEN 集合は本ツールの出力を tools/tsumeru/fixtures/fixed_sfen_v1.txt に保存したもの"]
} */

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"

#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Position;
using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::ProofStatus;

/* {
  "責務": { "random_board": "空の盤に玉と駒を乱数で置いた SFEN（手番は先手、攻め側は先手）を作る" },
  "引数": { "rng": "乱数の源" },
  "戻り値": { "sfen": "作った SFEN（局面の作り直しに失敗した場合は空）" },
  "副作用": "rng を進める",
  "エラー": "なし"
} */
std::string random_board(std::mt19937& rng) {
    const std::string black_pool = "RBGSNLP";
    const std::string white_pool = "GSPLN";
    char grid[9][9] = {};
    const auto put = [&grid](int row, int col, char piece) {
        if (grid[row][col] != 0) {
            return false;
        }
        grid[row][col] = piece;
        return true;
    };
    put(static_cast<int>(rng() % 3), static_cast<int>(rng() % 9), 'k');
    if (!put(static_cast<int>(rng() % 9), static_cast<int>(rng() % 9), 'K')) {
        return "";
    }
    const int black_count = 1 + static_cast<int>(rng() % 3);
    const int white_count = static_cast<int>(rng() % 3);
    for (int i = 0; i < black_count + white_count; ++i) {
        const bool black = i < black_count;
        const std::string& pool = black ? black_pool : white_pool;
        const char piece = pool[rng() % pool.size()];
        if (!put(static_cast<int>(rng() % 9), static_cast<int>(rng() % 9),
                 black ? piece : static_cast<char>(piece + 32))) {
            return "";
        }
    }
    std::string board;
    for (int row = 0; row < 9; ++row) {
        int empty = 0;
        for (int col = 0; col < 9; ++col) {
            if (grid[row][col] == 0) {
                ++empty;
                continue;
            }
            if (empty != 0) {
                board += std::to_string(empty);
                empty = 0;
            }
            board += grid[row][col];
        }
        if (empty != 0) {
            board += std::to_string(empty);
        }
        if (row < 8) {
            board += '/';
        }
    }
    return board + " b - 1";
}

/* {
  "責務": { "run_mate": "王手限定の最短詰み手数が N の局面を乱数で探す（mate モード）" },
  "引数": { "target": "N", "trials": "試行数", "seed": "seed" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に結果を書く",
  "エラー": "なし"
} */
int run_mate(const int target, const int trials, const unsigned seed) {
    std::mt19937 rng(seed);
    int found = 0;
    for (int trial = 0; trial < trials && found < 5; ++trial) {
        const std::string sfen = random_board(rng);
        if (sfen.empty()) {
            continue;
        }
        Position position;
        try {
            position = Position::from_sfen(sfen);
        } catch (...) {
            continue;
        }
        if (kadoka::shogi::is_in_check(position, kadoka::shogi::Color::White)) {
            continue;
        }
        bool ok = true;
        // N-1 手以内は証明されず、N 手で証明できる局面だけを採る
        for (unsigned n = 1; n < static_cast<unsigned>(target) && ok; ++n) {
            const auto shorter = kadoka::tsumeru::prove_mate_in(position, n, ProofBudget{2000000});
            ok = shorter.status == ProofStatus::NoMateWithinDepth;
        }
        if (!ok) {
            continue;
        }
        const auto proven =
            kadoka::tsumeru::prove_mate_in(position, static_cast<unsigned>(target), ProofBudget{2000000});
        if (proven.status != ProofStatus::Proved ||
            !kadoka::tsumeru::verify_mate_proof(position, *proven.proof, static_cast<unsigned>(target))) {
            continue;
        }
        std::cout << "mate " << target << " " << sfen << " " << proven.nodes << "\n";
        ++found;
    }
    return 0;
}

/* {
  "責務": { "run_cycle": "後手玉9a・先手玉1iの局面で先手の2駒を全配置し、循環により Unknown になる局面を列挙する（cycle モード）" },
  "引数": { "target": "N", "limit": "出力する上限数", "seed": "未使用（列挙のため）" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に結果を書く",
  "エラー": "なし"
} */
int run_cycle(const int target, const int limit) {
    const std::vector<std::string> pairs = {"RG", "BG", "RS", "RB", "GS", "LG"};
    int found = 0;
    for (const std::string& pair : pairs) {
        for (int first = 0; first < 81; ++first) {
            for (int second = 0; second < 81; ++second) {
                if (first == second) {
                    continue;
                }
                const int fr = first / 9;
                const int fc = first % 9;
                const int sr = second / 9;
                const int sc = second % 9;
                // 後手玉（9a = 行0・列8）と先手玉（1i = 行8・列0）に重ならないようにする
                if ((fr == 0 && fc == 8) || (sr == 0 && sc == 8) || (fr == 8 && fc == 0) || (sr == 8 && sc == 0)) {
                    continue;
                }
                char grid[9][9] = {};
                grid[0][8] = 'k';
                grid[8][0] = 'K';
                grid[fr][fc] = pair[0];
                grid[sr][sc] = pair[1];
                std::string board;
                for (int row = 0; row < 9; ++row) {
                    int empty = 0;
                    for (int col = 0; col < 9; ++col) {
                        if (grid[row][col] == 0) {
                            ++empty;
                            continue;
                        }
                        if (empty != 0) {
                            board += std::to_string(empty);
                            empty = 0;
                        }
                        board += grid[row][col];
                    }
                    if (empty != 0) {
                        board += std::to_string(empty);
                    }
                    if (row < 8) {
                        board += '/';
                    }
                }
                const std::string sfen = board + " b - 1";
                Position position;
                try {
                    position = Position::from_sfen(sfen);
                } catch (...) {
                    continue;
                }
                if (kadoka::shogi::is_in_check(position, kadoka::shogi::Color::White)) {
                    continue;
                }
                const auto result =
                    kadoka::tsumeru::prove_mate_in(position, static_cast<unsigned>(target), ProofBudget{200000});
                if (result.status == ProofStatus::Unknown) {
                    std::cout << "unknown " << target << " " << sfen << " " << result.nodes << "\n";
                    if (++found >= limit) {
                        return 0;
                    }
                }
            }
        }
    }
    return 0;
}

/* {
  "責務": { "run_playout": "平手から合法手をランダムに指した局面を作る（playout モード）" },
  "引数": { "plies": "指す手数", "count": "本数", "seed": "seed" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に結果を書く",
  "エラー": "なし"
} */
int run_playout(const int plies, const int count, const unsigned seed) {
    std::mt19937 rng(seed);
    const std::string startpos = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
    for (int game = 0; game < count; ++game) {
        Position position = Position::from_sfen(startpos);
        for (int ply = 0; ply < plies; ++ply) {
            const std::vector<kadoka::shogi::Move> moves = kadoka::shogi::generate_legal_moves(position);
            if (moves.empty()) {
                break;
            }
            position = position.after_move(moves[rng() % moves.size()]);
        }
        std::cout << "playout " << plies << " " << position.to_sfen() << "\n";
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "usage: kadoka_tsumeru_fixture_gen mate <N> <trials> <seed> | cycle <N> <limit> <unused> | "
                     "playout <plies> <count> <seed>\n";
        return 2;
    }
    const std::string mode = argv[1];
    const int a = std::atoi(argv[2]);
    const int b = std::atoi(argv[3]);
    const unsigned seed = static_cast<unsigned>(std::atoi(argv[4]));
    if (mode == "mate") {
        return run_mate(a, b, seed);
    }
    if (mode == "cycle") {
        return run_cycle(a, b);
    }
    if (mode == "playout") {
        return run_playout(a, b, seed);
    }
    std::cerr << "unknown mode\n";
    return 2;
}
