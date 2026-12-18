/* {
  "責務": { "kadoka_tsumeru_fixture_scan（#192・#193）": "乱数の小さな局面から、反撃で攻め側が崩れる例（counter）と、駒捨ての詰みを王手の連発より優先する例（sacrifice）を探し、fixture の候補を標準出力に書く" },
  "依存": ["kadoka/tsumeru/mate_proof.hpp（prove_after_move）", "kadoka/tsumeru/threat_classifier.hpp（classify_non_check_move）", "kadoka/tsumeru/tsumeru_engine.hpp（選ばれる手）"],
  "使い方": [
    "fixture_scan counter <試行数> <seed>: 防御側の王手で崩れた非王手の手を探す。その王手の駒を除いた局面で必至になるものだけを出す",
    "fixture_scan sacrifice <試行数> <seed>: 駒を捨てる証明済みの手を、エンジンが選んだ局面を出す。同じ局面に王手で駒を取るが証明できない手があるものだけを出す"
  ],
  "出力": "1行に 種別 SFEN 手 （防御側の王手 または 除いた駒の升）の形式",
  "補足": ["乱数の列は std::mt19937 と seed で決まる。出力は fixture の候補であり、採用は tests/ の検査で確かめる"]
} */

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/threat_classifier.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"
#include "kadoka/usi.hpp"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::ProofStatus;
using kadoka::tsumeru::ThreatKind;

/* {
  "責務": { "Grid": "9x9 の盤を、駒の文字（大文字が先手、小文字が後手、空は 0）で保持する" },
  "フィールド": { "cell": "cell[段-1][筋-1] に駒の文字を入れる" }
} */
struct Grid {
    char cell[9][9] = {};
};

/* {
  "責務": { "to_sfen": "盤の文字から、手番を指定した SFEN を作る" },
  "処理": ["段1から段9、筋9から筋1の順に SFEN の盤面を書く", "手駒は - とし、手数は 1 とする"],
  "引数": { "grid": "盤", "side": "手番（b または w）" },
  "戻り値": { "sfen": "SFEN 文字列" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string to_sfen(const Grid& grid, const char side) {
    std::string board;
    for (int rank = 0; rank < 9; ++rank) {
        int empty = 0;
        for (int file = 8; file >= 0; --file) {
            const char piece = grid.cell[rank][file];
            if (piece == 0) {
                ++empty;
                continue;
            }
            if (empty != 0) {
                board += std::to_string(empty);
                empty = 0;
            }
            board += piece;
        }
        if (empty != 0) {
            board += std::to_string(empty);
        }
        if (rank < 8) {
            board += '/';
        }
    }
    return board + " " + side + " - 1";
}

/* {
  "責務": { "random_grid": "先手玉・後手玉と、乱数で選んだ駒を盤に置く。不正な段の駒は置かない" },
  "処理": [
    "先手玉と後手玉を別の升に置く",
    "先手の駒を1〜2枚、後手の駒を1〜3枚、乱数で置く（歩・香は最終段、桂は最終2段を避ける）",
    "後手玉が先手の利きに入る局面は作らない"
  ],
  "引数": { "rng": "乱数生成器" },
  "戻り値": { "grid": "作った盤。作れなかった場合は先手玉の無い盤" },
  "副作用": "rng を進める",
  "エラー": "なし"
} */
Grid random_grid(std::mt19937& rng) {
    const std::string pool = "RBGSNLP";
    Grid grid;
    const auto free_square = [&grid](const int rank, const int file) { return grid.cell[rank][file] == 0; };
    // 先手の段は 0（一段目）が最終段。後手の段は 8（九段目）が最終段
    const auto legal_rank = [](const char piece, const int rank, const bool black) {
        const int distance = black ? rank : 8 - rank;
        if (piece == 'P' || piece == 'L') {
            return distance != 0;
        }
        if (piece == 'N') {
            return distance > 1;
        }
        return true;
    };
    const int black_king_rank = static_cast<int>(rng() % 3);
    const int black_king_file = static_cast<int>(rng() % 9);
    grid.cell[black_king_rank][black_king_file] = 'K';
    int white_rank = static_cast<int>(rng() % 9);
    int white_file = static_cast<int>(rng() % 9);
    if (!free_square(white_rank, white_file)) {
        return Grid{};
    }
    grid.cell[white_rank][white_file] = 'k';
    const int black_count = 1 + static_cast<int>(rng() % 2);
    const int white_count = 1 + static_cast<int>(rng() % 3);
    for (int i = 0; i < black_count + white_count; ++i) {
        const bool black = i < black_count;
        const char piece = pool[rng() % pool.size()];
        const int rank = static_cast<int>(rng() % 9);
        const int file = static_cast<int>(rng() % 9);
        if (!free_square(rank, file) || !legal_rank(piece, rank, black)) {
            continue;
        }
        grid.cell[rank][file] = black ? piece : static_cast<char>(piece + 32);
    }
    return grid;
}

