#include "kadoka/tree_training/tree_training_base.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <array>
#include <cstdio>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::tree_training {
namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::TerminalPositionStatus;
using kadoka::shogi::tree::PureTree;
using kadoka::shogi::tree::PureTreeEdge;
using kadoka::shogi::tree::PureTreeNode;

constexpr std::string_view kRootPathIdentity = "startpos";
constexpr std::string_view kSelfPlayPolicy = "uniform_legal_v1"; // 仮の方針: #197

// {
//   責務: [outcome_for: 対局結果を、ある手番側から見た1訪問の価値（勝ち+1・負け-1・引分0）にする],
//   処理: [1: 引き分けなら0] [2: 勝者と手番が一致すれば+1、違えば-1],
//   引数: [result: 対局結果] [side: 手番側],
//   戻り値: [value: -1, 0, 1 のいずれか],
//   副作用: [なし],
//   エラー: [なし]
// }
int outcome_for(GameResult result, Color side) noexcept {
    if (result == GameResult::Draw)
        return 0;
    const Color winner = result == GameResult::BlackWin ? Color::Black : Color::White;
    return winner == side ? 1 : -1;
}

// {
//   責務: [PlannedStep: 取り込み計画の1手（指し手・子局面・子の経路識別子）を保持する],
//   フィールド: [move_usi: 正準化したUSI指し手] [child_position: 子局面のSFEN] [child_path: 子の経路識別子]
// }
struct PlannedStep {
    std::string move_usi{};
    std::string child_position{};
    std::string child_path{};
};

// {
//   責務: [TreePlan: 1局の取り込み計画（ノードごとの手番と、手ごとの辺）を保持する],
//   フィールド: [sides: 各ノードの手番側（ルートから末端まで）] [steps: 各手の辺（ノード数は steps+1）]
// }
struct TreePlan {
    std::vector<Color> sides{};
    std::vector<PlannedStep> steps{};
};

// {
//   責務: [build_plan: 対局の指し手列から取り込み計画を作る。非合法な手は拒否する],
//   処理: [1: 開始局面から各手を合法手として解釈する] [2: 子局面と経路識別子を作る] [3: 各ノードの手番を記録する],
//   引数: [game: 取り込む対局],
//   戻り値: [plan: 取り込み計画],
//   副作用: [なし],
//   エラー: [指し手が合法手でない場合は invalid_argument]
// }
TreePlan build_plan(const GameRecord& game) {
    TreePlan plan;
    Position position = Position::startpos();
    std::string path{kRootPathIdentity};
    plan.sides.push_back(position.side_to_move());

    for (std::size_t index = 0; index < game.moves_usi.size(); ++index) {
        const std::optional<Move> move = kadoka::shogi::move_from_usi(position, game.moves_usi[index]);
        if (!move.has_value())
            throw std::invalid_argument("illegal or malformed move at ply " + std::to_string(index + 1));
        const std::string canonical = kadoka::shogi::move_to_usi(*move);
        position = position.after_move(*move);
        path += ' ';
        path += canonical;
        plan.steps.push_back(PlannedStep{canonical, position.to_sfen(), path});
        plan.sides.push_back(position.side_to_move());
    }
    return plan;
}

// {
//   責務: [total_of: データ源ごとの生統計を、全データ源の合計1つにまとめる],
//   処理: [1: 訪問・勝ち・負け・引き分けを各データ源から合算する],
//   引数: [per_source: データ源別の生統計],
//   戻り値: [total: 合計の統計],
//   副作用: [なし],
//   エラー: [なし]
// }
SourceOutcomeStats total_of(const std::array<SourceOutcomeStats, kDataSourceCount>& per_source) noexcept {
    SourceOutcomeStats total{};
    for (const SourceOutcomeStats& stats : per_source) {
        total.visits += stats.visits;
        total.wins += stats.wins;
        total.losses += stats.losses;
        total.draws += stats.draws;
    }
    return total;
}

// {
//   責務: [fnv1a64: 文字列のFNV-1a 64bit ハッシュを返す],
//   処理: [1: オフセット基底から各バイトを XOR と素数乗算で畳み込む],
//   引数: [text: ハッシュする文字列],
//   戻り値: [hash: 64bit ハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t fnv1a64(std::string_view text) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char ch : text) {
        hash ^= static_cast<std::uint8_t>(ch);
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: [node_id_for: 保存形式の位置番号からノード識別子を作る],
//   処理: [1: 接頭辞 n と番号を連結する],
//   引数: [index: ノードの添字],
//   戻り値: [id: ノード識別子],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string node_id_for(std::size_t index) {
    return "n" + std::to_string(index);
}

