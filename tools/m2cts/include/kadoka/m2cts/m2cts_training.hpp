#pragma once

#include "kadoka/m2cts/m2cts.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::m2cts {

/*
{
  "責務": { "js_divergence": "2つの確率分布の Jensen-Shannon divergence（自然対数）を返す" },
  "処理": ["平均分布との KL を平均する。値は 0 以上 ln2 以下", "0 の確率の項は 0 として扱う"],
  "引数": { "p": "分布1（合計 1）", "q": "分布2（合計 1）" },
  "戻り値": { "divergence": "JS divergence" },
  "エラー": { "std::invalid_argument": "長さが違う、または非有限・負の要素がある" }
}
*/
[[nodiscard]] double js_divergence(std::span<const double> p, std::span<const double> q);

/*
{
  "責務": { "CounterfactualSample": "同一局面・同一予算で3専門家を代替比較した router 教師の1件を保持する" },
  "フィールド": {
    "features": "根局面の Router 特徴",
    "valid": "専門家が出力できた（教師に使える）か",
    "quality": "専門家ごとの探索後の品質 [0,1]。基準探索との value 一致と最善手一致から作る",
    "cost": "専門家ごとの計算費用",
    "uncertainty": "専門家ごとの不確実性 [0,ln2]。根 policy と3体平均 policy の JS divergence"
  },
  "補足": ["実際に選ばれた専門家だけでなく、全員の反事実結果を持つ"]
}
*/
struct CounterfactualSample {
    RouterFeatures features{};
    std::array<bool, kExpertCount> valid{};
    std::array<double, kExpertCount> quality{};
    std::array<double, kExpertCount> cost{};
    std::array<double, kExpertCount> uncertainty{};
};

/*
{
  "責務": { "CounterfactualOptions": "反事実の教師を作る時の予算設定を保持する" },
  "フィールド": {
    "budget_playouts": "各専門家を単独で探索させる同一の評価回数",
    "reference_multiplier": "基準探索（全専門家の混合）の評価回数の倍率。1 以上",
    "value_weight": "品質のうち value 一致の重み。残りは最善手一致の重み"
  }
}
*/
struct CounterfactualOptions {
    std::uint64_t budget_playouts{64};
    std::uint32_t reference_multiplier{4};
    double value_weight{0.5};
};

/*
{
  "責務": { "make_counterfactual_sample": "同一局面・同一予算で各専門家を単独探索し、基準探索との差から router 教師を1件作る" },
  "処理": [
    "全専門家を混合した、倍率つきの予算の基準探索を行う",
    "専門家ごとに SingleExpertRouter で同じ予算の探索を行う",
    "value 一致と最善手一致から品質を、policy の JS divergence から不確実性を作る",
    "欠損した専門家は valid=false にする"
  ],
  "引数": { "position": "根局面", "history": "履歴（末尾は局面と一致）", "config": "探索設定", "bundle": "専門家の組", "options": "予算設定" },
  "戻り値": { "sample": "反事実の教師1件" },
  "エラー": { "std::invalid_argument": "履歴の不一致、設定の不正、reference_multiplier が 0" }
}
*/
[[nodiscard]] CounterfactualSample make_counterfactual_sample(const Position& position,
                                                              std::span<const Position> history,
                                                              const M2ctsConfig& config, const ExpertBundle& bundle,
                                                              const CounterfactualOptions& options = {});

/*
{
  "責務": { "RouterTrainingOptions": "バケット Router の学習設定を保持する" },
  "フィールド": {
    "cost_weight": "費用を効用から引く重み",
    "uncertainty_weight": "不確実性を効用から引く重み",
    "temperature": "効用を重みへ変える softmax の温度。正の値",
    "min_samples": "バケットを学習済みにする最小の教師件数",
    "version": "学習後の Router 版"
  }
}
*/
struct RouterTrainingOptions {
    double cost_weight{0.05};
    double uncertainty_weight{0.5};
    double temperature{0.1};
    std::size_t min_samples{1};
    std::string version{"bucket-router-v1"};
};

/*
{
  "責務": { "sample_utility": "教師1件の専門家の効用（品質 - 費用 - 不確実性）を返す" },
  "引数": { "sample": "教師", "expert": "専門家の添字", "options": "重み設定" },
  "戻り値": { "utility": "効用。無効な専門家は負の無限大" }
}
*/
[[nodiscard]] double sample_utility(const CounterfactualSample& sample, std::size_t expert,
                                    const RouterTrainingOptions& options);

