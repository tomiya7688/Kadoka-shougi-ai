#pragma once

#include "kadoka/ai_package/adaptive_search_policy.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::adaptive_hybrid {

/*
{
  "責務": {"EvaluationSample": "1つの評価元が局面に付けた評価を表す"},
  "フィールド": {
    "score_cp": "評価値（手番側の視点、センチポーン）",
    "confidence": "融合の重みに掛ける信頼度（0以上1以下）",
    "policy_entropy": "正規化した方策のエントロピー（提供できる評価元だけ）"
  }
}
*/
struct EvaluationSample {
    int score_cp = 0;
    double confidence = 1.0;
    std::optional<double> policy_entropy{};
};

/*
{
  "責務": {"EvaluationSource": "手作り評価と学習評価の共通の接続口。欠損は空で表す"},
  "補足": ["学習済みモデル（checkpoint）はこの口に実装して接続する"]
}
*/
class EvaluationSource {
  public:
    /* {"責務": {"~EvaluationSource": "派生クラスを基底経由で安全に破棄する"}} */
    virtual ~EvaluationSource() = default;

    /*
    {
      "責務": {"evaluate": "局面の評価を返す"},
      "引数": {"position": "評価する局面"},
      "戻り値": {"sample": "評価。評価できなければ nullopt"}
    }
    */
    [[nodiscard]] virtual std::optional<EvaluationSample> evaluate(const shogi::Position& position) const = 0;
};

/*
{
  "責務": {"EvaluatorSource": "既存の alpha_beta::Evaluator を評価元にする"},
  "フィールド": {"evaluator_": "包む評価関数"}
}
*/
class EvaluatorSource final : public EvaluationSource {
  public:
    /*
    {
      "責務": {"EvaluatorSource()": "評価関数を受け取る"},
      "引数": {"evaluator": "空でない評価関数"},
      "エラー": {"std::invalid_argument": "評価関数が空"}
    }
    */
    explicit EvaluatorSource(std::shared_ptr<const alpha_beta::Evaluator> evaluator);

    /* {"責務": {"evaluate": "包んだ評価関数の値を信頼度1で返す"}, "引数": {"position": "局面"},
       "戻り値": {"sample": "常に値を持つ"}} */
    [[nodiscard]] std::optional<EvaluationSample> evaluate(const shogi::Position& position) const override;

  private:
    std::shared_ptr<const alpha_beta::Evaluator> evaluator_;
};

/*
{
  "責務": {"HybridConfig": "融合の重みと不一致の正規化尺度を保持する"},
  "フィールド": {
    "handcrafted_weight": "手作り評価の重み（0以上）",
    "learned_weight": "学習評価の重み（0以上）",
    "disagreement_scale_cp": "不一致が0.5になる評価値の差（正の値）"
  },
  "補足": ["既定値は実測前の仮の値（#204）"]
}
*/
struct HybridConfig {
    double handcrafted_weight = 1.0;      // #204 仮の値
    double learned_weight = 1.0;          // #204 仮の値
    double disagreement_scale_cp = 200.0; // #204 仮の値
};

/*
{
  "責務": {"ScoreBreakdown": "手作り・学習・融合後の評価値と不一致を分けて保持する"},
  "フィールド": {
    "handcrafted_cp": "手作り評価（欠損は空）",
    "learned_cp": "学習評価（欠損は空）",
    "fused_cp": "融合後の評価値",
    "disagreement": "0から1の不一致。両方ある時だけ",
    "policy_entropy": "学習評価が提供したエントロピー"
  }
}
*/
struct ScoreBreakdown {
    std::optional<int> handcrafted_cp{};
    std::optional<int> learned_cp{};
    int fused_cp = 0;
    std::optional<double> disagreement{};
    std::optional<double> policy_entropy{};
};

