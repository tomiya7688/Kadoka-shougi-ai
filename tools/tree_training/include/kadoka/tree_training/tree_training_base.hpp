#pragma once

#include "kadoka/tree/pure_tree.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace kadoka::shogi::tree_training {

/*
{
  責務: [
    Outcome: 辺の着手を指した側から見た対局結果を表す
  ]
  補足: [
    勝ち・負け・引き分けの3値。数値の並びは変更しない
  ]
}
*/
enum class Outcome : std::uint8_t {
    win = 0,
    loss = 1,
    draw = 2,
};

/*
{
  責務: [
    EdgeVisit: 対局の1手分の訪問を、既存の辺IDと結果・評価値で表す
  ]
  フィールド: [
    edge_id: 訪問した既存辺の識別子 outcome: 着手側から見た結果 value: 着手側から見た評価値（-1以上1以下の有限値）
  ]
  補足: [
    辺は既に木に存在している必要がある。新しい辺や節は作らない
  ]
}
*/
struct EdgeVisit {
    std::string edge_id{};
    Outcome outcome{Outcome::draw};
    double value{0.0};
};

/*
{
  責務: [
    GameRecord: 1局分の訪問列と出所・識別子を保持する
  ]
  フィールド: [
    game_id: 対局の識別子 dataset_id: 由来データセットの識別子 source: 統計の出所 visits: 訪問列（空不可、同一辺の重複不可）
  ]
  補足: [
    game_id と dataset_id の組で二重加算を防ぐ
  ]
}
*/
struct GameRecord {
    std::string game_id{};
    std::string dataset_id{};
    tree::TreeSource source{tree::TreeSource::self};
    std::vector<EdgeVisit> visits{};
};

/*
{
  責務: [
    ApplyStatus: 対局の適用結果を表す
  ]
  補足: [
    applied は統計を加算した、duplicate は既に適用済みのため何も変えなかったことを表す
  ]
}
*/
enum class ApplyStatus : std::uint8_t {
    applied = 0,
    duplicate = 1,
};

/*
{
  責務: [
    TreeTrainingBase: Pure Tree の辺統計を、対局ごとに出所別へ加算する学習の基盤を提供する
  ]
  フィールド: [
    tree_: 更新対象の Pure Tree
    ledger_: 適用済みの game_id と dataset_id の組の索引
  ]
  処理: [
    1: 対局を検証し、二重適用なら何も変えない
    2: 検証済みの対局から新しい木を組み立て、木全体を検証する
    3: 検証が通った場合だけ木と索引を差し替える（失敗時は変更しない）
  ]
  補足: [
    既存の Pure Tree v1 形式を変えない。節の統計は変更せず、辺の統計のみ加算する。
    索引は永続化しない（後続の課題）
  ]
}
*/
class TreeTrainingBase {
  public:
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
    explicit TreeTrainingBase(tree::PureTree tree);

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
    ApplyStatus apply(const GameRecord& game);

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
    [[nodiscard]] bool contains(std::string_view game_id, std::string_view dataset_id) const;

    /*
{
  責務: [
    TreeTrainingBase::tree: 現在の Pure Tree を読み取り専用で参照する
  ]
  処理: [
    1: 現在の木を返す
  ]
  引数: [
  ]
  戻り値: [
    1: 現在の Pure Tree
  ]
}
*/
    [[nodiscard]] const tree::PureTree& tree() const noexcept {
        return tree_;
    }

    /*
{
  責務: [
    TreeTrainingBase::applied_count: 適用済みの対局数を返す
  ]
  処理: [
    1: 索引の件数を返す
  ]
  引数: [
  ]
  戻り値: [
    1: 適用済みの対局数
  ]
}
*/
    [[nodiscard]] std::size_t applied_count() const noexcept {
        return ledger_.size();
    }

  private:
    tree::PureTree tree_;
    std::unordered_set<std::string> ledger_{};
};

/*
{
  責務: [
    SourceWeights: 出所ごとの重みを保持し、生統計を壊さずに view を作るための係数とする
  ]
  フィールド: [
    weights: TreeSource の添字で並べた重み（0以上の有限値）
  ]
  補足: [
    既定は全出所 1.0。生統計は変更しない
  ]
}
*/
struct SourceWeights {
    std::array<double, tree::kTreeSourceCount> weights{1.0, 1.0, 1.0, 1.0, 1.0};
};

/*
{
  責務: [
    EdgeView: 出所の重みを掛けて合算した辺の読み取り専用の view を表す
  ]
  フィールド: [
    weighted_visits: 重み付き訪問数 weighted_value_sum: 重み付き評価値の合計 mean_value: 重み付き平均評価値（訪問0なら0）
  ]
  補足: [
    生統計の再計算ではなく、読み取り時にだけ作る
  ]
}
*/
struct EdgeView {
    double weighted_visits{0.0};
    double weighted_value_sum{0.0};
    double mean_value{0.0};
};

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
EdgeView make_edge_view(const tree::PureTreeEdge& edge, const SourceWeights& weights);

} // namespace kadoka::shogi::tree_training
