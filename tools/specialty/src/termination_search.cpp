#include "kadoka/specialty/termination_search.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace kadoka::specialty {
namespace {

/* {
  "責務": "NodeFacts: 部分木の終局確率を表す",
  "フィールド": {"within": "添字 k は k 手以内に終局する確率", "distribution": "深さ内の終局種別の確率"}
} */
struct NodeFacts {
    std::vector<double> within{};
    TerminalDistribution distribution{};
};

/* {
  "責務": "Walker: 深さを固定した全幅の探索を1段行う",
  "フィールド": {
    "history": "開始局面から訪問中の節点までの列",
    "perspective": "視点の色",
    "budget": "残りの節点予算",
    "result": "集計先",
    "depth_sum": "終局節点の手数の合計",
    "exhausted": "予算が尽きたか"
  }
} */
struct Walker {
    std::vector<shogi::Position> history;
    shogi::Color perspective{shogi::Color::Black};
    std::uint64_t budget{0};
    TerminationSearchResult result{};
    double depth_sum{0.0};
    bool exhausted{false};

    /* {
      "責務": "walk: 節点を訪問し、部分木の終局確率を返す",
      "引数": ["depth: 対象局面からの手数", "limit: この段の最大手数"],
      "戻り値": "添字 0..limit-depth の終局確率と種別",
      "副作用": "result・budget を更新する。予算切れは exhausted を立てる"
    } */
    NodeFacts walk(std::uint32_t depth, std::uint32_t limit) {
        NodeFacts facts;
        facts.within.assign(limit - depth + 1, 0.0);
        if (budget == 0) {
            exhausted = true;
            return facts;
        }
        --budget;
        ++result.evidence.searched_nodes;

        const shogi::Position position = history.back();
        const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
        const shogi::Color side = position.side_to_move();
        TerminalReason reason = TerminalReason::Ongoing;
        double TerminalDistribution::*kind = &TerminalDistribution::other;
        if (moves.empty()) {
            const bool mated = shogi::is_in_check(position, side);
            reason = mated ? TerminalReason::Checkmate : TerminalReason::NoLegalMoves;
            if (mated)
                kind = side == perspective ? &TerminalDistribution::loss : &TerminalDistribution::win;
        } else {
            const shogi::RepetitionStatus repetition = shogi::adjudicate_repetition(history).status;
            if (repetition != shogi::RepetitionStatus::None) {
                reason = TerminalReason::Repetition;
                if (repetition == shogi::RepetitionStatus::Draw) {
                    kind = &TerminalDistribution::draw;
                } else {
                    const shogi::Color loser = repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck
                                                   ? shogi::Color::Black
                                                   : shogi::Color::White;
                    kind = loser == perspective ? &TerminalDistribution::loss : &TerminalDistribution::win;
                }
            }
        }

        if (depth == 0) {
            result.reason = reason;
            result.evidence.legal_replies =
                reason == TerminalReason::Ongoing ? static_cast<std::uint32_t>(moves.size()) : 0U;
        }
        if (reason != TerminalReason::Ongoing) {
            ++result.evidence.terminal_nodes;
            depth_sum += depth;
            if (!result.min_terminal_depth || depth < *result.min_terminal_depth)
                result.min_terminal_depth = depth;
            if (depth == 1 && kind == &TerminalDistribution::loss)
                result.loss_next_ply = true;
            std::fill(facts.within.begin(), facts.within.end(), 1.0);
            facts.distribution.*kind = 1.0;
            return facts;
        }

        if (depth == 0) {
            /* 王手か駒取りを強制性のある応手と数える（深さ0でも数えられる） */
            for (const shogi::Move& move : moves) {
                const bool capture = !move.is_drop() && !position.at(move.to).empty();
                const shogi::Position next = position.after_move(move);
                if (capture || shogi::is_in_check(next, next.side_to_move()))
                    ++result.evidence.forcing_replies;
            }
        }
        if (depth == limit)
            return facts;

        const double share = 1.0 / static_cast<double>(moves.size());
        for (const shogi::Move& move : moves) {
            history.push_back(position.after_move(move));
            const NodeFacts child = walk(depth + 1, limit);
            history.pop_back();
            if (exhausted)
                return facts;
            for (std::size_t k = 0; k < child.within.size(); ++k)
                facts.within[k + 1] += share * child.within[k];
            facts.distribution.win += share * child.distribution.win;
            facts.distribution.loss += share * child.distribution.loss;
            facts.distribution.draw += share * child.distribution.draw;
            facts.distribution.other += share * child.distribution.other;
        }
        return facts;
    }
};

/* {
  "責務": "piece_value: 駒割りの値（センチポーン）を返す。一般的な将棋の駒価値の目安",
  "引数": ["type: 駒種"],
  "戻り値": "駒の値（玉と空は0）"
} */
int piece_value(shogi::PieceType type) {
    constexpr std::array<int, 15> values{0, 100, 300, 350, 500, 550, 800, 1000, 0, 600, 550, 550, 550, 1000, 1200};
    return values[static_cast<std::size_t>(type)];
}

} /* namespace */

