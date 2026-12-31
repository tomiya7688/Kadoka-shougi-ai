#include "kadoka/tabu/strategy_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace kadoka::tabu {

namespace {

// {
//   責務: [Node: 根からの着手列1つ分の局面と子の手],
//   フィールド: [path: 履歴を含む局面列] [moves: 合法手] [terminal: 終局（千日手・詰み）なら根の手番側の値]
// }
struct Node {
    std::vector<shogi::Position> path{};
    std::vector<shogi::Move> moves{};
    std::optional<int> terminal{};
};

// {
//   責務: [expand: 局面列の末尾を調べ、終局値か合法手を持つ節点にする],
//   引数: [path: 局面列] [ply: 根からの手数（偶数は根の手番）],
//   戻り値: [節点]
// }
Node expand(std::vector<shogi::Position> path, int ply) {
    Node node{std::move(path), {}, std::nullopt};
    const shogi::Position& position = node.path.back();
    const int sign = ply % 2 == 0 ? 1 : -1;
    const int mated = -alpha_beta::kMateScore + ply;
    const bool black = position.side_to_move() == shogi::Color::Black;
    switch (shogi::adjudicate_repetition(node.path).status) {
    case shogi::RepetitionStatus::Draw:
        node.terminal = 0;
        return node;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        node.terminal = sign * (black ? mated : -mated);
        return node;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        node.terminal = sign * (black ? -mated : mated);
        return node;
    case shogi::RepetitionStatus::None:
        break;
    }
    node.moves = shogi::generate_legal_moves(position);
    if (node.moves.empty()) {
        node.terminal = sign * mated;
    }
    return node;
}

// {
//   責務: [child: 節点から1手進めた節点を作る],
//   引数: [node: 親] [index: 手の番号] [ply: 子の手数],
//   戻り値: [子の節点]
// }
Node child(const Node& node, std::size_t index, int ply) {
    std::vector<shogi::Position> path = node.path;
    path.push_back(path.back().after_move(node.moves[index]));
    return expand(std::move(path), ply);
}

// {
//   責務: [related: 2つの根手が構造的に近いか（移動元・打つ駒か、移動先が同じ）],
//   引数: [lhs] [rhs],
//   戻り値: [近ければ true]
// }
bool related(const shogi::Move& lhs, const shogi::Move& rhs) {
    const bool same_origin = lhs.from ? lhs.from == rhs.from : !rhs.from && lhs.drop_piece == rhs.drop_piece;
    return same_origin || lhs.to == rhs.to;
}

} // namespace

