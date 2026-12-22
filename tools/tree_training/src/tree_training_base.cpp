#include "kadoka/tree_training/tree_training_base.hpp"

#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace kadoka::shogi::tree_training {

namespace {

/*
{
  責務: [
    ledger_key: game_id と dataset_id の組を一意な索引キーに変換する
  ]
  処理: [
    1: game_id の長さを前置して連結し、区切りの曖昧さをなくす
  ]
  引数: [
    game_id: 対局の識別子 dataset_id: データセットの識別子
  ]
  戻り値: [
    1: 索引キー
  ]
}
*/
std::string ledger_key(std::string_view game_id, std::string_view dataset_id) {
    std::string key = std::to_string(game_id.size());
    key += ':';
    key += game_id;
    key += dataset_id;
    return key;
}

/*
{
  責務: [
    validate_game: 対局記録の識別子・出所・訪問列を検証する
  ]
  処理: [
    1: 識別子が空でないことを確認する
    2: 出所が定義済みの値であることを確認する
    3: 訪問列が空でなく、辺が重複せず、評価値が有限で -1 以上 1 以下であることを確認する
  ]
  引数: [
    game: 検証する対局記録
  ]
  戻り値: [
  ]
  エラー: [
    条件を満たさない場合は std::invalid_argument を送出する
  ]
}
*/
void validate_game(const GameRecord& game) {
    if (game.game_id.empty()) {
        throw std::invalid_argument("game_id must not be empty");
    }
    if (game.dataset_id.empty()) {
        throw std::invalid_argument("dataset_id must not be empty");
    }
    if (static_cast<std::size_t>(game.source) >= tree::kTreeSourceCount) {
        throw std::invalid_argument("unknown tree source");
    }
    if (game.visits.empty()) {
        throw std::invalid_argument("game visits must not be empty");
    }
    std::unordered_set<std::string> seen_edges;
    for (const EdgeVisit& visit : game.visits) {
        if (visit.edge_id.empty()) {
            throw std::invalid_argument("edge_id must not be empty");
        }
        if (!seen_edges.insert(visit.edge_id).second) {
            throw std::invalid_argument("game visits must not repeat an edge");
        }
        if (!std::isfinite(visit.value) || visit.value < -1.0 || visit.value > 1.0) {
            throw std::invalid_argument("value must be finite and in [-1, 1]");
        }
    }
}

/*
{
  責務: [
    add_visit: 辺の統計に1回の訪問を加算する
  ]
  処理: [
    1: 訪問回数と結果の件数を1増やす
    2: 平均評価値を増分で更新する
    3: 出所別の統計へ同じ訪問を加算する
  ]
  引数: [
    edge: 更新する辺 visit: 加算する訪問 source: 統計の出所
  ]
  戻り値: [
  ]
}
*/
void add_visit(tree::PureTreeEdge& edge, const EdgeVisit& visit, tree::TreeSource source) {
    const double previous_visits = static_cast<double>(edge.visits);
    edge.visits += 1;
    edge.mean_value = (edge.mean_value * previous_visits + visit.value) / static_cast<double>(edge.visits);
    switch (visit.outcome) {
    case Outcome::win:
        edge.wins += 1;
        break;
    case Outcome::loss:
        edge.losses += 1;
        break;
    case Outcome::draw:
        edge.draws += 1;
        break;
    }

    tree::SourceStats& stats = edge.source_stats[static_cast<std::size_t>(source)];
    stats.visits += 1;
    stats.value_sum += visit.value;
    if (visit.outcome == Outcome::win) {
        stats.wins += 1;
    } else if (visit.outcome == Outcome::loss) {
        stats.losses += 1;
    }
}

} // namespace

/*
{
  責務: [
    TreeTrainingBase::TreeTrainingBase: 既存の Pure Tree を学習対象として受け取る
  ]
  処理: [
    1: 木を検証する
    2: 適用済みの索引を空で開始する
  ]
  引数: [
    tree: 学習対象の Pure Tree（空木も可）
  ]
  戻り値: [
  ]
  エラー: [
    木が不正なら std::invalid_argument を送出する
  ]
}
*/
TreeTrainingBase::TreeTrainingBase(tree::PureTree tree) : tree_(std::move(tree)) {
    tree::validate_pure_tree(tree_);
}

