#pragma once

/*
{
  "責務": { "merry_slime_engine.hpp": "賢者メリースライムの最小Engine骨格。評価・事前確率の部品を交換可能なI/Fで受け、候補を統合し、randomizer=0の決定論経路を提供する" },
  "依存": ["kadoka_shogi_core（Engine/Position）", "kadoka_shogi_alpha_beta（Evaluator）", "kadoka_shogi_score_fusion", "kadoka_shogi_move_selector"]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

/*
{
  "責務": { "DeterminismLevel": "決定論のレベルを区別する" },
  "フィールド": {
    "Logical": "同一build・同一thread数・同一設定で同一結果。時間上限は有効",
    "Strict": "時間・外部要因に依存しない検証用。時間上限を無視する"
  }
}
*/
enum class DeterminismLevel : std::uint8_t { Logical, Strict };

/*
{
  "責務": { "DecisionConfidenceConfig": "停止判定に使う decision_confidence の算出設定（版・最低深さ・飽和差・停止下限）を保持する" },
  "フィールド": {
    "version": "算出方式の版（設定hashと記録に含める）",
    "min_depth": "confidence stopを許可する最低探索深さ（1以上）",
    "saturation_gap": "この統合スコア差で確信度が1になる差（正の有限値）",
    "stop_threshold": "stopを許可する確信度の下限（0以上1以下）"
  },
  "補足": ["数値は既定の仮の値（#16）。実測（A/B・固定局面）で校正する"]
}
*/
struct DecisionConfidenceConfig {
    std::string version = "decision-conf-v1";
    int min_depth = 3;           // 仮の値（#16）
    double saturation_gap = 1.0; // 仮の値（#16）
    double stop_threshold = 0.8; // 仮の値（#16）
};

/*
{
  "責務": { "MerrySlimeConfig": "Engineの探索予算・randomizer・決定論・部品版・確信度設定を保持する" },
  "フィールド": {
    "depth": "候補ごとの探索深さ（1以上）",
    "node_limit_per_candidate": "候補ごとのノード上限（1以上）",
    "randomizer": "同等候補内で散らす確率（0以上1以下。0は完全決定論）",
    "near_best_threshold": "同等とみなす統合スコア差（0以上の有限値）",
    "seed": "randomizerの乱数seed（対局/Participant設定から注入）",
    "determinism": "決定論レベル",
    "calibration_version": "統合方式の版（設定hashに含める）",
    "policy_version": "policy部品の版",
    "value_version": "value/評価部品の版",
    "opening_version": "定跡部品の版",
    "search_version": "探索本体の版",
    "confidence": "decision_confidenceの算出設定"
  },
  "補足": ["policy/value/opening/search/calibrationの版はいずれも独立に設定hashへ含め、部品の版だけを変えた時にhashが変わることを保証する"]
}
*/
struct MerrySlimeConfig {
    int depth = 2;
    std::int64_t node_limit_per_candidate = 20000;
    double randomizer = 0.0;
    double near_best_threshold = 0.3;
    std::uint64_t seed = 1;
    DeterminismLevel determinism = DeterminismLevel::Logical;
    std::string calibration_version = "v1";
    std::string policy_version = "v1";
    std::string value_version = "v1";
    std::string opening_version = "v1";
    std::string search_version = "v1";
    DecisionConfidenceConfig confidence{};
};

/*
{
  "責務": { "DecisionConfidence": "根の1位と2位の差から求めた決定の確からしさと、停止を許可してよいかの判定結果を保持する" },
  "フィールド": {
    "value": "0以上1以下の確信度（2位が無い時は0）",
    "stop_allowed": "最低深さを満たし value が停止下限以上の時true"
  }
}
*/
struct DecisionConfidence {
    double value = 0.0;
    bool stop_allowed = false;
};

/*
{
  "責務": { "validate_decision_confidence_config": "確信度の設定が範囲内かを検査する" },
  "引数": { "config": "検査する設定" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "min_depthが1未満、saturation_gapが正の有限値でない、stop_thresholdが[0,1]外の場合" }
}
*/
void validate_decision_confidence_config(const DecisionConfidenceConfig& config);

/*
{
  "責務": { "estimate_decision_confidence": "1位・2位の統合スコアと完了深さから確信度と停止可否を求める（純粋関数）" },
  "処理": [
    "設定を検査する",
    "2位が無ければ確信度0・停止不可とする",
    "(1位-2位)/saturation_gap を0以上1以下に収める",
    "完了深さが最低深さ以上かつ確信度が停止下限以上なら停止可とする"
  ],
  "引数": {
    "best": "1位の統合スコア",
    "second": "2位の統合スコア（無ければempty）",
    "completed_depth": "1位と2位の両方が完了した探索深さ",
    "config": "算出設定"
  },
  "戻り値": { "confidence": "確信度と停止可否" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "設定が範囲外の場合" }
}
*/
[[nodiscard]] DecisionConfidence estimate_decision_confidence(double best, std::optional<double> second,
                                                              int completed_depth,
                                                              const DecisionConfidenceConfig& config);

