#pragma once

#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::adaptive_search {

/*
{
  "責務": {
    "SearchStopMode": "探索停止モードを表す（time は時間上限、con は収束、inf はフル探索）"
  },
  "補足": [
    "inf は収束・確信度・時間では停止しない",
    "to_stringの文字列は安定させる"
  ]
}
*/
enum class SearchStopMode : std::uint8_t {
    /* time: 時間上限まで探索する。上限前に収束したら早期終了できる */
    Time,
    /* con: 時間上限なしで、収束判定が成立するまで反復深化する */
    Convergence,
    /* inf: 収束・確信度・時間で止まらない。探索対象を読み切った時だけ終える */
    Full,
};

/*
{
  "責務": {
    "StopReason": "探索が停止した理由を表す（続行はNone）"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class StopReason : std::uint8_t {
    /* 続行 */
    None,
    /* 時間上限（停止要求の余裕を含む） */
    TimeLimit,
    /* 時間モードで、時間上限の前に収束判定が成立した */
    EarlyConvergence,
    /* 収束モードで、収束判定が成立した */
    Converged,
    /* 探索ノード数の上限に達した */
    NodeLimit,
    /* 探索深さの上限に達した */
    DepthLimit,
    /* 探索対象を読み切った（フル探索が完了した） */
    Exhausted,
};

/*
{
  "責務": {
    "ConvergenceConfig": "収束判定の閾値と連続回数を保持する"
  },
  "フィールド": {
    "min_confidence": "確信度の下限（0以上1以下）。これ未満の反復は安定と数えない",
    "max_score_delta_cp": "前の反復からの評価値の変動の上限（centipawn、0以上）",
    "stable_iterations": "安定条件を連続で満たす必要のある反復数（1以上）"
  },
  "補足": [
    "既定値は既存の類似実装の桁に合わせ、各行に Issue #204 の番号を記す"
  ]
}
*/
struct ConvergenceConfig {
    /* 確信度の下限。#204 InferenceStopPolicy の確信度閾値の既定値 0.9 と同じ */
    double min_confidence = 0.9;
    /* 評価値変動の上限（cp）。#204 CONFIDENCE_SCORER_V1 の候補差の基準 100 cp と同じ桁 */
    std::int32_t max_score_delta_cp = 100;
    /* 連続して安定する反復数。#204 InferenceStopPolicy の連続回数の既定値 3 と同じ */
    std::uint32_t stable_iterations = 3;
};

/*
{
  "責務": {
    "AdaptiveSearchPolicy": "停止モードと、そのモードで使う時間・収束・上限の設定を保持する"
  },
  "フィールド": {
    "mode": "停止モード（既定はinf）",
    "time_limit_ms": "時間上限（ミリ秒）。timeだけで必要、他のモードでは空",
    "time_margin_ms": "時間上限の前に停止要求を出す余裕（ミリ秒、0以上かつ上限未満）",
    "convergence": "収束判定の設定。infでは停止に使わない",
    "depth_limit": "探索深さの上限（1以上）。infでは指定できない",
    "node_limit": "探索ノード数の上限（1以上）。infでは指定できない"
  },
  "補足": [
    "既存SearchLimitsのoptionalが全て空という暗黙の解釈を使わず、モードを明示する"
  ]
}
*/
struct AdaptiveSearchPolicy {
    /* 停止モード。既定はフル探索 */
    SearchStopMode mode = SearchStopMode::Full;
    /* 時間上限（ミリ秒）。#204 MatchClock と整合させるため Engine 境界で既存 time_limit へ渡す */
    std::optional<std::int64_t> time_limit_ms{};
    /* 時間上限の前に停止要求を出す余裕（ミリ秒）。#204 InferenceStopPolicy の例の余裕 50 ms と同じ桁 */
    std::int64_t time_margin_ms = 50;
    /* 収束判定の設定 */
    ConvergenceConfig convergence{};
    /* 探索深さの上限（time・con のみ） */
    std::optional<std::uint32_t> depth_limit{};
    /* 探索ノード数の上限（time・con のみ） */
    std::optional<std::uint64_t> node_limit{};
};

