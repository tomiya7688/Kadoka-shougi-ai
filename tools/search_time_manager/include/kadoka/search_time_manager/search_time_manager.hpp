#pragma once

/* {
  "責務": "[Adaptive Time Manager v1: 残り時間・局面の複雑度・探索結果の信頼度から、1手の soft / hard の思考時間と追加 iteration の継続判断を決める（Issue #206）]",
  "依存": "[標準ライブラリのみ。時計（残り時間の正式な判定）は Runtime 側が持ち、この部品は与えられた値だけを使う]",
  "補足": "[時計を二重管理しない。深さ1の完了前に継続判断を呼ばない（深さ1は合法手の確保のため呼び出し側が必ず完了させる）]"
} */

#include <cstdint>

namespace kadoka::search_time_manager {

/* {
  "責務": "[TimeManagerConfig: 思考時間の配分と継続判断の基準を保持する]",
  "フィールド": "[safety_margin_ms: hard の計算前に残り時間から差し引く余裕（ミリ秒、0以上）] [expected_moves_left: 残りの手数の見込み（1以上の有限値）] [hard_multiplier: 基準の時間に掛けて hard を求める倍率（1以上の有限値）] [complexity_gain: 複雑度 1 のとき soft を基準の何倍まで伸ばすかの係数（0以上の有限値）] [soft_confidence_threshold: soft に達した時にこの信頼度以上なら終了する閾値（0から1）]",
  "補足": "[既定値は v1 の出発点。仮の値は Issue #206 で実測により決める。学習や対局による調整はまだ行っていない]"
} */
struct TimeManagerConfig {
    std::int64_t safety_margin_ms = 50;     // 仮の値（#206）
    double expected_moves_left = 30.0;      // 仮の値（#206）
    double hard_multiplier = 3.0;           // 仮の値（#206）
    double complexity_gain = 0.5;           // 仮の値（#206）
    double soft_confidence_threshold = 0.8; // 仮の値（#206）
};

/* {
  "責務": "[TimeBudget: 1手の思考に与える soft と hard の時間（ミリ秒）を保持する]",
  "フィールド": "[soft_ms: 十分考えたとみなせる時間。信頼度が高ければここで終了する（0以上、hard_ms 以下）] [hard_ms: 絶対に超えない停止境界（0以上、残り時間から安全余裕を引いた値以下）]",
  "補足": "[hard_ms が 0 の時は、探索を始める前に深さ1だけを完了させる（呼び出し側の責務）]"
} */
struct TimeBudget {
    std::int64_t soft_ms = 0;
    std::int64_t hard_ms = 0;
};

/* {
  "責務": "[TimeDecision: 1 iteration の完了後に追加の探索を続けるかの判断結果を表す]",
  "値": "[Continue: 追加の iteration を行う] [StopSoftConfident: soft に達し、信頼度が閾値以上なので終了する] [StopHardDeadline: hard に達したので探索中の iteration を捨てて終了する]"
} */
enum class TimeDecision {
    Continue,
    StopSoftConfident,
    StopHardDeadline,
};

/* {
  "責務": "[begin: 残り時間と局面の複雑度から1手の soft / hard の思考時間を決める]",
  "処理": "[1: 設定と引数の範囲を検証する] [2: 残り時間から安全余裕を引いた使える時間を求める] [3: 残りの手数の見込みで基準の時間を割る] [4: 複雑度で soft を伸ばし、hard は使える時間と基準の倍率の小さい方にする] [5: soft が hard を超えないように揃える]",
  "引数": "[remaining_ms: 残り時間（ミリ秒、0以上。Runtime / MatchClock から渡された正式な値）] [complexity: 局面の複雑度（0から1）] [config: 配分の設定]",
  "戻り値": "[budget: soft_ms と hard_ms]",
  "副作用": "[なし]",
  "エラー": "[remaining_ms が負、complexity が 0 から 1 の外、設定の値が範囲外の時は std::invalid_argument]"
} */
[[nodiscard]] TimeBudget begin(std::int64_t remaining_ms, double complexity, const TimeManagerConfig& config);

/* {
  "責務": "[should_continue: 1 iteration 完了後に、追加の iteration を続けるか判断する]",
  "処理": "[1: 引数の範囲を検証する] [2: 経過時間が hard 以上なら StopHardDeadline] [3: soft 以上で信頼度が閾値以上なら StopSoftConfident] [4: それ以外は Continue（soft 未満、または信頼度が低く hard まで追加する）]",
  "引数": "[budget: begin が決めた時間] [elapsed_ms: 探索開始からの経過時間（ミリ秒、0以上）] [confidence: 直近の iteration の信頼度（0から1）] [config: 継続判断の設定]",
  "戻り値": "[decision: 継続または停止の理由]",
  "副作用": "[なし]",
  "エラー": "[elapsed_ms が負、confidence が 0 から 1 の外、閾値が 0 から 1 の外、budget の soft が hard を超える時は std::invalid_argument]"
} */
[[nodiscard]] TimeDecision should_continue(const TimeBudget& budget, std::int64_t elapsed_ms, double confidence,
                                           const TimeManagerConfig& config);

} /* namespace kadoka::search_time_manager */