/*
{
  "責務": {"HybridEvaluator": "手作り評価と学習評価を ScoreFusion で融合する評価関数"},
  "処理": [
    "1: 両方の評価元を呼ぶ",
    "2: ScoreFusion で融合する",
    "3: 融合できなければ（有効重みが0など）手作り評価、次に学習評価へ戻す",
    "4: 詰みの点と混ざらないよう、±kMateScore/2 に収める"
  ],
  "フィールド": {"handcrafted_": "手作り評価元", "learned_": "学習評価元", "fusion_": "融合方式", "config_": "重みと尺度"}
}
*/
class HybridEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": {"HybridEvaluator()": "評価元と融合方式を受け取る"},
      "引数": {"handcrafted": "手作り評価元（空可）", "learned": "学習評価元（空可）",
               "fusion": "融合方式（空なら WeightedFusion）", "config": "重みと尺度"},
      "エラー": {"std::invalid_argument": "評価元が両方空、または重み・尺度が不正"}
    }
    */
    HybridEvaluator(std::shared_ptr<const EvaluationSource> handcrafted,
                    std::shared_ptr<const EvaluationSource> learned,
                    std::shared_ptr<const score_fusion::ScoreFusion> fusion = {}, HybridConfig config = {});

    /*
    {
      "責務": {"breakdown": "成分ごとの評価と融合結果を返す"},
      "引数": {"position": "局面"},
      "戻り値": {"breakdown": "評価の内訳"},
      "エラー": {"std::runtime_error": "両方の評価が欠損", "std::invalid_argument": "信頼度が範囲外"}
    }
    */
    [[nodiscard]] ScoreBreakdown breakdown(const shogi::Position& position) const;

    /* {"責務": {"evaluate": "融合後の評価値を返す"}, "引数": {"position": "局面"},
       "戻り値": {"score": "手番側の視点の評価値"}, "エラー": {"（breakdownと同じ）": "評価できない"}} */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    std::shared_ptr<const EvaluationSource> handcrafted_;
    std::shared_ptr<const EvaluationSource> learned_;
    std::shared_ptr<const score_fusion::ScoreFusion> fusion_;
    HybridConfig config_;
};

/*
{
  "責務": {"IterationSample": "反復1回分の、確信度の根拠になる観測を保持する"},
  "フィールド": {
    "depth": "完了深さ", "nodes": "ノード数", "elapsed_ms": "経過時間（time以外は空にして決定性を保つ）",
    "score_cp": "最善手の値", "second_score_cp": "次点の値", "previous_score_cp": "直前の反復の値",
    "same_move": "直前と最善手が同じか（初回は空）", "disagreement": "評価の不一致", "policy_entropy": "方策のエントロピー"
  }
}
*/
struct IterationSample {
    int depth = 0;
    std::uint64_t nodes = 0;
    std::optional<std::uint64_t> elapsed_ms{};
    int score_cp = 0;
    std::optional<int> second_score_cp{};
    std::optional<int> previous_score_cp{};
    std::optional<bool> same_move{};
    std::optional<double> disagreement{};
    std::optional<double> policy_entropy{};
};

// 反復間の評価値の差が、整合度を半分にする大きさ。#204 仮の値
inline constexpr double kScoreSwingScaleCp = 100.0; // #204 仮の値

/*
{
  "責務": {"make_confidence_inputs": "反復の観測を、既存の ConfidenceScorer の入力へ正規化する"},
  "処理": [
    "1: 深さ・ノード数・時間・不一致・エントロピーを写す",
    "2: 次点があれば候補差を入れる",
    "3: 直前の反復があれば、最善手が同じ時は 1/(1+差/尺度)、違う時は0を result_consistency にする"
  ],
  "引数": {"sample": "反復の観測"},
  "戻り値": {"inputs": "ConfidenceScorer の入力"}
}
*/
[[nodiscard]] confidence::ConfidenceInputs make_confidence_inputs(const IterationSample& sample);

/*
{
  "責務": {"StopCause": "Engine の探索が終わった理由を表す"},
  "補足": ["to_string の文字列は安定させる"]
}
*/
enum class StopCause : std::uint8_t {
    TimeLimit,
    Converged,
    NodeLimit,
    DepthLimit,
    TreeExhausted,
    ProvenMate,
    Cancelled,
    NoLegalMoves,
};

/* {"責務": {"to_string": "終了理由を安定した英字にする"}, "引数": {"cause": "終了理由"},
   "戻り値": {"text": "英字の名前（未知は unknown）"}} */
[[nodiscard]] std::string_view to_string(StopCause cause) noexcept;

/*
{
  "責務": {"SearchDiagnostics": "なぜ止まったかを再現するための計測値を保持する"},
  "フィールド": {
    "mode": "停止モード", "reason": "終了理由（反復の途中の通知では空）", "completed_depth": "完了深さ",
    "nodes": "ノード数", "elapsed": "経過時間", "confidence": "最後の確信度", "stable_count": "収束の連続回数",
    "candidate_gap_cp": "最後の候補差", "root": "根の局面の評価の内訳", "model_version": "学習モデルの版"
  }
}
*/
struct SearchDiagnostics {
    shogi::ai_package::SearchStopMode mode = shogi::ai_package::SearchStopMode::Full;
    std::optional<StopCause> reason{};
    int completed_depth = 0;
    std::uint64_t nodes = 0;
    std::chrono::milliseconds elapsed{0};
    std::optional<double> confidence{};
    std::uint32_t stable_count = 0;
    std::optional<int> candidate_gap_cp{};
    ScoreBreakdown root{};
    std::string model_version{};
};