/*
{
  "責務": { "train_bucket_router": "反事実の教師からバケットごとの専門家の重みを学習する" },
  "処理": [
    "教師をバケットへ振り分ける",
    "各教師の効用を温度つき softmax にして重みへ変え、バケット内で平均する",
    "教師が min_samples に満たないバケットは未学習のままにする"
  ],
  "引数": { "samples": "反事実の教師", "options": "学習設定" },
  "戻り値": { "table": "バケット表" },
  "エラー": { "std::invalid_argument": "温度が正でない、重みが負、またはバージョンが空" },
  "補足": ["勝敗だけから割当を決めない。実際に選ばれた専門家だけを教師にしない（#435）"]
}
*/
[[nodiscard]] BucketRouterTable train_bucket_router(std::span<const CounterfactualSample> samples,
                                                    const RouterTrainingOptions& options = {});

/*
{
  "責務": { "router_regret": "Router が選んだ専門家と、選ばなかった専門家の最良との効用差の平均を返す" },
  "処理": ["各教師で、選んだ専門家の効用と有効な専門家の最良の効用の差を求めて平均する"],
  "引数": { "samples": "反事実の教師", "router": "評価する Router", "options": "効用の重み" },
  "戻り値": { "regret": "平均 regret。教師が空なら 0。0 以上" },
  "補足": ["Router の選択は重みが最大の有効な専門家（同点は添字が小さい方）"]
}
*/
[[nodiscard]] double router_regret(std::span<const CounterfactualSample> samples, const Router& router,
                                   const RouterTrainingOptions& options = {});

/*
{
  "責務": { "CollapseVerdict": "専門家の利用分布の診断結果を表す" },
  "フィールド": {
    "Healthy": "利用が偏っておらず問題が無い",
    "ConcentratedBenign": "特定の専門家へ集中しているが、棋力が落ちていないため合理的な集中",
    "Collapsed": "特定の専門家へ集中し、かつ棋力が基準より落ちている崩壊",
    "Homogenized": "専門家の policy が互いにほぼ同じで分業になっていない"
  }
}
*/
enum class CollapseVerdict : std::uint8_t { Healthy, ConcentratedBenign, Collapsed, Homogenized };

/*
{
  "責務": { "CollapseOptions": "崩壊・同質化の診断の閾値を保持する" },
  "フィールド": {
    "max_share_threshold": "最大の利用割合がこの値以上なら集中とみなす",
    "strength_margin": "基準の勝率との差がこの値以上に悪化したら劣化とみなす",
    "homogeneity_threshold": "専門家間の平均 JS divergence がこの値未満なら同質とみなす"
  }
}
*/
struct CollapseOptions {
    double max_share_threshold{0.8};
    double strength_margin{0.05};
    double homogeneity_threshold{0.01};
};

/*
{
  "責務": { "CollapseReport": "利用分布の診断の結果と指標を保持する" },
  "フィールド": {
    "verdict": "診断結果",
    "shares": "専門家ごとの利用割合",
    "max_share": "最大の利用割合",
    "normalized_entropy": "利用分布のエントロピーを ln(3) で割った値 [0,1]",
    "strength_delta": "Router の勝率 - 基準の勝率",
    "mean_policy_divergence": "専門家間の平均 JS divergence"
  }
}
*/
struct CollapseReport {
    CollapseVerdict verdict{CollapseVerdict::Healthy};
    std::array<double, kExpertCount> shares{};
    double max_share{0.0};
    double normalized_entropy{0.0};
    double strength_delta{0.0};
    double mean_policy_divergence{0.0};
};

/*
{
  "責務": { "mean_pairwise_policy_divergence": "同じ局面群での専門家3体の policy の平均 JS divergence を返す" },
  "処理": ["各局面で専門家の全ペアの JS divergence を求め、局面と組で平均する"],
  "引数": { "outputs": "局面ごとの3体の出力（空の枠は欠損。2体未満の局面は無視）" },
  "戻り値": { "divergence": "平均。対象が無ければ 0" }
}
*/
[[nodiscard]] double
mean_pairwise_policy_divergence(std::span<const std::array<std::optional<ExpertOutput>, kExpertCount>> outputs);

