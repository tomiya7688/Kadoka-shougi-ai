#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/sage_meta/expert.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <memory>
#include <random>
#include <stdexcept>

namespace kadoka::sage_meta {

using shogi::Move;
using shogi::Position;

namespace {

/* {"責務": {"elapsed_ms": "開始からの経過ミリ秒"}, "引数": {"start": "開始時刻"}, "戻り値": ["ミリ秒"]} */
std::uint64_t elapsed_ms(std::chrono::steady_clock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

/* {"責務": {"root_candidates": "合法手を求め、budget の指定があれば絞る"}, "引数": {"position": "局面", "budget": "上限"}, "戻り値": ["根の手"]} */
std::vector<Move> root_candidates(const Position& position, const Budget& budget) {
    auto moves = shogi::generate_legal_moves(position);
    if (!budget.root_moves.empty()) {
        std::erase_if(moves, [&](const Move& move) {
            return std::none_of(budget.root_moves.begin(), budget.root_moves.end(),
                                [&](const Move& wanted) { return same_move(wanted, move); });
        });
    }
    return moves;
}

/* {"責務": {"MateContext": "詰み探索の残りノードと中断"}, "フィールド": {"nodes": "使用数", "limit": "上限", "cancel": "中断"}} */
struct MateContext {
    std::uint64_t nodes = 0;
    std::uint64_t limit = 0;
    const CancelToken* cancel = nullptr;
};

/*
{"責務": {"mate_after_attack": "攻め手を指した局面で、受けの全応手が詰むかを調べる"},
 "引数": {"position": "受け方の手番の局面", "plies": "残り手数", "context": "上限", "line": "成功時に手順を格納"},
 "戻り値": ["詰みを示せたら true。上限や中断は false（詰みなしとは扱わない）"]}
*/
bool mate_after_attack(const Position& position, unsigned plies, MateContext& context, std::vector<Move>& line);

/* {"責務": {"find_mate": "攻め方の王手から詰みを探す"}, "引数": {"position": "攻め方の局面", "plies": "残り手数", "context": "上限", "line": "手順"}, "戻り値": ["詰みがあれば true"]} */
bool find_mate(const Position& position, unsigned plies, MateContext& context, std::vector<Move>& line) {
    if (plies == 0)
        return false;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        if (++context.nodes > context.limit || context.cancel->expired())
            return false;
        const Position next = position.after_move(move);
        if (!shogi::is_in_check(next, next.side_to_move()))
            continue;
        std::vector<Move> rest;
        if (mate_after_attack(next, plies - 1, context, rest)) {
            line.assign(1, move);
            line.insert(line.end(), rest.begin(), rest.end());
            return true;
        }
    }
    return false;
}

bool mate_after_attack(const Position& position, unsigned plies, MateContext& context, std::vector<Move>& line) {
    const auto replies = shogi::generate_legal_moves(position);
    if (replies.empty())
        return shogi::is_in_check(position, position.side_to_move());
    if (plies < 2)
        return false;
    for (const Move& reply : replies) {
        std::vector<Move> rest;
        if (!find_mate(position.after_move(reply), plies - 1, context, rest))
            return false;
        // 最も長い受けを手順として残す
        if (rest.size() + 1 > line.size()) {
            line.assign(1, reply);
            line.insert(line.end(), rest.begin(), rest.end());
        }
    }
    return true;
}

/* {"責務": {"Node": "UCT の木の節"}, "フィールド": {"position": "局面", "moves": "合法手", "children": "展開済みの子", "stats": "手を指した側から見た統計"}} */
struct Node {
    Position position;
    std::vector<Move> moves;
    std::vector<std::unique_ptr<Node>> children;
    std::vector<tree_strategy::ChildStats> stats;

    /* {"責務": {"Node": "局面の合法手を展開する"}, "引数": {"p": "局面"}} */
    explicit Node(Position p)
        : position(std::move(p)), moves(shogi::generate_legal_moves(position)), children(moves.size()),
          stats(moves.size()) {}
};

} // namespace

bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

std::vector<std::string> validate_manifest(const ExpertManifest& manifest) {
    std::vector<std::string> issues;
    for (const auto& [name, value] :
         {std::pair{"id", &manifest.id}, std::pair{"version", &manifest.version}, std::pair{"family", &manifest.family},
          std::pair{"capability", &manifest.capability}, std::pair{"provenance", &manifest.provenance},
          std::pair{"license", &manifest.license}, std::pair{"device", &manifest.device},
          std::pair{"supported_rules", &manifest.supported_rules}, std::pair{"input_scale", &manifest.input_scale}}) {
        if (value->empty())
            issues.push_back(std::string(name) + " is empty");
    }
    if (manifest.typical_ms == 0 || manifest.memory_mb == 0)
        issues.emplace_back("cost profile must be positive");
    return issues;
}

CancelToken::CancelToken(Clock clock, std::optional<std::chrono::milliseconds> budget,
                         const std::atomic<bool>* external)
    : clock_(clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); })), external_(external) {
    if (budget)
        deadline_ = clock_() + *budget;
}

