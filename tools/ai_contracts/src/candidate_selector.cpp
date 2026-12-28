#include "kadoka/ai_contracts/candidate_selector.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::ai_contracts {

// {"責務": "candidates: 全合法手を返す", "引数": {"position": "局面"}, "戻り値": "合法手"}
std::vector<shogi::Move> LegalMoveProvider::candidates(const shogi::Position& position) const {
    return shogi::generate_legal_moves(position);
}

// {"責務": "ScoredSelectorAdapter: 空を拒否して保持する", "引数": {"selector": "MoveSelector"}}
ScoredSelectorAdapter::ScoredSelectorAdapter(std::unique_ptr<move_selector::MoveSelector> selector)
    : selector_(std::move(selector)) {
    if (!selector_)
        throw std::invalid_argument("selector must not be null");
}

// {"責務": "name: 内側の方式名を返す", "戻り値": "方式名"}
std::string ScoredSelectorAdapter::name() const {
    return selector_->name();
}

// {
//   "責務": "select: 候補を上限まで評価して MoveSelector で選ぶ",
//   "処理": ["上限を検査する", "候補を順に評価する", "MoveSelector に渡す"],
//   "引数": {"position": "局面", "candidates": "候補の供給", "evaluation": "評価の供給", "limits": "上限"},
//   "戻り値": "選んだ手と評価回数"
// }
Selection ScoredSelectorAdapter::select(const shogi::Position& position, const CandidateProvider& candidates,
                                        EvaluationProvider& evaluation, std::mt19937_64& /*rng*/,
                                        const SelectionLimits& limits) {
    if (limits.max_evaluations && *limits.max_evaluations == 0)
        throw std::invalid_argument("max_evaluations must be positive");
    const auto moves = candidates.candidates(position);
    const std::size_t count = std::min(moves.size(), limits.max_evaluations.value_or(moves.size()));
    std::vector<move_selector::ScoredMove> scored;
    scored.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        scored.push_back({moves[i], evaluation.evaluate(position, moves[i])});
    return Selection{selector_->select(scored), count};
}

} // namespace kadoka::ai_contracts
