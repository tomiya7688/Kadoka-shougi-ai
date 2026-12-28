#pragma once

/*
{
  "責務": {"adaptive_stop.hpp": "time / con / inf の停止方針、観測adapter、収束判定、停止制御、診断を提供する（Issue #204）"},
  "補足": ["仕様は doc/ai/HYBRID_ADAPTIVE_SEARCH_V1.md を参照する"]
}
*/

#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/hybrid/hybrid_evaluator.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::hybrid {

/*
{
  "責務": {"SearchStopMode": "探索の停止モード。Time=時間、Convergence=収束(con)、Full=フル探索(inf)"}
}
*/
enum class SearchStopMode : std::uint8_t { Time, Convergence, Full };

/*
{
  "責務": {"StopReason": "実際に停止した理由"}
}
*/
enum class StopReason : std::uint8_t { TreeExhausted, Converged, TimeLimit, NodeLimit, DepthLimit, Cancelled };

/*
{
  "責務": {"ConvergenceConfig": "収束判定の閾値を保持する"},
  "フィールド": {"min_confidence": "安定と数える最小confidence", "max_score_delta_cp": "反復間の評価値の変化の上限", "stable_iterations": "連続して安定すべき比較回数"}
}
*/
struct ConvergenceConfig {
    double min_confidence = 0.6;          // 仮の値 #204
    std::int32_t max_score_delta_cp = 30; // 仮の値 #204
    unsigned stable_iterations = 3;       // 仮の値 #204
};

/*
{
  "責務": {"AdaptiveSearchPolicy": "停止モードを明示する公開設定。既定はFull(inf)"},
  "フィールド": {"mode": "停止モード", "time_limit": "Timeで必須の最大時間", "convergence": "収束判定（ConvergenceとTimeの早期終了で使う）", "time_safety_margin": "時間上限より前に停止を要求する余裕"}
}
*/
struct AdaptiveSearchPolicy {
    SearchStopMode mode = SearchStopMode::Full;
    std::optional<std::chrono::milliseconds> time_limit{};
    ConvergenceConfig convergence{};
    std::chrono::milliseconds time_safety_margin{50}; // 仮の値 #204
};

/*
{
  "責務": {"IterationObservation": "完了した反復1回の観測値"},
  "フィールド": {"depth": "完了した深さ（1以上）", "nodes": "累計ノード数", "elapsed": "探索開始からの経過時間", "best_move": "最善手", "score_cp": "最善手の融合評価", "second_score_cp": "次善手の評価（合法手が1つなら空）", "evaluation": "根局面の評価の内訳", "tree_exhausted": "探索側がゲーム木を読み切ったと確定したか"}
}
*/
struct IterationObservation {
    unsigned depth = 0;
    std::uint64_t nodes = 0;
    std::chrono::milliseconds elapsed{0};
    shogi::Move best_move{};
    std::int32_t score_cp = 0;
    std::optional<std::int32_t> second_score_cp{};
    std::optional<HybridScore> evaluation{};
    bool tree_exhausted = false;
};

/*
{
  "責務": {"SearchDiagnostics": "早期停止の理由を再現するための記録"},
  "フィールド": {"mode": "停止モード", "stop_reason": "停止理由（停止前は空）", "completed_depth": "完了した深さ", "nodes": "ノード数", "elapsed": "経過時間", "final_confidence": "最後の反復のconfidence", "stable_count": "収束の連続安定回数", "evaluation": "最後の反復の評価の内訳"}
}
*/
struct SearchDiagnostics {
    SearchStopMode mode = SearchStopMode::Full;
    std::optional<StopReason> stop_reason{};
    unsigned completed_depth = 0;
    std::uint64_t nodes = 0;
    std::chrono::milliseconds elapsed{0};
    std::optional<double> final_confidence{};
    unsigned stable_count = 0;
    HybridScore evaluation{};
};

/*
{
  "責務": {"validate": "停止方針の組み合わせを検査する"},
  "処理": ["停止方針の組み合わせを検査する"],
  "引数": {"policy": "検査する方針"},
  "戻り値": [],
  "エラー": {"std::invalid_argument": "Timeに正の時間が無い、Time以外に時間がある、閾値が範囲外"}
}
*/
void validate(const AdaptiveSearchPolicy& policy);

/*
{
  "責務": {"resolve_limits": "停止方針と外部の制限（MatchClock適用後のSearchLimits）を1つの制限にまとめる"},
  "処理": ["方針と外部の制限を検査する", "Timeは方針と外部の時間の小さい方を使い、node・depthは引き継ぐ", "Convergenceは外部の時間を拒否し、node・depthは安全上限として引き継ぐ", "Fullは時間・node・depthの外部制限をすべて拒否する"],
  "引数": {"policy": "停止方針", "external": "Engine境界へ渡された制限"},
  "戻り値": {"limits": "実際に適用する制限"},
  "エラー": {"std::invalid_argument": "モードと矛盾する制限、または0以下の制限"}
}
*/
[[nodiscard]] shogi::SearchLimits resolve_limits(const AdaptiveSearchPolicy& policy,
                                                 const shogi::SearchLimits& external = {});

/*
{
  "責務": {"make_confidence_inputs": "反復の観測を既存ConfidenceScorerの入力へ正規化する"},
  "処理": ["depthとnodesを渡す", "次善手があれば差（負なら0）をcandidate_gap_cpにする", "不一致度とentropyがあれば渡す", "経過時間は決定性のため渡さない"],
  "引数": {"observation": "完了した反復の観測"},
  "戻り値": {"inputs": "confidence入力"}
}
*/
[[nodiscard]] confidence::ConfidenceInputs make_confidence_inputs(const IterationObservation& observation);

