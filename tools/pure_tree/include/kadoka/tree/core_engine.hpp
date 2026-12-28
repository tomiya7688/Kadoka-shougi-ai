#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/tree/pure_tree.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace kadoka::shogi::tree {

/*
{
  責務: [
    PureTreeEngineConfig: Pure Tree の着手選択の初期設定を保持する
  ]
  フィールド: [
    seed: 同点の並びを決める値
    candidate_budget: 調べる候補手数の上限（node_limit の指定がない時に使う）
    prior_visits: 少ない訪問の平均値を0へ寄せる加算訪問回数
    model_version: trace と Registry に残すモデルの版
    cancelled: 取消の確認。true を返したら打ち切る
  ]
}
*/
struct PureTreeEngineConfig {
    std::uint64_t seed{0};
    std::uint64_t candidate_budget{1000}; // 仮の初期値 #12（合法手の最大数より大きい値）
    double prior_visits{1.0};             // 仮の初期値 #12（固定条件の測定後に見直す）
    std::string model_version{"v1"};
    std::function<bool()> cancelled{};
};

/*
{
  責務: [
    tree_position_identity: 局面の識別子を作る
  ]
  処理: [
    1: SFEN から手数を除いた盤面・手番・持ち駒の文字列を返す（hash を使わないため衝突しない）
  ]
  引数: [
    position: 局面
  ]
  戻り値: [
    1: 局面識別子
  ]
}
*/
[[nodiscard]] std::string tree_position_identity(const Position& position);

/*
{
  責務: [
    record_game: 1局の着手列と結果を木へ蓄積する
  ]
  処理: [
    1: 空木なら開始局面をルートにし、そうでなければ開始局面とルートの一致を確認する
    2: 着手の合法性を確認しながら、履歴ごとのノードと辺を追加する
    3: 通ったノードは手番側、辺は着手側の視点で結果を加える
    4: 全て成功した場合だけ木を置き換える
  ]
  引数: [
    tree: 蓄積先
    start: 開始局面
    moves: 開始局面からの着手列
    winner: 勝者。引き分けは空
    source: 統計の出所
  ]
  戻り値: [
  ]
  エラー: [
    1: 開始局面の不一致・非合法手・局面識別子の食い違いは std::invalid_argument を送出し、木は変えない
  ]
}
*/
void record_game(PureTree& tree, const Position& start, std::span<const Move> moves, std::optional<Color> winner,
                 TreeSource source);

/*
{
  責務: [
    PureTreeEngine: 木の蓄積統計だけで着手を選ぶ Engine
  ]
  フィールド: [
    tree_: 参照する木 config_: 初期設定
  ]
  補足: [
    登録名は tomiya pure tree。UCT/PUCT・学習・自動調整は行わない。depth_limit は検査だけして使わない
  ]
}
*/
class PureTreeEngine final : public Engine {
  public:
    /*
{
  責務: [
    PureTreeEngine::PureTreeEngine: 木と設定を保持する
  ]
  処理: [
    1: 木と設定を検証して保持する
  ]
  引数: [
    tree: 参照する木（空木も可） config: 初期設定
  ]
  戻り値: [
  ]
  エラー: [
    1: 不正な木・prior_visits・model_version は std::invalid_argument を送出する
  ]
}
*/
    explicit PureTreeEngine(PureTree tree = PureTree::empty(), PureTreeEngineConfig config = {});
    /*
{
  責務: [
    PureTreeEngine::name: 登録名を返す
  ]
  処理: [
    1: 固定の名前を返す
  ]
  引数: [
  ]
  戻り値: [
    1: tomiya pure tree
  ]
}
*/
    [[nodiscard]] std::string name() const override;
    /*
{
  責務: [
    PureTreeEngine::search: 履歴なしの局面から手を選ぶ
  ]
  処理: [
    1: 局面だけの履歴を作り、履歴つき探索へ委譲する
  ]
  引数: [
    position: 局面 limits: 制限
  ]
  戻り値: [
    1: 選択結果
  ]
}
*/
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;
    /*
{
  責務: [
    PureTreeEngine::search: 履歴でノードを特定し、蓄積統計から手を選ぶ
  ]
  処理: [
    1: 詰み・合法手なしなら投了を返す
    2: 履歴をルートから辿ってノードを特定する
    3: 記録のある手を先に、予算・時間・取消の範囲で候補を評価する
    4: 平均値を加算訪問回数で0へ寄せた値、訪問回数、seed の順で選ぶ
  ]
  引数: [
    request: 局面・制限・履歴
  ]
  戻り値: [
    1: 着手（終局は Resign）、評価値（千分率）、調べた候補数、info の停止理由と trace
  ]
  エラー: [
    1: 履歴が空か末尾不一致、または depth_limit が0なら std::invalid_argument を送出する
  ]
}
*/
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;
    /*
{
  責務: [
    PureTreeEngine::history_aware: 履歴を使うことを示す
  ]
  処理: [
    1: true を返す
  ]
  引数: [
  ]
  戻り値: [
    1: 常に true
  ]
}
*/
    [[nodiscard]] bool history_aware() const override;

  private:
    PureTree tree_{};
    PureTreeEngineConfig config_{};
};

/*
{
  責務: [
    make_registry_participant: Pure Tree 個体の Registry 参加者情報を作る
  ]
  処理: [
    1: 設定と木の内容の checksum から個体の版と設定 hash を作る
    2: 参加者情報を検証して ID を付ける
  ]
  引数: [
    tree: 使う木 config: 設定
  ]
  戻り値: [
    1: family は pure_tree、model_id は tomiya-pure-tree の参加者
  ]
  エラー: [
    1: 登録条件を満たさない場合は std::invalid_argument を送出する
  ]
}
*/
[[nodiscard]] best::Participant make_registry_participant(const PureTree& tree, const PureTreeEngineConfig& config);

} // namespace kadoka::shogi::tree
