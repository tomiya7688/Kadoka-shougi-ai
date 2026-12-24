#pragma once

#include "kadoka/position.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace kadoka::shogi {

// 後手の千日手方針。STRICT は強制勝ちを捨てず、PRACTICAL は明白な勝ちを優先しない余地を残す。
/*
{
  "責務": { "GoteSennichitePolicy": "後手の千日手方針（研究用パラメータ）を表す" },
  "補足": ["公式の既定値は Strict とする（#356）", "先手の目的には影響しない"]
}
*/
enum class GoteSennichitePolicy : std::uint8_t {
    Strict,
    Practical,
};

// 千日手のサイクルの分類。判定順は Illegal, Forced, Stable・Fragile・LosingCycle の順。
/*
{
  "責務": { "CycleQuality": "千日手サイクルの品質の分類（#356 の5種）を表す" },
  "補足": ["分類は classify_cycle が決める"]
}
*/
enum class CycleQuality : std::uint8_t {
    Forced,
    Stable,
    Fragile,
    LosingCycle,
    IllegalPerpetualCheck,
};

// 手番ごとの目的関数の重みと、千日手を評価に使うかの設定。
/*
{
  "責務": { "ObjectiveProfile": "先手・後手それぞれの目的関数の重みを保持する" },
  "フィールド": {
    "w_win": "P(win) の重み（0 以上）",
    "w_draw": "P(draw by repetition) の重み（0 以上）",
    "w_loss": "P(loss) の重み（0 以上。効用では減点）",
    "repetition_preference": "千日手を評価に使うか。先手は false",
    "keep_forced_win": "強制勝ちを千日手より優先するか。Strict は true、Practical は false"
  },
  "補足": ["後手の重みは w_draw > w_win を満たす（#356 の STRICT 条件）"]
}
*/
struct ObjectiveProfile {
    double w_win{0.0};
    double w_draw{0.0};
    double w_loss{0.0};
    bool repetition_preference{false};
    bool keep_forced_win{false};
};

// 1 手の結果の確率。win + draw + loss は 1 に等しい。
/*
{
  "責務": { "OutcomeProbabilities": "1 手後の勝ち・千日手引き分け・負けの確率を保持する" },
  "フィールド": {
    "win": "P(win)。0 以上 1 以下",
    "draw": "P(draw by repetition)。0 以上 1 以下",
    "loss": "P(loss)。0 以上 1 以下"
  }
}
*/
struct OutcomeProbabilities {
    double win{0.0};
    double draw{0.0};
    double loss{0.0};
};

// 千日手に関する効用の補正項。escape_risk と perpetual_check_risk は大きさ（0 以上）で、効用では減点する。
/*
{
  "責務": { "DrawBonuses": "千日手に関する効用の補正項を保持する" },
  "フィールド": {
    "funnel_bonus": "Draw Funnel の加点（0 以上）",
    "cycle_stability": "サイクルの安定度の加点（0 以上）",
    "escape_risk": "相手の脱出リスクの大きさ（0 以上）",
    "perpetual_check_risk": "連続王手の反則リスクの大きさ（0 以上）"
  }
}
*/
struct DrawBonuses {
    double funnel_bonus{0.0};
    double cycle_stability{0.0};
    double escape_risk{0.0};
    double perpetual_check_risk{0.0};
};

// サイクルの評価に使う入力。確率は [0, 1] とする。
/*
{
  "責務": { "CycleMetrics": "サイクル分類と品質スコアの入力を保持する" },
  "フィールド": {
    "p_draw": "サイクルが千日手で終わる確率",
    "p_loss_after_escape": "相手が抜けた後に負ける確率",
    "opponent_can_escape": "相手がサイクルから抜けられるか",
    "perpetual_check_violation": "連続王手の反則を含むか"
  }
}
*/
struct CycleMetrics {
    double p_draw{0.0};
    double p_loss_after_escape{0.0};
    bool opponent_can_escape{false};
    bool perpetual_check_violation{false};
};

// Draw Funnel の入力。すべて [0, 1] の値とする。
/*
{
  "責務": { "DrawFunnelInputs": "Draw Funnel の値を計算する入力を保持する" },
  "フィールド": {
    "repetition_reachability": "千日手への到達しやすさ",
    "cycle_stability": "サイクルの安定度",
    "opponent_return_pressure": "相手を戻す圧力",
    "escape_quality": "相手の脱出の質（大きいほど悪い）",
    "tactical_risk": "戦術的な危険（大きいほど悪い）"
  }
}
*/
struct DrawFunnelInputs {
    double repetition_reachability{0.0};
    double cycle_stability{0.0};
    double opponent_return_pressure{0.0};
    double escape_quality{0.0};
    double tactical_risk{0.0};
};

// 手番に対応する目的関数の設定を返す。先手は勝ちと負けだけ、後手は千日手も含める。
/*
{
  "責務": { "select_objective": "手番と後手の方針から目的関数の重みを決める" },
  "処理": [
    "先手は w_win = 1, w_loss = 1, w_draw = 0 とし、千日手の評価を使わない",
    "後手は w_draw = 1, w_loss = 1, w_win = 0.5 とし、千日手の評価を使う",
    "後手の keep_forced_win は方針が Strict のとき true とする"
  ],
  "引数": {
    "side": "判定する手番",
    "policy": "後手の千日手方針"
  },
  "戻り値": { "profile": "手番に対応する目的関数の設定" },
  "補足": ["重みの初期値は #356 の未確定値。既定値は既存の評価の桁（1 と 0.5）に合わせた"]
}
*/
[[nodiscard]] ObjectiveProfile select_objective(Color side, GoteSennichitePolicy policy);

