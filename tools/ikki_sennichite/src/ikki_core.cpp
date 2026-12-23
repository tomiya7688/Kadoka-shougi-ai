#include "kadoka/ikki/ikki_core.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <stdexcept>

namespace kadoka::ikki {

RepetitionOutcome map_repetition(shogi::RepetitionStatus status, shogi::Color mover) {
    switch (status) {
    case shogi::RepetitionStatus::None:
        return RepetitionOutcome::None;
    case shogi::RepetitionStatus::Draw:
        return RepetitionOutcome::Draw;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        return mover == shogi::Color::Black ? RepetitionOutcome::MoverLoses : RepetitionOutcome::MoverWins;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        return mover == shogi::Color::White ? RepetitionOutcome::MoverLoses : RepetitionOutcome::MoverWins;
    }
    throw std::invalid_argument("ikki: unknown repetition status");
}

IkkiDecision decide_fixed(const std::vector<shogi::Position>& history, const IkkiDecisionRequest& request) {
    if (history.empty()) {
        throw std::invalid_argument("ikki: history must not be empty");
    }
    if (!request.estimate) {
        throw std::invalid_argument("ikki: estimate must not be empty");
    }
    validate_config(request.config);

    const shogi::Position& position = history.back();
    IkkiDecision decision;
    decision.version = request.version;

    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(position);
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        decision.stop_reason = IkkiStopReason::Terminal;
        return decision;
    }

    const shogi::Color mover = position.side_to_move();
    decision.objective = objective_for_side(mover == shogi::Color::Black);

    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        decision.stop_reason = IkkiStopReason::NoCandidates;
        return decision;
    }

    // 各合法手の子局面を履歴に足し、Core の千日手判定で状態を決める（#356 2 節）
    std::vector<IkkiCandidate> candidates;
    candidates.reserve(legal.size());
    for (const shogi::Move& move : legal) {
        const shogi::Position child = position.after_move(move);
        std::vector<shogi::Position> line = history;
        line.push_back(child);

        IkkiCandidate candidate;
        candidate.move = shogi::move_to_usi(move);
        candidate.repetition = map_repetition(shogi::adjudicate_repetition(line).status, mover);
        if (candidate.repetition == RepetitionOutcome::None) {
            const WinLossEstimate estimate = request.estimate(child, mover);
            candidate.win = estimate.win;
            candidate.loss = estimate.loss;
        }
        decision.trace.push_back(IkkiTraceEntry{candidate.move, candidate.repetition,
                                                ikki_utility(decision.objective, candidate, request.config)});
        candidates.push_back(std::move(candidate));
    }

    const IkkiChoice choice = choose_ikki_move(decision.objective, request.mode, candidates, request.config);
    if (!choice.index.has_value()) {
        decision.stop_reason = IkkiStopReason::NoCandidates;
        return decision;
    }
    decision.move = legal[*choice.index];
    decision.stop_reason = IkkiStopReason::Completed;
    return decision;
}

} // namespace kadoka::ikki