// {
//   責務: [edge_id_for: 保存形式の位置番号から辺識別子を作る],
//   処理: [1: 接頭辞 e と番号を連結する],
//   引数: [index: 辺の添字],
//   戻り値: [id: 辺識別子],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string edge_id_for(std::size_t index) {
    return "e" + std::to_string(index);
}

} // namespace

std::string_view self_play_policy_name() noexcept {
    return kSelfPlayPolicy;
}

std::string training_config_hash(const SelfPlayConfig& config) {
    const std::string canonical = "seed=" + std::to_string(config.seed) + ";games=" + std::to_string(config.games) +
                                  ";max_plies=" + std::to_string(config.max_plies) +
                                  ";dataset_id=" + config.dataset_id + ";game_id_prefix=" + config.game_id_prefix +
                                  ";policy=" + std::string(kSelfPlayPolicy);
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(fnv1a64(canonical)));
    return std::string(buffer);
}

std::vector<GameRecord> generate_self_play_games(const SelfPlayConfig& config) {
    if (config.max_plies == 0)
        throw std::invalid_argument("max_plies must be positive");
    if (!is_valid_identifier(config.dataset_id) || !is_valid_identifier(config.game_id_prefix))
        throw std::invalid_argument("dataset_id and game_id_prefix must be identifiers");

    std::mt19937_64 random(config.seed);
    std::vector<GameRecord> games;
    games.reserve(config.games);

    for (std::uint32_t index = 0; index < config.games; ++index) {
        GameRecord game;
        game.dataset_id = config.dataset_id;
        game.game_id = config.game_id_prefix + "-" + std::to_string(index);
        game.source = DataSource::Self;
        game.result = GameResult::Draw;

        Position position = Position::startpos();
        while (true) {
            const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
            if (terminal.status != TerminalPositionStatus::Ongoing) {
                if (terminal.winner.has_value())
                    game.result = *terminal.winner == Color::Black ? GameResult::BlackWin : GameResult::WhiteWin;
                break;
            }
            if (game.moves_usi.size() >= config.max_plies)
                break;

            const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
            if (legal.empty())
                break;
            // 一様ランダムの選択は乱数の剰余で行う（標準分布の実装差を避けるため）。
            const Move& chosen = legal[static_cast<std::size_t>(random() % legal.size())];
            game.moves_usi.push_back(kadoka::shogi::move_to_usi(chosen));
            position = position.after_move(chosen);
        }
        games.push_back(std::move(game));
    }
    return games;
}

bool TreeTrainingBaseModel::learn_game(const GameRecord& game) {
    if (!is_valid_identifier(game.dataset_id) || !is_valid_identifier(game.game_id))
        throw std::invalid_argument("dataset_id and game_id must be identifiers");

    // 木を変える前に、指し手列を全部検証する。
    const TreePlan plan = build_plan(game);
    if (!stats_.mark_game_applied(game.dataset_id, game.game_id))
        return false;

    if (nodes_.empty()) {
        nodes_.push_back(NodeRecord{node_id_for(0), Position::startpos().to_sfen(), std::string(kRootPathIdentity)});
    }

    std::size_t current = 0;
    for (std::size_t index = 0; index < plan.steps.size(); ++index) {
        const Color side = plan.sides[index];
        stats_.add_outcome(nodes_[current].id, game.source, outcome_for(game.result, side));
        const PlannedStep& step = plan.steps[index];
        const std::size_t child = find_or_create_child(current, step.move_usi, step.child_position, step.child_path);
        const std::string& edge_id = edges_[edge_index_.at({nodes_[current].id, step.move_usi})].id;
        stats_.add_outcome(edge_id, game.source, outcome_for(game.result, side));
        current = child;
    }
    stats_.add_outcome(nodes_[current].id, game.source, outcome_for(game.result, plan.sides.back()));
    return true;
}

std::size_t TreeTrainingBaseModel::learn_games(const std::vector<GameRecord>& games) {
    std::size_t applied = 0;
    for (const GameRecord& game : games) {
        if (learn_game(game))
            ++applied;
    }
    return applied;
}

std::size_t TreeTrainingBaseModel::node_count() const noexcept {
    return nodes_.size();
}

std::size_t TreeTrainingBaseModel::edge_count() const noexcept {
    return edges_.size();
}

const SourceStatsTable& TreeTrainingBaseModel::stats() const noexcept {
    return stats_;
}