/*
{
  "責務": { "diagnose_usage": "利用分布と棋力差から、集中が合理的か崩壊か、同質化かを区別する" },
  "処理": [
    "利用割合・エントロピーを求める",
    "同質化の閾値を下回れば Homogenized",
    "最大の利用割合が閾値以上で、棋力が基準より strength_margin 以上悪化していれば Collapsed",
    "集中していても棋力が落ちていなければ ConcentratedBenign、そうでなければ Healthy"
  ],
  "引数": { "usage": "探索の利用集計", "router_win_rate": "Router の勝率 [0,1]", "baseline_win_rate": "基準の勝率 [0,1]", "mean_policy_divergence": "専門家間の平均 JS divergence", "options": "閾値" },
  "戻り値": { "report": "診断結果" },
  "補足": ["三者の利用率が均等かどうかではなく、棋力の劣化を伴うかで崩壊を判定する（#435）"]
}
*/
[[nodiscard]] CollapseReport diagnose_usage(const ExpertUsage& usage, double router_win_rate, double baseline_win_rate,
                                            double mean_policy_divergence, const CollapseOptions& options = {});

/*
{
  "責務": { "WinRateInterval": "勝率の点推定と Wilson の 95% 信頼区間を保持する（#435 の同予算 ablation の統計比較）" },
  "フィールド": {
    "rate": "点推定の勝率。引き分けは 0.5 勝として数える",
    "lower": "95% 信頼区間の下限 [0,1]",
    "upper": "95% 信頼区間の上限 [0,1]"
  }
}
*/
struct WinRateInterval {
    double rate{0.0};
    double lower{0.0};
    double upper{1.0};
};

/*
{
  "責務": { "wilson_win_rate_interval": "勝ち・引き分け・局数から勝率と Wilson の 95% 信頼区間を作る" },
  "処理": [
    "引き分けを 0.5 勝として勝ち点を求める",
    "z = 1.959963984540054（両側 95%、標準正規分布の分位点）で Wilson の区間を計算する",
    "区間は [0,1] に収める"
  ],
  "引数": { "wins": "勝ち数", "draws": "引き分け数", "games": "総局数（勝ち・引き分け・負けの合計）" },
  "戻り値": { "interval": "勝率と信頼区間" },
  "エラー": { "std::invalid_argument": "games が 0、または wins + draws が games を超える" },
  "補足": ["同予算の比較で、局数が少ない時に区間が広がることを示すために使う。区間が重なる差は有意と断定しない"]
}
*/
[[nodiscard]] WinRateInterval wilson_win_rate_interval(std::uint64_t wins, std::uint64_t draws, std::uint64_t games);

/*
{
  "責務": { "GamePhase": "局面の進行度から決まる序盤・中盤・終盤の区分。専門領域別の勝率の集計に使う（#435）" },
  "フィールド": {
    "Opening": "進行度が第1境界未満。長女の専門領域の初期値",
    "Middlegame": "進行度が第1境界以上、第2境界未満。次女の専門領域の初期値",
    "Endgame": "進行度が第2境界以上。三女の専門領域の初期値"
  }
}
*/
enum class GamePhase : std::uint8_t { Opening, Middlegame, Endgame };

/*
{
  "責務": { "kGamePhaseCount": "GamePhase の区分数" }
}
*/
inline constexpr std::size_t kGamePhaseCount = 3;

/*
{
  "責務": { "classify_game_phase": "進行度から序盤・中盤・終盤の区分を決める" },
  "処理": [
    "進行度が第1境界未満なら Opening、第2境界未満なら Middlegame、それ以外は Endgame",
    "境界の既定値は FixedPhaseRouter と同じ 0.25 と 0.6（#435 の初期値）"
  ],
  "引数": {
    "progress": "進行度 [0,1]",
    "first_boundary": "序盤と中盤の境界。0 より大きく second_boundary 未満",
    "second_boundary": "中盤と終盤の境界。first_boundary 超 1 以下"
  },
  "戻り値": { "phase": "区分" },
  "エラー": { "std::invalid_argument": "進行度が非有限または [0,1] の外、境界が不正" }
}
*/
[[nodiscard]] GamePhase classify_game_phase(double progress, double first_boundary = 0.25,
                                            double second_boundary = 0.6);

/*
{
  "責務": { "GameScore": "1局の結果。勝ち・引き分け・負けを表す（先手後手は対局側の視点で数える）" }
}
*/
enum class GameScore : std::uint8_t { Win, Draw, Loss };

/*
{
  "責務": { "PhaseGameResult": "専門領域別勝率の集計に渡す1局分の記録を保持する" },
  "フィールド": {
    "progress": "対局側の局面の進行度 [0,1]。区分の決定に使う",
    "score": "対局側から見た結果"
  }
}
*/
struct PhaseGameResult {
    double progress{0.0};
    GameScore score{GameScore::Loss};
};

