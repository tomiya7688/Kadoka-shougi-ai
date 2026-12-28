#pragma once

/* {
  "責務": "ブザービーターの探索ベース v0。canonical core の合法手・終局・千日手から終局の証拠を作り、候補手を選ぶ",
  "依存": ["termination（分析・プリセット）", "kadoka_shogi_core"]
} */

#include "kadoka/position.hpp"
#include "kadoka/specialty/termination.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::specialty {

/* {
  "責務": "終局確率を分けて持つ多段 horizon の手数（#405 の Termination Horizon）"
} */
inline constexpr std::array<std::uint32_t, 4> kTerminationHorizons{4, 8, 16, 32};

/* {
  "責務": "TerminationSearchConfig: 終局の証拠を集める探索の予算を表す",
  "フィールド": {
    "depth": "対象局面から先を読む最大手数",
    "node_budget": "訪問してよい節点数の上限（反復深化の全段の合計。1以上）"
  }
} */
struct TerminationSearchConfig {
    std::uint32_t depth{2};
    std::uint64_t node_budget{20000};
};

/* {
  "責務": "TerminalDistribution: 一様ランダムな応手での終局種別ごとの確率を表す（視点は指定した色）",
  "フィールド": {
    "win": "視点の色が勝つ終局の確率",
    "loss": "視点の色が負ける終局の確率",
    "draw": "千日手の引分けの確率",
    "other": "勝者を定められない終局（王手でない合法手なし）の確率"
  }
} */
struct TerminalDistribution {
    double win{0.0};
    double loss{0.0};
    double draw{0.0};
    double other{0.0};
};

/* {
  "責務": "TerminationSearchResult: 1局面の探索で得た終局の事実を表す",
  "フィールド": {
    "evidence": "TerminationAnalyzer へ渡す証拠",
    "reason": "対象局面そのものの終了理由（終局していなければ Ongoing）",
    "explored_depth": "全節点を読み切った手数",
    "truncated": "節点予算で要求の深さまで読めなかったか（実際の終局ではない）",
    "terminal_within": "添字 k は k 手以内に終局する確率（k = 0..explored_depth。一様ランダム応手）",
    "distribution": "explored_depth 手以内の終局種別の確率",
    "min_terminal_depth": "最も浅い終局までの手数（見つからなければ空）",
    "loss_next_ply": "次の1手で視点の色が負ける終局があるか（自滅の警告）"
  }
} */
struct TerminationSearchResult {
    SearchTerminationEvidence evidence{};
    TerminalReason reason{TerminalReason::Ongoing};
    std::uint32_t explored_depth{0};
    bool truncated{false};
    std::vector<double> terminal_within{};
    TerminalDistribution distribution{};
    std::optional<std::uint32_t> min_terminal_depth{};
    bool loss_next_ply{false};
};

/* {
  "責務": "search_termination: 履歴の末尾の局面から終局の証拠を集める",
  "処理": ["1: 反復深化で全合法手を読み、予算内で読み切れた最も深い段の結果を返す", "2: 各節点で詰み・合法手なし・千日手を Core で判定する"],
  "引数": ["history: 開始局面から対象局面までの列（空でない）", "perspective: 勝敗を数える視点の色", "config: 探索予算"],
  "戻り値": "終局の事実",
  "エラー": "history が空、node_budget が0なら std::invalid_argument"
} */
[[nodiscard]] TerminationSearchResult search_termination(std::span<const shogi::Position> history,
                                                         shogi::Color perspective,
                                                         const TerminationSearchConfig& config);

/* {
  "責務": "horizon_probability: k 手以内の終局確率を返す。読んでいない手数は推定しない",
  "引数": ["result: 探索結果", "horizon: 手数"],
  "戻り値": "確率。読み切った深さより先は、確率が既に1の場合を除き空"
} */
[[nodiscard]] std::optional<double> horizon_probability(const TerminationSearchResult& result, std::uint32_t horizon);

/* {
  "責務": "OutcomeEvaluator: 勝敗評価（BaseOutcome）の接続口",
  "引数": ["history: 候補手の後までの局面列", "mover: 候補手を指した色"],
  "戻り値": "mover から見た評価（センチポーン）"
} */
using OutcomeEvaluator = std::function<int(std::span<const shogi::Position> history, shogi::Color mover)>;

/* {
  "責務": "material_outcome: 既定の勝敗評価（盤と持ち駒の駒割り）。学習評価を接続するまでの非学習の基準",
  "引数": ["history: 局面列（末尾を評価する）", "mover: 視点の色"],
  "戻り値": "駒割りの差（センチポーン）",
  "エラー": "history が空なら std::invalid_argument"
} */
[[nodiscard]] int material_outcome(std::span<const shogi::Position> history, shogi::Color mover);

/* {
  "責務": "終局が確定した候補の勝敗評価に使う値（駒割りより常に大きい）"
} */
inline constexpr int kTerminalOutcomeCp = 30000;

/* {
  "責務": "TerminationChoice: 候補1手の分析を表す",
  "フィールド": {
    "move": "候補手",
    "base_score_cp": "勝敗評価。即時の終局と次の1手の負けは kTerminalOutcomeCp で上書きする",
    "search": "候補手の後の局面の探索結果",
    "analysis": "Endability・期待残り手数・終局圧力",
    "progress": "TerminationProgress = Endability(後) - Endability(前)"
  }
} */
struct TerminationChoice {
    shogi::Move move{};
    int base_score_cp{0};
    TerminationSearchResult search{};
    TerminationAnalysis analysis{};
    double progress{0.0};
};

/* {
  "責務": "TerminationDecision: 1手の決定と全候補の分析（telemetry）を表す",
  "フィールド": {
    "preset": "使ったプリセット",
    "before": "着手前の局面の分析",
    "candidates": "合法手の順の候補分析（合法手が無ければ空）",
    "selected": "選んだ候補の添字（候補が無ければ空）"
  }
} */
struct TerminationDecision {
    TerminationPreset preset{TerminationPreset::Sane};
    TerminationAnalysis before{};
    std::vector<TerminationChoice> candidates{};
    std::optional<std::size_t> selected{};
};

/* {
  "責務": "decide_termination_move: 全合法手を分析し、プリセットに従って1手を選ぶ",
  "処理": [
    "1: 着手前の局面を分析する",
    "2: 各合法手の後の局面を探索し、勝敗評価と終局圧力を作る",
    "3: 同点は、勝敗を見るプリセットでは勝敗評価、次に Endability の高い手を優先する"
  ],
  "引数": ["history: 現局面までの列", "preset: プリセット", "config: 終局性の設定", "search: 候補1手あたりの探索予算",
           "evaluator: 勝敗評価（空なら material_outcome）"],
  "戻り値": "決定と候補の分析",
  "エラー": "history が空、設定が範囲外なら std::invalid_argument"
} */
[[nodiscard]] TerminationDecision decide_termination_move(std::span<const shogi::Position> history,
                                                          TerminationPreset preset, const TerminationConfig& config,
                                                          const TerminationSearchConfig& search,
                                                          const OutcomeEvaluator& evaluator = {});

} /* namespace kadoka::specialty */