/*
{
  "責務": {
    "HybridConfig": "手書き評価と学習評価を統合する際の重みと、不一致度の正規化の尺度を保持する"
  },
  "フィールド": {
    "handcrafted_weight": "手書き評価の重み（0以上）",
    "learned_weight": "学習評価の重み（0以上）",
    "disagreement_scale_cp": "不一致度の正規化の尺度（cp、正の値）"
  },
  "補足": [
    "統合の評価値はcp単位で、尺度は1cpとする"
  ]
}
*/
struct HybridConfig {
    /* 手書き評価の重み。既定は等重み */
    double handcrafted_weight = 1.0;
    /* 学習評価の重み。既定は等重み */
    double learned_weight = 1.0;
    /* 不一致度の尺度（cp）。#204 CONFIDENCE_SCORER_V1 の候補差の基準 100 cp と同じ桁 */
    double disagreement_scale_cp = 100.0;
};

/*
{
  "責務": {
    "HybridScore": "1局面の手書き評価・学習評価・統合評価と不一致度を保持する"
  },
  "フィールド": {
    "handcrafted_cp": "手書き評価（cp）",
    "learned_cp": "学習評価（cp）。欠損なら空",
    "fused_cp": "統合評価（cp）。学習評価が使えない時は手書き評価と同じ",
    "disagreement": "手書きと学習の不一致度（0以上1未満）。学習評価が無ければ空",
    "learned_used": "統合に学習評価を使えたか（欠損・重み0・信頼度0ならfalse）"
  },
  "補足": [
    "不一致度は差 / (差 + 尺度) で、0から1へ飽和する"
  ]
}
*/
struct HybridScore {
    double handcrafted_cp = 0.0;
    std::optional<double> learned_cp{};
    double fused_cp = 0.0;
    std::optional<double> disagreement{};
    bool learned_used = false;
};

/*
{
  "責務": {
    "HybridEvaluator": "手書き評価と学習評価を既存のScoreFusion境界で統合し、欠損時は手書き評価へfallbackする"
  },
  "フィールド": {
    "fusion": "統合方式（参照を保持し、所有しない）",
    "config": "重みと不一致度の尺度"
  },
  "処理": [
    "1: 入力の有限性と範囲を検証する",
    "2: 学習評価が使える時だけScoreFusionへ渡す",
    "3: 統合できなければ手書き評価を返す",
    "4: 学習評価があれば不一致度を計算する"
  ]
}
*/
class HybridEvaluator {
  public:
    /*
    {
      "責務": "統合方式と設定を受け取り、尺度を検査する",
      "引数": {"fusion": "統合方式（呼び出し中は有効であること）", "config": "統合設定"},
      "副作用": "なし",
      "エラー": "不一致度の尺度が有限でない、または0以下ならstd::invalid_argument"
    }
    */
    HybridEvaluator(const score_fusion::ScoreFusion& fusion, HybridConfig config);

    /*
    {
      "責務": "1局面の手書き評価と学習評価を統合する",
      "処理": [
        "1: 評価値と学習の信頼度を検証する",
        "2: 学習評価が欠損・信頼度0・重み0なら手書き評価を使う",
        "3: それ以外はScoreFusionで統合し、失敗なら手書き評価へ戻す",
        "4: 学習評価があれば不一致度を求める"
      ],
      "引数": {
        "handcrafted_cp": "手書き評価（cp、有限値）",
        "learned_cp": "学習評価（cp、有限値。欠損は空）",
        "learned_confidence": "学習評価の信頼度（0以上1以下）"
      },
      "戻り値": "統合結果と不一致度",
      "副作用": "なし",
      "エラー": "値が有限でない、または信頼度が範囲外ならstd::invalid_argument"
    }
    */
    [[nodiscard]] HybridScore evaluate(double handcrafted_cp, std::optional<double> learned_cp,
                                       double learned_confidence) const;

