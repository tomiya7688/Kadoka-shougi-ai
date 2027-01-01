#pragma once

#include "kadoka/ai_package/adaptive_search_policy.hpp"
#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "HybridEvaluationSource": "統合した評価値の出どころを表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "Noneは両方の評価が欠損、または有効重みが0で統合できなかったことを表す"
  ]
}
*/
enum class HybridEvaluationSource : std::uint8_t {
    None,
    HandcraftedOnly,
    LearnedOnly,
    Fused,
};

/*
{
  "責務": {
    "to_string": "HybridEvaluationSourceを安定した英字の名前へ変換する"
  },
  "引数": {
    "source": "変換する評価の出どころ"
  },
  "戻り値": {
    "name": "none・handcrafted_only・learned_only・fusedのいずれか"
  }
}
*/
[[nodiscard]] std::string_view to_string(HybridEvaluationSource source);

/*
{
  "責務": {
    "HybridEvaluatorConfig": "手書き評価と学習評価の統合に使う尺度と重みを保持する"
  },
  "フィールド": {
    "cp_scale": "両成分を正規化する共通の尺度（センチポーン、正の有限値）",
    "handcrafted_weight": "手書き評価の重み（0以上の有限値）",
    "learned_weight": "学習評価の重み（0以上の有限値）"
  },
  "補足": [
    "既定値は持たず、呼び出し側が実測後に与える",
    "値はAI本体へ埋め込まない"
  ]
}
*/
struct HybridEvaluatorConfig {
    double cp_scale{};
    double handcrafted_weight{};
    double learned_weight{};
};

/*
{
  "責務": {
    "HybridEvaluationInput": "1局面（1候補手）分の手書き評価と学習評価を保持する"
  },
  "フィールド": {
    "handcrafted_cp": "手書き評価（センチポーン）。欠損ならnullopt",
    "learned_cp": "学習評価（センチポーン）。欠損ならnullopt",
    "learned_confidence": "学習評価の信頼度（0以上1以下）。低いほど統合での重みが下がる"
  }
}
*/
struct HybridEvaluationInput {
    std::optional<double> handcrafted_cp{};
    std::optional<double> learned_cp{};
    double learned_confidence{1.0};
};

/*
{
  "責務": {
    "HybridEvaluation": "統合結果と、統合前の成分・不一致量・評価の出どころを保持する"
  },
  "フィールド": {
    "fused_cp": "統合後の評価値（センチポーン）。統合できなければnullopt",
    "handcrafted_cp": "統合に使った手書き評価。欠損ならnullopt",
    "learned_cp": "統合に使った学習評価。欠損ならnullopt",
    "disagreement_cp": "両方ある時の |手書き - 学習|（センチポーン）。片方でも欠損ならnullopt",
    "source": "統合した評価の出どころ"
  }
}
*/
struct HybridEvaluation {
    std::optional<double> fused_cp{};
    std::optional<double> handcrafted_cp{};
    std::optional<double> learned_cp{};
    std::optional<double> disagreement_cp{};
    HybridEvaluationSource source{HybridEvaluationSource::None};
};

/*
{
  "責務": {
    "HybridEvaluator": "手書き評価と学習評価を、既存のScoreFusionへ渡して1つの評価値にする境界を提供する"
  },
  "処理": [
    "1: 成分と設定を検査する（不正ならstd::invalid_argument）",
    "2: 両成分を同じ尺度で正規化して ScoreFusion へ渡す",
    "3: 統合値を尺度で戻し、欠損の組合せから出どころを決める",
    "4: 両方ある時は不一致量を求める"
  ],
  "フィールド": {
    "fusion_": "統合方式（参照で保持し、所有しない）",
    "config_": "尺度と重みの設定"
  },
  "補足": [
    "学習評価が欠損しても手書き評価だけで統合できる（静的評価へのfallback）"
  ]
}
*/
class HybridEvaluator {
  public:
    /*
    {
      "責務": "設定を検査し、統合方式を参照して受け取る",
      "引数": {
        "fusion": "評価の統合方式（呼び出し側が寿命を保証する）",
        "config": "尺度と重みの設定"
      },
      "エラー": "尺度または重みが不正ならstd::invalid_argument"
    }
    */
    HybridEvaluator(const score_fusion::ScoreFusion& fusion, HybridEvaluatorConfig config);

    /*
    {
      "責務": "手書き評価と学習評価を統合し、出どころと不一致量を返す",
      "引数": {
        "input": "1局面分の両成分と学習評価の信頼度"
      },
      "戻り値": "統合結果（統合できなければfused_cpはnullopt）",
      "エラー": "成分の値・信頼度が不正ならstd::invalid_argument（ScoreFusionが検査する）",
      "副作用": "なし"
    }
    */
    [[nodiscard]] HybridEvaluation evaluate(const HybridEvaluationInput& input) const;

