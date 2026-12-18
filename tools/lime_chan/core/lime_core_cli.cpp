// トレーニングセンターのライムちゃん（#310）の Core adapter の実行ファイル。
// 標準入力の 1 行 1 コマンドを読み、Core（合法手・適用・終局判定・αβ探索）の結果を 1 行で返す。

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

// {
//   "責務": {"color_name": "手番の色を、応答の文字列にする"},
//   "引数": {"color": "先手（Black）または後手（White）"},
//   "戻り値": {"name": "black または white"}
// }
std::string color_name(kadoka::shogi::Color color) {
    return color == kadoka::shogi::Color::Black ? "black" : "white";
}

// {
//   "責務": {"legal_moves_line": "局面の合法手を USI の文字列にし、整列して空白で連結する"},
//   "処理": ["合法手を生成する", "USI の文字列にする", "整列する", "空白で連結する"],
//   "引数": {"position": "局面"},
//   "戻り値": {"line": "合法手の並び。手が無ければ none"}
// }
std::string legal_moves_line(const kadoka::shogi::Position& position) {
    std::vector<std::string> moves;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        moves.push_back(kadoka::shogi::move_to_usi(move));
    }
    std::sort(moves.begin(), moves.end());
    if (moves.empty()) {
        return "none";
    }
    std::string line;
    for (const auto& move : moves) {
        if (!line.empty()) {
            line += ' ';
        }
        line += move;
    }
    return line;
}

// {
//   "責務": {"apply_line": "合法手を 1 手適用した局面の SFEN を返す"},
//   "処理": ["USI の着手を局面の合法手と照合する", "合法なら適用し SFEN にする"],
//   "引数": {"sfen": "局面の SFEN", "move": "USI の着手"},
//   "戻り値": {"line": "適用後の SFEN"},
//   "エラー": {"invalid_argument": "着手が合法手に無い時"}
// }
std::string apply_line(const std::string& sfen, const std::string& move_text) {
    const auto position = kadoka::shogi::Position::from_sfen(sfen);
    const auto move = kadoka::shogi::move_from_usi(position, move_text);
    if (!move) {
        throw std::invalid_argument("illegal move: " + move_text);
    }
    return position.after_move(*move).to_sfen();
}

// {
//   "責務": {"terminal_line": "局面の終局の事実を 1 行にする（局面だけで決まるもの）"},
//   "処理": ["終局判定を行う", "状態・勝者・敗者を文字列にする"],
//   "引数": {"sfen": "局面の SFEN"},
//   "戻り値": {"line": "ongoing、checkmate:勝者、no_legal_moves:敗者 のいずれか"}
// }
std::string terminal_line(const std::string& sfen) {
    const auto position = kadoka::shogi::Position::from_sfen(sfen);
    const auto result = kadoka::shogi::adjudicate_terminal_position(position);
    switch (result.status) {
    case kadoka::shogi::TerminalPositionStatus::Ongoing:
        return "ongoing";
    case kadoka::shogi::TerminalPositionStatus::Checkmate:
        return "checkmate:" + (result.winner ? color_name(*result.winner) : std::string("none"));
    case kadoka::shogi::TerminalPositionStatus::NoLegalMoves:
        return "no_legal_moves:" + (result.loser ? color_name(*result.loser) : std::string("none"));
    }
    return "ongoing";
}

// {
//   "責務": {"search_line": "αβ探索で最善手と評価値を求め、1 行にする"},
//   "処理": ["評価関数の spec から評価関数を作る", "深さとノード上限で探索する", "最善手・評価値・完了した深さ・ノード数を並べる"],
//   "引数": {"sfen": "局面", "depth": "探索の深さ（1 以上）", "nodes": "ノード上限（1 以上）", "spec": "評価関数の spec"},
//   "戻り値": {"line": "bestmove 評価値 完了した深さ ノード数。合法手が無ければ bestmove は resign"},
//   "エラー": {"invalid_argument": "深さ・ノード上限が 1 未満、または spec が不正な時"}
// }
std::string search_line(const std::string& sfen, int depth, std::int64_t nodes, const std::string& spec) {
    const auto position = kadoka::shogi::Position::from_sfen(sfen);
    const auto evaluator = kadoka::alpha_beta::make_evaluator_from_spec(spec);
    const kadoka::alpha_beta::AlphaBetaSearch search(*evaluator);
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = depth;
    options.node_limit = nodes;
    const auto result = search.search(position, options);
    const std::string best = result.best_move ? kadoka::shogi::move_to_usi(*result.best_move) : std::string("resign");
    std::ostringstream out;
    out << best << ' ' << result.score << ' ' << result.depth_reached << ' ' << result.nodes;
    return out.str();
}

