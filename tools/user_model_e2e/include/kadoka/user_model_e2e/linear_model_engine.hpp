#pragma once

// {
//   責務: [線形モデルの指し手評価と、その評価で指すEngineを定義する],
//   依存: [kadoka_shogi_core（合法手・局面）, kadoka_shogi_runtime（Engine）]
// }

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::user_model_e2e {

using shogi::Engine;
using shogi::Move;
using shogi::Position;
using shogi::SearchLimits;
using shogi::SearchResult;

// {
//   責務: [move_feature_count: 指し手特徴量の次元数を返す（学習データと推論で共有する）],
//   戻り値: [count: 特徴量の個数]
// }
inline constexpr std::size_t kMoveFeatureCount = 6;

// {
//   責務: [move_features: 局面で指し手を6個の数値特徴量にする],
//   処理: [1: 打ちかどうか・成りかどうかを0か1にする] [2: 移動先・移動元の筋と段を0から1へ正規化する（打ちは移動元を0にする）],
//   引数: [position: 指し手が指される局面（現時点では特徴量の計算に使わない）] [move: 対象の指し手],
//   戻り値: [features: kMoveFeatureCount個の特徴量]
// }
[[nodiscard]] std::vector<double> move_features(const Position& position, const Move& move);

// {
//   責務: [LinearModelEngine: 線形モデルで合法手を採点し、最高点の手を指す],
//   処理: [1: 合法手を列挙する] [2: 各手の特徴量と重みの内積にバイアスを足す] [3: 最高点の手を選ぶ（同点は先に列挙された手）],
//   フィールド: [weights_: 学習済みの重み] [bias_: 学習済みのバイアス] [name_: 表示名]
// }
class LinearModelEngine final : public Engine {
  public:
    // {
    //   責務: [LinearModelEngine: 学習済みの重みで採点するEngineを作る],
    //   処理: [1: 重みの個数が特徴量数と一致することを確かめる] [2: 重みとバイアスを保存する],
    //   引数: [weights: 学習済みの重み] [bias: 学習済みのバイアス] [name: 表示名],
    //   戻り値: [engine: 指し手を選べるEngine],
    //   エラー: [std::invalid_argument: 重みの個数が特徴量数と違う場合]
    // }
    LinearModelEngine(std::vector<double> weights, double bias, std::string name);

    // {
    //   責務: [name: Engineの表示名を返す],
    //   戻り値: [name: 表示名]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 合法手の中で採点が最も高い手を返す],
    //   処理: [1: 合法手を列挙する] [2: 採点して最高点の手を選ぶ] [3: 結果に手と点数を入れる],
    //   引数: [position: 現在の局面] [limits: 探索上限（この評価では使わない）],
    //   戻り値: [result: 選んだ手と点数],
    //   副作用: [なし]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    // {
    //   責務: [score: 指し手1つの採点値を計算する],
    //   引数: [position: 局面] [move: 指し手],
    //   戻り値: [score: 内積とバイアスの和]
    // }
    [[nodiscard]] double score(const Position& position, const Move& move) const;

    std::vector<double> weights_{};
    double bias_{0.0};
    std::string name_{};
};

// {
//   責務: [FirstLegalEngine: 参照対戦相手として、合法手の先頭を指す],
//   処理: [1: 合法手を列挙する] [2: 先頭の手を返す],
//   フィールド: [なし]
// }
class FirstLegalEngine final : public Engine {
  public:
    // {
    //   責務: [name: Engineの表示名を返す],
    //   戻り値: [name: 表示名]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 合法手の先頭を返す],
    //   処理: [1: 合法手を列挙する] [2: 先頭の手を結果に入れる],
    //   引数: [position: 現在の局面] [limits: 探索上限（使わない）],
    //   戻り値: [result: 先頭の合法手],
    //   副作用: [なし]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;
};

// {
//   責務: [IllegalFirstEngine: 不正手の後も対局が続くことを確かめるため、最初の1手だけ不正手を返して以降は内側のEngineに委ねる],
//   処理: [1: 初回は初期局面で指せない手を返す] [2: 2回目以降は内側のEngineに探索を委ねる],
//   フィールド: [inner_: 委ね先のEngine（所有しない）] [calls_: 探索回数],
//   副作用: [calls_ を増やす]
// }
class IllegalFirstEngine final : public Engine {
  public:
    // {
    //   責務: [illegal_opening_move: 初回に返す不正手（初期局面で歩を2マス進める手）を返す],
    //   戻り値: [move: 不正手]
    // }
    [[nodiscard]] static Move illegal_opening_move();

    // {
    //   責務: [IllegalFirstEngine: 委ね先のEngineを受け取って初期化する],
    //   引数: [inner: 委ね先のEngine。このオブジェクトより長く生存させる],
    //   戻り値: [engine: 初回だけ不正手を返すEngine]
    // }
    explicit IllegalFirstEngine(Engine& inner);

    // {
    //   責務: [name: Engineの表示名を返す],
    //   戻り値: [name: 表示名]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 初回は不正手、以降は内側のEngineの結果を返す],
    //   処理: [1: 探索回数を数える] [2: 初回は不正手を返す] [3: 以降は内側に委ねる],
    //   引数: [position: 現在の局面] [limits: 探索上限],
    //   戻り値: [result: 探索結果],
    //   副作用: [calls_ を増やす]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    Engine& inner_;
    unsigned calls_{0};
};

} // namespace kadoka::user_model_e2e