/*
{
  "責務": { "RootScorer": "根の候補手1つを評価して統合入力（値・scale・weight・confidence）にする交換可能な部品のI/F" },
  "処理": ["局面と候補手を受ける", "値が無ければ value を空にした入力を返す"],
  "補足": ["HandcraftedEvaluator・ValueEvaluator（ML/NNUE）・SearchCore の差替え口", "ML/NNUE実体は未実装（#16 後続段階）"]
}
*/
class RootScorer {
  public:
    /*
    {
      "責務": { "~RootScorer": "派生クラスを基底ポインタ経由で安全に破棄する" },
      "副作用": { "なし": "" }
    }
    */
    virtual ~RootScorer() = default;

    /*
    {
      "責務": { "name": "部品名と版を返す（設定hashに含める）" },
      "処理": ["部品名を返す"],
      "引数": {},
      "戻り値": { "name": "部品名" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] virtual std::string name() const = 0;

    /*
    {
      "責務": { "score": "候補手を評価して統合入力にする" },
      "処理": ["局面と候補手を受ける", "指定の深さ・ノード上限で評価する", "値が得られなければ value を空にした入力を返す"],
      "引数": {
        "position": "根の局面",
        "move": "評価する合法手",
        "depth": "探索深さ",
        "node_limit": "ノード上限"
      },
      "戻り値": { "input": "統合入力。scaleでcp相当へ正規化される。評価できなければ value が空" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] virtual score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move,
                                                          int depth, std::int64_t node_limit) const = 0;
};

/*
{
  "責務": { "PriorProvider": "定跡・ML policy由来の候補prior（root候補制御）を返すI/F" },
  "処理": ["局面を受ける", "候補手ごとのprior入力を返す"],
  "補足": [
    "OpeningProvider・PolicyProvider の差替え口",
    "実体は未実装（#16 後続段階）",
    "priorが無い手は統合に加わらない"
  ]
}
*/
class PriorProvider {
  public:
    /*
    {
      "責務": { "~PriorProvider": "派生クラスを基底ポインタ経由で安全に破棄する" },
      "副作用": { "なし": "" }
    }
    */
    virtual ~PriorProvider() = default;

    /*
    {
      "責務": { "name": "部品名と版を返す（設定hashに含める）" },
      "処理": ["部品名を返す"],
      "引数": {},
      "戻り値": { "name": "部品名" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] virtual std::string name() const = 0;

    /*
    {
      "責務": { "prior": "候補手のprior入力を返す" },
      "処理": ["局面と候補手を受ける", "事前情報が無ければ value を空にした入力を返す"],
      "引数": {
        "position": "根の局面",
        "move": "候補手"
      },
      "戻り値": { "input": "prior入力。この手に事前情報が無ければ value が空" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] virtual score_fusion::FusionInput prior(const shogi::Position& position,
                                                          const shogi::Move& move) const = 0;
};

/*
{
  "責務": { "AlphaBetaScorer": "既存のEvaluatorとAlphaBetaSearchで候補を評価するRootScorer（HandcraftedEvaluator相当）" },
  "フィールド": {
    "evaluator_": "葉の評価関数（参照）",
    "scale_": "cp相当へ正規化する除数",
    "weight_": "統合の重み"
  }
}
*/
class AlphaBetaScorer final : public RootScorer {
  public:
    /*
    {
      "責務": { "AlphaBetaScorer": "評価関数・scale・重みを指定して作る" },
      "処理": ["scaleが正の有限値か検査する", "weightが0以上の有限値か検査する", "各値を保持する"],
      "引数": {
        "evaluator": "評価関数（寿命は呼び出し側が保証する）",
        "scale": "正の有限値",
        "weight": "0以上の有限値"
      },
      "戻り値": { "scorer": "作った部品" },
      "エラー": { "std::invalid_argument": "scale・weightが範囲外の場合" }
    }
    */
    AlphaBetaScorer(const alpha_beta::Evaluator& evaluator, double scale, double weight);