/* {
  "責務": { "random_grid_near_king": "後手玉を盤の隅の近くに置き、先手の駒を後手玉の近くに置く（詰みの局面を多く作るため）" },
  "処理": [
    "後手玉を1段目から3段目、1筋から3筋の範囲に置く",
    "先手玉は盤の離れた所に置く",
    "先手の駒を2〜3枚、後手玉から3マス以内に置く（歩・香・桂の段の制約は random_grid と同じ）",
    "後手玉が先手の利きに入る局面は呼び出し側で除く"
  ],
  "引数": { "rng": "乱数生成器" },
  "戻り値": { "grid": "作った盤（作れなければ空）" },
  "副作用": "rng を進める",
  "エラー": "なし"
} */
Grid random_grid_near_king(std::mt19937& rng) {
    const std::string pool = "RBGSNLP";
    Grid grid;
    const int white_rank = static_cast<int>(rng() % 3);
    const int white_file = static_cast<int>(rng() % 3);
    grid.cell[white_rank][white_file] = 'k';
    const int black_rank = 6 + static_cast<int>(rng() % 3);
    const int black_file = 6 + static_cast<int>(rng() % 3);
    grid.cell[black_rank][black_file] = 'K';
    const int count = 2 + static_cast<int>(rng() % 2);
    for (int i = 0; i < count; ++i) {
        const char piece = pool[rng() % pool.size()];
        const int rank = static_cast<int>(rng() % 6);
        const int file = static_cast<int>(rng() % 6);
        if (grid.cell[rank][file] != 0) {
            continue;
        }
        if ((piece == 'P' || piece == 'L') && rank == 0) {
            continue;
        }
        if (piece == 'N' && rank <= 1) {
            continue;
        }
        grid.cell[rank][file] = piece;
    }
    return grid;
}

