#pragma once

// {
//   責務: [ML評価と手書き評価などの複数の評価値を、候補手1つ分のスコアへ統合する交換可能なFusionを提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace kadoka::score_fusion {

// {
//   責務: [FusionInput: 1つの評価成分（ML・手書き等）の値と、統合時の重みと信頼度を保持する],
//   フィールド: [value: 評価値（有限値。無ければ欠損として扱う）] [scale: 正規化のための尺度（正の有限値。value/scaleで正規化する）]
//              [weight: 成分の重み（0以上の有限値）] [confidence: 信頼度（0以上1以下の有限値。重みに掛ける）]
//              [nodes: 評価に使った探索ノード数（確信度の根拠用。統合の値には使わない。#16）]
// }
struct FusionInput {
    std::optional<double> value;
    double scale = 1.0;
    double weight = 1.0;
    double confidence = 1.0;
    std::uint64_t nodes = 0;
};

// {
//   責務: [ScoreFusion: 複数の成分の評価を1つのスコアへ統合する共通インターフェース],
//   処理: [1: 成分を検証する] [2: 欠損を除いて統合する] [3: 統合できなければnullopt]
// }
class ScoreFusion {
  public:
    // {
    //   責務: [~ScoreFusion: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~ScoreFusion() = default;

    // {
    //   責務: [name: 統合方式の表示名を返す],
    //   戻り値: [name: 方式の名前]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [fuse: 成分の評価を1つのスコアへ統合する],
    //   引数: [inputs: 成分の評価の列（欠損を含んでよい）],
    //   戻り値: [score: 統合したスコア。使える成分が無ければ nullopt],
    //   エラー: [尺度・重み・信頼度・評価値が不正ならinvalid_argument]
    // }
    [[nodiscard]] virtual std::optional<double> fuse(std::span<const FusionInput> inputs) const = 0;
};

// {
//   責務: [WeightedFusion: 正規化した評価の、重みと信頼度を掛けた加重平均を返す（参照実装）],
//   処理: [1: 欠損の成分を外す] [2: 各成分の値を尺度で割る] [3: 有効重み（重み×信頼度）で加重平均する],
//   フィールド: [なし（状態を持たない）]
// }
class WeightedFusion final : public ScoreFusion {
  public:
    // {
    //   責務: [name: 統合方式の表示名を返す],
    //   戻り値: [name: "weighted"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [fuse: 欠損を除いた有効重みの加重平均を返す],
    //   処理: [1: 各成分を検証する] [2: 欠損を外す] [3: 有効重みの合計が0なら nullopt を返す] [4: 加重平均を返す],
    //   引数: [inputs: 成分の評価の列],
    //   戻り値: [score: 加重平均。使える成分が無ければ nullopt],
    //   エラー: [尺度・重み・信頼度・評価値が不正ならinvalid_argument]
    // }
    [[nodiscard]] std::optional<double> fuse(std::span<const FusionInput> inputs) const override;
};

} // namespace kadoka::score_fusion
