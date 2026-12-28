#include "kadoka/attack_route/benchmark.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::attack_route {
namespace {

// Rating の換算で結果をこの範囲に収める（0 と 1 では Rating が無限大になるため）。
constexpr double kMinScoreRate = 0.001;
constexpr double kMaxScoreRate = 0.999;

/* {"責務": {"require_game": "1局の結果と費用が有効かを確かめる"}, "処理": ["1: 結果が0以上1以下か確かめる", "2: 費用が有限かつ0以上か確かめる"], "引数": {"game": "検査する1局"}, "戻り値": "", "副作用": "なし", "エラー": "範囲外・非有限でinvalid_argument"} */
void require_game(const BenchmarkGame& game) {
    if (!std::isfinite(game.score) || game.score < 0.0 || game.score > 1.0)
        throw std::invalid_argument("score must be within 0 to 1");
    for (const double cost : {game.planned_cost, game.paid_cost}) {
        if (!std::isfinite(cost) || cost < 0.0)
            throw std::invalid_argument("cost must be finite and nonnegative");
    }
}

/* {"責務": {"mean_score": "対局の結果の平均を求める（対局が無ければ0）"}, "処理": ["1: 結果を合計する", "2: 対局数で割る"], "引数": {"sum": "結果の合計", "count": "対局数"}, "戻り値": {"mean": "平均"}, "副作用": "なし", "エラー": "なし"} */
double mean_score(const double sum, const std::size_t count) {
    return count == 0 ? 0.0 : sum / static_cast<double>(count);
}

} // namespace

double score_to_rating_difference(const double score_rate) {
    if (!std::isfinite(score_rate))
        throw std::invalid_argument("score rate must be finite");
    const double p = std::clamp(score_rate, kMinScoreRate, kMaxScoreRate);
    return -400.0 * std::log10(1.0 / p - 1.0);
}

BenchmarkReport summarize_benchmark(const std::span<const BenchmarkGame> games) {
    BenchmarkReport report;
    double on_score = 0.0;
    double off_score = 0.0;
    double on_reached = 0.0;
    double on_switches = 0.0;
    double off_reached = 0.0;
    BenchmarkGame total;
    std::size_t completed = 0;
    for (const BenchmarkGame& game : games) {
        require_game(game);
        if (!game.route_enabled && game.king_zone_reached)
            off_reached += 1.0;
        if (game.route_enabled) {
            total.gain_samples += game.gain_samples;
            total.predicted_gain += game.predicted_gain;
            total.realized_gain += game.realized_gain;
            total.gain_abs_error += game.gain_abs_error;
            total.attacker_moves += game.attacker_moves;
            total.breakthroughs += game.breakthroughs;
            total.unnecessary_sacrifices += game.unnecessary_sacrifices;
            total.bottleneck_attempts += game.bottleneck_attempts;
            total.bottleneck_removed += game.bottleneck_removed;
            total.blocked += game.blocked;
            total.recovered += game.recovered;
            if (game.completion_ply > 0) {
                ++completed;
                total.completion_ply += game.completion_ply;
            }
        }
        if (game.route_enabled) {
            ++report.on_games;
            on_score += game.score;
            report.planned_total += game.planned_cost;
            report.paid_total += game.paid_cost;
            on_switches += static_cast<double>(game.route_switches);
            if (game.king_zone_reached)
                on_reached += 1.0;
        } else {
            ++report.off_games;
            off_score += game.score;
        }
    }

    report.on_score_rate = mean_score(on_score, report.on_games);
    report.off_score_rate = mean_score(off_score, report.off_games);
    report.score_difference = report.on_score_rate - report.off_score_rate;
    // 対局が無い群があると Rating は比べられないので0とする。
    report.rating_difference = report.on_games == 0 ? 0.0 : score_to_rating_difference(report.on_score_rate);
    report.planned_paid_gap = report.paid_total - report.planned_total;
    report.paid_over_planned = report.planned_total > 0.0 ? report.paid_total / report.planned_total : 0.0;
    report.king_zone_reach_rate = mean_score(on_reached, report.on_games);
    report.route_switches_per_game = mean_score(on_switches, report.on_games);
    report.gain_prediction_mae = mean_score(total.gain_abs_error, total.gain_samples);
    report.gain_realization = total.predicted_gain > 0.0 ? total.realized_gain / total.predicted_gain : 0.0;
    report.breakthrough_rate = mean_score(static_cast<double>(total.breakthroughs), total.attacker_moves);
    report.unnecessary_sacrifice_rate =
        mean_score(static_cast<double>(total.unnecessary_sacrifices), total.attacker_moves);
    report.bottleneck_removal_rate =
        mean_score(static_cast<double>(total.bottleneck_removed), total.bottleneck_attempts);
    report.recovery_rate = mean_score(static_cast<double>(total.recovered), total.blocked);
    report.completion_rate = mean_score(static_cast<double>(completed), report.on_games);
    report.mean_completion_ply = mean_score(static_cast<double>(total.completion_ply), completed);
    report.off_king_zone_reach_rate = mean_score(off_reached, report.off_games);
    return report;
}

} // namespace kadoka::attack_route
