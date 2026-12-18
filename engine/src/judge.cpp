#include "kadoka/judge.hpp"

#include "kadoka/impasse.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <stdexcept>

namespace kadoka::shogi {

namespace {

// { "責務": "FNV-1a 64bitの1バイトを混ぜる", "引数": { "hash": "現在値", "byte": "混ぜる値" }, "戻り値": "更新後の値" }
std::uint64_t mix(std::uint64_t hash, std::uint8_t byte) {
    return (hash ^ byte) * 1099511628211ULL;
}

// { "責務": "二つの着手が同じか比較する", "引数": { "a": "着手", "b": "着手" }, "戻り値": "同じならtrue" }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// { "責務": "勝者を指定した結果を作る", "引数": { "status": "分類", "winner": "勝者" }, "戻り値": "JudgeResult" }
JudgeResult win_result(JudgeStatus status, Color winner) {
    return JudgeResult{status, winner, opposite(winner)};
}

} // namespace

std::uint64_t position_id(const Position& position) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const Piece& piece : position.board()) {
        hash = mix(hash, static_cast<std::uint8_t>(piece.type));
        hash = mix(hash, static_cast<std::uint8_t>(piece.color));
    }
    for (const auto count : position.hands().black) hash = mix(hash, count);
    hash = mix(hash, 0xFF);
    for (const auto count : position.hands().white) hash = mix(hash, count);
    return mix(hash, static_cast<std::uint8_t>(position.side_to_move()));
}

std::string position_key(const Position& position) {
    std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

bool is_legal_move(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) return true;
    }
    return false;
}

UndoRecord apply_legal_move(Position& position, const Move& move) {
    if (!is_legal_move(position, move)) throw std::invalid_argument("illegal move");
    UndoRecord record{position, move};
    position = position.after_move(move);
    return record;
}

void unmake_move(Position& position, const UndoRecord& record) {
    position = record.before;
}

JudgeResult judge_history(const std::vector<Position>& history) {
    if (history.empty()) throw std::invalid_argument("history must not be empty");
    const TerminalPositionResult terminal = adjudicate_terminal_position(history.back());
    if (terminal.status == TerminalPositionStatus::Checkmate) {
        return JudgeResult{JudgeStatus::Checkmate, terminal.winner, terminal.loser};
    }
    if (terminal.status == TerminalPositionStatus::NoLegalMoves) {
        return JudgeResult{JudgeStatus::NoLegalMoves, terminal.winner, terminal.loser};
    }
    const RepetitionResult repetition = adjudicate_repetition(history);
    if (repetition.status == RepetitionStatus::Draw) return JudgeResult{JudgeStatus::RepetitionDraw};
    if (repetition.status == RepetitionStatus::BlackLosesPerpetualCheck) {
        return win_result(JudgeStatus::PerpetualCheckLoss, Color::White);
    }
    if (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck) {
        return win_result(JudgeStatus::PerpetualCheckLoss, Color::Black);
    }
    if (adjudicate_500_move_impasse(history) == Move500ImpasseStatus::Replay) {
        return JudgeResult{JudgeStatus::ImpasseReplay};
    }
    return JudgeResult{};
}

GameJudge::GameJudge() : history_{Position::startpos()} {}

GameJudge::GameJudge(const Position& start) : history_{start} {}

std::vector<Move> GameJudge::legal_moves() const {
    return generate_legal_moves(current());
}

void GameJudge::apply(const Move& move) {
    if (judge().status != JudgeStatus::Ongoing) throw std::invalid_argument("game is already finished");
    Position next = current();
    undo_.push_back(apply_legal_move(next, move));
    history_.push_back(next);
}

bool GameJudge::unmake() {
    if (undo_.empty()) return false;
    Position restored = history_.back();
    unmake_move(restored, undo_.back());
    undo_.pop_back();
    history_.pop_back();
    forced_.reset();
    return true;
}

void GameJudge::resign(Color color) {
    forced_ = win_result(JudgeStatus::Resignation, opposite(color));
}

void GameJudge::declare_entering_king(Color declarer) {
    const EnteringKingDeclarationResult result = adjudicate_entering_king_declaration(current(), declarer);
    if (result.verdict == EnteringKingDeclarationVerdict::Win) {
        forced_ = win_result(JudgeStatus::DeclarationWin, declarer);
    } else if (result.verdict == EnteringKingDeclarationVerdict::Replay) {
        forced_ = JudgeResult{JudgeStatus::ImpasseReplay};
    } else {
        forced_ = win_result(JudgeStatus::DeclarationLoss, opposite(declarer));
    }
}

JudgeResult GameJudge::judge() const {
    if (forced_) return *forced_;
    return judge_history(history_);
}

} // namespace kadoka::shogi