std::vector<EdgeView> TreeTrainingBaseModel::child_views(std::string_view position_sfen,
                                                         const SourceWeights& weights) const {
    // 同じ局面が複数のノードに出ることがあるため、訪問数が最大のノードを代表にする。
    std::optional<std::size_t> representative;
    std::uint64_t representative_visits = 0;
    for (std::size_t index = 0; index < nodes_.size(); ++index) {
        if (nodes_[index].position_identity != position_sfen)
            continue;
        const std::uint64_t visits = stats_.weighted_view(nodes_[index].id, all_sources_weight()).visits;
        if (!representative || visits > representative_visits) {
            representative = index;
            representative_visits = visits;
        }
    }

    std::vector<EdgeView> views;
    if (!representative)
        return views;
    for (const EdgeRecord& edge : edges_) {
        if (edge.parent_node_id != nodes_[*representative].id)
            continue;
        const WeightedView view = stats_.weighted_view(edge.id, weights);
        views.push_back(EdgeView{edge.move_usi, view.visits, view.mean_value});
    }
    return views;
}

std::vector<std::string> TreeTrainingBaseModel::dataset_ids() const {
    std::set<std::string> unique;
    for (const auto& game : stats_.applied_games())
        unique.insert(game.first);
    return std::vector<std::string>(unique.begin(), unique.end());
}

kadoka::shogi::tree::PureTree TreeTrainingBaseModel::export_pure_tree() const {
    if (nodes_.empty())
        return PureTree::empty();

    PureTree tree = PureTree::empty();
    for (const NodeRecord& node : nodes_) {
        const SourceOutcomeStats total = total_of(stats_.raw(node.id));
        PureTreeNode out;
        out.id = node.id;
        out.position_identity = node.position_identity;
        out.path_identity = node.path_identity;
        out.visits = total.visits;
        out.wins = total.wins;
        out.losses = total.losses;
        out.draws = total.draws;
        out.mean_value = total.mean_value();
        tree.add_node(out);
    }
    tree.set_root(nodes_.front().id);
    for (const EdgeRecord& edge : edges_) {
        const SourceOutcomeStats total = total_of(stats_.raw(edge.id));
        PureTreeEdge out;
        out.id = edge.id;
        out.parent_node_id = edge.parent_node_id;
        out.child_node_id = edge.child_node_id;
        out.move_usi = edge.move_usi;
        out.visits = total.visits;
        out.wins = total.wins;
        out.losses = total.losses;
        out.draws = total.draws;
        out.mean_value = total.mean_value();
        tree.add_edge(out);
    }
    return tree;
}

TreeTrainingBaseModel TreeTrainingBaseModel::restore(const kadoka::shogi::tree::PureTree& tree,
                                                     SourceStatsTable stats) {
    TreeTrainingBaseModel model;
    model.stats_ = std::move(stats);
    if (tree.nodes().empty()) {
        if (!tree.edges().empty())
            throw std::invalid_argument("empty tree cannot have edges");
        return model;
    }
    if (!tree.root_node_id().has_value() || *tree.root_node_id() != node_id_for(0))
        throw std::invalid_argument("restored root must be n0");

    for (std::size_t index = 0; index < tree.nodes().size(); ++index) {
        const PureTreeNode& node = tree.nodes()[index];
        if (node.id != node_id_for(index))
            throw std::invalid_argument("restored node ids must follow the n<index> form");
        if (total_of(model.stats_.raw(node.id)).visits == 0)
            throw std::invalid_argument("restored node has no statistics");
        model.nodes_.push_back(NodeRecord{node.id, node.position_identity, node.path_identity});
    }
    for (std::size_t index = 0; index < tree.edges().size(); ++index) {
        const PureTreeEdge& edge = tree.edges()[index];
        if (edge.id != edge_id_for(index))
            throw std::invalid_argument("restored edge ids must follow the e<index> form");
        if (total_of(model.stats_.raw(edge.id)).visits == 0)
            throw std::invalid_argument("restored edge has no statistics");
        model.edges_.push_back(EdgeRecord{edge.id, edge.parent_node_id, edge.child_node_id, edge.move_usi});
        model.edge_index_[{edge.parent_node_id, edge.move_usi}] = index;
    }
    return model;
}

std::size_t TreeTrainingBaseModel::find_or_create_child(std::size_t parent_index, const std::string& move_usi,
                                                        const std::string& child_position,
                                                        const std::string& child_path) {
    const std::string parent_id = nodes_[parent_index].id;
    const auto found = edge_index_.find({parent_id, move_usi});
    if (found != edge_index_.end()) {
        const EdgeRecord& edge = edges_[found->second];
        for (std::size_t index = 0; index < nodes_.size(); ++index) {
            if (nodes_[index].id == edge.child_node_id)
                return index;
        }
        throw std::logic_error("edge references a missing child node");
    }

    const std::size_t child_index = nodes_.size();
    nodes_.push_back(NodeRecord{node_id_for(child_index), child_position, child_path});
    const std::size_t edge_index = edges_.size();
    edges_.push_back(EdgeRecord{edge_id_for(edge_index), parent_id, nodes_[child_index].id, move_usi});
    edge_index_[{parent_id, move_usi}] = edge_index;
    return child_index;
}

} // namespace kadoka::tree_training
