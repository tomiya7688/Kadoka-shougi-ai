#include "kadoka/tree/shogi_tree_game.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <span>
#include <stdexcept>

namespace kadoka::shogi::tree {
namespace {

/* {"責務": {"replay": "着手列を適用して局面の履歴を作る"}, "引数": {"sfen": "開始局面", "line": "着手列"}, "戻り値": ["開始局面を含む履歴"], "エラー": ["非合法手は std::invalid_argument"]} */
std::vector<Position> replay(const std::string& sfen, const Line& line) {
    std::vector<Position> history{sfen.empty() ? Position::startpos() : Position::from_sfen(sfen)};
    for (const auto& text : line) {
        bool applied = false;
        for (const auto& move : generate_legal_moves(history.back())) {
            if (move_to_usi(move) == text) {
                history.push_back(history.back().after_move(move));
                applied = true;
                break;
            }
        }
        if (!applied) {
            throw std::invalid_argument("illegal move: " + text);
        }
    }
    return history;
}

} /* namespace */

/* {"責務": {"ShogiTreeGame": "開始局面を保持する"}} */
ShogiTreeGame::ShogiTreeGame(std::string initial_sfen) : initial_sfen_(std::move(initial_sfen)) {}

/* {"責務": {"legal_moves": "USI表記の合法手を返す"}} */
std::vector<std::string> ShogiTreeGame::legal_moves(const Line& line) const {
    std::vector<std::string> moves;
    for (const auto& move : generate_legal_moves(replay(initial_sfen_, line).back())) {
        moves.push_back(move_to_usi(move));
    }
    return moves;
}

/* {"責務": {"outcome": "詰み・千日手を手番側の結果にする"}} */
std::optional<int> ShogiTreeGame::outcome(const Line& line) const {
    const std::vector<Position> history = replay(initial_sfen_, line);
    const Color mover = history.back().side_to_move();
    const TerminalPositionResult terminal = adjudicate_terminal_position(history.back());
    if (terminal.status != TerminalPositionStatus::Ongoing && terminal.loser.has_value()) {
        return *terminal.loser == mover ? -1 : 1;
    }
    switch (adjudicate_repetition(std::span<const Position>(history)).status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return mover == Color::Black ? -1 : 1;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return mover == Color::White ? -1 : 1;
    }
    return std::nullopt;
}

/* {"責務": {"position_key": "手数を除くSFENを返す"}} */
std::string ShogiTreeGame::position_key(const Line& line) const {
    const std::string sfen = replay(initial_sfen_, line).back().to_sfen();
    return sfen.substr(0, sfen.find_last_of(' '));
}

} /* namespace kadoka::shogi::tree */