// {
//   "責務": {"features_line": "局面の各合法手について、手を指した後の局面の評価項目 6 つの値を 1 行にする（学習の特徴量）"},
//   "処理": [
//     "合法手を生成し整列する",
//     "各手を適用した局面で、評価項目を重み 1 の単独の評価関数として評価する（手番は指した後の相手側の視点）",
//     "手ごとに 手:値,値,... の形にし、空白で連結する"
//   ],
//   "引数": {"sfen": "局面の SFEN"},
//   "戻り値": {"line": "項目の順は material, king_safety, mobility, piece_square, pawn_advance, hanging_piece。合法手が無ければ none"}
// }
std::string features_line(const std::string& sfen) {
    static const char* const kTerms[] = {"material", "king_safety", "mobility", "piece_square", "pawn_advance", "hanging_piece"};
    std::vector<std::unique_ptr<kadoka::alpha_beta::WeightedEvaluator>> evaluators;
    for (const char* name : kTerms) {
        evaluators.push_back(kadoka::alpha_beta::make_evaluator_from_spec(std::string(name) + "=1"));
    }
    const auto position = kadoka::shogi::Position::from_sfen(sfen);
    std::vector<std::pair<std::string, std::string>> entries;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        const auto child = position.after_move(move);
        std::string values;
        for (const auto& evaluator : evaluators) {
            if (!values.empty()) {
                values += ',';
            }
            values += std::to_string(evaluator->evaluate(child));
        }
        entries.emplace_back(kadoka::shogi::move_to_usi(move), values);
    }
    std::sort(entries.begin(), entries.end());
    if (entries.empty()) {
        return "none";
    }
    std::string line;
    for (const auto& [move, values] : entries) {
        if (!line.empty()) {
            line += ' ';
        }
        line += move + ':' + values;
    }
    return line;
}

// {
//   "責務": {"split_tabs": "タブ区切りの行を語の列にする（SFEN は空白を含むため、区切りはタブにする）"},
//   "引数": {"line": "タブ区切りの 1 行"},
//   "戻り値": {"fields": "タブで分けた語の列"}
// }
std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::string current;
    for (const char ch : line) {
        if (ch == '\t') {
            fields.push_back(current);
            current.clear();
        } else {
            current += ch;
        }
    }
    fields.push_back(current);
    return fields;
}

// {
//   "責務": {"handle_line": "1 行のコマンドを読み、応答の 1 行を返す"},
//   "処理": ["タブで語に分ける", "先頭の語でコマンドを選ぶ", "未知のコマンドと例外は ERR の行にする"],
//   "引数": {"line": "標準入力の 1 行"},
//   "戻り値": {"response": "応答の 1 行（失敗時は ERR で始まる）"},
//   "補足": [
//     "legal\t<SFEN>、terminal\t<SFEN>、check\t<SFEN> を受け付ける",
//     "apply\t<SFEN>\t<USI着手> を受け付ける",
//     "features\t<SFEN> を受け付ける（各合法手の後の評価項目の値）",
//     "search\t<SFEN>\t<深さ>\t<ノード上限>\t<評価関数の spec> を受け付ける"
//   ]
// }
std::string handle_line(const std::string& line) {
    const std::vector<std::string> fields = split_tabs(line);
    const std::string& command = fields[0];
    try {
        if (command == "legal" && fields.size() == 2) {
            return legal_moves_line(kadoka::shogi::Position::from_sfen(fields[1]));
        }
        if (command == "apply" && fields.size() == 3) {
            return apply_line(fields[1], fields[2]);
        }
        if (command == "terminal" && fields.size() == 2) {
            return terminal_line(fields[1]);
        }
        if (command == "search" && fields.size() == 5) {
            const int depth = std::stoi(fields[2]);
            const std::int64_t nodes = std::stoll(fields[3]);
            if (depth < 1 || nodes < 1) {
                return "ERR depth and nodes must be 1 or more";
            }
            return search_line(fields[1], depth, nodes, fields[4]);
        }
        if (command == "features" && fields.size() == 2) {
            return features_line(fields[1]);
        }
        if (command == "check" && fields.size() == 2) {
            const auto position = kadoka::shogi::Position::from_sfen(fields[1]);
            static_cast<void>(position);
            return "ok";
        }
        return "ERR unknown command or wrong field count: " + command;
    } catch (const std::exception& error) {
        return std::string("ERR ") + error.what();
    }
}

} // namespace

// {
//   "責務": {"main": "標準入力の 1 行 1 コマンドを処理し、1 行ずつ応答を標準出力へ返す"},
//   "処理": ["空行は読み飛ばす", "各行を handle_line で処理し、応答を flush する", "quit で終了する"],
//   "戻り値": {"exit_code": "常に 0（個々の失敗は ERR の行で返す）"}
// }
int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        if (line == "quit") {
            break;
        }
        std::cout << handle_line(line) << '\n' << std::flush;
    }
    return 0;
}
