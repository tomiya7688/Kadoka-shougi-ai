#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::foreshadow {

/*
{
  "責務": { "FutureEventKind": "将来の重要局面の種類（回収の対象として数える事象）を表す" },
  "補足": [
    "事象の検出器は交換可能にする。本ファイルは検出を行わず、種類の値だけを扱う",
    "候補の一覧は Issue #371 の Future Event に従う"
  ]
}
*/
enum class FutureEventKind : std::uint8_t {
    mate,
    material_swing,
    promotion,
    breakthrough,
    king_escape_restriction,
    line_opening,
    key_square_control,
    tactical_motif,
    successful_sacrifice,
    entering_king,
    draw_escape,
    evaluation_jump,
};

/*
{
  "責務": { "FutureEvent": "将来の手数で起きた重要事象と、その重要度を表す" },
  "フィールド": {
    "ply": "事象が起きた手数（0始まり）",
    "kind": "事象の種類",
    "importance": "重要度（有限、0以上1以下）。FutureImportance に当たる"
  }
}
*/
struct FutureEvent {
    std::size_t ply = 0;
    FutureEventKind kind = FutureEventKind::evaluation_jump;
    double importance = 0.0;
};

/*
{
  "責務": { "CounterfactualObservation": "同じ事象について、着手を指した履歴と代替の履歴の価値を並べて保持する" },
  "フィールド": {
    "event": "比較の対象になる将来事象",
    "actual_value": "実際の履歴（着手あり）での事象の価値（有限）",
    "counterfactual_value": "反事実の履歴（着手なし・代替）での事象の価値（有限）",
    "samples": "同一相手方策で比較した対局や seed の数。min_samples 未満は採用しない"
  },
  "補足": [
    "CausalCredit = actual_value - counterfactual_value として使う",
    "単一の読み筋（PV）を因果の証拠にしないため、複数 seed の平均値を渡すことを前提にする"
  ]
}
*/
struct CounterfactualObservation {
    FutureEvent event{};
    double actual_value = 0.0;
    double counterfactual_value = 0.0;
    std::size_t samples = 0;
};

/*
{
  "責務": { "MoveCreditTrace": "1手について、即時の効果と、後で回収された遅延因果の記録を保持する" },
  "フィールド": {
    "move_id": "着手の識別子（空でない）",
    "ply": "着手した手数（0始まり）",
    "immediate_effect": "指した直後の効果（有限。ImmediateContribution に当たる）",
    "observations": "反事実の比較の一覧。事象の手数は着手の手数より後であること"
  }
}
*/
struct MoveCreditTrace {
    std::string move_id;
    std::size_t ply = 0;
    double immediate_effect = 0.0;
    std::vector<CounterfactualObservation> observations;
};

/*
{
  "責務": { "ForeshadowConfig": "伏線評価の有効遅延区間・即効性の重み・安全下限・標本数の閾値を設定する" },
  "フィールド": {
    "min_delay": "有効な遅延の下限（手数、1以上）。既定は仮の値 #371",
    "max_delay": "有効な遅延の上限（手数、min_delay 以上）。これを超える遅延は価値を 0 にする。既定は仮の値 #371",
    "immediate_lambda": "即効性の重み λ（0以上）。既定は仮の値 #371",
    "unsoundness_weight": "安全下限より弱い手への罰則の重み（0以上）。既定は仮の値 #371",
    "min_samples": "採用する反事実の標本数の下限（1以上）。既定は仮の値 #371",
    "sound_epsilon": "SOUND_FORESHADOW の安全下限の幅（評価値と同じ単位、0以上）。既定は仮の値 #371",
    "near_equal_epsilon": "NEAR_EQUAL_FORESHADOW の近似最善の幅（評価値と同じ単位、0以上）。既定は仮の値 #371"
  },
  "補足": [
    "数値はリーグの結果で調整する入口。自動調整（auto_tuning）の探索空間へ渡す前提で、すべて設定値にする",
    "既定値は実測前の仮の値であり、採用条件は #371 の実測後に定める"
  ]
}
*/
struct ForeshadowConfig {
    std::size_t min_delay = 4;        // 仮の値 #371
    std::size_t max_delay = 40;       // 仮の値 #371
    double immediate_lambda = 1.0;    // 仮の値 #371
    double unsoundness_weight = 1.0;  // 仮の値 #371
    std::size_t min_samples = 2;      // 仮の値 #371
    double sound_epsilon = 50.0;      // 仮の値 #371
    double near_equal_epsilon = 20.0; // 仮の値 #371
};

/*
{
  "責務": { "ForeshadowPreset": "伏線評価の研究用プリセットを表す（候補の安全下限の有無を決める）" },
  "補足": [
    "pure: 安全下限なし。罰則の重みも 0 にする",
    "sound: 最善評価から sound_epsilon 以内の手だけを候補にし、罰則を掛ける",
    "near_equal: 最善評価から near_equal_epsilon 以内の手だけを候補にし、罰則を掛ける"
  ]
}
*/
enum class ForeshadowPreset : std::uint8_t {
    pure,
    sound,
    near_equal,
};

