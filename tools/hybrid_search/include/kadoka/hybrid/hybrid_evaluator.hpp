#pragma once

/*
{
  "責務": {"hybrid_evaluator.hpp": "手書き評価と学習評価を ScoreFusion で融合する境界を提供する（Issue #204）"},
  "補足": ["仕様は doc/ai/HYBRID_ADAPTIVE_SEARCH_V1.md を参照する"]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <optional>

namespace kadoka::hybrid {

/*
{
  "責務": {"kMaxEvaluationCp": "融合後の評価値が詰み点と混ざらないための絶対値の上限（cp）"}
}
*/
inline constexpr int kMaxEvaluationCp = alpha_beta::kMateScore / 2;

/*
{
  "責務": {"LearnedEvaluation": "学習評価1回分の出力を表す"},
  "フィールド": {"value_cp": "手番側の視点のcp値（winrate等からの変換は学習側adapterが行う）", "confidence": "学習器の信頼度（0以上1以下）", "policy_entropy": "最大entropyで正規化した値（0以上1以下）。提供できなければ空"}
}
*/
struct LearnedEvaluation {
    double value_cp = 0.0;
    double confidence = 1.0;
    std::optional<double> policy_entropy{};
};

/*
{
  "責務": {"LearnedEvaluator": "学習済み評価の差し替え境界。checkpointは探索開始時に固定して生成する"},
  "フィールド": {}
}
*/
class LearnedEvaluator {
  public:
    /*
    {
      "責務": {"~LearnedEvaluator": "派生クラスを安全に破棄する"},
      "処理": ["派生クラスを安全に破棄する"],
      "引数": {},
      "戻り値": []
    }
    */
    virtual ~LearnedEvaluator() = default;

    /*
    {
      "責務": {"evaluate": "局面の学習評価を返す"},
      "処理": ["局面の学習評価を返す"],
      "引数": {"position": "評価する局面"},
      "戻り値": {"evaluation": "評価。モデルが無い・評価できない場合は空"}
    }
    */
    [[nodiscard]] virtual std::optional<LearnedEvaluation> evaluate(const shogi::Position& position) const = 0;
};

/*
{
  "責務": {"HybridConfig": "融合の重みと不一致度の尺度を保持する"},
  "フィールド": {"handcrafted_weight": "手書き評価の重み（正の値。fallback先を常に残す）", "learned_weight": "学習評価の重み（0以上）", "min_learned_confidence": "これ未満の学習評価は欠損として扱う", "disagreement_reference_cp": "不一致度が0.5になる評価差（cp）"}
}
*/
struct HybridConfig {
    double handcrafted_weight = 1.0;          // 仮の値 #204
    double learned_weight = 1.0;              // 仮の値 #204
    double min_learned_confidence = 0.0;      // 仮の値 #204
    double disagreement_reference_cp = 200.0; // 仮の値 #204
};

/*
{
  "責務": {"HybridScore": "融合の内訳を保持する（教師データと診断で静的評価と学習評価を区別する）"},
  "フィールド": {"handcrafted_cp": "手書き評価（欠損なら空）", "learned_cp": "有効な形式の学習評価（低confidenceで未使用でも記録する）", "fused_cp": "融合値（両方欠損なら空）", "disagreement": "両方を融合に使った時の不一致度（0以上1未満）", "policy_entropy": "融合に使った学習評価のentropy", "learned_used": "学習評価を融合に使ったか", "learned_rejected": "学習評価が非有限値・範囲外で破棄されたか"}
}
*/
struct HybridScore {
    std::optional<int> handcrafted_cp{};
    std::optional<double> learned_cp{};
    std::optional<int> fused_cp{};
    std::optional<double> disagreement{};
    std::optional<double> policy_entropy{};
    bool learned_used = false;
    bool learned_rejected = false;
};

/*
{
  "責務": {"validate": "融合設定が使える値かを確かめる"},
  "処理": ["融合設定が使える値かを確かめる"],
  "引数": {"config": "検査する設定"},
  "戻り値": [],
  "エラー": {"std::invalid_argument": "非有限値または範囲外"}
}
*/
void validate(const HybridConfig& config);

/*
{
  "責務": {"fuse_hybrid": "手書き評価と学習評価をScoreFusionで合成する"},
  "処理": ["非有限値・範囲外の学習評価を破棄する", "学習重み0または低confidenceの学習評価を融合から外す", "cp尺度のまま融合し、詰み点と混ざらない範囲に丸める", "両方を使った場合は不一致度 |h-l| / (|h-l| + 基準) を求める"],
  "引数": {"handcrafted_cp": "手書き評価", "learned": "学習評価", "config": "融合設定", "fusion": "融合方式"},
  "戻り値": {"score": "融合の内訳"},
  "エラー": {"std::invalid_argument": "設定が不正"}
}
*/
[[nodiscard]] HybridScore fuse_hybrid(std::optional<int> handcrafted_cp,
                                      const std::optional<LearnedEvaluation>& learned, const HybridConfig& config,
                                      const score_fusion::ScoreFusion& fusion);

/*
{
  "責務": {"HybridEvaluator": "融合した評価を既存のαβ探索の Evaluator として提供する"},
  "フィールド": {"handcrafted_": "手書き評価", "learned_": "学習評価（無ければnullptr）", "fusion_": "融合方式", "config_": "融合設定"},
  "補足": ["参照先の寿命は呼び出し側が保証する"]
}
*/
class HybridEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": {"HybridEvaluator": "部品を借用して構築する"},
      "処理": ["部品を借用して構築する"],
      "引数": {"handcrafted": "手書き評価", "learned": "学習評価（nullptr可）", "fusion": "融合方式", "config": "融合設定"},
      "戻り値": [],
      "エラー": {"std::invalid_argument": "設定が不正"}
    }
    */
    HybridEvaluator(const alpha_beta::Evaluator& handcrafted, const LearnedEvaluator* learned,
                    const score_fusion::ScoreFusion& fusion, const HybridConfig& config = {});

    /*
    {
      "責務": {"evaluate": "手番側の視点の融合評価を返す"},
      "処理": ["手番側の視点の融合評価を返す"],
      "引数": {"position": "評価する局面"},
      "戻り値": {"score": "融合値。学習評価が使えなければ手書き評価"}
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    /*
    {
      "責務": {"breakdown": "融合の内訳を返す"},
      "処理": ["融合の内訳を返す"],
      "引数": {"position": "評価する局面"},
      "戻り値": {"score": "融合の内訳"}
    }
    */
    [[nodiscard]] HybridScore breakdown(const shogi::Position& position) const;

  private:
    const alpha_beta::Evaluator& handcrafted_;
    const LearnedEvaluator* learned_;
    const score_fusion::ScoreFusion& fusion_;
    HybridConfig config_;
};

} // namespace kadoka::hybrid
