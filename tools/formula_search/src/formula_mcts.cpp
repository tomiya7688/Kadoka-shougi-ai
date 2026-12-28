#include "kadoka/formula_search/formula_mcts.hpp"

#include "kadoka/formula_search/formula_spec.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::formula_search {
namespace {

/* {"責務": {"TreeNode": "探索木の1局面"},
    "フィールド": {"position": "局面", "moves": "合法手", "stats": "手ごとの統計（親の手番視点）", "children": "手ごとの子",
      "terminal": "終局なら手番視点の価値"}} */
struct TreeNode {
    shogi::Position position;
    std::vector<shogi::Move> moves;
    std::vector<tree_strategy::ChildStats> stats;
    std::vector<std::unique_ptr<TreeNode>> children;
    std::optional<double> terminal;
};

/* {"責務": {"piece_value": "駒の価値"}, "処理": ["駒種の表を引く"], "引数": {"type": "駒種"},
    "戻り値": {"value": "歩を1とした値。玉と空は0"}} */
double piece_value(const shogi::PieceType type) {
    // 駒種の列挙順の固定値
    static constexpr double values[] = {0, 1, 3, 4, 5, 6, 8, 10, 0, 6, 6, 6, 6, 10, 12};
    return values[static_cast<std::size_t>(type)];
}

/* {"責務": {"expand": "局面を展開し、終局・千日手でなければ評価して手の事前確率を設定する"},
    "処理": ["千日手と詰み・合法手なしを判定する", "合法手と事前確率を設定する"],
    "引数": {"node": "展開する節", "line": "履歴と探索経路（末尾がnodeの局面）", "evaluator": "評価器"},
    "戻り値": {"value": "nodeの手番視点の価値"},
    "副作用": {"node": "手・統計・終局値を設定する"},
    "エラー": {"std::runtime_error": "評価器が不正な値や個数を返した"}} */
double expand(TreeNode& node, const std::vector<shogi::Position>& line, const Evaluator& evaluator) {
    const auto repetition = shogi::adjudicate_repetition(line).status;
    if (repetition != shogi::RepetitionStatus::None) {
        double value = 0.0;
        if (repetition != shogi::RepetitionStatus::Draw) {
            const auto loser = repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck ? shogi::Color::Black
                                                                                               : shogi::Color::White;
            value = node.position.side_to_move() == loser ? -1.0 : 1.0;
        }
        node.terminal = value;
        return value;
    }
    if (shogi::adjudicate_terminal_position(node.position).status != shogi::TerminalPositionStatus::Ongoing) {
        node.terminal = -1.0;
        return -1.0;
    }
    node.moves = shogi::generate_legal_moves(node.position);
    const auto evaluation = evaluator.evaluate(node.position, node.moves);
    if (evaluation.priors.size() != node.moves.size() || !std::isfinite(evaluation.value))
        throw std::runtime_error("evaluator returned an invalid evaluation");
    node.stats.resize(node.moves.size());
    node.children.resize(node.moves.size());
    for (std::size_t i = 0; i < node.moves.size(); ++i)
        node.stats[i].prior = evaluation.priors[i];
    return std::clamp(evaluation.value, -1.0, 1.0);
}

} // namespace

MaterialPolicyEvaluator::MaterialPolicyEvaluator(const double capture_weight) : capture_weight_(capture_weight) {
    if (!std::isfinite(capture_weight) || capture_weight < 0.0)
        throw std::invalid_argument("capture weight must be finite and non-negative");
}

std::string MaterialPolicyEvaluator::name() const {
    return "material-" + std::to_string(capture_weight_) + "-v1";
}

Evaluation MaterialPolicyEvaluator::evaluate(const shogi::Position& position,
                                             const std::span<const shogi::Move> moves) const {
    const auto mover = position.side_to_move();
    double balance = 0.0;
    for (const auto& piece : position.board()) {
        if (!piece.empty())
            balance += (piece.color == mover ? 1.0 : -1.0) * piece_value(piece.type);
    }
    for (std::size_t i = 0; i < 7; ++i) {
        const double value = piece_value(static_cast<shogi::PieceType>(i + 1));
        const double black = static_cast<double>(position.hands().black[i]) * value;
        const double white = static_cast<double>(position.hands().white[i]) * value;
        balance += mover == shogi::Color::Black ? black - white : white - black;
    }
    Evaluation result;
    result.value = std::tanh(balance / 10.0);
    double total = 0.0;
    for (const auto& move : moves) {
        double weight = 1.0;
        if (!position.at(move.to).empty() || move.promote)
            weight += capture_weight_;
        result.priors.push_back(weight);
        total += weight;
    }
    for (auto& prior : result.priors)
        prior /= total;
    return result;
}