    /*
    {
      "責務": { "name": "部品名を返す" },
      "処理": ["部品名 alpha_beta_scorer を返す"],
      "引数": {},
      "戻り値": { "name": "\"alpha_beta_scorer\"" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "score": "着手後の局面を探索し、根視点の値を統合入力にする" },
      "処理": [
        "相手に合法手が無ければ詰みとする",
        "子局面を指定深さ・ノード上限で探索する",
        "深さに届かなければ value を空にする"
      ],
      "引数": {
        "position": "根の局面",
        "move": "候補手",
        "depth": "子局面の探索深さの上限",
        "node_limit": "ノード上限"
      },
      "戻り値": { "input": "根視点の値とscale・weightを持つ入力" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move, int depth,
                                                  std::int64_t node_limit) const override;

  private:
    const alpha_beta::Evaluator& evaluator_;
    double scale_;
    double weight_;
};

/*
{
  "責務": { "MerrySlimeTelemetry": "直近の探索の記録（停止理由・設定hash・randomizer発動の有無・確信度）を保持する" },
  "フィールド": {
    "stop_reason": "停止理由（complete・time_limit・cancel・no_legal_moves）",
    "config_hash": "設定と部品名から作る16進hash",
    "candidates": "評価した候補数",
    "randomized": "randomizerが最高点以外を選んだか",
    "selected_probability_pool": "同等候補集合の大きさ",
    "decision_confidence": "直近の確信度（0以上1以下）",
    "confidence_stop_allowed": "停止を許可してよいか",
    "confidence_version": "確信度の算出版"
  }
}
*/
struct MerrySlimeTelemetry {
    std::string stop_reason;
    std::string config_hash;
    std::size_t candidates = 0;
    bool randomized = false;
    std::size_t selected_probability_pool = 0;
    double decision_confidence = 0.0;
    bool confidence_stop_allowed = false;
    std::string confidence_version;
};

/*
{
  "責務": { "MerrySlimeEngine": "部品を統合して根候補を選ぶEngine。randomizerは最終選択層だけに置く" },
  "処理": [
    "合法手を列挙する",
    "各候補をScorerとPriorで評価し統合する",
    "randomizer=0なら最高点（同点は先頭）、>0なら同等集合内だけで確率選択する"
  ],
  "フィールド": {
    "config_": "設定",
    "scorers_": "評価部品の一覧",
    "priors_": "prior部品の一覧",
    "fusion_": "統合方式（WeightedFusion）",
    "cancel_": "外部からの中断旗",
    "telemetry_": "直近の探索の記録"
  }
}
*/
class MerrySlimeEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "MerrySlimeEngine": "設定と部品を受けて作る" },
      "処理": ["設定と部品を検査する", "設定hashを記録へ入れる"],
      "引数": {
        "config": "設定",
        "scorers": "評価部品（1つ以上）",
        "priors": "prior部品（空でもよい）"
      },
      "戻り値": { "engine": "作ったEngine" },
      "エラー": { "std::invalid_argument": "設定が範囲外・scorersが空・部品がnullの場合" }
    }
    */
    MerrySlimeEngine(MerrySlimeConfig config, std::vector<std::shared_ptr<const RootScorer>> scorers,
                     std::vector<std::shared_ptr<const PriorProvider>> priors = {});

    /*
    {
      "責務": { "name": "Engine名を返す" },
      "処理": ["Engine名 merry_slime を返す"],
      "引数": {},
      "戻り値": { "name": "\"merry_slime\"" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "SearchLimitsを受けて根候補から1手を選ぶ" },
      "処理": [
        "合法手が無ければ Resign を返す",
        "depth_limit・node_limit を設定の予算に上書きする（小さい方）",
        "候補ごとに中断旗と時間上限を確かめる（Strict では時間上限を無視する）",
        "統合し selector で選ぶ",
        "打ち切りで1つも評価できなければ合法手の決定的先頭を返す"
      ],
      "引数": {
        "position": "探索対象",
        "limits": "時間・ノード・深さの上限"
      },
      "戻り値": { "result": "選んだ手と統合スコア（cp相当×100の整数）" },
      "副作用": {
        "telemetry_": "直近の記録を更新する",
        "乱数": "randomizer>0 のときだけ使い、呼び出しごとに seed から作り直す"
      }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "request_cancel": "外部から探索の中断を要求する（infでも必ず受け付ける経路）" },
      "副作用": { "cancel_": "中断旗を立てる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断旗を下ろす" },
      "副作用": { "cancel_": "中断旗を下ろす" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "config_hash": "設定と部品名・版から決まる16進hashを返す" },
      "戻り値": { "hash": "同じ設定・部品なら同じ文字列" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::string config_hash() const;

    /*
    {
      "責務": { "telemetry": "直近のsearchの記録を返す" },
      "戻り値": { "telemetry": "記録の写し" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] MerrySlimeTelemetry telemetry() const;

  private:
    MerrySlimeConfig config_;
    std::vector<std::shared_ptr<const RootScorer>> scorers_;
    std::vector<std::shared_ptr<const PriorProvider>> priors_;
    score_fusion::WeightedFusion fusion_;
    std::atomic<bool> cancel_{false};
    MerrySlimeTelemetry telemetry_;
};

} // namespace kadoka::merry_slime
