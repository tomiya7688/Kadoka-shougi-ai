#include "kadoka/mine_fox/package_adapter.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <istream>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "choose_legal_move": "Engine に局面を渡し、合法手を受け取る" },
  "引数": { "engine": "コン", "position": "対象局面" },
  "戻り値": { "move": "選んだ合法手。終局または合法手なしなら空" },
  "副作用": { "engine": "乱数列と trace が進む" },
  "補足": ["終局では Engine が既定値の Move を返すため、合法手との一致で判定する"]
}
*/
std::optional<SearchResult> choose_legal_move(FoxEngine& engine, const Position& position) {
    if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
        return std::nullopt;
    }
    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        return std::nullopt;
    }
    SearchResult result = engine.search(position, SearchLimits{});
    const std::string chosen = move_to_usi(result.best_move);
    if (std::none_of(legal.begin(), legal.end(), [&](const Move& move) { return move_to_usi(move) == chosen; })) {
        throw std::logic_error("fox engine returned an illegal move");
    }
    return result;
}

/*
{
  "責務": { "write_move": "着手をプロトコルの move 行として書く" },
  "引数": { "output": "出力先", "move": "合法手" },
  "副作用": { "output": "move normal または move drop の1行を書く" }
}
*/
void write_move(std::ostream& output, const Move& move) {
    const int to_file = move.to.file;
    const int to_rank = move.to.rank;
    if (move.from) {
        output << "move normal " << static_cast<int>(move.from->file) << ' ' << static_cast<int>(move.from->rank) << ' '
               << to_file << ' ' << to_rank << ' ' << (move.promote ? 1 : 0) << '\n';
        return;
    }
    // USI の打ち駒表記（例: P*5e）の先頭1文字が、プロトコルの駒コードと同じ。
    output << "move drop " << move_to_usi(move).substr(0, 1) << ' ' << to_file << ' ' << to_rank << '\n';
}

/*
{
  "責務": { "read_line": "改行コードの差を除いて1行読む" },
  "引数": { "input": "入力", "line": "読んだ行" },
  "戻り値": { "read": "読めたら true" }
}
*/
bool read_line(std::istream& input, std::string& line) {
    if (!std::getline(input, line)) {
        return false;
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return true;
}

} // namespace

/*
{
  "責務": { "decide_player_action": "Player API の観測に対して行動を返す" },
  "引数": { "engine": "コン", "observation": "観測" },
  "戻り値": { "action": "着手または投了" }
}
*/
runtime::PlayerAction decide_player_action(FoxEngine& engine, const runtime::PlayerObservation& observation) {
    const std::optional<SearchResult> chosen = choose_legal_move(engine, Position::from_sfen(observation.sfen));
    return chosen ? runtime::PlayerAction::move_action(chosen->best_move) : runtime::PlayerAction::resign_action();
}

/*
{
  "責務": { "serve_package": "行単位の対局プロトコルに応答する" },
  "引数": { "input": "入力", "output": "出力", "engine": "コン", "include_trace": "trace を info に入れるか" },
  "エラー": { "std::invalid_argument": "要求が不正" }
}
*/
void serve_package(std::istream& input, std::ostream& output, FoxEngine& engine, bool include_trace) {
    const std::string request_prefix = "request ";
    const std::string sfen_prefix = "sfen ";
    std::string line;
    while (read_line(input, line)) {
        if (line.rfind(request_prefix, 0) != 0) {
            throw std::invalid_argument("expected a request line");
        }
        const std::string request_id = line.substr(request_prefix.size());
        std::optional<std::string> sfen;
        bool impasse_offer = false;
        bool ended = false;
        while (!ended && read_line(input, line)) {
            if (line == "end") {
                ended = true;
            } else if (line == "interaction mutual_impasse_offer") {
                impasse_offer = true;
            } else if (line.rfind(sfen_prefix, 0) == 0) {
                sfen = line.substr(sfen_prefix.size());
            }
        }
        if (!ended || !sfen) {
            throw std::invalid_argument("incomplete request");
        }
        if (impasse_offer) {
            output << "result " << request_id << "\nagreement decline\nend\n" << std::flush;
            continue;
        }
        const std::optional<SearchResult> chosen = choose_legal_move(engine, Position::from_sfen(*sfen));
        output << "result " << request_id << '\n';
        if (chosen) {
            write_move(output, chosen->best_move);
            output << "score_cp " << chosen->score_cp << '\n';
            output << "nodes " << chosen->nodes << '\n';
            output << "depth " << chosen->depth << '\n';
            output << "info " << (include_trace ? trace_to_json(engine.last_trace()) : chosen->info) << '\n';
        } else {
            output << "action resign\n";
        }
        output << "end\n" << std::flush;
    }
}

} // namespace kadoka::shogi::mine_fox
