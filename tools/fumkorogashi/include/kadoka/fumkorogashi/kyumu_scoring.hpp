#pragma once

// フンコロガシ（Issue #342）の入玉志向評価の純粋部分。
// Core・探索・学習に依存せず、呼び出し側が与えた数値だけから評価値を返す。

#include <cstddef>
#include <optional>
#include <span>

namespace kadoka::fumkorogashi {

/* {
  "責務": "同一性制約で使う既定の安全下限（TacticalSafety の下限）を与える",
  "補足": "値 0.5 は既存の類似実装 bad_move_evaluator の SafetySelectionConfig::unsafe_threshold と同じ桁に合わせた（#342）"
} */
inline constexpr double kDefaultSafetyFloor = 0.5;

/* {
  "責務": "入玉評価（EnteringKingValue）の10成分を保持する",
  "フィールド": {
    "entry_probability": "敵陣へ玉が入る確率（[0, 1]）",
    "survival_after_entry": "入玉後に玉が生き残る度合い（[0, 1]）",
    "enemy_camp_mobility": "敵陣内での玉の可動性（[0, 1]）",
    "piece_point_retention": "入玉時に駒点を保持している度合い（[0, 1]）",
    "supporting_piece_penetration": "支援駒が敵陣へ侵入している度合い（[0, 1]）",
    "declaration_feasibility": "適用ルールで宣言が成立する見込み（[0, 1]）",
    "opponent_mate_difficulty": "相手が詰ませにくい度合い（[0, 1]）",
    "entry_trap_risk": "入玉途中の罠の危険（[0, 1]、減点）",
    "material_deficit": "駒損の度合い（[0, 1]、減点）",
    "counter_declaration_risk": "相手に宣言を返される危険（[0, 1]、減点）"
  },
  "補足": "各成分は既定で重み 1.0 とする。重みの調整は adjust_lambda（依存: 学習・対局評価）"
} */
struct EnteringKingFeatures {
    double entry_probability = 0.0;
    double survival_after_entry = 0.0;
    double enemy_camp_mobility = 0.0;
    double piece_point_retention = 0.0;
    double supporting_piece_penetration = 0.0;
    double declaration_feasibility = 0.0;
    double opponent_mate_difficulty = 0.0;
    double entry_trap_risk = 0.0;
    double material_deficit = 0.0;
    double counter_declaration_risk = 0.0;
};

/* {
  "責務": "玉の能動価値（ActiveKingValue）の10成分を保持する",
  "フィールド": {
    "support_value": "隣接する味方駒を支援する度合い（[0, 1]）",
    "capture_value": "玉による駒取りの可能性（[0, 1]）",
    "space_gain": "玉が確保した空間（[0, 1]）",
    "opponent_restriction": "相手の駒の働きを制限する度合い（[0, 1]）",
    "escort_synergy": "護衛駒との連携（[0, 1]）",
    "endgame_activation": "終盤で玉が働く度合い（[0, 1]）",
    "check_exposure": "王手にさらされる度合い（[0, 1]、減点）",
    "mate_risk": "詰みの危険（[0, 1]、減点）",
    "escape_loss": "逃げ道を失う度合い（[0, 1]、減点）",
    "tactical_fragility": "戦術的な脆さ（[0, 1]、減点）"
  },
  "補足": "各成分は既定で重み 1.0 とする"
} */
struct ActiveKingFeatures {
    double support_value = 0.0;
    double capture_value = 0.0;
    double space_gain = 0.0;
    double opponent_restriction = 0.0;
    double escort_synergy = 0.0;
    double endgame_activation = 0.0;
    double check_exposure = 0.0;
    double mate_risk = 0.0;
    double escape_loss = 0.0;
    double tactical_fragility = 0.0;
};

/* {
  "責務": "前進回廊（Forward Corridor）の辺1本ぶんの成分を保持する",
  "フィールド": {
    "forward_progress": "前進の度合い（[0, 1]）",
    "escort_density": "護衛駒の密度（[0, 1]）",
    "local_control": "周囲の利きの支配（[0, 1]）",
    "retreat_options": "退路の数（[0, 1] に正規化した値）",
    "check_probability": "王手を受ける確率（[0, 1]、減点）",
    "mate_probability": "詰まされる確率（[0, 1]、減点）",
    "tactical_cutoff": "戦術的に遮断される度合い（[0, 1]、減点）"
  },
  "補足": "辺の列挙と安全予測は find_forward_corridor が行う"
} */
struct CorridorFeatures {
    double forward_progress = 0.0;
    double escort_density = 0.0;
    double local_control = 0.0;
    double retreat_options = 0.0;
    double check_probability = 0.0;
    double mate_probability = 0.0;
    double tactical_cutoff = 0.0;
};

/* {
  "責務": "王手の税（CheckTax）の4成分を保持する",
  "フィールド": {
    "expected_forced_king_moves": "王手で強制される玉の手数の期待値（0 以上）",
    "initiative_loss": "先手を失う量（0 以上）",
    "route_disruption": "玉の通路が乱れる量（0 以上）",
    "mate_escalation_risk": "詰みへ進む危険の増加（0 以上）"
  }
} */
struct CheckTaxFeatures {
    double expected_forced_king_moves = 0.0;
    double initiative_loss = 0.0;
    double route_disruption = 0.0;
    double mate_escalation_risk = 0.0;
};

/* {
  "責務": "棒玉の同一性スコア（IdentityScore）の3成分を保持する",
  "フィールド": {
    "king_forward_progress": "玉の前進量（0 以上）",
    "front_king_duration": "玉が前線にいた期間（0 以上）",
    "active_king_contribution": "玉の能動的な寄与（0 以上）"
  }
} */
struct IdentityFeatures {
    double king_forward_progress = 0.0;
    double front_king_duration = 0.0;
    double active_king_contribution = 0.0;
};

/* {
  "責務": "同一性制約の下で比較する候補手1つ分の数値を保持する",
  "フィールド": {
    "win_value": "勝ちに関する評価値（有限値）",
    "identity_score": "IdentityScore（有限値）",
    "tactical_safety": "戦術的な安全度（[0, 1]）",
    "identity_compliant": "棒玉の制約（strategy_identity）の内側なら true"
  }
} */
struct IdentityCandidate {
    double win_value = 0.0;
    double identity_score = 0.0;
    double tactical_safety = 0.0;
    bool identity_compliant = false;
};

/* {
  "責務": "入玉評価値 EnteringKingValue を、10成分の和と差として計算する",
  "処理": [
    "各成分が有限で [0, 1] に収まるか検査する",
    "正の7成分の和から減点の3成分の和を引く"
  ],
  "引数": { "features": "入玉評価の成分" },
  "戻り値": { "value": "[-3, 7] に収まる入玉評価値" },
  "副作用": "なし",
  "エラー": "成分が非有限、または [0, 1] の外なら std::invalid_argument",
  "補足": "勝率や宣言の成否は含めない。宣言・持将棋の条件は適用ルールに従い別に扱う"
} */
double entering_king_value(const EnteringKingFeatures& features);

/* {
  "責務": "玉の能動価値 ActiveKingValue を、正の6成分から負の4成分を引いて計算する",
  "処理": [
    "各成分が有限で [0, 1] に収まるか検査する",
    "正の6成分の和から負の4成分の和を引く"
  ],
  "引数": { "features": "玉の能動価値の成分" },
  "戻り値": { "value": "[-4, 6] に収まる能動価値" },
  "副作用": "なし",
  "エラー": "成分が非有限、または [0, 1] の外なら std::invalid_argument",
  "補足": "各成分の重みは既定で 1.0"
} */
double active_king_value(const ActiveKingFeatures& features);

/* {
  "責務": "前進回廊の辺1本の CorridorScore を計算する",
  "処理": [
    "各成分が有限で [0, 1] に収まるか検査する",
    "正の4成分の和から減点の3成分の和を引く"
  ],
  "引数": { "features": "回廊の辺1本ぶんの成分" },
  "戻り値": { "score": "[-3, 4] に収まる回廊スコア" },
  "副作用": "なし",
  "エラー": "成分が非有限、または [0, 1] の外なら std::invalid_argument",
  "補足": "経路全体の探索は Core 接続後に行う（find_forward_corridor が行う）"
} */
double corridor_score(const CorridorFeatures& features);

/* {
  "責務": "王手の税 CheckTax を4成分の和として計算する",
  "処理": [
    "各成分が有限かつ 0 以上か検査する",
    "4成分を合計する"
  ],
  "引数": { "features": "王手の税の成分" },
  "戻り値": { "tax": "0 以上の王手の税" },
  "副作用": "なし",
  "エラー": "成分が非有限、または負なら std::invalid_argument",
  "補足": "前進の価値との比較は should_push_forward を使う"
} */
double check_tax(const CheckTaxFeatures& features);

/* {
  "責務": "棒玉の同一性スコア IdentityScore を3成分の和として計算する",
  "処理": [
    "各成分が有限かつ 0 以上か検査する",
    "3成分を合計する"
  ],
  "引数": { "features": "同一性スコアの成分" },
  "戻り値": { "score": "0 以上の IdentityScore" },
  "副作用": "なし",
  "エラー": "成分が非有限、または負なら std::invalid_argument",
  "補足": "λ の調整は adjust_lambda が行う"
} */
double identity_score(const IdentityFeatures& features);

/* {
  "責務": "前進の価値が王手の税を上回るときだけ押すという判定を行う",
  "処理": [
    "両方の値が有限か検査する",
    "forward_value が tax より大きいときだけ true を返す"
  ],
  "引数": {
    "forward_value": "前進によって得られる価値",
    "tax": "check_tax で求めた王手の税"
  },
  "戻り値": { "push": "押してよいなら true（同値は false）" },
  "副作用": "なし",
  "エラー": "値が非有限なら std::invalid_argument",
  "補足": "同値のときは押さない（前進を避ける側に倒す）"
} */
bool should_push_forward(double forward_value, double tax);

/* {
  "責務": "同一性制約の内側かつ安全下限以上の候補から、WinValue + λ × IdentityScore が最大の手を選ぶ",
  "処理": [
    "λ と安全下限が有効範囲にあるか、全候補の数値が有限かを検査する",
    "identity_compliant が true で tactical_safety が安全下限以上の候補だけを対象にする",
    "得点が最大の候補を選ぶ。同点は添字の小さい候補を選ぶ"
  ],
  "引数": {
    "candidates": "候補手の一覧",
    "lambda": "同一性の重み λ（0 以上の有限値。調整は adjust_lambda）",
    "safety_floor": "安全下限（[0, 1]。既定は kDefaultSafetyFloor）"
  },
  "戻り値": { "index": "選ばれた候補の添字。対象が無ければ std::nullopt" },
  "副作用": "なし",
  "エラー": "λ・安全下限・候補の数値が不正なら std::invalid_argument",
  "補足": "対象が無いときの代替手（棒玉を離れる手）の選び方は呼び出し側で決める"
} */
std::optional<std::size_t> select_identity_candidate(std::span<const IdentityCandidate> candidates, double lambda,
                                                     double safety_floor = kDefaultSafetyFloor);

} // namespace kadoka::fumkorogashi
