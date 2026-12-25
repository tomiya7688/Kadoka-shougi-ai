#include "kadoka/pure_ssstar/pure_ssstar_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::pure_ssstar {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Position;

/*
{
  "責務": { "status_name": "SSS*の終了理由を説明用の名前にする" },
  "引数": { "status": "終了理由" },
  "戻り値": { "名前": "説明用の英字の名前" },
  "処理": ["終了理由ごとに固定の名前を返す"],
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
std::string status_name(SsstarStatus status) {
    switch (status) {
    case SsstarStatus::Completed:
        return "completed";
    case SsstarStatus::NodeLimit:
        return "node_limit";
    case SsstarStatus::MemoryLimit:
        return "memory_limit";
    case SsstarStatus::DeadlineReached:
        return "time_limit";
    }
    return "unknown";
}

/*
{
  "責務": { "loss_value": "負けた側の視点に応じた詰み点（根視点）を返す" },
  "引数": {
    "loser": "負けた側",
    "root_side": "根の手番側",
    "mate": "詰み点（距離を含む正の値）"
  },
  "戻り値": { "値": "根側が負けたなら -mate、相手側が負けたなら +mate" },
  "処理": ["負けた側が根側なら負の値を返す"],
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
std::int32_t loss_value(Color loser, Color root_side, std::int32_t mate) {
    return loser == root_side ? -mate : mate;
}

} // namespace

ShogiSsstarTree::ShogiSsstarTree(std::span<const Position> history, const Position& root, unsigned max_depth,
                                 const alpha_beta::Evaluator& evaluator)
    : history_(history.begin(), history.end()), max_depth_(max_depth), evaluator_(evaluator) {
    if (max_depth == 0) {
        throw std::invalid_argument("pure_ssstar max_depth must be at least 1");
    }
    if (history.empty() || !shogi::detail::same_position(history.back(), root)) {
        throw std::invalid_argument("pure_ssstar history must end at the root position");
    }
    nodes_.push_back(Node{root, 0, std::nullopt, 0, false, std::nullopt});
}

NodeId ShogiSsstarTree::root() const {
    return 0;
}

bool ShogiSsstarTree::is_max(NodeId node) const {
    return nodes_.at(static_cast<std::size_t>(node)).depth % 2 == 0;
}

std::optional<std::int32_t> ShogiSsstarTree::leaf_value(NodeId node) {
    Node& entry = nodes_.at(static_cast<std::size_t>(node));
    if (!entry.known) {
        compute_leaf(node);
    }
    return nodes_[static_cast<std::size_t>(node)].leaf;
}

std::vector<NodeId> ShogiSsstarTree::children(NodeId node) {
    // push_back で節の配列が伸びても参照が壊れないように、局面を複写してから使う
    const Position position = nodes_.at(static_cast<std::size_t>(node)).position;
    const unsigned child_depth = nodes_[static_cast<std::size_t>(node)].depth + 1;
    std::vector<NodeId> ids;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        nodes_.push_back(Node{position.after_move(move), node, move, child_depth, false, std::nullopt});
        ids.push_back(static_cast<NodeId>(nodes_.size() - 1));
    }
    return ids;
}

std::optional<shogi::Move> ShogiSsstarTree::move_of(NodeId node) const {
    return nodes_.at(static_cast<std::size_t>(node)).move;
}

std::vector<Position> ShogiSsstarTree::path_history(NodeId node) const {
    std::vector<Position> path = history_;
    std::vector<NodeId> chain;
    for (NodeId current = node; current != 0; current = nodes_[static_cast<std::size_t>(current)].parent) {
        chain.push_back(current);
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        path.push_back(nodes_[static_cast<std::size_t>(*it)].position);
    }
    return path;
}

void ShogiSsstarTree::compute_leaf(NodeId node) {
    const std::size_t index = static_cast<std::size_t>(node);
    const Position position = nodes_[index].position;
    const unsigned depth = nodes_[index].depth;
    const Color root_side = nodes_[0].position.side_to_move();
    const auto mate = static_cast<std::int32_t>(alpha_beta::kMateScore - static_cast<int>(depth));

    std::optional<std::int32_t> leaf{};
    // 終局は Core の判定を優先する。負けが定まらない終局（手が無いが王手でない）は0とする
    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(position);
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        leaf = terminal.loser.has_value() ? loss_value(*terminal.loser, root_side, mate) : 0;
    } else if (depth >= 1) {
        // 千日手と連続王手の反則は、履歴と経路から Core で判定する
        const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(path_history(node));
        switch (repetition.status) {
        case shogi::RepetitionStatus::None:
            break;
        case shogi::RepetitionStatus::Draw:
            leaf = 0;
            break;
        case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
            leaf = loss_value(Color::Black, root_side, mate);
            break;
        case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
            leaf = loss_value(Color::White, root_side, mate);
            break;
        }
    }
    if (!leaf.has_value() && depth >= max_depth_) {
        // 深さ上限の葉は評価関数の値を手番側の視点から根視点へ直す
        const std::int32_t score = evaluator_.evaluate(position);
        leaf = position.side_to_move() == root_side ? score : -score;
    }
    nodes_[index].leaf = leaf;
    nodes_[index].known = true;
}

std::string PureSsstarEngine::name() const {
    return kEngineName;
}

bool PureSsstarEngine::history_aware() const {
    return true;
}

shogi::SearchResult PureSsstarEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    const std::vector<Position> history{position};
    const shogi::SearchRequest request{position, limits, shogi::SearchHistoryView{history}};
    return search(request);
}

shogi::SearchResult PureSsstarEngine::search(const shogi::SearchRequest& request) {
    const std::span<const Position> history = request.history.positions;
    if (history.empty()) {
        throw std::invalid_argument("pure_ssstar search request history must not be empty");
    }
    if (!shogi::detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("pure_ssstar search request history must end at the searched position");
    }
    const unsigned max_depth = request.limits.depth_limit.value_or(kDefaultDepth);
    if (max_depth == 0) {
        throw std::invalid_argument("pure_ssstar depth_limit must be at least 1");
    }
    const std::uint64_t node_limit = request.limits.node_limit.value_or(kEngineNodeLimit);
    if (node_limit == 0) {
        throw std::invalid_argument("pure_ssstar node_limit must be at least 1");
    }

    shogi::SearchResult result;
    const std::vector<Move> legal = shogi::generate_legal_moves(request.position);
    if (legal.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.info = "pure_ssstar: no legal moves";
        return result;
    }
    // 開始時に合法手を確保する。何も完了しなければこの手を返す
    result.best_move = legal.front();
    result.info = "pure_ssstar: fallback first legal move";

    std::optional<std::chrono::steady_clock::time_point> deadline{};
    if (request.limits.time_limit.has_value()) {
        deadline = std::chrono::steady_clock::now() + *request.limits.time_limit;
    }

    std::uint64_t remaining = node_limit;
    std::uint64_t total_nodes = 0;
    unsigned completed_depth = 0;
    std::string stop_reason = "depth_limit";
    // 深さ1から順に固定深さのSSS*を実行し、完了した深さの結果だけを採用する（反復深化）
    for (unsigned depth = 1; depth <= max_depth; ++depth) {
        if (remaining == 0) {
            stop_reason = "node_limit";
            break;
        }
        if (deadline.has_value() && std::chrono::steady_clock::now() >= *deadline) {
            stop_reason = "time_limit";
            break;
        }
        ShogiSsstarTree tree(history, request.position, depth, evaluator_);
        SsstarOptions options;
        options.node_limit = remaining;
        options.max_arena_nodes = kEngineMaxArenaNodes;
        options.deadline = deadline;
        const SsstarResult run = run_ssstar(tree, options);
        total_nodes += run.expansions;
        remaining -= std::min(remaining, run.expansions);
        if (run.status != SsstarStatus::Completed) {
            stop_reason = status_name(run.status);
            break;
        }
        if (!run.best_child.has_value()) {
            break;
        }
        const std::optional<Move> move = tree.move_of(*run.best_child);
        if (!move.has_value()) {
            break;
        }
        result.best_move = *move;
        result.score_cp = run.value;
        completed_depth = depth;
    }

    result.nodes = total_nodes;
    result.depth = completed_depth;
    result.info = "pure_ssstar depth=" + std::to_string(completed_depth) + " stop=" + stop_reason +
                  " nodes=" + std::to_string(total_nodes);
    return result;
}

best::Participant pure_ssstar_participant() {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = kEngineName;
    participant.layer = best::LayerType::raw;
    participant.model_id = "no_model";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"algorithm", "sss_star"},
        {"evaluator", "material"},
        {"max_depth", std::to_string(kDefaultDepth)},
        {"node_limit", std::to_string(kEngineNodeLimit)},
        {"max_arena_nodes", std::to_string(kEngineMaxArenaNodes)},
        {"iterative_deepening", "true"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"time_control", "limit_only"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::pure_ssstar