  private:
    /* 統合方式の参照。所有しない */
    const score_fusion::ScoreFusion& fusion_;
    /* 統合設定 */
    HybridConfig config_;
};

/*
{
  "責務": {
    "IterationObservation": "完了した1反復の観測（深さ・ノード・時間・最善手・評価値・根拠）を保持する"
  },
  "フィールド": {
    "depth": "完了した探索深さ",
    "nodes": "これまでの探索ノード数",
    "elapsed_ms": "探索開始からの経過時間（ミリ秒）",
    "best_move": "最善手の表記（空不可）",
    "score_cp": "統合評価（cp、有限値）",
    "candidate_gap_cp": "最善候補と次点の評価値差（cp、0以上。無ければ空）",
    "policy_entropy": "正規化済みpolicy entropy（0以上1以下。提供されなければ空）"
  },
  "補足": [
    "未完了の反復は観測しない（途中結果を確定しない）"
  ]
}
*/
struct IterationObservation {
    /* 完了した探索深さ */
    std::uint32_t depth = 0;
    /* これまでの探索ノード数 */
    std::uint64_t nodes = 0;
    /* 経過時間（ミリ秒） */
    std::uint64_t elapsed_ms = 0;
    /* 最善手の表記 */
    std::string best_move;
    /* 統合評価（cp） */
    double score_cp = 0.0;
    /* 最善候補と次点の評価値差（cp） */
    std::optional<double> candidate_gap_cp{};
    /* 正規化済みpolicy entropy */
    std::optional<double> policy_entropy{};
};

/*
{
  "責務": {
    "ConvergenceDetector": "反復間の最善手・評価値変動・確信度から、安定した反復の連続数を管理し収束を判定する"
  },
  "フィールド": {
    "config": "収束判定の設定",
    "stable_count": "安定条件を連続で満たした反復数",
    "last_best_move": "直前の反復の最善手（無ければ空）",
    "last_score_cp": "直前の反復の評価値（無ければ空）"
  },
  "処理": [
    "1: 直前の反復が無ければ安定数を0にする",
    "2: 最善手が同じ・変動が上限以下・確信度が下限以上ならば安定数を増やす",
    "3: いずれかを満たさなければ安定数を0にする",
    "4: 安定数が必要数に達したかを返す"
  ]
}
*/
class ConvergenceDetector {
  public:
    /*
    {
      "責務": "収束判定の設定を受け取り、検査して初期化する",
      "引数": {"config": "収束判定の設定"},
      "副作用": "なし",
      "エラー": "設定が範囲外ならstd::invalid_argument"
    }
    */
    explicit ConvergenceDetector(ConvergenceConfig config);

    /*
    {
      "責務": "完了した反復を観測し、収束が成立したかを返す",
      "処理": [
        "1: 観測値の有効性を検査する",
        "2: 直前の反復と比べて安定条件を判定する",
        "3: 安定数を更新し、必要数に達したかを返す"
      ],
      "引数": {
        "observation": "完了した反復の観測",
        "confidence": "その反復の確信度（0以上1以下）"
      },
      "戻り値": "安定数が必要数に達していればtrue",
      "副作用": "安定数と直前の反復の値を更新する",
      "エラー": "最善手が空、評価値が有限でない、確信度が範囲外ならstd::invalid_argument"
    }
    */
    bool observe(const IterationObservation& observation, double confidence);

    /*
    {
      "責務": "現在の安定反復数を返す",
      "処理": "保持している安定数を返す",
      "戻り値": "安定条件を連続で満たした反復数",
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::uint32_t stable_count() const noexcept;

  private:
    /* 収束判定の設定 */
    ConvergenceConfig config_;
    /* 安定条件を連続で満たした反復数 */
    std::uint32_t stable_count_ = 0;
    /* 直前の反復の最善手（無ければ空） */
    std::optional<std::string> last_best_move_{};
    /* 直前の反復の評価値（無ければ空） */
    std::optional<double> last_score_cp_{};
};

