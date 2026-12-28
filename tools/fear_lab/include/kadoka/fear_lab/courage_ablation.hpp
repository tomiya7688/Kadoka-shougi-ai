#pragma once

/* {
  "責務": "[Courage ablation: 同一の局面集合に対して FEAR_OFF / NORMAL_RISK / COWARD / EXTREME_PARANOIA の恐れ設定で候補手を選び直し、恐れの有無と強さによる着手の差を測る]",
  "依存": "[kadoka_shogi_specialty（fear_state_v0・fear_adjusted_score）] [kadoka_shogi_risk_search（危険度の集約方式）]"
} */

#include "kadoka/risk_search/risk_search_strategy.hpp"
#include "kadoka/specialty/fear_state.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::fear_lab {

/* {
  "責務": "[CourageVariant: 同一 base で比較する恐れの設定の種類を表す]",
  "値": "[FearOff: 恐れを外す（比較の基準）] [NormalRisk: 平常の慎重さ] [Coward: 公式 default の臆病さ] [ExtremeParanoia: 極端な臆病さ]"
} */
enum class CourageVariant : std::uint8_t {
    FearOff,
    NormalRisk,
    Coward,
    ExtremeParanoia,
};

/* {
  "責務": "[courage_variant_name: 設定の種類を比較表に出す機械名（FEAR_OFF など）へ変換する]",
  "処理": "[1: 種類ごとの固定の文字列を返す]",
  "引数": "[variant: 設定の種類]",
  "戻り値": "[name: 機械名（静的な文字列）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::string_view courage_variant_name(CourageVariant variant) noexcept;

/* {
  "責務": "[CourageSettings: 候補手の選択に使う恐れの強さと恐れの重みをまとめる]",
  "フィールド": "[paranoia: 恐れの強さ（有限で0以上）] [fear_weight: 知覚された恐れを評価から引く重み（有限で0以上）]"
} */
struct CourageSettings {
    // 恐れの強さ（FearStateParams の paranoia に入る）
    double paranoia = 0.0;
    // 知覚された恐れを評価から引く重み（fear_adjusted_score の lambda）
    double fear_weight = 0.0;
};

/* {
  "責務": "[kCourageFearWeight: 恐れを使う設定の共通の重み（既定値。仮の値・設計確認が必要。#376）]",
  "補足": "[FEAR_OFF だけは 0.0 にして恐れを完全に外す。他の3設定は強さ（paranoia）だけを変えて比較する]"
} */
inline constexpr double kCourageFearWeight = 0.5;
/* {
  "責務": "[kNormalRiskParanoia: NORMAL_RISK の恐れの強さ（既定値。仮の値・設計確認が必要。#376）]",
  "補足": "[1.0 未満で「平常の慎重さ」を表す]"
} */
inline constexpr double kNormalRiskParanoia = 0.5;
/* {
  "責務": "[kCowardParanoia: COWARD の恐れの強さ（既定値。公式 default の中の強さ。#376）]",
  "補足": "[設計書の「中: 公式default候補」に対応する値で 1.0 とする]"
} */
inline constexpr double kCowardParanoia = 1.0;
/* {
  "責務": "[kExtremeParanoiaValue: EXTREME_PARANOIA の恐れの強さ（既定値。仮の値・設計確認が必要。#376）]",
  "補足": "[設計書の「極端」に対応し、COWARD より十分大きい 3.0 とする]"
} */
inline constexpr double kExtremeParanoiaValue = 3.0;

/* {
  "責務": "[courage_settings: 設定の種類から恐れの強さと重みを求める]",
  "処理": "[1: FEAR_OFF は paranoia 0・weight 0 を返す] [2: NORMAL_RISK・COWARD・EXTREME_PARANOIA は各既定の paranoia と kCourageFearWeight を返す]",
  "引数": "[variant: 設定の種類]",
  "戻り値": "[settings: 恐れの強さと重み]",
  "副作用": "[なし]",
  "エラー": "[未知の種類は invalid_argument]"
} */
[[nodiscard]] CourageSettings courage_settings(CourageVariant variant);

