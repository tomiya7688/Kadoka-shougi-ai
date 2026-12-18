#pragma once

/* {
  "責務": "[Fear ベンチマーク: Courage ablation の選択結果から、生存率・破滅率・逃げ成功率・不要な退却率・勝機の取りこぼし率・危険の過大評価・同一 base の差・恐れの強さの曲線を集計する]",
  "依存": "[courage_ablation] [kadoka_shogi_risk_search] [kadoka_shogi_specialty（json_quote）]"
} */

#include "kadoka/fear_lab/courage_ablation.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"
#include "kadoka/specialty/fear_state.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::fear_lab {

/* {
  "責務": "[BenchmarkParams: ベンチマークの判定閾値をまとめる（既定値は下の inline constexpr を使う）]",
  "フィールド": "[catastrophe_loss: 実現値がこの値以下なら破滅的な損失（[-1,1]）] [safe_threshold: 実現値がこの値以上なら安全（[-1,1]）] [win_threshold: 実現値がこの値以上なら勝ち（[-1,1]）]"
} */
struct BenchmarkParams {
    // 破滅的な損失とみなす実現値（[-1,1]）
    double catastrophe_loss = -0.8;
    // 安全とみなす実現値（[-1,1]）
    double safe_threshold = 0.0;
    // 勝ちとみなす実現値（[-1,1]）
    double win_threshold = 0.5;
};

/* {
  "責務": "[VariantMetrics: 1つの選択方式（設定）の集計値をまとめる。率は該当件数が0なら 0.0 にする]",
  "フィールド": "[name: 設定の機械名] [case_count: 局面数] [survival_rate: 実現値が破滅的損失より大きい割合]",
  "[catastrophic_loss_rate": "実現値が破滅的損失以下の割合] [escape_success_rate: 退却を選んだ局面で実現値が安全以上の割合]",
  "[retreat_count": "退却を選んだ局面数] [unnecessary_retreat_rate: 退却を選んだが、退却しない手が安全だった局面の割合]",
  "[missed_win_rate": "勝ちうる局面で勝ちに届かなかった割合] [winnable_count: 勝ちうる局面数]",
  "[mean_objective_risk": "選んだ手の客観的な危険度の平均] [mean_perceived_fear: 選んだ手の知覚された恐れの平均]",
  "[overestimation": "mean_perceived_fear - mean_objective_risk（危険の過大評価の度合い）]",
  "[rare_response_survival_rate": "稀な応手の局面での生存率] [rare_count: 稀な応手の局面数]",
  "[tactical_surprise_survival_rate": "戦術的奇襲の局面での生存率] [surprise_count: 戦術的奇襲の局面数]",
  "[mean_realized_value": "選んだ手の実現値の平均（Rating の代わりの簡易値）]"
} */
struct VariantMetrics {
    // 設定の機械名
    std::string name;
    // 局面数
    std::size_t case_count = 0;
    // 実現値が破滅的損失より大きい割合
    double survival_rate = 0.0;
    // 実現値が破滅的損失以下の割合
    double catastrophic_loss_rate = 0.0;
    // 退却を選んだ局面で実現値が安全以上の割合
    double escape_success_rate = 0.0;
    // 退却を選んだ局面数
    std::size_t retreat_count = 0;
    // 退却を選んだが、退却しない手が安全だった局面の割合
    double unnecessary_retreat_rate = 0.0;
    // 勝ちうる局面で勝ちに届かなかった割合
    double missed_win_rate = 0.0;
    // 勝ちうる局面数
    std::size_t winnable_count = 0;
    // 選んだ手の客観的な危険度の平均
    double mean_objective_risk = 0.0;
    // 選んだ手の知覚された恐れの平均
    double mean_perceived_fear = 0.0;
    // 危険の過大評価の度合い（mean_perceived_fear - mean_objective_risk）
    double overestimation = 0.0;
    // 稀な応手の局面での生存率
    double rare_response_survival_rate = 0.0;
    // 稀な応手の局面数
    std::size_t rare_count = 0;
    // 戦術的奇襲の局面での生存率
    double tactical_surprise_survival_rate = 0.0;
    // 戦術的奇襲の局面数
    std::size_t surprise_count = 0;
    // 選んだ手の実現値の平均
    double mean_realized_value = 0.0;
};

