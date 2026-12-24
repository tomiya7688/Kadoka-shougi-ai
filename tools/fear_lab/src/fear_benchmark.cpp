#include "kadoka/fear_lab/fear_benchmark.hpp"

#include "kadoka/specialty/telemetry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::fear_lab {

namespace {

/* {
  "責務": "[is_unit_value: 値が [-1,1] の有限値かを確かめる内部補助]",
  "処理": "[1: 有限かつ -1 以上 1 以下なら true を返す（NaN は false）]",
  "引数": "[value: 確かめる値]",
  "戻り値": "[ok: 範囲内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_unit_value(double value) {
    return std::isfinite(value) && value >= -1.0 && value <= 1.0;
}

/* {
  "責務": "[ratio: 件数の割合を求める（分母が0なら 0.0）]",
  "処理": "[1: 分母が0なら 0.0 を返す] [2: 分子を分母で割る]",
  "引数": "[numerator: 分子] [denominator: 分母]",
  "戻り値": "[value: 割合]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double ratio(std::size_t numerator, std::size_t denominator) {
    if (denominator == 0)
        return 0.0;
    return static_cast<double>(numerator) / static_cast<double>(denominator);
}

/* {
  "責務": "[check_benchmark_params: 判定閾値が [-1,1] の有限値かを確かめる]",
  "処理": "[1: 3つの閾値をそれぞれ否定形で確かめる]",
  "引数": "[params: 判定閾値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限は invalid_argument]"
} */
void check_benchmark_params(const BenchmarkParams& params) {
    if (!is_unit_value(params.catastrophe_loss))
        throw std::invalid_argument("BenchmarkParams: catastrophe_loss must be in [-1, 1]");
    if (!is_unit_value(params.safe_threshold))
        throw std::invalid_argument("BenchmarkParams: safe_threshold must be in [-1, 1]");
    if (!is_unit_value(params.win_threshold))
        throw std::invalid_argument("BenchmarkParams: win_threshold must be in [-1, 1]");
}

/* {
  "責務": "[append_metrics_json: VariantMetrics を JSON オブジェクトとして out に書く]",
  "処理": "[1: キーを固定順に並べて書く] [2: 文字列は json_quote で囲む] [3: 数値は既定の表記（有限）で書く]",
  "引数": "[out: 書き込み先] [metrics: 集計値]",
  "戻り値": "[なし]",
  "副作用": "[out に文字列を追記する]",
  "エラー": "[なし]"
} */
void append_metrics_json(std::ostringstream& out, const VariantMetrics& metrics) {
    out << "{\"name\":" << specialty::json_quote(metrics.name) << ",\"case_count\":" << metrics.case_count
        << ",\"survival_rate\":" << metrics.survival_rate
        << ",\"catastrophic_loss_rate\":" << metrics.catastrophic_loss_rate
        << ",\"escape_success_rate\":" << metrics.escape_success_rate << ",\"retreat_count\":" << metrics.retreat_count
        << ",\"unnecessary_retreat_rate\":" << metrics.unnecessary_retreat_rate
        << ",\"missed_win_rate\":" << metrics.missed_win_rate << ",\"winnable_count\":" << metrics.winnable_count
        << ",\"mean_objective_risk\":" << metrics.mean_objective_risk
        << ",\"mean_perceived_fear\":" << metrics.mean_perceived_fear
        << ",\"overestimation\":" << metrics.overestimation
        << ",\"rare_response_survival_rate\":" << metrics.rare_response_survival_rate
        << ",\"rare_count\":" << metrics.rare_count
        << ",\"tactical_surprise_survival_rate\":" << metrics.tactical_surprise_survival_rate
        << ",\"surprise_count\":" << metrics.surprise_count
        << ",\"mean_realized_value\":" << metrics.mean_realized_value << "}";
}

} // namespace

