#pragma once

// {
//   責務: [相手の応手ごとの評価から、平均より厳しい応手を重視する危険度（risk）を測る交換可能な探索戦略を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace kadoka::risk_search {

// {
//   責務: [kProvisionalCvarAlpha: CvarStrategy に渡す alpha の推奨値（仮の値（#54））を保持する],
//   補足: [合成データの推定値で、対局評価の実測後に見直す。コンストラクタの既定引数にはしない]
// }
inline constexpr double kProvisionalCvarAlpha = 0.1; // 仮の値（#54）

// {
//   責務: [RiskSearchStrategy: 応手ごとの評価の列を1つの危険度つきの評価へまとめる共通インターフェース],
//   処理: [1: 評価の列を検証する] [2: 方式に従って厳しい側の値を集約する]
// }
class RiskSearchStrategy {
  public:
    // {
    //   責務: [~RiskSearchStrategy: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~RiskSearchStrategy() = default;

    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: 方式の名前]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [aggregate: 応手ごとの評価（手番側から見て高いほど良い）を集約する],
    //   処理: [1: 評価が有限かを確かめる] [2: 方式に従って厳しい側の値を求める],
    //   引数: [replies: 応手ごとの評価の列],
    //   戻り値: [value: 集約した評価。応手が無ければ nullopt],
    //   エラー: [非有限の評価があればinvalid_argument]
    // }
    [[nodiscard]] virtual std::optional<double> aggregate(std::span<const double> replies) const = 0;
};

// {
//   責務: [WorstCaseStrategy: 応手の中で最も悪い評価を返す（最悪ケースの参照実装）],
//   処理: [1: 有限性を検証する] [2: 最小値を返す],
//   フィールド: [なし（状態を持たない）]
// }
class WorstCaseStrategy final : public RiskSearchStrategy {
  public:
    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: "worst_case"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [aggregate: 最小値を返す],
    //   引数: [replies: 応手ごとの評価の列],
    //   戻り値: [value: 最小値。応手が無ければ nullopt],
    //   エラー: [非有限の評価があればinvalid_argument]
    // }
    [[nodiscard]] std::optional<double> aggregate(std::span<const double> replies) const override;
};

// {
//   責務: [CvarStrategy: 最も悪い alpha の割合の応手の平均（条件付きVaR）を返す（CVaRの参照実装）],
//   処理: [1: 評価を昇順に並べる] [2: 件数に alpha を掛けて切り上げた数（1以上）を数える] [3: その数だけの平均を返す],
//   フィールド: [alpha_: 悪い側の割合（0より大きく1以下の有限値。1は全体の平均）]
// }
class CvarStrategy final : public RiskSearchStrategy {
  public:
    // {
    //   責務: [CvarStrategy: 割合 alpha を指定して作る],
    //   引数: [alpha: 悪い側の割合（0より大きく1以下の有限値）],
    //   戻り値: [strategy: 作った戦略],
    //   エラー: [alphaが範囲外または非有限ならinvalid_argument]
    // }
    explicit CvarStrategy(double alpha);

    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: "cvar"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [aggregate: 悪い側 alpha の割合の平均を返す],
    //   引数: [replies: 応手ごとの評価の列],
    //   戻り値: [value: 平均。応手が無ければ nullopt],
    //   エラー: [非有限の評価があればinvalid_argument]
    // }
    [[nodiscard]] std::optional<double> aggregate(std::span<const double> replies) const override;

  private:
    double alpha_;
};

// {
//   責務: [select_safest: 各候補手の応手評価を危険度の方式で集約し、最も良い候補手の添字を返す],
//   処理: [1: 候補手ごとに集約する] [2: 応手が無い候補は除く] [3: 最大の添字を返す（同点は先）],
//   引数: [strategy: 危険度の方式] [replies_per_move: 候補手ごとの応手評価の列],
//   戻り値: [index: 選んだ候補手の添字。使える候補が無ければ nullopt],
//   エラー: [非有限の評価があればinvalid_argument]
// }
std::optional<std::size_t> select_safest(const RiskSearchStrategy& strategy,
                                         std::span<const std::span<const double>> replies_per_move);

} // namespace kadoka::risk_search