// {
//   責務: [search_strategy: 局面を戦略探索の問題に変換して解く],
//   処理: [1: 根手ごと・応手ごとの節点を必要になった時に展開して覚える] [2: 末端は駒得評価を根の手番側にする]
//   [3: 結果が無ければ最初の合法手] [4: 要求があれば全末端から3手minimaxの正解値を計算する],
//   引数: [history] [config] [with_exact],
//   戻り値: [結果と計測値],
//   エラー: [history が空なら invalid_argument]
// }
StrategyOutcome search_strategy(const std::vector<shogi::Position>& history, const StrategyConfig& config,
                                bool with_exact) {
    if (history.empty()) {
        throw std::invalid_argument("history must not be empty");
    }
    StrategyOutcome out;
    const Node root{history, shogi::generate_legal_moves(history.back()), std::nullopt};
    if (root.moves.empty()) {
        out.search.score_cp = -alpha_beta::kMateScore;
        out.search.info = "strategy_tabu no_legal_moves";
        return out;
    }
    std::map<std::size_t, std::unique_ptr<Node>> first;
    std::map<std::pair<std::size_t, std::size_t>, std::unique_ptr<Node>> second;
    // { 責務: [at_root: 根手後の節点を返す（初回に展開）], 引数: [move], 戻り値: [節点] }
    const auto at_root = [&](std::size_t move) -> const Node& {
        auto& slot = first[move];
        if (!slot) {
            slot = std::make_unique<Node>(child(root, move, 1));
        }
        return *slot;
    };
    // { 責務: [at_reply: 応手後の節点を返す（終局した根手後は同じ終局値）], 引数: [move] [reply], 戻り値: [節点] }
    const auto at_reply = [&](std::size_t move, std::size_t reply) -> const Node& {
        const Node& parent = at_root(move);
        if (parent.terminal) {
            return parent;
        }
        auto& slot = second[{move, reply}];
        if (!slot) {
            slot = std::make_unique<Node>(child(parent, reply, 2));
        }
        return *slot;
    };
    const alpha_beta::MaterialEvaluator material;
    StrategyProblem problem;
    problem.root_count = root.moves.size();
    problem.reply_count = [&](std::size_t move) { return std::max<std::size_t>(1, at_root(move).moves.size()); };
    problem.answer_count = [&](std::size_t move, std::size_t reply) {
        return std::max<std::size_t>(1, at_reply(move, reply).moves.size());
    };
    problem.leaf = [&](std::size_t move, std::size_t reply, std::size_t answer) -> std::optional<int> {
        const Node& node = at_reply(move, reply);
        if (node.terminal) {
            return node.terminal;
        }
        const Node leaf = child(node, answer, 3);
        return leaf.terminal ? *leaf.terminal : -material.evaluate(leaf.path.back());
    };
    problem.related_roots = [&](std::size_t move) {
        std::vector<std::size_t> result;
        for (std::size_t other = 0; other < root.moves.size(); ++other) {
            if (other != move && related(root.moves[move], root.moves[other])) {
                result.push_back(other);
            }
        }
        return result;
    };

    out.stats = run_strategy_search(problem, config);
    out.search.nodes = out.stats.leaf_evaluations;
    out.search.depth = 3;
    out.search.best_move = root.moves[out.stats.best_root.value_or(0)];
    out.search.score_cp = out.stats.best_root ? out.stats.best_value : 0;
    out.search.info = std::string("strategy_tabu seed=") + std::to_string(config.seed) +
                      " iterations=" + std::to_string(out.stats.iterations) +
                      (!out.stats.best_root         ? " stop=fallback"
                       : out.stats.budget_exhausted ? " stop=budget"
                                                    : " stop=iteration_limit");
    if (with_exact) {
        for (std::size_t move = 0; move < root.moves.size(); ++move) {
            std::optional<int> worst;
            for (std::size_t reply = 0; reply < problem.reply_count(move); ++reply) {
                std::optional<int> best;
                for (std::size_t answer = 0; answer < problem.answer_count(move, reply); ++answer) {
                    best =
                        std::max(best.value_or(*problem.leaf(move, reply, answer)), *problem.leaf(move, reply, answer));
                }
                worst = std::min(worst.value_or(*best), *best);
            }
            out.exact_values.push_back(*worst);
        }
    }
    return out;
}

// { 責務: [StrategyTabuEngine: 設定を保持する], 引数: [config: 設定] }
StrategyTabuEngine::StrategyTabuEngine(StrategyConfig config) : config_(std::move(config)) {}

// { 責務: [name: 表示名を返す], 戻り値: [名前] }
std::string StrategyTabuEngine::name() const {
    return "strategy_tabu_experimental";
}

// { 責務: [limited: node_limit を末端評価の上限、time_limit を停止判定にする], 引数: [limits], 戻り値: [設定] }
StrategyConfig StrategyTabuEngine::limited(const shogi::SearchLimits& limits) const {
    StrategyConfig config = config_;
    if (limits.node_limit) {
        config.max_leaf_evaluations = static_cast<std::size_t>(*limits.node_limit);
    }
    if (limits.time_limit) {
        const auto deadline = std::chrono::steady_clock::now() + *limits.time_limit;
        config.time_up = [deadline]() { return std::chrono::steady_clock::now() >= deadline; };
    }
    return config;
}

// { 責務: [search: 局面1つの履歴で探索する], 引数: [position] [limits], 戻り値: [探索結果] }
shogi::SearchResult StrategyTabuEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    return search_strategy({position}, limited(limits)).search;
}

// { 責務: [search: 履歴を検査して探索する], 引数: [request], 戻り値: [探索結果], エラー: [履歴が不正なら invalid_argument] }
shogi::SearchResult StrategyTabuEngine::search(const shogi::SearchRequest& request) {
    const auto history = request.history.positions;
    if (history.empty() || !shogi::detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_strategy({history.begin(), history.end()}, limited(request.limits)).search;
}

// { 責務: [history_aware: 履歴を使うことを返す], 戻り値: [true] }
bool StrategyTabuEngine::history_aware() const {
    return true;
}

} // namespace kadoka::tabu
