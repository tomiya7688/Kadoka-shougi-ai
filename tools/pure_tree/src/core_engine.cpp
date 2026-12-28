#include "kadoka/tree/core_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/tree/pure_tree_snapshot.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::shogi::tree {
namespace {

constexpr const char* kLeagueName = "tomiya pure tree";

/*
{
  責務: [
    TreeIndex: ノードIDと親子の着手から、一覧内の位置を引く索引を保持する
  ]
  フィールド: [
    nodes: ノードID → nodes() の位置 moves: 親ノードIDと着手 → edges() の位置 edge_ids: 辺ID → edges() の位置
  ]
}
*/
struct TreeIndex {
    std::map<std::string, std::size_t> nodes;
    std::map<std::pair<std::string, std::string>, std::size_t> moves;
    std::map<std::string, std::size_t> edge_ids;
};

/*
{
  責務: [
    make_index: 木の索引を作る
  ]
  処理: [
    1: ノードと辺を順に登録する
  ]
  引数: [
    tree: 対象の木
  ]
  戻り値: [
    1: 索引
  ]
}
*/
TreeIndex make_index(const PureTree& tree) {
    TreeIndex index;
    for (std::size_t i = 0; i < tree.nodes().size(); ++i)
        index.nodes.emplace(tree.nodes()[i].id, i);
    for (std::size_t i = 0; i < tree.edges().size(); ++i) {
        const PureTreeEdge& edge = tree.edges()[i];
        index.moves.emplace(std::pair{edge.parent_node_id, edge.move_usi}, i);
        index.edge_ids.emplace(edge.id, i);
    }
    return index;
}

/*
{
  責務: [
    unused_id: 使われていない識別子を作る
  ]
  処理: [
    1: 接頭辞と番号を組み合わせ、未使用になるまで番号を進める
  ]
  引数: [
    used: 使用中の識別子の索引 prefix: 接頭辞
  ]
  戻り値: [
    1: 未使用の識別子
  ]
}
*/
std::string unused_id(const std::map<std::string, std::size_t>& used, const std::string& prefix) {
    std::size_t number = used.size();
    while (used.contains(prefix + std::to_string(number)))
        ++number;
    return prefix + std::to_string(number);
}

/*
{
  責務: [
    outcome_for: 勝者を指定した側の視点の結果へ変換する
  ]
  処理: [
    1: 勝者がなければ引き分け、一致すれば勝ち、そうでなければ負けにする
  ]
  引数: [
    winner: 勝者 side: 視点の側
  ]
  戻り値: [
    1: 結果
  ]
}
*/
TreeOutcome outcome_for(std::optional<Color> winner, Color side) {
    if (!winner.has_value())
        return TreeOutcome::draw;
    return *winner == side ? TreeOutcome::win : TreeOutcome::loss;
}

/*
{
  責務: [
    find_node: 履歴に対応するノードの位置を探す
  ]
  処理: [
    1: 履歴内でルート局面と一致する位置を前から選ぶ
    2: 以降の局面と一致する子を順に辿り、末尾まで辿れた位置を返す
  ]
  引数: [
    tree: 木 index: 索引 history: 局面の履歴
  ]
  戻り値: [
    1: nodes() の位置。該当がなければ空
  ]
}
*/
std::optional<std::size_t> find_node(const PureTree& tree, const TreeIndex& index, std::span<const Position> history) {
    if (!tree.root_node_id().has_value())
        return std::nullopt;
    const std::size_t root = index.nodes.at(*tree.root_node_id());
    std::vector<std::string> keys;
    keys.reserve(history.size());
    for (const Position& position : history)
        keys.push_back(tree_position_identity(position));
    for (std::size_t start = 0; start < keys.size(); ++start) {
        if (keys[start] != tree.nodes()[root].position_identity)
            continue;
        std::size_t node = root;
        std::size_t next = start + 1;
        for (; next < keys.size(); ++next) {
            const std::string& parent = tree.nodes()[node].id;
            bool moved = false;
            for (auto it = index.moves.lower_bound({parent, std::string{}});
                 it != index.moves.end() && it->first.first == parent; ++it) {
                const std::size_t child = index.nodes.at(tree.edges()[it->second].child_node_id);
                if (tree.nodes()[child].position_identity == keys[next]) {
                    node = child;
                    moved = true;
                    break;
                }
            }
            if (!moved)
                break;
        }
        if (next == keys.size())
            return node;
    }
    return std::nullopt;
}

} // namespace

/*
{
  責務: [
    tree_position_identity: 手数を除いた SFEN を返す
  ]
  処理: [
    1: SFEN の最後の欄（手数）を取り除く
  ]
  引数: [
    position: 局面
  ]
  戻り値: [
    1: 局面識別子
  ]
}
*/
std::string tree_position_identity(const Position& position) {
    std::string sfen = position.to_sfen();
    sfen.erase(sfen.rfind(' '));
    return sfen;
}

