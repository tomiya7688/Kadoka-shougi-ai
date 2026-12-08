#pragma once

// {
//   責務: [学習出力の候補手スコアから、実際に指す手を選ぶ差し替え可能なSelectorを提供する],
//   依存: [kadoka_shogi_core（Move）]
// }

#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace kadoka::move_selector {

using shogi::Move;

// {
//   責務: [ScoredMove: 候補手と、その学習出力のスコアを組にする],
//   フィールド: [move: 候補の指し手] [score: 有限の実数のスコア（大きいほど良い）]
// }
struct ScoredMove {
    Move move{};
    double score = 0.0;
};

// {
//   責務: [MoveSelector: スコア付き候補から1手を選ぶ共通インターフェース],
//   処理: [1: 有限のスコアだけを候補として扱う] [2: 方式に従って1手を選ぶ] [3: 候補が無ければ nullopt を返す]
// }
class MoveSelector {
  public:
    // {
    //   責務: [~MoveSelector: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~MoveSelector() = default;

    // {
    //   責務: [name: 方式の表示名を返す（ログと設定の記録に使う）],
    //   戻り値: [name: 方式の名前]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [select: スコア付き候補から1手を選ぶ],
    //   処理: [1: 有限のスコアを持つ候補だけを残す] [2: 方式に従って1手を選ぶ],
    //   引数: [candidates: スコア付きの候補手（順序は呼び出し側の決めた順）],
    //   戻り値: [move: 選んだ手。有効な候補が無ければ nullopt]
    // }
    [[nodiscard]] virtual std::optional<Move> select(std::span<const ScoredMove> candidates) = 0;
};

// {
//   責務: [ArgmaxSelector: 最もスコアが高い手を選ぶ（同点は先に並んだ手）],
//   処理: [1: 有限のスコアを持つ候補を走査する] [2: 最高点を更新するときだけ採用する],
//   フィールド: [なし（状態を持たない）]
// }
class ArgmaxSelector final : public MoveSelector {
  public:
    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: "argmax"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [select: 最高点の手を返す],
    //   処理: [1: 有限のスコアだけを見る] [2: 同点は先の候補を残す],
    //   引数: [candidates: スコア付きの候補手],
    //   戻り値: [move: 最高点の手。無ければ nullopt]
    // }
    [[nodiscard]] std::optional<Move> select(std::span<const ScoredMove> candidates) override;
};

// {
//   責務: [TopKSelector: 上位k手の中から、seedで決まる一様な抽選で1手を選ぶ],
//   処理: [1: 有限のスコアを持つ候補をスコア降順（同点は先の候補順）に並べる] [2: 上位k手（候補がk未満なら全部）を残す] [3: 乱数で1手を選ぶ],
//   フィールド: [k_: 上位の個数] [rng_: 決定的な乱数源（seedで初期化する）]
// }
class TopKSelector final : public MoveSelector {
  public:
    // {
    //   責務: [TopKSelector: 上位k手の抽選器を作る],
    //   処理: [1: kが1以上か確かめる] [2: seedで乱数源を初期化する],
    //   引数: [k: 上位の個数（1以上）] [seed: 乱数のseed],
    //   戻り値: [selector: 抽選器],
    //   エラー: [std::invalid_argument: kが0の場合]
    // }
    TopKSelector(std::size_t k, std::uint64_t seed);

    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: "top_k"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [select: 上位k手から乱数で1手を選ぶ],
    //   処理: [1: 有限のスコアを持つ候補を降順に並べる] [2: 上位k手を残す] [3: 乱数で1つ選ぶ],
    //   引数: [candidates: スコア付きの候補手],
    //   戻り値: [move: 選んだ手。無ければ nullopt],
    //   副作用: [乱数源の状態が進む]
    // }
    [[nodiscard]] std::optional<Move> select(std::span<const ScoredMove> candidates) override;

  private:
    std::size_t k_;
    std::mt19937_64 rng_;
};

// {
//   責務: [FallbackSelector: 主の選択が手を返さないとき、代わりの選択器で指す],
//   処理: [1: 主の選択器で選ぶ] [2: 手が無ければ代わりの選択器で選ぶ],
//   フィールド: [primary_: 主の選択器] [fallback_: 代わりの選択器]
// }
class FallbackSelector final : public MoveSelector {
  public:
    // {
    //   責務: [FallbackSelector: 主と代わりの選択器を組み合わせる],
    //   引数: [primary: 主の選択器（空でないこと）] [fallback: 代わりの選択器（空でないこと）],
    //   戻り値: [selector: 組み合わせた選択器],
    //   エラー: [std::invalid_argument: どちらかが空の場合]
    // }
    FallbackSelector(std::unique_ptr<MoveSelector> primary, std::unique_ptr<MoveSelector> fallback);

    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: 主と代わりの名前を組にした表示名]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [select: 主で選び、無ければ代わりで選ぶ],
    //   引数: [candidates: スコア付きの候補手],
    //   戻り値: [move: 選んだ手。両方が無ければ nullopt],
    //   副作用: [主と代わりの乱数源の状態が進むことがある]
    // }
    [[nodiscard]] std::optional<Move> select(std::span<const ScoredMove> candidates) override;

  private:
    std::unique_ptr<MoveSelector> primary_;
    std::unique_ptr<MoveSelector> fallback_;
};

} // namespace kadoka::move_selector