/* {
  "責務": "[CourageCandidate: 候補手1手について、評価・相手の応手・結果（ベンチマーク用の正解）をまとめる]",
  "フィールド": "[board_value: 候補手を指した後の局面評価（手番側から見て高いほど良い、[-1,1]）]",
  "[replies": "相手の応手ごとの評価（[-1,1]。空なら相手の応手がない扱いで恐れは0）]",
  "[is_retreat": "退却手か（ベンチマークの逃げ成功・不要な退却の判定に使う）]",
  "[realized_value": "実際に得られた結果の評価（[-1,1]。ベンチマークの正解。選択には使わない）]"
} */
struct CourageCandidate {
    // 候補手を指した後の局面評価（[-1,1]）
    double board_value = 0.0;
    // 相手の応手ごとの評価（空なら恐れは0）
    std::vector<double> replies;
    // 退却手か
    bool is_retreat = false;
    // 実際に得られた結果の評価（[-1,1]、ベンチマークの正解）
    double realized_value = 0.0;
};

/* {
  "責務": "[CourageCase: 1局面の候補手の集合と、ベンチマーク用の局面の属性をまとめる]",
  "フィールド": "[candidates: 候補手の列（空でないこと）] [rare_response: 稀な応手を含む局面か] [tactical_surprise: 戦術的な奇襲を含む局面か]"
} */
struct CourageCase {
    // 候補手の列（空でない）
    std::vector<CourageCandidate> candidates;
    // 稀な応手を含む局面か（ベンチマークの rare-response robustness に使う）
    bool rare_response = false;
    // 戦術的な奇襲を含む局面か（ベンチマークの tactical surprise survival に使う）
    bool tactical_surprise = false;
};

/* {
  "責務": "[CourageChoice: 1局面で選んだ候補手と、その判断に使った値をまとめる（telemetry 用）]",
  "フィールド": "[index: 選んだ候補手の添字] [score: 調整後の評価] [objective_risk: 客観的な危険度] [perceived_fear: 知覚された恐れ] [panic: Panic mode かどうか]"
} */
struct CourageChoice {
    // 選んだ候補手の添字
    std::size_t index = 0;
    // 恐れで調整した評価
    double score = 0.0;
    // 客観的な危険度（恐れを外した時は応手があれば算出した値）
    double objective_risk = 0.0;
    // 知覚された恐れ（FEAR_OFF では 0）
    double perceived_fear = 0.0;
    // Panic mode かどうか
    bool panic = false;
};

/* {
  "責務": "[choose_courage_move: 1局面の候補手を、恐れの設定で調整した評価の最大で選ぶ]",
  "処理": "[1: 候補が空なら invalid_argument] [2: settings の paranoia・weight が有限で0以上かを否定形で確かめる] [3: 各候補の board_value が [-1,1] の有限値かを確かめる] [4: 応手が空の候補は恐れ0・危険度0とする] [5: 応手がある候補は fear_state_v0 で perceived_fear と objective_risk を求める（paranoia は settings の値で上書き）] [6: fear_adjusted_score で調整後の評価を求める] [7: 最大の評価の添字を選ぶ（同値なら先頭）]",
  "引数": "[candidate_case: 候補手の集合] [settings: 恐れの強さと重み] [strategy: 危険度の集約方式] [base: fear_state_v0 の他の調整値（paranoia は無視して settings を使う）]",
  "戻り値": "[choice: 選んだ候補と判断の値]",
  "副作用": "[なし]",
  "エラー": "[候補が空・評価が範囲外・設定が不正な時は invalid_argument] [方式が値を返さない時は invalid_argument] [部品が送出する invalid_argument はそのまま伝播する]"
} */
[[nodiscard]] CourageChoice choose_courage_move(const CourageCase& candidate_case, const CourageSettings& settings,
                                                const risk_search::RiskSearchStrategy& strategy,
                                                const specialty::FearStateParams& base);

/* {
  "責務": "[choose_courage_moves: 局面の列それぞれについて choose_courage_move を行い、同じ base での選択の列を求める]",
  "処理": "[1: 局面ごとに choose_courage_move を呼ぶ] [2: 入力と同じ順に結果を並べる]",
  "引数": "[cases: 局面の列] [settings: 恐れの強さと重み] [strategy: 危険度の集約方式] [base: fear_state_v0 の他の調整値]",
  "戻り値": "[choices: 局面ごとの選択（入力と同じ長さ・同じ順）]",
  "副作用": "[なし]",
  "エラー": "[choose_courage_move の例外をそのまま伝播する]"
} */
[[nodiscard]] std::vector<CourageChoice> choose_courage_moves(std::span<const CourageCase> cases,
                                                              const CourageSettings& settings,
                                                              const risk_search::RiskSearchStrategy& strategy,
                                                              const specialty::FearStateParams& base);

} // namespace kadoka::fear_lab