/*
{
  "責務": { "CandidateEvaluation": "候補手の強い評価値と、その伏線の記録を組にして保持する" },
  "フィールド": {
    "strong_eval": "強い探索（基礎となる評価）の評価値（有限）。安全下限の判定に使う",
    "trace": "その候補手の MoveCreditTrace"
  }
}
*/
struct CandidateEvaluation {
    double strong_eval = 0.0;
    MoveCreditTrace trace{};
};

/*
{
  "責務": { "ForeshadowBreakdown": "1手の伏線評価の内訳を保持し、説明に使えるようにする" },
  "フィールド": {
    "move_id": "着手の識別子",
    "first_effective_ply": "正の寄与を持つ事象のうち最も早い手数。無ければ未設定",
    "peak_effective_ply": "寄与が最大の事象の手数。無ければ未設定",
    "delayed_contribution": "遅延寄与の合計（重要度・因果・遅延の係数の積の和）",
    "immediate_penalty": "即効性の罰則 λ * max(0, immediate_effect)",
    "foreshadowness": "delayed_contribution - λ * max(0, immediate_effect)",
    "unsoundness_penalty": "安全下限からの不足に掛ける罰則 weight * max(0, best - eval)",
    "foreshadow_score": "foreshadowness - unsoundness_penalty",
    "counterfactual_gap": "採用した反事実の因果の最大値（単一事象の寄与の目安）",
    "rejected_observations": "標本数が min_samples 未満で採用しなかった比較の件数"
  }
}
*/
struct ForeshadowBreakdown {
    std::string move_id;
    std::optional<std::size_t> first_effective_ply;
    std::optional<std::size_t> peak_effective_ply;
    double delayed_contribution = 0.0;
    double immediate_penalty = 0.0;
    double foreshadowness = 0.0;
    double unsoundness_penalty = 0.0;
    double foreshadow_score = 0.0;
    double counterfactual_gap = 0.0;
    std::size_t rejected_observations = 0;
};

/*
{
  "責務": { "ForeshadowSelection": "伏線評価で選ばれた手と、候補の絞り込みの結果を保持する" },
  "フィールド": {
    "found": "安全下限を通る候補があり、手が選ばれたら true",
    "chosen": "選ばれた手の内訳。found が false の時は未設定の意味を持つ既定値",
    "excluded_by_floor": "安全下限で除かれた候補の件数"
  }
}
*/
struct ForeshadowSelection {
    bool found = false;
    ForeshadowBreakdown chosen{};
    std::size_t excluded_by_floor = 0;
};

/*
{
  "責務": { "delay_preference": "遅延の手数から有効な遅延区間の係数（0から1）を返す。通常の割引とは逆に、区間内で遅いほど大きい" },
  "処理": [
    "1: 遅延が [min_delay, max_delay] の外なら 0 を返す",
    "2: 区間内なら (delay - min_delay + 1) / (max_delay - min_delay + 1) を返す"
  ],
  "引数": {
    "delay": "着手から事象までの手数の差（1以上）",
    "config": "遅延区間の設定"
  },
  "戻り値": { "preference": "0以上1以下の係数" },
  "エラー": "config が不正な時は std::invalid_argument",
  "補足": [
    "上限を超えた遅延の価値を 0 にするのは、遅ければ無限に良いとしないため"
  ]
}
*/
double delay_preference(std::size_t delay, const ForeshadowConfig& config);

/*
{
  "責務": { "score_move": "1手の伏線評価（遅延寄与・即効性の分離・安全下限からの罰則）を計算する" },
  "処理": [
    "1: 設定と入力の値域を検査する",
    "2: 標本数が min_samples 未満の比較を除き、事象ごとに因果 = actual - counterfactual を求める",
    "3: 遅延の係数を掛けた寄与を合計し、正の寄与の最早・最大の手数を記録する",
    "4: 即効性の罰則を引き、安全下限からの不足に罰則を掛けて引く"
  ],
  "引数": {
    "trace": "着手の記録",
    "strength_gap": "最善評価との差 max(0, best - eval)（非負）",
    "config": "伏線評価の設定",
    "unsoundness_weight": "罰則の重み（プリセットで決まる実効値）"
  },
  "戻り値": { "breakdown": "内訳（説明と比較に使う）" },
  "副作用": "なし",
  "エラー": "着手識別子が空、事象が着手より前か同じ手数、重要度が範囲外、値が非有限、設定が不正な時は std::invalid_argument",
  "補足": [
    "即効性の罰則は正の即効果だけに掛ける。即座に損をした手は、安全下限と罰則で別に扱う"
  ]
}
*/
ForeshadowBreakdown score_move(const MoveCreditTrace& trace, double strength_gap, const ForeshadowConfig& config,
                               double unsoundness_weight);