/* {"責務": {"format_diagnostics": "診断を key=value の1行にする"}, "引数": {"diagnostics": "診断"},
   "戻り値": {"text": "空の値は none"}} */
[[nodiscard]] std::string format_diagnostics(const SearchDiagnostics& diagnostics);

/*
{
  "責務": {"EngineConfig": "Engine の停止方針・融合設定・時間の余裕を保持する"},
  "フィールド": {
    "policy": "停止方針（既定は inf）", "hybrid": "融合設定",
    "time_margin": "時間上限より早く止める余裕"
  }
}
*/
struct EngineConfig {
    shogi::ai_package::AdaptiveSearchPolicy policy{};
    HybridConfig hybrid{};
    std::chrono::milliseconds time_margin{10}; // #204 仮の値
};

/*
{
  "責務": {"AdaptiveHybridEngine": "融合評価と反復深化αβで、time・con・inf の方針に従い手を選ぶ"},
  "処理": [
    "1: 探索開始時に学習評価元（モデル）を固定する",
    "2: SearchLimits と方針を統合する",
    "3: 反復ごとに確信度と収束を観測して停止する",
    "4: 診断を残す"
  ],
  "フィールド": {
    "handcrafted_": "手作り評価元", "learned_": "次の探索で使う学習評価元", "model_version_": "モデルの版",
    "config_": "設定", "clock_": "時計", "cancel_": "外部の中断", "listener_": "反復の通知先",
    "scorer_": "確信度の計算", "diagnostics_": "直近の診断"
  },
  "補足": [
    "inf は収束・確信度では止まらない。SearchLimits.time_limit（対局時計）は外部の打ち切りとして守る",
    "別スレッドから設定を変更しないこと"
  ]
}
*/
class AdaptiveHybridEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": {"AdaptiveHybridEngine()": "評価元と設定を受け取る"},
      "引数": {"handcrafted": "手作り評価元", "config": "設定", "clock": "時計（空なら実時計）"},
      "エラー": {"AdaptiveSearchPolicyError": "方針が不正", "std::invalid_argument": "評価元・融合設定・余裕が不正"}
    }
    */
    explicit AdaptiveHybridEngine(std::shared_ptr<const EvaluationSource> handcrafted, EngineConfig config = {},
                                  shogi::ai_package::MillisecondClock clock = {});

    /* {"責務": {"set_learned": "学習評価元と版を差し替える。次の探索から使う"},
       "引数": {"learned": "評価元（空で解除）", "model_version": "manifest の版"}} */
    void set_learned(std::shared_ptr<const EvaluationSource> learned, std::string model_version);

    /* {"責務": {"set_cancel": "外部からの中断関数を設定する"}, "引数": {"cancel": "true で打ち切る"}} */
    void set_cancel(std::function<bool()> cancel);

    /* {"責務": {"set_iteration_listener": "反復ごとの診断の通知先を設定する"}, "引数": {"listener": "通知先"}} */
    void set_iteration_listener(std::function<void(const SearchDiagnostics&)> listener);

    /* {"責務": {"name": "AIの名前を返す"}, "戻り値": {"name": "adaptive_hybrid"}} */
    [[nodiscard]] std::string name() const override;

    using shogi::Engine::search;

    /*
    {
      "責務": {"search": "方針と制限に従って探索し、最善手を返す"},
      "引数": {"position": "局面", "limits": "対局側の制限（時間は打ち切り、inf ではノード・深さは拒否）"},
      "戻り値": {"result": "最善手。合法手が無ければ投了"},
      "副作用": {"diagnostics_": "直近の診断を置き換える"},
      "エラー": {"AdaptiveSearchPolicyError": "inf にノード・深さ上限を指定"}
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /* {"責務": {"diagnostics": "直近の探索の診断を返す"}, "戻り値": {"diagnostics": "診断"}} */
    [[nodiscard]] const SearchDiagnostics& diagnostics() const noexcept {
        return diagnostics_;
    }

  private:
    std::shared_ptr<const EvaluationSource> handcrafted_;
    std::shared_ptr<const EvaluationSource> learned_{};
    std::string model_version_{};
    EngineConfig config_;
    shogi::ai_package::MillisecondClock clock_;
    std::function<bool()> cancel_{};
    std::function<void(const SearchDiagnostics&)> listener_{};
    confidence::DefaultConfidenceScorer scorer_{};
    SearchDiagnostics diagnostics_{};
};

} // namespace kadoka::adaptive_hybrid
