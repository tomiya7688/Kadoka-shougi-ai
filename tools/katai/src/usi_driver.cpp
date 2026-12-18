#include "kadoka/katai/usi_driver.hpp"

#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cstddef>
#include <exception>
#include <istream>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

namespace kadoka::katai {

namespace {

// {
//   責務: [split_tokens: 1行を空白で区切ったトークン列にする],
//   引数: [line: 1行の文字列],
//   戻り値: [tokens: 空白で区切った語の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split_tokens(const std::string& line) {
    std::istringstream stream(line);
    std::vector<std::string> tokens;
    std::string token;
    while (stream >> token)
        tokens.push_back(token);
    return tokens;
}

// {
//   責務: [apply_position: position コマンドの局面と指し手を読み、現在局面を更新する],
//   処理: [1: startpos か sfen を読む] [2: moves 以降を USI の手として順に適用する] [3: 不正な手があれば失敗を返す],
//   引数: [tokens: position 以降のトークン列] [current: 更新する現在局面],
//   戻り値: [ok: 全部適用できれば true],
//   副作用: [current を書き換える],
//   エラー: [なし（不正な入力は false で返す）]
// }
bool apply_position(const std::vector<std::string>& tokens, shogi::Position& current) {
    if (tokens.size() < 2)
        return false;
    std::size_t index = 0;
    if (tokens[1] == "startpos") {
        current = shogi::Position::startpos();
        index = 2;
    } else if (tokens[1] == "sfen") {
        std::string sfen;
        index = 2;
        while (index < tokens.size() && tokens[index] != "moves") {
            if (!sfen.empty())
                sfen += ' ';
            sfen += tokens[index];
            ++index;
        }
        current = shogi::Position::from_sfen(sfen);
    } else {
        return false;
    }
    if (index < tokens.size() && tokens[index] == "moves") {
        for (std::size_t move_index = index + 1; move_index < tokens.size(); ++move_index) {
            const auto move = shogi::move_from_usi(current, tokens[move_index]);
            if (!move)
                return false;
            current = current.after_move(*move);
        }
    }
    return true;
}

// {
//   責務: [parse_go_limits: go の引数から探索上限を作る（movetime のみ対応）],
//   処理: [1: movetime の次の語を読む] [2: 0以上の整数ミリ秒なら時間上限にする] [3: 解釈できない語は無視する],
//   引数: [tokens: go 以降のトークン列（先頭は go）],
//   戻り値: [limits: 探索上限。movetime が無ければ上限なし],
//   副作用: [なし],
//   エラー: [不正な数値は上限にせず無視する]
// }
shogi::SearchLimits parse_go_limits(const std::vector<std::string>& tokens) {
    shogi::SearchLimits limits;
    for (std::size_t index = 1; index + 1 < tokens.size(); ++index) {
        if (tokens[index] != "movetime")
            continue;
        try {
            const long long milliseconds = std::stoll(tokens[index + 1]);
            if (milliseconds >= 0)
                limits.time_limit = std::chrono::milliseconds(milliseconds);
        } catch (const std::exception&) {
            // 数値でなければ時間上限は付けない。
        }
    }
    return limits;
}

} // namespace

int run_usi_loop(std::istream& in, std::ostream& out, shogi::Engine& engine) {
    shogi::Position current = shogi::Position::startpos();
    int status = 0;
    std::string line;
    while (std::getline(in, line)) {
        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.empty())
            continue;
        const std::string& command = tokens[0];
        if (command == "usi") {
            out << "id name " << engine.name() << "\n";
            out << "id author Tomiya\n";
            out << "usiok\n" << std::flush;
        } else if (command == "isready") {
            out << "readyok\n" << std::flush;
        } else if (command == "position") {
            if (!apply_position(tokens, current)) {
                // 不正な局面は読まず、そのまま次のコマンドを待つ。
                out << "info string invalid position\n" << std::flush;
                status = 1;
            }
        } else if (command == "go") {
            const shogi::SearchResult result = engine.search(current, parse_go_limits(tokens));
            if (result.action != shogi::EngineAction::Move) {
                out << "bestmove resign\n" << std::flush;
            } else {
                out << "info depth " << result.depth << " score cp " << result.score_cp << " nodes " << result.nodes
                    << " string " << result.info << "\n";
                out << "bestmove " << shogi::move_to_usi(result.best_move) << "\n" << std::flush;
            }
        } else if (command == "quit") {
            break;
        }
        // usinewgame・setoption・stop などは、この Engine では何もしない。
    }
    return status;
}

} // namespace kadoka::katai