/*
{
  責務: [
    record_game: 1局を木の複製へ反映してから置き換える
  ]
  処理: [
    1: ルートを用意して一致を確認する
    2: 1手ずつノードと辺を用意し、結果を加える
    3: 成功した複製で置き換える
  ]
  引数: [
    tree: 蓄積先 start: 開始局面 moves: 着手列 winner: 勝者 source: 出所
  ]
  戻り値: [
  ]
}
*/
void record_game(PureTree& tree, const Position& start, std::span<const Move> moves, std::optional<Color> winner,
                 TreeSource source) {
    PureTree updated = tree;
    TreeIndex index = make_index(updated);
    const std::string start_key = tree_position_identity(start);
    if (!updated.root_node_id().has_value()) {
        updated.add_node(PureTreeNode{"n0", start_key, "root"});
        updated.set_root("n0");
        index.nodes.emplace("n0", 0);
    }
    std::size_t node = index.nodes.at(*updated.root_node_id());
    if (updated.nodes()[node].position_identity != start_key)
        throw std::invalid_argument("game start position does not match the tree root");

    Position position = start;
    updated.record_node_result(node, outcome_for(winner, position.side_to_move()), source);
    for (const Move& move : moves) {
        const std::string usi = move_to_usi(move);
        const std::vector<Move> legal = generate_legal_moves(position);
        if (std::none_of(legal.begin(), legal.end(), [&](const Move& other) { return move_to_usi(other) == usi; }))
            throw std::invalid_argument("illegal move in recorded game: " + usi);
        const Color mover = position.side_to_move();
        position = position.after_move(move);
        const std::string key = tree_position_identity(position);
        const std::string parent = updated.nodes()[node].id;

        std::size_t edge = 0;
        if (const auto found = index.moves.find({parent, usi}); found != index.moves.end()) {
            edge = found->second;
            node = index.nodes.at(updated.edges()[edge].child_node_id);
            if (updated.nodes()[node].position_identity != key)
                throw std::invalid_argument("stored position identity does not match the move");
        } else {
            const std::string child = unused_id(index.nodes, "n");
            const std::string path = updated.nodes()[node].path_identity + " " + usi;
            updated.add_node(PureTreeNode{child, key, path});
            node = updated.nodes().size() - 1;
            index.nodes.emplace(child, node);
            const std::string edge_id = unused_id(index.edge_ids, "e");
            updated.add_edge(PureTreeEdge{edge_id, parent, child, usi});
            edge = updated.edges().size() - 1;
            index.edge_ids.emplace(edge_id, edge);
            index.moves.emplace(std::pair{parent, usi}, edge);
        }
        updated.record_edge_result(edge, outcome_for(winner, mover), source);
        updated.record_node_result(node, outcome_for(winner, position.side_to_move()), source);
    }
    tree = std::move(updated);
}

/*
{
  責務: [
    PureTreeEngine::PureTreeEngine: 入力を検証して保持する
  ]
  処理: [
    1: 木と設定を確認する
  ]
  引数: [
    tree: 木 config: 設定
  ]
  戻り値: [
  ]
}
*/
PureTreeEngine::PureTreeEngine(PureTree tree, PureTreeEngineConfig config)
    : tree_(std::move(tree)), config_(std::move(config)) {
    validate_pure_tree(tree_);
    if (!std::isfinite(config_.prior_visits) || config_.prior_visits < 0.0)
        throw std::invalid_argument("prior_visits must be a finite non-negative value");
    if (config_.model_version.empty())
        throw std::invalid_argument("model_version must not be empty");
}

/*
{
  責務: [
    PureTreeEngine::name: 登録名を返す
  ]
  処理: [
    1: 固定名を返す
  ]
  引数: [
  ]
  戻り値: [
    1: 登録名
  ]
}
*/
std::string PureTreeEngine::name() const {
    return kLeagueName;
}

/*
{
  責務: [
    PureTreeEngine::search: 1局面の履歴で委譲する
  ]
  処理: [
    1: 要求を作る
  ]
  引数: [
    position: 局面 limits: 制限
  ]
  戻り値: [
    1: 選択結果
  ]
}
*/
SearchResult PureTreeEngine::search(const Position& position, const SearchLimits& limits) {
    return search(SearchRequest{position, limits, SearchHistoryView{std::span<const Position>(&position, 1)}});
}