/*
{
  "責務": {
    "StopDecision": "1反復の判定結果として、停止するか・停止理由は何かを表す"
  },
  "フィールド": {
    "stop": "停止するならtrue",
    "reason": "停止理由（続行ならNone）"
  }
}
*/
struct StopDecision {
    bool stop = false;
    StopReason reason = StopReason::None;
};

/*
{
  "責務": {
    "AdaptiveSearchDiagnostics": "停止の判定と、その時点の計測値を構造化して保持する"
  },
  "フィールド": {
    "stop_mode": "停止モード",
    "stop_reason": "停止理由",
    "completed_depth": "完了した探索深さ",
    "nodes": "探索ノード数",
    "elapsed_ms": "経過時間（ミリ秒）",
    "final_confidence": "最後に計算した確信度",
    "convergence_stable_count": "安定反復数",
    "handcrafted_cp": "手書き評価（cp）",
    "learned_cp": "学習評価（cp）。欠損なら空",
    "fused_cp": "統合評価（cp）",
    "disagreement": "不一致度。学習評価が無ければ空"
  }
}
*/
struct AdaptiveSearchDiagnostics {
    SearchStopMode stop_mode = SearchStopMode::Full;
    StopReason stop_reason = StopReason::None;
    std::uint32_t completed_depth = 0;
    std::uint64_t nodes = 0;
    std::uint64_t elapsed_ms = 0;
    double final_confidence = 0.0;
    std::uint32_t convergence_stable_count = 0;
    double handcrafted_cp = 0.0;
    std::optional<double> learned_cp{};
    double fused_cp = 0.0;
    std::optional<double> disagreement{};
};

/*
{
  "責務": {
    "to_string": "停止モードを安定した英字の文字列へ変換する"
  },
  "引数": {
    "mode": "変換する停止モード"
  },
  "戻り値": {
    "text": "time・con・infのいずれか"
  }
}
*/
[[nodiscard]] std::string_view to_string(SearchStopMode mode) noexcept;

/*
{
  "責務": {
    "to_string": "停止理由を安定した英字の文字列へ変換する"
  },
  "引数": {
    "reason": "変換する停止理由"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(StopReason reason) noexcept;

/*
{
  "責務": "収束判定の設定の値が範囲内かを検査する",
  "処理": [
    "1: 確信度の下限が有限で0以上1以下かを検査する",
    "2: 評価値変動の上限が0以上かを検査する",
    "3: 連続反復数が1以上かを検査する"
  ],
  "引数": {"config": "検査する設定"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外ならstd::invalid_argument"
}
*/
void validate_convergence_config(const ConvergenceConfig& config);

/*
{
  "責務": "停止方針がモードごとの組み合わせ規則を満たすかを検査する",
  "処理": [
    "1: 収束の設定と上限の値を検査する",
    "2: timeは正の時間上限と、上限未満の余裕を必要とする",
    "3: conは時間上限を持たない",
    "4: infは時間・収束・深さ・ノード数による停止を持たない"
  ],
  "引数": {"policy": "検査する停止方針"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "規則に反すればstd::invalid_argument"
}
*/
void validate_policy(const AdaptiveSearchPolicy& policy);

/*
{
  "責務": {
    "AdaptiveStopController": "停止モードに従って、反復ごとに続行か停止かを決める"
  },
  "フィールド": {
    "policy": "検査済みの停止方針",
    "detector": "収束判定の状態"
  },
  "処理": [
    "1: 反復を収束判定へ渡す",
    "2: 読み切りなら停止する（全モード共通）",
    "3: timeは時間上限、次に収束を判定する",
    "4: conは収束を判定する",
    "5: time・conは深さとノード数の上限を判定する",
    "6: infは収束・確信度・時間では止めない"
  ]
}
*/
class AdaptiveStopController {
  public:
    /*
    {
      "責務": "停止方針を検査して受け取り、収束判定を初期化する",
      "引数": {"policy": "停止方針"},
      "副作用": "なし",
      "エラー": "停止方針が規則に反すればstd::invalid_argument"
    }
    */
    explicit AdaptiveStopController(AdaptiveSearchPolicy policy);