/*
{
  "責務": { "select_foreshadow_move": "安全下限を通る候補の中から伏線スコアが最大の手を選ぶ" },
  "処理": [
    "1: 候補が空、または値が不正なら例外にする",
    "2: 最善評価を求め、プリセットの安全下限の内側の候補だけを残す（pure は全候補）",
    "3: 残った候補の伏線スコアを求め、最大の手を選ぶ。同点は一覧で先の手を選ぶ",
    "4: 選ばれた手の内訳と、下限で除かれた件数を返す"
  ],
  "引数": {
    "candidates": "候補手の評価の一覧",
    "preset": "研究用プリセット",
    "config": "伏線評価の設定"
  },
  "戻り値": { "selection": "選ばれた手と絞り込みの結果" },
  "副作用": "なし",
  "エラー": "候補が空、評価値が非有限、設定が不正な時は std::invalid_argument",
  "補足": [
    "pure では罰則の重みを 0 にする。研究用の意味で、安全性の検査は行わない",
    "同じ入力には常に同じ手を返す（乱数を使わない）"
  ]
}
*/
ForeshadowSelection select_foreshadow_move(std::span<const CandidateEvaluation> candidates, ForeshadowPreset preset,
                                           const ForeshadowConfig& config);

/*
{
  "責務": { "ForeshadowEdge": "1手から将来事象への辺を保持する。辺の重みは遅延の係数と因果の積で、遅延寄与の1項に当たる" },
  "フィールド": {
    "move_id": "着手の識別子（空でない）",
    "move_ply": "着手した手数（0始まり）",
    "event": "辺の先の将来事象",
    "causal_credit": "反事実の因果 actual_value - counterfactual_value（負もありうる）",
    "delay_coefficient": "遅延の係数 delay_preference（0超1以下。区間外の比較は辺にしない）",
    "weight": "辺の重み importance * causal_credit * delay_coefficient。正の辺を有効な辺とする"
  },
  "補足": [
    "辺は標本数の下限と有効な遅延区間を満たす比較だけに作る",
    "同じ手の辺の weight の総和は、score_move の delayed_contribution と一致する"
  ]
}
*/
struct ForeshadowEdge {
    std::string move_id;
    std::size_t move_ply = 0;
    FutureEvent event{};
    double causal_credit = 0.0;
    double delay_coefficient = 0.0;
    double weight = 0.0;
};

/*
{
  "責務": { "ForeshadowGraph": "安全下限を通った候補手と、それぞれから将来事象への辺・伏線スコアを保持する" },
  "フィールド": {
    "edges": "辺の一覧。候補の順、同じ手の中では比較の登録順",
    "moves": "安全下限を通った手の内訳（score_move の結果）。候補の順",
    "excluded_by_floor": "安全下限で除かれた候補の件数"
  },
  "補足": [
    "閾値は既存の設定値だけを使う。遅延区間（min_delay, max_delay）、標本数（min_samples）、安全下限の幅（sound_epsilon / near_equal_epsilon）",
    "有効な辺は weight が正のものとし、新しい数値の閾値は設けない"
  ]
}
*/
struct ForeshadowGraph {
    std::vector<ForeshadowEdge> edges;
    std::vector<ForeshadowBreakdown> moves;
    std::size_t excluded_by_floor = 0;
};

/*
{
  "責務": { "build_foreshadow_graph": "安全下限の内側の候補から、手と将来事象の辺・各手の伏線スコアを作る" },
  "処理": [
    "1: 候補が空、または値域外・非有限なら例外にする",
    "2: プリセットの安全下限を select_foreshadow_move と同じ規則で決め、下限の外の候補を除外件数に数える",
    "3: 残った候補ごとに score_move の内訳を作る",
    "4: 標本数が min_samples 以上で、遅延の係数が正の比較を辺として登録する（重みは importance * 因果 * 係数）"
  ],
  "引数": {
    "candidates": "候補手の評価の一覧（空でないこと）",
    "preset": "研究用プリセット（pure は下限なし、罰則の重みは 0）",
    "config": "伏線評価の設定"
  },
  "戻り値": { "graph": "辺と各手の内訳、下限で除外した件数" },
  "副作用": "なし",
  "エラー": "候補が空、または値域外や非有限の入力、設定が不正な時は std::invalid_argument",
  "補足": [
    "辺の作り方は、因果を持つ比較だけを遅延寄与の項にする案を採る。退けた案は設計書に記す",
    "同じ入力には常に同じグラフを返す（乱数を使わない）"
  ]
}
*/
ForeshadowGraph build_foreshadow_graph(std::span<const CandidateEvaluation> candidates, ForeshadowPreset preset,
                                       const ForeshadowConfig& config);

} // namespace kadoka::foreshadow
