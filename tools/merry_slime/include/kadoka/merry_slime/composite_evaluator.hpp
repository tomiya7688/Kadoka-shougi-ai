#pragma once

// {
//   責務: [ScoreFusion と同じ設定（scale・weight・confidence）を起動時に係数へ解決し、αβの葉で使う合成評価関数を提供する（Issue #16）],
//   依存: [kadoka_shogi_alpha_beta（Evaluator）] [kadoka_shogi_score_fusion（FusionInput の意味）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <memory>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [EvaluatorComponent: 合成する評価成分1つの設定を保持する],
//   フィールド: [evaluator: 評価関数] [scale: 正規化の除数（正の有限値）] [weight: 重み（0以上の有限値）] [confidence: 信頼度（0以上1以下）]
// }
struct EvaluatorComponent {
    std::shared_ptr<const alpha_beta::Evaluator> evaluator;
    double scale = 100.0;
    double weight = 1.0;
    double confidence = 1.0;
};

// {
//   責務: [CompositeEvaluator: 複数の評価成分を固定の係数で合成する、探索の hot path 用の Evaluator],
//   処理: [1: 構築時に各成分を検証し、weight × confidence / (scale × 有効重みの合計) を係数にする] [2: 評価時は係数との積和を cp（×100）にする],
//   フィールド: [terms_: 評価関数と係数の組（有効重みが0の成分は除く）],
//   補足: [WeightedFusion の結果×100 を四捨五入した値と一致する] [ノードごとの確保はしない]
//   [詰みの評価と混同しないよう ±kMateScore/2 に収める]
// }
class CompositeEvaluator final : public alpha_beta::Evaluator {
  public:
    // {
    //   責務: [CompositeEvaluator: 成分の列を検証して係数へ解決する],
    //   引数: [components: 評価成分の列],
    //   戻り値: [evaluator: 作った合成評価],
    //   エラー: [std::invalid_argument: 成分が null、scale・weight・confidence が範囲外、有効重みの合計が0の場合]
    // }
    explicit CompositeEvaluator(std::vector<EvaluatorComponent> components);

    // {
    //   責務: [evaluate: 成分の値を係数で足し合わせる],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の cp 相当の整数],
    //   副作用: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    // {
    //   責務: [Term: 解決済みの成分を保持する],
    //   フィールド: [evaluator: 評価関数] [coefficient: 成分の値に掛ける係数]
    // }
    struct Term {
        std::shared_ptr<const alpha_beta::Evaluator> evaluator;
        double coefficient = 0.0;
    };

    std::vector<Term> terms_;
};

} // namespace kadoka::merry_slime