    /*
    {
      "責務": "完了した1反復を受けて、続行か停止かを決める",
      "処理": "収束判定を更新し、停止モードの規則に従って判定する",
      "引数": {
        "observation": "完了した反復の観測",
        "confidence": "その反復の確信度（0以上1以下）",
        "search_exhausted": "探索対象を読み切ったならtrue"
      },
      "戻り値": "停止するかと停止理由",
      "副作用": "収束判定の状態を更新する",
      "エラー": "観測値が無効ならstd::invalid_argument"
    }
    */
    [[nodiscard]] StopDecision decide(const IterationObservation& observation, double confidence,
                                      bool search_exhausted);

    /*
    {
      "責務": "時間モードで、探索を途中で止める要求を出すべきかを返す",
      "処理": "時間モードで経過時間と余裕の和が時間上限以上なら要求する",
      "引数": {"elapsed_ms": "探索開始からの経過時間（ミリ秒）"},
      "戻り値": "停止要求を出すならtrue（時間モード以外はfalse）",
      "副作用": "なし"
    }
    */
    [[nodiscard]] bool should_request_stop(std::uint64_t elapsed_ms) const noexcept;

    /*
    {
      "責務": "現在の安定反復数を返す",
      "処理": "収束判定の安定数を返す",
      "戻り値": "安定反復数",
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::uint32_t stable_count() const noexcept;

  private:
    /* 検査済みの停止方針 */
    AdaptiveSearchPolicy policy_;
    /* 収束判定の状態 */
    ConvergenceDetector detector_;
};

/*
{
  "責務": "反復の観測と統合結果から、確信度の根拠（ConfidenceInputs）を組み立てる",
  "処理": [
    "1: 深さ・ノード数・時間・候補差・entropyを写す",
    "2: 不一致度は統合結果のものを使う",
    "3: 出典rating・結果整合度は探索からは得られないため空にする"
  ],
  "引数": {
    "observation": "完了した反復の観測",
    "hybrid": "統合結果"
  },
  "戻り値": "確信度の根拠",
  "副作用": "なし"
}
*/
[[nodiscard]] confidence::ConfidenceInputs make_confidence_inputs(const IterationObservation& observation,
                                                                  const HybridScore& hybrid);

/*
{
  "責務": "反復の根拠を既存のConfidenceScorerへ渡し、確信度を求める",
  "処理": [
    "1: make_confidence_inputsで根拠を組み立てる",
    "2: 渡されたscorerで確信度を計算する"
  ],
  "引数": {
    "scorer": "確信度の計算方式（既存ConfidenceScorerの境界）",
    "observation": "完了した反復の観測",
    "hybrid": "統合結果"
  },
  "戻り値": "確信度の計算結果",
  "副作用": "なし",
  "エラー": "根拠が無効ならscorerからstd::invalid_argument"
}
*/
[[nodiscard]] confidence::ConfidenceResult score_iteration(const confidence::ConfidenceScorer& scorer,
                                                           const IterationObservation& observation,
                                                           const HybridScore& hybrid);

/*
{
  "責務": "停止判定と計測値から、診断情報を1件にまとめる",
  "処理": "各値を診断の項目へ写す",
  "引数": {
    "mode": "停止モード",
    "reason": "停止理由",
    "observation": "完了した反復の観測",
    "hybrid": "統合結果",
    "confidence": "確信度の計算結果",
    "stable_count": "安定反復数"
  },
  "戻り値": "診断情報",
  "副作用": "なし"
}
*/
[[nodiscard]] AdaptiveSearchDiagnostics
make_diagnostics(SearchStopMode mode, StopReason reason, const IterationObservation& observation,
                 const HybridScore& hybrid, const confidence::ConfidenceResult& confidence, std::uint32_t stable_count);

}