/*
{
  "責務": {"ConvergenceDetector": "反復が連続して安定した回数を数える"},
  "フィールド": {"config_": "閾値", "previous_move_": "前回の最善手", "previous_score_": "前回の評価値", "previous_depth_": "前回の深さ", "stable_count_": "連続安定回数"}
}
*/
class ConvergenceDetector {
  public:
    /*
    {
      "責務": {"ConvergenceDetector": "閾値を検査して構築する"},
      "処理": ["閾値を検査して構築する"],
      "引数": {"config": "閾値"},
      "戻り値": [],
      "エラー": {"std::invalid_argument": "閾値が範囲外"}
    }
    */
    explicit ConvergenceDetector(const ConvergenceConfig& config);

    /*
    {
      "責務": {"observe": "完了した反復を1つ取り込み、収束したかを返す"},
      "処理": ["最善手が同じ・評価差が閾値以下・confidenceが閾値以上なら数え、そうでなければ0に戻す"],
      "引数": {"observation": "反復の観測", "confidence": "その反復のconfidence"},
      "戻り値": {"converged": "連続回数が必要数に達したらtrue"},
      "エラー": {"std::invalid_argument": "深さが増えていない、またはconfidenceが範囲外"}
    }
    */
    bool observe(const IterationObservation& observation, double confidence);

    /*
    {
      "責務": {"stable_count": "連続安定回数を返す"},
      "処理": ["連続安定回数を返す"],
      "引数": {},
      "戻り値": {"count": "回数"}
    }
    */
    [[nodiscard]] unsigned stable_count() const noexcept;

  private:
    ConvergenceConfig config_;
    std::optional<shogi::Move> previous_move_{};
    std::int32_t previous_score_ = 0;
    unsigned previous_depth_ = 0;
    unsigned stable_count_ = 0;
};

/*
{
  "責務": {"AdaptiveStopController": "time / con / inf の停止判定を1回の探索の間だけ行う"},
  "フィールド": {"policy_": "停止方針", "limits_": "適用する制限", "scorer_": "confidence算出器", "detector_": "収束判定", "diagnostics_": "診断"}
}
*/
class AdaptiveStopController {
  public:
    /*
    {
      "責務": {"AdaptiveStopController": "方針と制限を確定して構築する"},
      "処理": ["方針と制限を確定して構築する"],
      "引数": {"policy": "停止方針", "scorer": "confidence算出器（寿命は呼び出し側が保証）", "external": "外部の制限"},
      "戻り値": [],
      "エラー": {"std::invalid_argument": "方針または制限が不正"}
    }
    */
    AdaptiveStopController(const AdaptiveSearchPolicy& policy, const confidence::ConfidenceScorer& scorer,
                           const shogi::SearchLimits& external = {});

    /*
    {
      "責務": {"poll": "反復の途中で打ち切るかを判定する"},
      "処理": ["停止済みなら同じ理由を返す", "node上限を確認する", "Timeは上限から余裕を引いた時点で停止する"],
      "引数": {"elapsed": "経過時間", "nodes": "累計ノード数"},
      "戻り値": {"reason": "停止理由。継続なら空"},
      "補足": ["打ち切った反復は on_iteration に渡さない"]
    }
    */
    std::optional<StopReason> poll(std::chrono::milliseconds elapsed, std::uint64_t nodes);

    /*
    {
      "責務": {"on_iteration": "完了した反復を記録し、次の反復へ進むかを判定する"},
      "処理": ["confidenceと収束回数を更新する", "読み切り、収束(Full以外)、depth、node、時間の順に理由を決める"],
      "引数": {"observation": "完了した反復の観測"},
      "戻り値": {"reason": "停止理由。継続なら空"},
      "エラー": {"std::invalid_argument": "深さが増えていない"}
    }
    */
    std::optional<StopReason> on_iteration(const IterationObservation& observation);

    /*
    {
      "責務": {"cancel": "外部からの取り消しを記録する（全モードで有効）"},
      "処理": ["外部からの取り消しを記録する（全モードで有効）"],
      "引数": {},
      "戻り値": []
    }
    */
    void cancel() noexcept;

    /*
    {
      "責務": {"limits": "適用する制限を返す"},
      "処理": ["適用する制限を返す"],
      "引数": {},
      "戻り値": {"limits": "制限"}
    }
    */
    [[nodiscard]] const shogi::SearchLimits& limits() const noexcept;

    /*
    {
      "責務": {"diagnostics": "診断を返す"},
      "処理": ["診断を返す"],
      "引数": {},
      "戻り値": {"diagnostics": "現在の記録"}
    }
    */
    [[nodiscard]] const SearchDiagnostics& diagnostics() const noexcept;

  private:
    /*
    {
      "責務": {"time_expired": "時間制限の停止時点を過ぎたかを返す"},
      "処理": ["時間制限の停止時点を過ぎたかを返す"],
      "引数": {"elapsed": "経過時間"},
      "戻り値": {"expired": "過ぎていればtrue"}
    }
    */
    [[nodiscard]] bool time_expired(std::chrono::milliseconds elapsed) const noexcept;

    AdaptiveSearchPolicy policy_;
    shogi::SearchLimits limits_;
    const confidence::ConfidenceScorer& scorer_;
    ConvergenceDetector detector_;
    SearchDiagnostics diagnostics_{};
};

/*
{
  "責務": {"to_info_string": "診断を SearchResult.info に載せる1行にする"},
  "処理": ["診断を SearchResult.info に載せる1行にする"],
  "引数": {"diagnostics": "診断"},
  "戻り値": {"info": "空白区切りの key=value。欠損値は none"}
}
*/
[[nodiscard]] std::string to_info_string(const SearchDiagnostics& diagnostics);

} // namespace kadoka::hybrid