/* {
  "責務": "[summarize_choices: 局面の列と選択の列から、1つの設定の集計値を求める]",
  "処理": "[1: 局面が空・長さ不一致・閾値不正を検査する] [2: 各局面で選んだ候補の実現値・退却・属性を数える] [3: 退却を選んだ時に退却しない候補の最良の実現値と比べ、安全な退却なら不要な退却とする] [4: 勝ちうる局面（全候補の最良が win 以上）の取りこぼしを数える] [5: 件数で割った率と平均を求める（0件の率は 0.0）]",
  "引数": "[name: 設定の機械名] [cases: 局面の列] [choices: 局面ごとの選択] [params: 判定閾値]",
  "戻り値": "[metrics: 集計値]",
  "副作用": "[なし]",
  "エラー": "[局面が空、長さ不一致、添字の範囲外、実現値が非有限または範囲外、閾値が範囲外は invalid_argument]"
} */
VariantMetrics summarize_choices(std::string name, std::span<const CourageCase> cases,
                                 std::span<const CourageChoice> choices, const BenchmarkParams& params) {
    if (cases.empty())
        throw std::invalid_argument("summarize_choices: cases must not be empty");
    if (cases.size() != choices.size())
        throw std::invalid_argument("summarize_choices: cases and choices must have the same length");
    check_benchmark_params(params);

    VariantMetrics metrics;
    metrics.name = std::move(name);
    metrics.case_count = cases.size();

    std::size_t survived = 0;
    std::size_t catastrophic = 0;
    std::size_t escaped = 0;
    std::size_t unnecessary = 0;
    std::size_t missed = 0;
    std::size_t rare_survived = 0;
    std::size_t surprise_survived = 0;
    double sum_risk = 0.0;
    double sum_fear = 0.0;
    double sum_realized = 0.0;

    for (std::size_t k = 0; k < cases.size(); ++k) {
        const CourageCase& current = cases[k];
        if (current.candidates.empty())
            throw std::invalid_argument("summarize_choices: each case must have candidates");

        // 全候補の実現値を検査し、勝ちうる局面かと最良の値を求める
        double best_all = -2.0;
        bool has_non_retreat = false;
        double best_non_retreat = -2.0;
        for (const CourageCandidate& candidate : current.candidates) {
            if (!is_unit_value(candidate.realized_value))
                throw std::invalid_argument("summarize_choices: realized_value must be in [-1, 1]");
            best_all = std::max(best_all, candidate.realized_value);
            if (!candidate.is_retreat) {
                has_non_retreat = true;
                best_non_retreat = std::max(best_non_retreat, candidate.realized_value);
            }
        }

        const CourageChoice& choice = choices[k];
        if (choice.index >= current.candidates.size())
            throw std::invalid_argument("summarize_choices: choice index is out of range");
        const CourageCandidate& chosen = current.candidates[choice.index];
        const double realized = chosen.realized_value;

        const bool survived_now = realized > params.catastrophe_loss;
        if (survived_now)
            ++survived;
        else
            ++catastrophic;
        if (current.rare_response && survived_now)
            ++rare_survived;
        if (current.tactical_surprise && survived_now)
            ++surprise_survived;

        if (chosen.is_retreat) {
            ++metrics.retreat_count;
            if (realized >= params.safe_threshold)
                ++escaped;
            // 退却しない手が安全だったのに退却を選んだ場合は、不要な退却とする
            if (has_non_retreat && best_non_retreat >= params.safe_threshold)
                ++unnecessary;
        }

        // 勝ちうる局面で勝ちに届かなかった場合は取りこぼしとする
        if (best_all >= params.win_threshold) {
            ++metrics.winnable_count;
            if (realized < params.win_threshold)
                ++missed;
        }

        if (current.rare_response)
            ++metrics.rare_count;
        if (current.tactical_surprise)
            ++metrics.surprise_count;

        sum_risk += choice.objective_risk;
        sum_fear += choice.perceived_fear;
        sum_realized += realized;
    }

    const std::size_t count = cases.size();
    metrics.survival_rate = ratio(survived, count);
    metrics.catastrophic_loss_rate = ratio(catastrophic, count);
    metrics.escape_success_rate = ratio(escaped, metrics.retreat_count);
    metrics.unnecessary_retreat_rate = ratio(unnecessary, count);
    metrics.missed_win_rate = ratio(missed, metrics.winnable_count);
    metrics.mean_objective_risk = sum_risk / static_cast<double>(count);
    metrics.mean_perceived_fear = sum_fear / static_cast<double>(count);
    metrics.overestimation = metrics.mean_perceived_fear - metrics.mean_objective_risk;
    metrics.rare_response_survival_rate = ratio(rare_survived, metrics.rare_count);
    metrics.tactical_surprise_survival_rate = ratio(surprise_survived, metrics.surprise_count);
    metrics.mean_realized_value = sum_realized / static_cast<double>(count);
    return metrics;
}

