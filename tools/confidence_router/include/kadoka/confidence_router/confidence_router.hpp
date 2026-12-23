#pragma once

// {
//   責務: [確信度に応じた振り分け（Confidence Router）と、局面の段階に応じた手法の選択（Meta-selector）の判定規則を、状態を持たない純粋関数として提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <optional>

namespace kadoka::confidence_router {

/*
{
  "責務": "ConfidenceRoute: 確信度に応じて次の手の扱いを表す区分",
  "処理": [
    "kAccept: 確信度が採用の境界以上。速い手法の結果をそのまま使う",
    "kStandard: 確信度が中間。既定の計算量で続ける",
    "kEscalate: 確信度が延長の境界未満。計算量を増やして再評価する",
    "kFallback: 確信度が無い。既定の手法を既定の計算量で使う（安全側の既定）"
  ]
}
*/
enum class ConfidenceRoute {
    kAccept,
    kStandard,
    kEscalate,
    kFallback,
};

/*
{
  "責務": "ConfidenceRouterConfig: 確信度の振り分けに使う境界値を保持する",
  "フィールド": {
    "accept_at_or_above": "この値以上の確信度を kAccept にする（#213 仮の値。範囲は [0, 1]）",
    "escalate_below": "この値未満の確信度を kEscalate にする（#213 仮の値。範囲は [0, 1]）"
  },
  "補足": [
    "既定値 0.8 と 0.4 は #213 の仮の値。Issue の完了条件が固まるまでの既定値で、対局結果から更新しない",
    "有効条件は 0 <= escalate_below <= accept_at_or_above <= 1 で、外れた値は invalid_argument にする"
  ]
}
*/
struct ConfidenceRouterConfig {
    double accept_at_or_above = 0.8; // #213 仮の値
    double escalate_below = 0.4;     // #213 仮の値
};

/*
{
  "責務": "GamePhase: 手数で分けた局面の段階を表す区分",
  "処理": [
    "kOpening: 序盤（手数が opening_end_ply 未満）",
    "kMidgame: 中盤（序盤と終盤の間）",
    "kEndgame: 終盤（手数が endgame_start_ply 以上）"
  ]
}
*/
enum class GamePhase {
    kOpening,
    kMidgame,
    kEndgame,
};

/*
{
  "責務": "MetaSelectorConfig: 局面の段階を分ける手数の境界を保持する",
  "フィールド": {
    "opening_end_ply": "この手数未満を序盤とする（#213 仮の値）",
    "endgame_start_ply": "この手数以上を終盤とする（#213 仮の値）"
  },
  "補足": [
    "既定値 24 と 120 は #213 の仮の値。盤面の情報は使わず、手数だけで段階を分ける最小の規則",
    "有効条件は opening_end_ply <= endgame_start_ply で、外れた値は invalid_argument にする"
  ]
}
*/
struct MetaSelectorConfig {
    std::uint32_t opening_end_ply = 24;    // #213 仮の値
    std::uint32_t endgame_start_ply = 120; // #213 仮の値
};

/*
{
  "責務": "SpecialistSlots: 段階ごとに使う手法の、呼び出し側の登録一覧での添字を保持する",
  "フィールド": {
    "opening": "序盤で使う手法の添字",
    "midgame": "中盤で使う手法の添字",
    "endgame": "終盤で使う手法の添字"
  },
  "補足": [
    "添字は呼び出し側の登録一覧（ParticipantRegistry など）の位置を指す。この関数は登録を読まず、添字だけを返す",
    "Registry への接続は未実施（#213 の後続）"
  ]
}
*/
struct SpecialistSlots {
    std::size_t opening = 0;
    std::size_t midgame = 0;
    std::size_t endgame = 0;
};

/*
{
  "責務": "route_by_confidence: 確信度と境界値から、次の手の扱いを決める純粋な振り分け規則",
  "処理": [
    "境界値の有効性を確かめる（有限値で 0 <= escalate_below <= accept_at_or_above <= 1）",
    "確信度が無ければ kFallback を返す（安全側の既定）",
    "確信度の有効性を確かめる（有限値で [0, 1]）",
    "確信度が accept_at_or_above 以上なら kAccept を返す",
    "確信度が escalate_below 未満なら kEscalate を返す",
    "それ以外は kStandard を返す"
  ],
  "引数": {
    "confidence": "手法が返した確信度。無ければ empty（#205 仮: 範囲は [0, 1]）",
    "config": "振り分けの境界値"
  },
  "戻り値": { "route": "次の手の扱い" },
  "副作用": "なし（状態を読まず、対局間で何も保存しない）",
  "エラー": {
    "invalid_argument": "境界値が有効範囲外、または確信度が有限値でない、または [0, 1] の外"
  },
  "補足": [
    "確信度が無い場合を kFallback にするのは、根拠なしに速い手法を採用しないため（#213）",
    "この規則は Learning ではない。対局結果や経験で境界値を変えない（#213 の意図）"
  ]
}
*/
[[nodiscard]] ConfidenceRoute route_by_confidence(std::optional<double> confidence,
                                                  const ConfidenceRouterConfig& config);

/*
{
  "責務": "phase_of_ply: 手数から局面の段階を決める純粋な規則",
  "処理": [
    "境界の有効性を確かめる（opening_end_ply <= endgame_start_ply）",
    "手数が opening_end_ply 未満なら kOpening を返す",
    "手数が endgame_start_ply 以上なら kEndgame を返す",
    "それ以外は kMidgame を返す"
  ],
  "引数": {
    "ply": "現在の手数（0 始まり）",
    "config": "段階の境界"
  },
  "戻り値": { "phase": "局面の段階" },
  "副作用": "なし",
  "エラー": {
    "invalid_argument": "opening_end_ply が endgame_start_ply より大きい"
  }
}
*/
[[nodiscard]] GamePhase phase_of_ply(std::uint32_t ply, const MetaSelectorConfig& config);

/*
{
  "責務": "select_specialist: 局面の段階に応じて、使う手法の添字を選ぶ Meta-selector の純粋な規則",
  "処理": [
    "phase_of_ply で段階を決める",
    "段階に対応する添字（slots）を返す"
  ],
  "引数": {
    "ply": "現在の手数（0 始まり）",
    "config": "段階の境界",
    "slots": "段階ごとに使う手法の添字"
  },
  "戻り値": { "index": "呼び出し側の登録一覧での添字" },
  "副作用": "なし（対局間で選択を更新しない。更新する Learning 版は #213 の後続）",
  "エラー": {
    "invalid_argument": "config の境界が不正"
  }
}
*/
[[nodiscard]] std::size_t select_specialist(std::uint32_t ply, const MetaSelectorConfig& config,
                                            const SpecialistSlots& slots);

} // namespace kadoka::confidence_router