// 目的関数の効用を計算する。千日手の補正項は repetition_preference が true のときだけ使う。
/*
{
  "責務": { "objective_utility": "確率と補正項から目的関数の効用を計算する" },
  "処理": [
    "w_win * P(win) - w_loss * P(loss) + w_draw * P(draw) を計算する",
    "repetition_preference が true のときだけ補正項を加減する（加点は funnel_bonus と cycle_stability、減点は escape_risk と perpetual_check_risk）"
  ],
  "引数": {
    "profile": "select_objective が返した設定",
    "outcome": "1 手後の結果の確率",
    "bonuses": "千日手の補正項"
  },
  "戻り値": { "utility": "効用の値" },
  "エラー": {
    "std::invalid_argument": "確率が [0, 1] の外、または合計が 1 から外れるとき。補正項が負または非有限のとき"
  },
  "補足": ["先手の効用は千日手の確率と補正項の影響を受けない"]
}
*/
[[nodiscard]] double objective_utility(const ObjectiveProfile& profile, const OutcomeProbabilities& outcome,
                                       const DrawBonuses& bonuses);

// サイクルの品質のスコアを計算する。P(draw) - P(loss after escape) から連続王手の反則の罰則を引く。
/*
{
  "責務": { "cycle_quality_score": "サイクルの品質スコアを計算する" },
  "処理": [
    "入力の確率を検査する",
    "P(draw) - P(loss after escape) を計算する",
    "連続王手の反則があれば罰則 1 を引く（#356 の値）"
  ],
  "引数": { "metrics": "サイクルの入力" },
  "戻り値": { "score": "品質スコア。大きいほど良い" },
  "エラー": { "std::invalid_argument": "確率が [0, 1] の外、または非有限のとき" }
}
*/
[[nodiscard]] double cycle_quality_score(const CycleMetrics& metrics);

// サイクルを 5 種類のどれかに分類する。反則を最優先し、次に脱出の可否、最後にスコアで決める。
/*
{
  "責務": { "classify_cycle": "サイクルの品質を分類する" },
  "処理": [
    "連続王手の反則があれば IllegalPerpetualCheck を返す",
    "相手が抜けられなければ Forced を返す",
    "スコアが 0.5 以上なら Stable、0 以上なら Fragile、0 未満なら LosingCycle を返す"
  ],
  "引数": { "metrics": "サイクルの入力" },
  "戻り値": { "quality": "分類結果" },
  "エラー": { "std::invalid_argument": "cycle_quality_score と同じ条件" },
  "補足": ["0.5 は #356 の未確定値で、既存の確率判定の桁（0.5）に合わせた"]
}
*/
[[nodiscard]] CycleQuality classify_cycle(const CycleMetrics& metrics);

// Draw Funnel の値を計算する。到達・安定・圧力を加点し、脱出の質と戦術的な危険を減点する。
/*
{
  "責務": { "draw_funnel_value": "後手の Draw Funnel の値を計算する" },
  "処理": [
    "DrawFunnelValue = 到達 + 安定 + 圧力 - 脱出の質 - 戦術的な危険 を計算する",
    "各入力は重み 1 で扱う（式は #356 の定義どおり）"
  ],
  "引数": { "inputs": "Draw Funnel の入力" },
  "戻り値": { "value": "Draw Funnel の値" },
  "エラー": { "std::invalid_argument": "いずれかの入力が [0, 1] の外、または非有限のとき" }
}
*/
[[nodiscard]] double draw_funnel_value(const DrawFunnelInputs& inputs);

// 千日手の局面の状態。履歴から出現回数・サイクルの長さ・連続王手の状態を得る。
/*
{
  "責務": { "RepetitionState": "最新局面の千日手に関する履歴上の状態を保持する" },
  "フィールド": {
    "occurrence_count": "最新局面と同一の局面の出現回数（最新を含む）。履歴が空なら 0",
    "cycle_length": "直前の同一局面からの手数（手数単位）。同一局面が 1 回以下なら 0",
    "side_to_move": "最新局面の手番",
    "perpetual_check_status": "adjudicate_repetition の判定結果（連続王手の反則を含む）"
  },
  "補足": [
    "探索に依存する項目（distance_to_next_occurrence、cycle_signature、escape_edges、opponent_break_edges）は未実装で、探索の実装後に追加する",
    "千日手の判定の正本は adjudicate_repetition とする"
  ]
}
*/
struct RepetitionState {
    std::size_t occurrence_count{0};
    std::size_t cycle_length{0};
    Color side_to_move{Color::Black};
    RepetitionStatus perpetual_check_status{RepetitionStatus::None};
};

// 履歴の最新局面について RepetitionState を作る。履歴の順序は adjudicate_repetition と同じとする。
/*
{
  "責務": { "build_repetition_state": "履歴から最新局面の千日手の状態を作る" },
  "処理": [
    "履歴が空なら既定値を返す",
    "最新と同一局面の出現回数を数え、直前の出現との手数差を cycle_length とする",
    "連続王手の状態は adjudicate_repetition から得る"
  ],
  "引数": { "history": "初期局面から順に並んだ局面の履歴。最後の要素が最新" },
  "戻り値": { "state": "最新局面の千日手の状態" },
  "補足": ["履歴の過去の局面だけを使う。将来の出現は見ない"]
}
*/
[[nodiscard]] RepetitionState build_repetition_state(std::span<const Position> history);

} // namespace kadoka::shogi