/* {
  "責務": { "find_legal": "合法手の中から USI 文字列が一致する手を探す" },
  "引数": { "position": "局面", "usi": "USI の指し手" },
  "戻り値": { "move": "一致した合法手。なければ空" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::optional<Move> find_legal(const Position& position, const std::string& usi) {
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        if (kadoka::shogi::move_to_usi(move) == usi) {
            return move;
        }
    }
    return std::nullopt;
}

/* {
  "責務": { "scan_counter": "防御側の王手で崩れた非王手の手を探し、その王手の駒を除くと必至になる局面を出す（#192）" },
  "処理": [
    "先手の非王手の合法手ごとに、N=3 で分類する。必至なら対象外",
    "防御側の王手の応手を調べ、その駒（盤上の駒）を除いた局面で同じ手が必至になるかを確かめる",
    "条件に合う組を標準出力に書く"
  ],
  "引数": { "trials": "試行数", "seed": "seed" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に結果を書く",
  "エラー": "なし"
} */
int scan_counter(const int trials, const unsigned seed) {
    std::mt19937 rng(seed);
    const unsigned mate_moves = 3;
    const ProofBudget budget{50000};
    for (int trial = 0; trial < trials; ++trial) {
        const Grid grid = random_grid(rng);
        const std::string sfen = to_sfen(grid, 'b');
        const Position root = Position::from_sfen(sfen);
        if (kadoka::shogi::is_in_check(root, Color::White)) {
            continue;
        }
        for (const Move& move : kadoka::shogi::generate_legal_moves(root)) {
            const Position after = root.after_move(move);
            if (kadoka::shogi::is_in_check(after, Color::White)) {
                continue;
            }
            std::optional<kadoka::tsumeru::ThreatVerdict> maybe;
            try {
                maybe = kadoka::tsumeru::classify_non_check_move(root, move, mate_moves, budget);
            } catch (const std::exception& error) {
                std::cerr << "error\t" << sfen << '\t' << kadoka::shogi::move_to_usi(move) << '\t' << error.what() << '\n';
                continue;
            }
            const auto verdict = *maybe;
            if (verdict.kind == ThreatKind::Inevitable) {
                continue;
            }
            for (const Move& reply : kadoka::shogi::generate_legal_moves(after)) {
                const Position check = after.after_move(reply);
                if (!reply.from || !kadoka::shogi::is_in_check(check, Color::Black)) {
                    continue;
                }
                Grid removed = grid;
                const int rank = reply.from->rank - 1;
                const int file = reply.from->file - 1;
                if (removed.cell[rank][file] == 'k') {
                    continue;
                }
                removed.cell[rank][file] = 0;
                const Position without = Position::from_sfen(to_sfen(removed, 'b'));
                // 駒を除いたことで後手玉が先手の利きに入る局面は、手番の前提に反するため作らない
                // 駒を除いたことで後手玉が先手の利きに入る局面は、手番の前提に反するため作らない（合法手の生成も行えない）
                if (kadoka::shogi::is_in_check(without, Color::White)) {
                    continue;
                }
                const auto same_move = find_legal(without, kadoka::shogi::move_to_usi(move));
                // 手が王手になる局面は、非王手の前提に反するため作らない
                if (!same_move || kadoka::shogi::is_in_check(without.after_move(*same_move), Color::White)) {
                    continue;
                }
                const auto counterfactual = kadoka::tsumeru::classify_non_check_move(without, move, mate_moves, budget);
                if (counterfactual.kind == ThreatKind::Inevitable) {
                    std::cout << "counter\t" << sfen << '\t' << kadoka::shogi::move_to_usi(move) << '\t'
                              << kadoka::shogi::move_to_usi(reply) << '\t' << to_sfen(removed, 'b') << '\n';
                    break;
                }
            }
        }
    }
    return 0;
}

/* {
  "責務": { "scan_sacrifice": "エンジンが駒捨ての証明済みの手を選ぶ局面と、王手で駒を取るが証明できない手がある局面を出す（#193）" },
  "処理": [
    "先手の合法手ごとに N=3 の全応手証明を調べ、証明済みの手を集める",
    "証明済みの手が駒捨て（取られる升へ動かす）で、エンジンが同じ手を選ぶ局面だけを残す",
    "同じ局面に、王手で駒を取るが証明できない手があるものを出す"
  ],
  "引数": { "trials": "試行数", "seed": "seed" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に結果を書く",
  "エラー": "なし"
} */
int scan_sacrifice(const int trials, const unsigned seed) {
    std::mt19937 rng(seed);
    const unsigned mate_moves = 3;
    const ProofBudget budget{50000};
    kadoka::tsumeru::TsumeruEngineConfig config;
    config.proof_budget = budget;
    for (int trial = 0; trial < trials; ++trial) {
        const Grid grid = random_grid_near_king(rng);
        const std::string sfen = to_sfen(grid, 'b');
        const Position root = Position::from_sfen(sfen);
        if (kadoka::shogi::is_in_check(root, Color::White)) {
            continue;
        }
        std::vector<Move> proven;
        bool sacrifice_exists = false;
        for (const Move& move : kadoka::shogi::generate_legal_moves(root)) {
            const auto result = kadoka::tsumeru::prove_after_move(root, move, mate_moves, budget);
            if (result.status != ProofStatus::Proved) {
                continue;
            }
            proven.push_back(move);
            const Position after = root.after_move(move);
            for (const Move& reply : kadoka::shogi::generate_legal_moves(after)) {
                const auto& target = after.at(reply.to);
                if (!target.empty() && target.color == Color::Black && root.at(move.to).empty()) {
                    sacrifice_exists = true;
                }
            }
        }
        if (proven.empty() || !sacrifice_exists) {
            continue;
        }
        kadoka::tsumeru::TsumeruEngine engine(config);
        const auto result = engine.search(root, kadoka::shogi::SearchLimits{});
        if (result.action != kadoka::shogi::EngineAction::Move) {
            continue;
        }
        bool chosen_is_proven = false;
        for (const Move& move : proven) {
            if (kadoka::shogi::move_to_usi(move) == kadoka::shogi::move_to_usi(result.best_move)) {
                chosen_is_proven = true;
            }
        }
        if (!chosen_is_proven) {
            continue;
        }
        std::cout << "sacrifice\t" << sfen << '\t' << kadoka::shogi::move_to_usi(result.best_move) << '\n';
    }
    return 0;
}