  private:
    const score_fusion::ScoreFusion& fusion_;
    HybridEvaluatorConfig config_;
};

/*
{
  "責務": {
    "SearchIterationObservation": "探索の1反復分の観測を、信頼度計算の入力になる形で保持する"
  },
  "フィールド": {
    "depth": "この反復で完了した探索深さ",
    "nodes": "この反復までの探索ノード数",
    "time_ms": "この反復までの経過時間（ミリ秒）",
    "candidate_gap_cp": "最善候補と次点候補の評価値差（センチポーン）。無ければnullopt",
    "disagreement_cp": "手書き評価と学習評価の不一致量（HybridEvaluation::disagreement_cp）。無ければnullopt",
    "policy_entropy": "正規化済みpolicy entropy（0から1）。無ければnullopt"
  }
}
*/
struct SearchIterationObservation {
    std::uint32_t depth{};
    std::uint64_t nodes{};
    std::uint64_t time_ms{};
    std::optional<double> candidate_gap_cp{};
    std::optional<double> disagreement_cp{};
    std::optional<double> policy_entropy{};
};

/*
{
  "責務": {
    "ConfidenceAdapterConfig": "不一致量を0から1へ正規化する尺度を保持する"
  },
  "フィールド": {
    "disagreement_scale_cp": "不一致量を正規化する尺度（センチポーン、正の有限値）。|差| / 尺度 を1で頭打ちにする"
  },
  "補足": [
    "既定値は持たず、実測後に与える"
  ]
}
*/
struct ConfidenceAdapterConfig {
    double disagreement_scale_cp{};
};

/*
{
  "責務": {
    "to_confidence_inputs": "探索の1反復の観測を、既存ConfidenceScorerの入力へ変換する"
  },
  "処理": [
    "1: 尺度と不一致量が有効かを検査する",
    "2: 不一致量を尺度で正規化して0から1の範囲に収める",
    "3: 深さ・ノード・時間・候補差・entropyをそのまま対応する欄へ写す"
  ],
  "引数": {
    "observation": "探索の1反復の観測",
    "config": "不一致量の正規化尺度"
  },
  "戻り値": "ConfidenceScorerへ渡す入力（出典ratingは含めない）",
  "エラー": "尺度が正の有限値でない、または不一致量が負・非有限ならstd::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] confidence::ConfidenceInputs to_confidence_inputs(const SearchIterationObservation& observation,
                                                                const ConfidenceAdapterConfig& config);

/*
{
  "責務": {
    "score_search_iteration": "探索の1反復の観測を既存ConfidenceScorerで採点する"
  },
  "処理": [
    "1: to_confidence_inputsで入力へ変換する",
    "2: scorerへ渡して結果を得る"
  ],
  "引数": {
    "scorer": "信頼度計算方式（交換可能な境界）",
    "observation": "探索の1反復の観測",
    "config": "不一致量の正規化尺度"
  },
  "戻り値": "confidenceとuncertaintyを含む結果",
  "エラー": "入力が不正、またはscorerが根拠不足を報告した場合はstd::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] confidence::ConfidenceResult score_search_iteration(const confidence::ConfidenceScorer& scorer,
                                                                  const SearchIterationObservation& observation,
                                                                  const ConfidenceAdapterConfig& config);

/*
{
  "責務": {
    "AdaptiveSearchDiagnostics": "探索が何を根拠に、どこで止まったかを後から再現するための値を保持する"
  },
  "フィールド": {
    "stop_mode": "停止モード（time・con・inf）",
    "stop_reason": "停止理由（None・TimeLimit・Converged）",
    "completed_depth": "完了した探索深さ",
    "nodes": "探索ノード数",
    "elapsed_ms": "経過時間（ミリ秒）",
    "final_confidence": "最後の反復の信頼度。無ければnullopt",
    "stable_count": "収束の連続安定回数",
    "handcrafted_cp": "手書き評価（センチポーン）",
    "learned_cp": "学習評価（センチポーン）",
    "fused_cp": "統合後の評価値（センチポーン）",
    "disagreement_cp": "手書きと学習の不一致量（センチポーン）"
  },
  "補足": [
    "既定値はinf・None。計測を行う探索エンジン側の接続は未実装（Issue 204の範囲外）"
  ]
}
*/
struct AdaptiveSearchDiagnostics {
    SearchStopMode stop_mode{SearchStopMode::Full};
    AdaptiveStopReason stop_reason{AdaptiveStopReason::None};
    std::uint32_t completed_depth{0};
    std::uint64_t nodes{0};
    std::uint64_t elapsed_ms{0};
    std::optional<double> final_confidence{};
    std::uint32_t stable_count{0};
    std::optional<double> handcrafted_cp{};
    std::optional<double> learned_cp{};
    std::optional<double> fused_cp{};
    std::optional<double> disagreement_cp{};
};

} // namespace kadoka::shogi::ai_package