SearchStats search(const std::span<const shogi::Position> history, const tree_strategy::TreeSearchStrategy& strategy,
                   const Evaluator& evaluator, const Budget& budget) {
    if (history.empty() || budget.simulations == 0)
        throw std::invalid_argument("search needs a history and at least one simulation");
    const auto start = std::chrono::steady_clock::now();
    const auto* formula = dynamic_cast<const FormulaStrategy*>(&strategy);
    SearchStats result;
    TreeNode root{history.back(), {}, {}, {}, {}};
    std::vector<shogi::Position> line(history.begin(), history.end());
    // 根は千日手でも指し手が必要なため、現局面だけで展開する
    static_cast<void>(expand(root, {history.back()}, evaluator));
    result.nodes = 1;
    const std::uint32_t limit = std::min(budget.simulations, kMaxSimulations);
    while (!root.moves.empty() && result.simulations < limit) {
        if (budget.time_limit && result.simulations > 0 &&
            std::chrono::steady_clock::now() - start >= *budget.time_limit)
            break;
        line.resize(history.size());
        std::vector<std::pair<TreeNode*, std::size_t>> path;
        TreeNode* node = &root;
        double value = 0.0;
        while (true) {
            std::size_t index = 0;
            if (formula != nullptr) {
                const auto trace = formula->select_traced(node->stats);
                index = *trace.index;
                result.fallbacks += trace.fallback_used ? 1 : 0;
            } else {
                index = *strategy.select_child(node->stats);
            }
            ++result.selections;
            path.emplace_back(node, index);
            auto& child = node->children[index];
            const bool created = !child;
            if (created)
                child =
                    std::make_unique<TreeNode>(TreeNode{node->position.after_move(node->moves[index]), {}, {}, {}, {}});
            line.push_back(child->position);
            node = child.get();
            if (created) {
                value = expand(*node, line, evaluator);
                ++result.nodes;
                break;
            }
            if (node->terminal) {
                value = *node->terminal;
                break;
            }
        }
        result.max_depth = std::max(result.max_depth, static_cast<unsigned>(path.size()));
        // 手番が1手ごとに替わるので符号を反転しながら戻す
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            value = -value;
            tree_strategy::backup(it->first->stats[it->second], value);
        }
        ++result.simulations;
    }
    if (!root.moves.empty()) {
        std::size_t best = 0;
        std::size_t prior_top = 0;
        std::size_t unvisited = 0;
        std::optional<std::size_t> mate;
        for (std::size_t i = 0; i < root.moves.size(); ++i) {
            const auto& stats = root.stats[i];
            if (stats.visits > root.stats[best].visits ||
                (stats.visits == root.stats[best].visits && stats.mean_value() > root.stats[best].mean_value()))
                best = i;
            if (stats.prior > root.stats[prior_top].prior)
                prior_top = i;
            unvisited += stats.visits == 0 ? 1 : 0;
            if (!mate && shogi::adjudicate_terminal_position(root.position.after_move(root.moves[i])).status !=
                             shogi::TerminalPositionStatus::Ongoing)
                mate = i;
            if (stats.visits > 0 && result.simulations > 0) {
                const double p = static_cast<double>(stats.visits) / result.simulations;
                result.root_entropy -= p * std::log(p);
            }
        }
        const std::size_t chosen = mate.value_or(best);
        result.move = root.moves[chosen];
        result.value = mate ? 1.0 : root.stats[chosen].mean_value();
        result.unvisited_rate = static_cast<double>(unvisited) / static_cast<double>(root.moves.size());
        result.prior_top_rate =
            result.simulations > 0 ? static_cast<double>(root.stats[prior_top].visits) / result.simulations : 0.0;
    }
    result.elapsed_us = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
    return result;
}

FormulaEngine::FormulaEngine(std::shared_ptr<const tree_strategy::TreeSearchStrategy> strategy,
                             std::shared_ptr<const Evaluator> evaluator, const Budget default_budget)
    : strategy_(std::move(strategy)), evaluator_(std::move(evaluator)), default_budget_(default_budget) {
    if (!strategy_ || !evaluator_)
        throw std::invalid_argument("FormulaEngine needs a strategy and an evaluator");
}

std::string FormulaEngine::name() const {
    return "formula-mcts";
}

shogi::SearchResult FormulaEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const shogi::Position history[] = {position};
    return search(shogi::SearchRequest{position, limits, {history}});
}

bool FormulaEngine::history_aware() const {
    return true;
}

shogi::SearchResult FormulaEngine::search(const shogi::SearchRequest& request) {
    Budget budget = default_budget_;
    if (request.limits.node_limit)
        budget.simulations =
            static_cast<std::uint32_t>(std::clamp<std::uint64_t>(*request.limits.node_limit, 1, kMaxSimulations));
    if (request.limits.time_limit)
        budget.time_limit = request.limits.time_limit;
    const auto stats = formula_search::search(request.history.positions, *strategy_, *evaluator_, budget);
    shogi::SearchResult result;
    if (stats.move)
        result.best_move = *stats.move;
    else
        result.action = shogi::EngineAction::Resign;
    result.score_cp = static_cast<std::int32_t>(std::lround(stats.value * 1000.0));
    result.nodes = stats.nodes;
    result.depth = stats.max_depth;
    result.info = "fallbacks=" + std::to_string(stats.fallbacks);
    return result;
}

} // namespace kadoka::formula_search
