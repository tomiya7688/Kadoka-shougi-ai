#pragma once

// {
//   責務: [探索木の子ノード統計から次に訪問する子を選ぶ、交換可能な探索戦略の境界を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace kadoka::tree_strategy {

// {
//   責務: [ChildStats: 1つの子ノードの訪問回数・価値の合計・事前確率を保持する],
//   フィールド: [visits: 訪問回数] [value_sum: 価値の合計（手番視点）] [prior: 事前確率（0以上の有限値。PUCTで使う）]
// }
struct ChildStats {
    std::uint32_t visits = 0;
    double value_sum = 0.0;
    double prior = 0.0;

    // {
    //   責務: [mean_value: 平均価値を返す。未訪問は0],
    //   処理: [1: 訪問0なら0を返す] [2: 合計を訪問数で割る],
    //   引数: [なし],
    //   戻り値: [mean: 平均価値],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double mean_value() const noexcept;
};

// {
//   責務: [TreeSearchStrategy: 子ノード統計から1つの子を選ぶ共通インターフェース],
//   処理: [1: 子の統計を検証する] [2: 方式のスコアで最大の子の添字を返す（同点は先の添字）]
// }
class TreeSearchStrategy {
  public:
    // {
    //   責務: [~TreeSearchStrategy: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~TreeSearchStrategy() = default;

    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: 方式の名前]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [select_child: 次に訪問する子の添字を選ぶ],
    //   処理: [1: 事前確率と統計を検証する] [2: 方式のスコアを計算する] [3: 最大の添字を返す],
    //   引数: [children: 子ノードの統計（空でもよい）],
    //   戻り値: [index: 選んだ子の添字。子が無ければ nullopt],
    //   エラー: [事前確率が負または非有限ならinvalid_argument]
    // }
    [[nodiscard]] virtual std::optional<std::size_t> select_child(std::span<const ChildStats> children) const = 0;
};

// {
//   責務: [backup: 選んだ子の訪問回数と価値の合計を1回分更新する（visit/value update）],
//   処理: [1: 訪問回数を1増やす] [2: 価値を合計に加える],
//   引数: [child: 更新する子の統計] [value: 今回の価値（有限値）],
//   戻り値: [],
//   副作用: [childの訪問回数と価値の合計が変わる],
//   エラー: [価値が非有限ならinvalid_argument]
// }
void backup(ChildStats& child, double value);

// {
//   責務: [UctStrategy: UCB1型の探索項で子を選ぶ（参照実装）],
//   処理: [1: 未訪問の子を最優先する] [2: 平均価値と c * sqrt(ln N / n) の和で比べる]
//   フィールド: [exploration_: 探索項の係数 c（0以上の有限値）]
// }
class UctStrategy final : public TreeSearchStrategy {
  public:
    // {
    //   責務: [UctStrategy: 探索係数を指定して作る],
    //   引数: [exploration: 探索係数 c（0以上の有限値）],
    //   戻り値: [strategy: 作った戦略],
    //   エラー: [cが負または非有限ならinvalid_argument]
    // }
    explicit UctStrategy(double exploration);

    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: "uct"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [select_child: UCTのスコアが最大の子を選ぶ],
    //   引数: [children: 子ノードの統計],
    //   戻り値: [index: 選んだ子の添字。子が無ければ nullopt],
    //   エラー: [事前確率が負または非有限ならinvalid_argument]
    // }
    [[nodiscard]] std::optional<std::size_t> select_child(std::span<const ChildStats> children) const override;

  private:
    double exploration_;
};

// {
//   責務: [PuctStrategy: 事前確率（prior hook）を重みに使うPUCTの探索項で子を選ぶ],
//   処理: [1: 平均価値と c * prior * sqrt(N) / (1 + n) の和で比べる] [2: 事前確率が0の子は探索項が0になる],
//   フィールド: [exploration_: 探索係数 c（0以上の有限値）]
// }
class PuctStrategy final : public TreeSearchStrategy {
  public:
    // {
    //   責務: [PuctStrategy: 探索係数を指定して作る],
    //   引数: [exploration: 探索係数 c（0以上の有限値）],
    //   戻り値: [strategy: 作った戦略],
    //   エラー: [cが負または非有限ならinvalid_argument]
    // }
    explicit PuctStrategy(double exploration);

    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: "puct"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [select_child: PUCTのスコアが最大の子を選ぶ],
    //   引数: [children: 子ノードの統計（prior必須）],
    //   戻り値: [index: 選んだ子の添字。子が無ければ nullopt],
    //   エラー: [事前確率が負または非有限ならinvalid_argument]
    // }
    [[nodiscard]] std::optional<std::size_t> select_child(std::span<const ChildStats> children) const override;

  private:
    double exploration_;
};

} // namespace kadoka::tree_strategy