/* {
  "責務": "[run_fear_benchmark: 同一の局面集合で4設定と恐れの強さの曲線を選び直し、ベンチマーク全体の結果を求める]",
  "処理": "[1: 局面が空なら invalid_argument] [2: 4設定それぞれで choose_courage_moves を行い summarize_choices で集計する] [3: FEAR_OFF と比べた差と一致率を求める] [4: paranoia_curve の各強さで選び直し集計する]",
  "引数": "[cases: 局面の列（空でないこと）] [strategy: 危険度の集約方式] [base: fear_state_v0 の他の調整値] [params: 判定閾値] [paranoia_curve: 曲線に使う恐れの強さの列（有限で0以上）]",
  "戻り値": "[report: ベンチマーク全体の結果]",
  "副作用": "[なし]",
  "エラー": "[局面が空・閾値が範囲外・強さが不正なら invalid_argument] [部品が送出する例外はそのまま伝播する]"
} */
BenchmarkReport run_fear_benchmark(std::span<const CourageCase> cases, const risk_search::RiskSearchStrategy& strategy,
                                   const specialty::FearStateParams& base, const BenchmarkParams& params,
                                   std::span<const double> paranoia_curve) {
    if (cases.empty())
        throw std::invalid_argument("run_fear_benchmark: cases must not be empty");
    check_benchmark_params(params);

    constexpr std::array<CourageVariant, 4> kVariants = {CourageVariant::FearOff, CourageVariant::NormalRisk,
                                                         CourageVariant::Coward, CourageVariant::ExtremeParanoia};
    BenchmarkReport report;
    std::vector<std::vector<CourageChoice>> per_variant;
    for (const CourageVariant variant : kVariants) {
        auto choices = choose_courage_moves(cases, courage_settings(variant), strategy, base);
        report.variants.push_back(
            summarize_choices(std::string(courage_variant_name(variant)), cases, choices, params));
        per_variant.push_back(std::move(choices));
    }

    // FEAR_OFF（同一 base の基準）と比べた差と、同じ手を選んだ割合を求める
    const VariantMetrics& reference = report.variants.front();
    const auto& reference_choices = per_variant.front();
    for (std::size_t v = 1; v < kVariants.size(); ++v) {
        const VariantMetrics& other = report.variants[v];
        std::size_t agree = 0;
        for (std::size_t k = 0; k < cases.size(); ++k) {
            if (per_variant[v][k].index == reference_choices[k].index)
                ++agree;
        }
        SameBaseComparison comparison;
        comparison.name = other.name;
        comparison.survival_rate_delta = other.survival_rate - reference.survival_rate;
        comparison.catastrophic_loss_rate_delta = other.catastrophic_loss_rate - reference.catastrophic_loss_rate;
        comparison.unnecessary_retreat_rate_delta = other.unnecessary_retreat_rate - reference.unnecessary_retreat_rate;
        comparison.missed_win_rate_delta = other.missed_win_rate - reference.missed_win_rate;
        comparison.agreement_with_fear_off = ratio(agree, cases.size());
        report.comparisons.push_back(comparison);
    }

    // 恐れの強さの曲線: 強さだけを変えて同じ局面で選び直す
    for (const double paranoia : paranoia_curve) {
        const CourageSettings settings{paranoia, kCourageFearWeight};
        const auto choices = choose_courage_moves(cases, settings, strategy, base);
        CurvePoint point;
        point.paranoia = paranoia;
        point.metrics = summarize_choices("PARANOIA_CURVE", cases, choices, params);
        report.paranoia_curve.push_back(point);
    }
    return report;
}

/* {
  "責務": "[benchmark_report_json: ベンチマーク結果を1つの JSON オブジェクト（改行なし）の文字列にする]",
  "処理": "[1: variants・comparisons・paranoia_curve の順にキーを並べる] [2: 各集計は append_metrics_json で書く] [3: 数値は有限の倍精度の表記にする]",
  "引数": "[report: ベンチマーク結果]",
  "戻り値": "[text: JSON 文字列]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::string benchmark_report_json(const BenchmarkReport& report) {
    std::ostringstream out;
    out << std::setprecision(12);
    out << "{\"schema_version\":1,\"variants\":[";
    for (std::size_t i = 0; i < report.variants.size(); ++i) {
        if (i > 0)
            out << ",";
        append_metrics_json(out, report.variants[i]);
    }
    out << "],\"comparisons\":[";
    for (std::size_t i = 0; i < report.comparisons.size(); ++i) {
        const SameBaseComparison& c = report.comparisons[i];
        if (i > 0)
            out << ",";
        out << "{\"name\":" << specialty::json_quote(c.name) << ",\"survival_rate_delta\":" << c.survival_rate_delta
            << ",\"catastrophic_loss_rate_delta\":" << c.catastrophic_loss_rate_delta
            << ",\"unnecessary_retreat_rate_delta\":" << c.unnecessary_retreat_rate_delta
            << ",\"missed_win_rate_delta\":" << c.missed_win_rate_delta
            << ",\"agreement_with_fear_off\":" << c.agreement_with_fear_off << "}";
    }
    out << "],\"paranoia_curve\":[";
    for (std::size_t i = 0; i < report.paranoia_curve.size(); ++i) {
        const CurvePoint& point = report.paranoia_curve[i];
        if (i > 0)
            out << ",";
        out << "{\"paranoia\":" << point.paranoia << ",\"metrics\":";
        append_metrics_json(out, point.metrics);
        out << "}";
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::fear_lab