/* {
  "責務": { "verify_sacrifice": "駒捨ての候補の1行（SFEN と手）について、取る手か、取り返されるか、王手で駒を取る手があるかを表示する" },
  "引数": { "sfen": "局面", "usi": "エンジンが選んだ手" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に書く",
  "エラー": "なし"
} */
int verify_sacrifice(const std::string& sfen, const std::string& usi) {
    const Position root = Position::from_sfen(sfen);
    const auto chosen = find_legal(root, usi);
    if (!chosen) {
        std::cout << "illegal\t" << usi << '\n';
        return 0;
    }
    const bool capture = !root.at(chosen->to).empty();
    const Position after = root.after_move(*chosen);
    bool recapture = false;
    for (const Move& reply : kadoka::shogi::generate_legal_moves(after)) {
        const auto& target = after.at(reply.to);
        if (!target.empty() && target.color == Color::Black && reply.to == chosen->to) {
            recapture = true;
        }
    }
    const auto proof = kadoka::tsumeru::prove_after_move(root, *chosen, 3, ProofBudget{50000});
    std::cout << "verify\t" << usi << "\tcapture=" << capture << "\tdefender_takes_black=" << recapture << "\tproof=" << static_cast<int>(proof.status) << '\n';
    for (const Move& move : kadoka::shogi::generate_legal_moves(root)) {
        if (!kadoka::shogi::is_in_check(root.after_move(move), Color::White) || root.at(move.to).empty()) {
            continue;
        }
        if (!kadoka::shogi::is_in_check(root.after_move(move), Color::White)) {
            continue;
        }
        const auto check_proof = kadoka::tsumeru::prove_after_move(root, move, 3, ProofBudget{50000});
        std::cout << "  check_capture\t" << kadoka::shogi::move_to_usi(move) << "\tproof=" << static_cast<int>(check_proof.status) << '\n';
    }
    return 0;
}

} // namespace

/* {
  "責務": { "main": "モード名と引数から、counter または sacrifice の走査を実行する" },
  "引数": { "argv": "モード・試行数・seed" },
  "戻り値": { "exit_code": "成功なら 0、引数が不正なら 2" },
  "副作用": "標準出力に結果を書く",
  "エラー": "引数が不正なら標準エラーに使い方を書く"
} */
int main(int argc, char** argv) {
    const std::string mode = argc >= 2 ? argv[1] : "";
    if (mode == "verify") {
        return argc == 4 ? verify_sacrifice(argv[2], argv[3]) : 2;
    }
    if (argc != 4) {
        std::cerr << "usage: kadoka_tsumeru_fixture_scan counter|sacrifice <trials> <seed> | verify <sfen> <usi>\n";
        return 2;
    }
    const int trials = std::atoi(argv[2]);
    const unsigned seed = static_cast<unsigned>(std::atoi(argv[3]));
    if (mode == "counter") {
        return scan_counter(trials, seed);
    }
    if (mode == "sacrifice") {
        return scan_sacrifice(trials, seed);
    }
    if (mode == "verify" && argc == 4) {
        return verify_sacrifice(argv[2], argv[3]);
    }
    std::cerr << "unknown mode\n";
    return 2;
}