/*
{
  "責務": { "PhaseWinRates": "区分ごとの勝率の点推定・95% 信頼区間と局数を保持する" },
  "フィールド": {
    "intervals": "区分ごとの勝率と信頼区間。局数が 0 の区分は既定値（勝率 0、区間 [0,1]）のまま",
    "games": "区分ごとの局数"
  }
}
*/
struct PhaseWinRates {
    std::array<WinRateInterval, kGamePhaseCount> intervals{};
    std::array<std::uint64_t, kGamePhaseCount> games{};
};

/*
{
  "責務": { "phase_win_rates": "局の記録を序盤・中盤・終盤の区分ごとに集計し、勝率と Wilson の 95% 信頼区間を作る（#435 の専門領域別勝率）" },
  "処理": [
    "各局を classify_game_phase で区分に入れる",
    "区分ごとに勝ち・引き分け・局数を数え、局数が 1 以上の区分だけ wilson_win_rate_interval で区間を作る"
  ],
  "引数": {
    "results": "1局ごとの進行度と結果",
    "first_boundary": "序盤と中盤の境界",
    "second_boundary": "中盤と終盤の境界"
  },
  "戻り値": { "rates": "区分ごとの勝率と局数" },
  "エラー": { "std::invalid_argument": "進行度や境界が不正（classify_game_phase と同じ）" },
  "補足": ["局数が少ない区分は区間が広くなる。区間が重なる差は有意と断定しない"]
}
*/
[[nodiscard]] PhaseWinRates phase_win_rates(std::span<const PhaseGameResult> results, double first_boundary = 0.25,
                                            double second_boundary = 0.6);

/*
{
  "責務": { "kCalibrationBinCount": "予測校正で予測勝率を等間隔に分ける区間の数（#435 の初期値。比較の結果を見て見直す）" }
}
*/
inline constexpr std::size_t kCalibrationBinCount = 10;

/*
{
  "責務": { "CalibrationSample": "予測校正の1件。専門家の予測勝率と実際の結果を保持する" },
  "フィールド": {
    "predicted": "校正済みの予測勝率 [0,1]（対局側の視点）",
    "outcome": "実際の結果。勝ち 1、引き分け 0.5、負け 0"
  }
}
*/
struct CalibrationSample {
    double predicted{0.5};
    double outcome{0.5};
};

/*
{
  "責務": { "CalibrationBin": "予測勝率の区間ごとの件数と平均を保持する" },
  "フィールド": {
    "count": "区間に入った件数",
    "mean_predicted": "予測勝率の平均。件数が 0 なら 0",
    "mean_outcome": "実際の結果の平均。件数が 0 なら 0"
  }
}
*/
struct CalibrationBin {
    std::uint64_t count{0};
    double mean_predicted{0.0};
    double mean_outcome{0.0};
};

/*
{
  "責務": { "CalibrationReport": "予測校正の区間ごとの内訳と期待校正誤差を保持する" },
  "フィールド": {
    "bins": "予測勝率を等間隔に分けた区間ごとの内訳",
    "expected_calibration_error": "件数で重み付けした |予測の平均 - 結果の平均| の和 [0,1]。小さいほど校正されている"
  }
}
*/
struct CalibrationReport {
    std::array<CalibrationBin, kCalibrationBinCount> bins{};
    double expected_calibration_error{0.0};
};

/*
{
  "責務": { "calibration_report": "専門家の予測勝率と実際の結果から予測校正を作る（#435 の予測校正）" },
  "処理": [
    "予測勝率を kCalibrationBinCount 個の等間隔の区間へ入れる（1.0 は最後の区間）",
    "区間ごとに件数・予測の平均・結果の平均を求める",
    "期待校正誤差は、件数で重み付けした区間ごとの |予測の平均 - 結果の平均| の和"
  ],
  "引数": { "samples": "予測と結果の組。1件以上" },
  "戻り値": { "report": "区間ごとの内訳と期待校正誤差" },
  "エラー": { "std::invalid_argument": "試料が空、または予測・結果が非有限か [0,1] の外" },
  "補足": ["予測の平均と結果が一致しても、区間内の個々の予測の良し悪しは分からない"]
}
*/
[[nodiscard]] CalibrationReport calibration_report(std::span<const CalibrationSample> samples);

} // namespace kadoka::shogi::m2cts