void CancelToken::cancel() noexcept {
    cancelled_ = true;
}

bool CancelToken::expired() const {
    return cancelled_ || (external_ && *external_) || (deadline_ && clock_() >= *deadline_);
}

std::optional<std::chrono::milliseconds> CancelToken::remaining() const {
    if (cancelled_ || (external_ && *external_))
        return std::chrono::milliseconds(0);
    if (!deadline_)
        return std::nullopt;
    return std::max(std::chrono::milliseconds(0),
                    std::chrono::duration_cast<std::chrono::milliseconds>(*deadline_ - clock_()));
}

AlphaBetaExpert::AlphaBetaExpert(const alpha_beta::Evaluator& evaluator, std::string id)
    : manifest_{std::move(id), "1", "alpha_beta", "search", ScoreType::centipawn, false,
                true,          50,  16,           "cpu",    "tools/alpha_beta",   "repository"},
      evaluator_(evaluator) {}

const ExpertManifest& AlphaBetaExpert::manifest() const {
    return manifest_;
}

std::vector<RootEvidence> AlphaBetaExpert::analyze(const shogi::SearchRequest& request, const Budget& budget,
                                                   const CancelToken& cancel) {
    const auto start = std::chrono::steady_clock::now();
    const Position& root = request.position;
    const auto moves = root_candidates(root, budget);
    const alpha_beta::AlphaBetaSearch search(evaluator_);
    std::vector<RootEvidence> completed;
    std::uint64_t used = 0;
    for (unsigned depth = 1; depth <= budget.max_depth; ++depth) {
        std::vector<RootEvidence> current;
        for (const Move& move : moves) {
            if (cancel.expired() || used >= budget.nodes)
                return completed;
            const Position child = root.after_move(move);
            RootEvidence evidence;
            if (depth == 1) {
                ++used;
                evidence.score =
                    shogi::generate_legal_moves(child).empty() ? alpha_beta::kMateScore : -evaluator_.evaluate(child);
                evidence.pv = {move};
            } else {
                alpha_beta::SearchOptions options;
                options.max_depth = static_cast<int>(depth - 1);
                options.node_limit = static_cast<std::int64_t>(budget.nodes - used);
                if (const auto left = cancel.remaining())
                    options.time_limit_ms = std::max<std::int64_t>(1, left->count());
                const auto result = search.search(child, options);
                used += result.nodes;
                if (result.best_move && result.depth_reached < options.max_depth)
                    return completed;
                evidence.score = -result.score;
                evidence.pv = {move};
                if (result.best_move)
                    evidence.pv.push_back(*result.best_move);
            }
            evidence.move = move;
            evidence.perspective = root.side_to_move();
            evidence.depth = depth;
            evidence.nodes = used;
            evidence.time_ms = elapsed_ms(start);
            evidence.uncertainty = 1.0 / (1.0 + depth);
            evidence.expert_id = manifest_.id;
            evidence.version = manifest_.version;
            evidence.family = manifest_.family;
            current.push_back(std::move(evidence));
        }
        completed = std::move(current);
    }
    return completed;
}

MctsExpert::MctsExpert(std::uint64_t seed, unsigned rollout_plies)
    : manifest_{"mcts",
                "1",
                "mcts",
                "search",
                ScoreType::monte_carlo_value,
                true,
                true,
                80,
                64,
                "cpu",
                "tools/sage_meta",
                "repository"},
      seed_(seed), rollout_plies_(rollout_plies) {}

const ExpertManifest& MctsExpert::manifest() const {
    return manifest_;
}