/* {"責務": "search_termination: 反復深化で終局の事実を集める（仕様は宣言を参照）"} */
TerminationSearchResult search_termination(std::span<const shogi::Position> history, shogi::Color perspective,
                                           const TerminationSearchConfig& config) {
    if (history.empty())
        throw std::invalid_argument("termination search history must not be empty");
    if (config.node_budget == 0)
        throw std::invalid_argument("termination node_budget must be at least 1");

    TerminationSearchResult best;
    std::uint64_t remaining = config.node_budget;
    for (std::uint32_t limit = 0; limit <= config.depth; ++limit) {
        Walker walker{
            std::vector<shogi::Position>(history.begin(), history.end()), perspective, remaining, {}, 0.0, false};
        const NodeFacts facts = walker.walk(0, limit);
        if (walker.exhausted) {
            best.truncated = true;
            break;
        }
        remaining = walker.budget;
        best = std::move(walker.result);
        best.explored_depth = limit;
        best.terminal_within = facts.within;
        best.distribution = facts.distribution;
        if (best.evidence.terminal_nodes > 0)
            best.evidence.mean_terminal_depth_ply =
                walker.depth_sum / static_cast<double>(best.evidence.terminal_nodes);
        if (best.reason != TerminalReason::Ongoing) {
            best.explored_depth = config.depth;
            best.terminal_within.assign(static_cast<std::size_t>(config.depth) + 1, 1.0);
            break;
        }
    }
    return best;
}

/* {"責務": "horizon_probability: 読んだ範囲だけの終局確率を返す（仕様は宣言を参照）"} */
std::optional<double> horizon_probability(const TerminationSearchResult& result, std::uint32_t horizon) {
    if (result.terminal_within.empty())
        return std::nullopt;
    if (horizon < result.terminal_within.size())
        return result.terminal_within[horizon];
    if (result.terminal_within.back() >= 1.0 - 1e-12)
        return 1.0;
    return std::nullopt;
}

/* {"責務": "material_outcome: 駒割りの差を返す（仕様は宣言を参照）"} */
int material_outcome(std::span<const shogi::Position> history, shogi::Color mover) {
    if (history.empty())
        throw std::invalid_argument("material_outcome history must not be empty");
    const shogi::Position& position = history.back();
    int black = 0;
    for (const shogi::Piece& piece : position.board()) {
        if (!piece.empty())
            black += (piece.color == shogi::Color::Black ? 1 : -1) * piece_value(piece.type);
    }
    for (std::size_t i = 0; i < position.hands().black.size(); ++i) {
        const int value = piece_value(static_cast<shogi::PieceType>(i + 1));
        black += value * (static_cast<int>(position.hands().black[i]) - static_cast<int>(position.hands().white[i]));
    }
    return mover == shogi::Color::Black ? black : -black;
}

/* {"責務": "decide_termination_move: 候補を分析して選ぶ（仕様は宣言を参照）"} */
TerminationDecision decide_termination_move(std::span<const shogi::Position> history, TerminationPreset preset,
                                            const TerminationConfig& config, const TerminationSearchConfig& search,
                                            const OutcomeEvaluator& evaluator) {
    if (history.empty())
        throw std::invalid_argument("termination decision history must not be empty");
    if (search.depth > config.horizon_ply)
        throw std::invalid_argument("termination search depth must not exceed horizon_ply");
    const TerminationAnalyzer analyzer(config);
    const shogi::Position current = history.back();
    const shogi::Color mover = current.side_to_move();

    TerminationDecision decision;
    decision.preset = preset;
    const TerminationSearchResult root = search_termination(history, mover, search);
    decision.before = analyzer.analyze(root.evidence);
    if (root.reason != TerminalReason::Ongoing)
        return decision;

    std::vector<shogi::Position> line(history.begin(), history.end());
    for (const shogi::Move& move : shogi::generate_legal_moves(current)) {
        line.push_back(current.after_move(move));
        TerminationChoice choice;
        choice.move = move;
        choice.search = search_termination(line, mover, search);
        choice.analysis = analyzer.analyze(choice.search.evidence);
        choice.progress = choice.analysis.endability - decision.before.endability;
        if (choice.search.reason != TerminalReason::Ongoing) {
            const TerminalDistribution& d = choice.search.distribution;
            choice.base_score_cp = d.win > 0.0 ? kTerminalOutcomeCp : d.loss > 0.0 ? -kTerminalOutcomeCp : 0;
        } else if (choice.search.loss_next_ply) {
            choice.base_score_cp = -kTerminalOutcomeCp;
        } else {
            choice.base_score_cp = evaluator ? evaluator(line, mover) : material_outcome(line, mover);
        }
        decision.candidates.push_back(std::move(choice));
        line.pop_back();
    }
    if (decision.candidates.empty())
        return decision;

    const bool uses_outcome = preset_weights(preset).outcome_weight > 0.0;
    std::vector<std::size_t> order(decision.candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const TerminationChoice& x = decision.candidates[a];
        const TerminationChoice& y = decision.candidates[b];
        if (uses_outcome && x.base_score_cp != y.base_score_cp)
            return x.base_score_cp > y.base_score_cp;
        return x.analysis.endability > y.analysis.endability;
    });

    std::vector<TerminationCandidate> inputs;
    inputs.reserve(order.size());
    for (const std::size_t index : order)
        inputs.push_back(TerminationCandidate{decision.candidates[index].base_score_cp,
                                              decision.candidates[index].analysis.urgency});
    decision.selected = order[select_termination_candidate(inputs, preset, config)];
    return decision;
}

} /* namespace kadoka::specialty */