/*
{
  責務: [
    TreeTrainingBase::apply: 1局分の訪問を辺統計へ出所別に加算する
  ]
  処理: [
    1: 識別子・出所・訪問列を検証する
    2: 同じ game_id と dataset_id の組が適用済みなら duplicate を返す
    3: 各訪問の辺を探し、訪問回数・勝敗分・平均評価値・出所別統計を加算した新しい木を組み立てる
    4: 新しい木を検証し、成功した場合だけ木と索引を差し替える
  ]
  引数: [
    game: 適用する1局分の記録
  ]
  戻り値: [
    ApplyStatus: 加算した場合は applied、二重適用の場合は duplicate
  ]
  副作用: [
    成功時のみ木と適用済み索引が変わる
  ]
  エラー: [
    識別子が空、出所が不正、訪問列が空または辺が重複、評価値が範囲外、未知の辺の場合は std::invalid_argument を送出し、状態は変えない
  ]
}
*/
ApplyStatus TreeTrainingBase::apply(const GameRecord& game) {
    validate_game(game);
    const std::string key = ledger_key(game.game_id, game.dataset_id);
    if (ledger_.count(key) != 0) {
        return ApplyStatus::duplicate;
    }

    std::unordered_map<std::string, const EdgeVisit*> visits_by_edge;
    for (const EdgeVisit& visit : game.visits) {
        visits_by_edge.emplace(visit.edge_id, &visit);
    }

    tree::PureTree next = tree::PureTree::empty();
    for (const tree::PureTreeNode& node : tree_.nodes()) {
        next.add_node(node);
    }
    if (tree_.root_node_id().has_value()) {
        next.set_root(*tree_.root_node_id());
    }

    std::size_t matched = 0;
    for (tree::PureTreeEdge edge : tree_.edges()) {
        const auto found = visits_by_edge.find(edge.id);
        if (found != visits_by_edge.end()) {
            add_visit(edge, *found->second, game.source);
            ++matched;
        }
        next.add_edge(std::move(edge));
    }
    if (matched != visits_by_edge.size()) {
        throw std::invalid_argument("game visit references an unknown edge");
    }

    tree::validate_pure_tree(next);
    tree_ = std::move(next);
    ledger_.insert(key);
    return ApplyStatus::applied;
}

/*
{
  責務: [
    TreeTrainingBase::contains: 指定の game_id と dataset_id の組が適用済みかを返す
  ]
  処理: [
    1: 組の索引キーを作る
    2: 索引に存在するかを返す
  ]
  引数: [
    game_id: 対局の識別子 dataset_id: データセットの識別子
  ]
  戻り値: [
    1: 適用済みなら true
  ]
}
*/
bool TreeTrainingBase::contains(std::string_view game_id, std::string_view dataset_id) const {
    return ledger_.count(ledger_key(game_id, dataset_id)) != 0;
}

/*
{
  責務: [
    make_edge_view: 辺の出所別統計へ出所の重みを掛けて合算した view を作る
  ]
  処理: [
    1: 重みが0以上の有限値であることを検証する
    2: 出所ごとの訪問数と評価値の合計に重みを掛けて足す
    3: 重み付き訪問数が正なら平均を計算する
  ]
  引数: [
    edge: 参照する辺 weights: 出所別の重み
  ]
  戻り値: [
    1: 重み付き view
  ]
  エラー: [
    重みが負または非有限なら std::invalid_argument を送出する
  ]
}
*/
EdgeView make_edge_view(const tree::PureTreeEdge& edge, const SourceWeights& weights) {
    for (const double weight : weights.weights) {
        if (!std::isfinite(weight) || weight < 0.0) {
            throw std::invalid_argument("source weight must be finite and non-negative");
        }
    }
    EdgeView view{};
    for (std::size_t index = 0; index < tree::kTreeSourceCount; ++index) {
        const tree::SourceStats& stats = edge.source_stats[index];
        view.weighted_visits += weights.weights[index] * static_cast<double>(stats.visits);
        view.weighted_value_sum += weights.weights[index] * stats.value_sum;
    }
    if (view.weighted_visits > 0.0) {
        view.mean_value = view.weighted_value_sum / view.weighted_visits;
    }
    return view;
}

} // namespace kadoka::shogi::tree_training