std::vector<RootEvidence> MctsExpert::analyze(const shogi::SearchRequest& request, const Budget& budget,
                                              const CancelToken& cancel) {
    const auto start = std::chrono::steady_clock::now();
    Node root(request.position);
    if (!budget.root_moves.empty()) {
        root.moves = root_candidates(request.position, budget);
        root.children.clear();
        root.children.resize(root.moves.size());
        root.stats.assign(root.moves.size(), {});
    }
    // 打ち切り時の駒価値を [-1,1] へ写す尺度（仮の値、#443）
    constexpr double kLeafScaleCp = 1000.0;
    const alpha_beta::MaterialEvaluator material;
    const tree_strategy::UctStrategy uct(1.4);
    std::mt19937_64 rng(seed_);
    std::vector<Position> history(request.history.positions.begin(), request.history.positions.end());
    if (history.empty())
        history.push_back(request.position);
    const std::size_t base = history.size();
    for (std::uint64_t trial = 0; trial < budget.nodes && !cancel.expired(); ++trial) {
        history.resize(base);
        Node* node = &root;
        std::vector<tree_strategy::ChildStats*> path;
        double value = 0.0; // 現在の history 末尾の手番から見た値
        bool decided = false;
        while (!node->moves.empty()) {
            const std::size_t index = *uct.select_child(node->stats);
            path.push_back(&node->stats[index]);
            const bool fresh = !node->children[index];
            if (fresh)
                node->children[index] = std::make_unique<Node>(node->position.after_move(node->moves[index]));
            node = node->children[index].get();
            history.push_back(node->position);
            const auto repetition = shogi::adjudicate_repetition(history).status;
            if (repetition != shogi::RepetitionStatus::None) {
                if (repetition != shogi::RepetitionStatus::Draw) {
                    const bool black_loses = repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
                    value = black_loses == (node->position.side_to_move() == shogi::Color::Black) ? -1.0 : 1.0;
                }
                decided = true;
                break;
            }
            if (fresh)
                break;
        }
        if (!decided) {
            Position position = node->position;
            double sign = 1.0;
            for (unsigned ply = 0;; ++ply) {
                const auto moves = shogi::generate_legal_moves(position);
                if (moves.empty()) {
                    value = -sign;
                    break;
                }
                if (ply >= rollout_plies_) {
                    value = sign * std::clamp(material.evaluate(position) / kLeafScaleCp, -1.0, 1.0);
                    break;
                }
                position = position.after_move(moves[rng() % moves.size()]);
                sign = -sign;
            }
        }
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            value = -value;
            tree_strategy::backup(**it, value);
        }
    }
    std::vector<RootEvidence> result;
    for (std::size_t index = 0; index < root.moves.size(); ++index) {
        const auto& stats = root.stats[index];
        if (stats.visits == 0)
            continue;
        RootEvidence evidence;
        evidence.move = root.moves[index];
        evidence.pv = {evidence.move};
        evidence.score = stats.mean_value();
        evidence.score_type = ScoreType::monte_carlo_value;
        evidence.perspective = request.position.side_to_move();
        evidence.nodes = stats.visits;
        evidence.time_ms = elapsed_ms(start);
        evidence.uncertainty = 1.0 / (1.0 + stats.visits / 4.0);
        evidence.expert_id = manifest_.id;
        evidence.version = manifest_.version;
        evidence.family = manifest_.family;
        result.push_back(std::move(evidence));
    }
    return result;
}

MateSolverExpert::MateSolverExpert(unsigned max_plies)
    : manifest_{"mate_solver",
                "1",
                "mate_solver",
                "proof",
                ScoreType::proven_win,
                false,
                true,
                30,
                8,
                "cpu",
                "tools/sage_meta",
                "repository"},
      max_plies_(max_plies) {}

const ExpertManifest& MateSolverExpert::manifest() const {
    return manifest_;
}

std::vector<RootEvidence> MateSolverExpert::analyze(const shogi::SearchRequest& request, const Budget& budget,
                                                    const CancelToken& cancel) {
    MateContext context{0, budget.nodes, &cancel};
    std::vector<Move> line;
    if (!find_mate(request.position, max_plies_, context, line))
        return {};
    RootEvidence evidence;
    evidence.move = line.front();
    evidence.pv = line;
    evidence.score = 1.0;
    evidence.score_type = ScoreType::proven_win;
    evidence.kind = EvidenceKind::proof;
    evidence.perspective = request.position.side_to_move();
    evidence.depth = static_cast<unsigned>(line.size());
    evidence.nodes = context.nodes;
    evidence.uncertainty = 0.0;
    for (const Move& move : line)
        evidence.proof_certificate.push_back(shogi::move_to_usi(move));
    evidence.expert_id = manifest_.id;
    evidence.version = manifest_.version;
    evidence.family = manifest_.family;
    return {evidence};
}

bool check_mate_proof(const Position& position, const std::vector<std::string>& certificate, unsigned max_plies) {
    if (certificate.empty() || certificate.size() > max_plies || certificate.size() % 2 == 0)
        return false;
    // 根の攻め手だけを固定し、その後は受けの全応手を独立に読み直す
    for (const Move& move : shogi::generate_legal_moves(position)) {
        if (shogi::move_to_usi(move) != certificate.front())
            continue;
        const Position next = position.after_move(move);
        if (!shogi::is_in_check(next, next.side_to_move()))
            return false;
        // 検証は専用の上限で行う（仮の値、#443）
        const CancelToken unlimited;
        MateContext context{0, 2'000'000, &unlimited};
        std::vector<Move> line;
        return mate_after_attack(next, max_plies - 1, context, line);
    }
    return false;
}

} // namespace kadoka::sage_meta