/*
{
  責務: [
    PureTreeEngine::search: 蓄積統計で候補手を比べる
  ]
  処理: [
    1: 要求を検証し、終局なら投了を返す
    2: ノードを特定して候補を並べる
    3: 打ち切り条件を確認しながら最良手を選ぶ
  ]
  引数: [
    request: 探索要求
  ]
  戻り値: [
    1: 選択結果
  ]
}
*/
SearchResult PureTreeEngine::search(const SearchRequest& request) {
    const auto started = std::chrono::steady_clock::now();
    const std::span<const Position> history = request.history.positions;
    if (history.empty() || !detail::same_position(history.back(), request.position))
        throw std::invalid_argument("search request history must end at the searched position");
    if (request.limits.depth_limit.has_value() && *request.limits.depth_limit == 0)
        throw std::invalid_argument("depth_limit must be at least 1");

    const std::string trace = " seed=" + std::to_string(config_.seed) + " version=" + config_.model_version +
                              " schema=" + std::to_string(kPureTreeSchemaVersion);
    SearchResult result;
    const std::vector<Move> legal = generate_legal_moves(request.position);
    const TerminalPositionResult terminal = adjudicate_terminal_position(request.position);
    if (legal.empty() || (terminal.status != TerminalPositionStatus::Ongoing && terminal.loser.has_value())) {
        result.action = EngineAction::Resign;
        result.info = "pure_tree stop=terminal" + trace;
        return result;
    }

    const TreeIndex index = make_index(tree_);
    const std::optional<std::size_t> node = find_node(tree_, index, history);

    struct Candidate {
        Move move;
        std::string usi;
        const PureTreeEdge* edge;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(legal.size());
    for (const Move& move : legal) {
        const std::string usi = move_to_usi(move);
        const PureTreeEdge* edge = nullptr;
        if (node.has_value()) {
            const auto found = index.moves.find({tree_.nodes()[*node].id, usi});
            if (found != index.moves.end())
                edge = &tree_.edges()[found->second];
        }
        candidates.push_back(Candidate{move, usi, edge});
    }
    // 予算が少ない場合にも記録のある手を調べられるよう、先頭へ寄せる
    std::stable_partition(candidates.begin(), candidates.end(),
                          [](const Candidate& candidate) { return candidate.edge != nullptr; });

    const std::uint64_t budget = request.limits.node_limit.value_or(config_.candidate_budget);
    const std::string key = tree_position_identity(request.position);
    const Candidate* best = &candidates.front();
    double best_score = 0.0;
    std::uint64_t best_visits = 0;
    std::uint64_t best_order = 0;
    std::uint64_t examined = 0;
    const char* stop = "exhausted";
    for (const Candidate& candidate : candidates) {
        if (config_.cancelled && config_.cancelled()) {
            stop = "cancelled";
            break;
        }
        if (request.limits.time_limit.has_value() &&
            std::chrono::steady_clock::now() - started >= *request.limits.time_limit) {
            stop = "deadline";
            break;
        }
        if (examined >= budget) {
            stop = "node_budget";
            break;
        }
        const std::uint64_t visits = candidate.edge == nullptr ? 0 : candidate.edge->visits;
        const double score = visits == 0 ? 0.0
                                         : candidate.edge->mean_value * static_cast<double>(visits) /
                                               (static_cast<double>(visits) + config_.prior_visits);
        const std::uint64_t order = pure_tree_checksum(std::to_string(config_.seed) + '|' + key + '|' + candidate.usi);
        if (examined == 0 || score > best_score ||
            (score == best_score && (visits > best_visits || (visits == best_visits && order < best_order)))) {
            best = &candidate;
            best_score = score;
            best_visits = visits;
            best_order = order;
        }
        ++examined;
    }

    result.best_move = best->move;
    result.score_cp = static_cast<std::int32_t>(std::lround(best_score * 1000.0));
    result.nodes = examined;
    result.depth = 1;
    result.info = std::string("pure_tree stop=") + stop + " node=" + (node.has_value() ? "hit" : "miss") +
                  " candidates=" + std::to_string(candidates.size()) + " examined=" + std::to_string(examined) +
                  " best_visits=" + std::to_string(best_visits) + trace;
    return result;
}

/*
{
  責務: [
    PureTreeEngine::history_aware: 履歴対応を返す
  ]
  処理: [
    1: true を返す
  ]
  引数: [
  ]
  戻り値: [
    1: true
  ]
}
*/
bool PureTreeEngine::history_aware() const {
    return true;
}

/*
{
  責務: [
    make_registry_participant: 参加者情報を作る
  ]
  処理: [
    1: 木の checksum を版に含める
    2: 設定 hash と ID を作り検証する
  ]
  引数: [
    tree: 木 config: 設定
  ]
  戻り値: [
    1: 参加者情報
  ]
}
*/
best::Participant make_registry_participant(const PureTree& tree, const PureTreeEngineConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "pure_tree";
    participant.layer = best::LayerType::raw;
    participant.model_id = "tomiya-pure-tree";
    participant.model_version =
        config.model_version + "-" + std::to_string(pure_tree_checksum(serialize_pure_tree(tree)));
    participant.search_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"selection", "shrunk_mean_visits"},
        {"seed", std::to_string(config.seed)},
        {"candidate_budget", std::to_string(config.candidate_budget)},
        {"prior_visits", std::to_string(config.prior_visits)},
    });
    participant.orchestrator_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"orchestrator", "none"},
    });
    participant.time_control_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"time_control", "candidate_budget_only"},
    });
    participant.id = best::participant_id(participant);
    const auto errors = best::validate_participant(participant);
    if (!errors.empty())
        throw std::invalid_argument("pure tree participant is invalid: " + errors.front());
    return participant;
}

} // namespace kadoka::shogi::tree