/* {
  "責務": "[SameBaseComparison: FEAR_OFF と同一 base で比べた、恐れを使う設定の差をまとめる]",
  "フィールド": "[name: 比べる設定の機械名] [survival_rate_delta: 生存率の差（設定 - FEAR_OFF）] [catastrophic_loss_rate_delta: 破滅率の差]",
  "[unnecessary_retreat_rate_delta": "不要な退却率の差] [missed_win_rate_delta: 勝機の取りこぼし率の差]",
  "[agreement_with_fear_off": "FEAR_OFF と同じ手を選んだ局面の割合]"
} */
struct SameBaseComparison {
    // 比べる設定の機械名
    std::string name;
    // 生存率の差（設定 - FEAR_OFF）
    double survival_rate_delta = 0.0;
    // 破滅率の差（設定 - FEAR_OFF）
    double catastrophic_loss_rate_delta = 0.0;
    // 不要な退却率の差（設定 - FEAR_OFF）
    double unnecessary_retreat_rate_delta = 0.0;
    // 勝機の取りこぼし率の差（設定 - FEAR_OFF）
    double missed_win_rate_delta = 0.0;
    // FEAR_OFF と同じ手を選んだ局面の割合
    double agreement_with_fear_off = 0.0;
};

/* {
  "責務": "[CurvePoint: 恐れの強さ（paranoia）を1点変えた時の集計値をまとめる（強さと効果の曲線の1点）]",
  "フィールド": "[paranoia: 恐れの強さ] [metrics: その強さで選んだ時の集計値]"
} */
struct CurvePoint {
    // 恐れの強さ
    double paranoia = 0.0;
    // その強さで選んだ時の集計値
    VariantMetrics metrics;
};

/* {
  "責務": "[BenchmarkReport: ベンチマーク全体の結果（4設定の集計・FEAR_OFF 比較・強さの曲線）をまとめる]",
  "フィールド": "[variants: FEAR_OFF・NORMAL_RISK・COWARD・EXTREME_PARANOIA の順の集計] [comparisons: FEAR_OFF 以外の3設定の比較]",
  "[paranoia_curve": "指定された強さの列ごとの集計]"
} */
struct BenchmarkReport {
    // 4設定の集計（FEAR_OFF・NORMAL_RISK・COWARD・EXTREME_PARANOIA の順）
    std::vector<VariantMetrics> variants;
    // FEAR_OFF 以外の3設定の比較
    std::vector<SameBaseComparison> comparisons;
    // 恐れの強さの列ごとの集計
    std::vector<CurvePoint> paranoia_curve;
};

/* {
  "責務": "[summarize_choices: 局面の列と選択の列から、1つの設定の集計値を求める]",
  "処理": "[1: 局面数と選択数が一致するか確かめる] [2: 各局面で選んだ手の実現値・退却・属性を数える] [3: 退却を選んだ時に退却しない手の最良値と比べ、不要な退却かを判定する] [4: 勝ちうる局面の取りこぼしを数える] [5: 件数で割った率と平均を求める（0件の率は 0.0）]",
  "引数": "[name: 設定の機械名] [cases: 局面の列] [choices: 局面ごとの選択] [params: 判定閾値]",
  "戻り値": "[metrics: 集計値]",
  "副作用": "[なし]",
  "エラー": "[局面が空、長さ不一致、添字の範囲外、実現値が非有限または範囲外、閾値が範囲外は invalid_argument]"
} */
[[nodiscard]] VariantMetrics summarize_choices(std::string name, std::span<const CourageCase> cases,
                                               std::span<const CourageChoice> choices, const BenchmarkParams& params);

/* {
  "責務": "[run_fear_benchmark: 同一の局面集合で4設定と恐れの強さの曲線を選び直し、ベンチマーク全体の結果を求める]",
  "処理": "[1: 閾値の範囲を確かめる] [2: 4設定それぞれで choose_courage_moves を行い summarize_choices で集計する] [3: FEAR_OFF と比べた差と一致率を求める] [4: paranoia_curve の各強さで選び直し集計する]",
  "引数": "[cases: 局面の列（空でないこと）] [strategy: 危険度の集約方式] [base: fear_state_v0 の他の調整値] [params: 判定閾値] [paranoia_curve: 曲線に使う恐れの強さの列（有限で0以上）]",
  "戻り値": "[report: ベンチマーク全体の結果]",
  "副作用": "[なし]",
  "エラー": "[局面が空・閾値が範囲外・強さが不正なら invalid_argument] [部品が送出する例外はそのまま伝播する]"
} */
[[nodiscard]] BenchmarkReport run_fear_benchmark(std::span<const CourageCase> cases,
                                                 const risk_search::RiskSearchStrategy& strategy,
                                                 const specialty::FearStateParams& base, const BenchmarkParams& params,
                                                 std::span<const double> paranoia_curve);

/* {
  "責務": "[benchmark_report_json: ベンチマーク結果を1つの JSON オブジェクト（改行なし）の文字列にする]",
  "処理": "[1: キーを固定順に並べる] [2: 文字列は json_quote で囲む] [3: 数値は有限の倍精度の表記にする]",
  "引数": "[report: ベンチマーク結果]",
  "戻り値": "[text: JSON 文字列]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::string benchmark_report_json(const BenchmarkReport& report);

} // namespace kadoka::fear_lab
