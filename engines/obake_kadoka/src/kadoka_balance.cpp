#include "kadoka/obake_kadoka/kadoka_balance.hpp"

#include "kadoka/obake_kadoka/kadoka_league_link.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace kadoka::shogi::obake_kadoka {

namespace {

/* {
  "責務": { "ratio": "分子と分母から比率を返す（分母が 0 なら 0）" },
  "処理": ["分母が 0 なら 0 を返し、それ以外は分子を分母で割る"],
  "引数": { "numerator": "分子", "denominator": "分母" },
  "戻り値": { "ratio": "比率" }
} */
double ratio(std::size_t numerator, std::size_t denominator) {
    if (denominator == 0U) {
        return 0.0;
    }
    return static_cast<double>(numerator) / static_cast<double>(denominator);
}

} // namespace

WilsonBounds wilson_bounds(std::size_t wins, std::size_t trials) {
    if (trials == 0U) {
        return WilsonBounds{};
    }
    // 95% に対応する標準正規分布の分位点
    constexpr double z = 1.96;
    const double n = static_cast<double>(trials);
    const double p = static_cast<double>(wins) / n;
    const double z2 = z * z;
    const double center = (p + z2 / (2.0 * n)) / (1.0 + z2 / n);
    const double margin = z * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / (1.0 + z2 / n);
    WilsonBounds bounds{};
    bounds.lower = std::clamp(center - margin, 0.0, 1.0);
    bounds.upper = std::clamp(center + margin, 0.0, 1.0);
    return bounds;
}

BalanceReport compute_balance_report(const std::vector<BalanceGame>& games, const KadokaConfig& config) {
    if (games.empty()) {
        throw std::invalid_argument("釣り合いの集計には 1 局以上の入力が必要です");
    }

    BalanceReport report{};
    report.games = games.size();
    std::set<std::uint64_t> seeds;
    std::size_t black_wins = 0;
    std::size_t white_wins = 0;
    std::size_t white_decided = 0;

    for (const BalanceGame& game : games) {
        seeds.insert(game.seed);
        // 先後別の決着数は勝敗の分類より前に数える（先後の偏りの確認用）
        const bool decided_outcome =
            game.outcome == BalanceOutcome::KadokaWin || game.outcome == BalanceOutcome::KadokaLoss;
        if (decided_outcome) {
            if (game.kadoka_black) {
                ++report.black_decided;
            } else {
                ++white_decided;
            }
        }
        switch (game.outcome) {
        case BalanceOutcome::KadokaWin:
            ++report.kadoka_wins;
            if (game.kadoka_black) {
                ++black_wins;
            } else {
                ++white_wins;
            }
            break;
        case BalanceOutcome::KadokaLoss:
            ++report.kadoka_losses;
            break;
        case BalanceOutcome::Draw:
            ++report.draws;
            break;
        case BalanceOutcome::Replay:
            ++report.replays;
            break;
        case BalanceOutcome::PlyLimit:
            ++report.ply_limits;
            break;
        case BalanceOutcome::KadokaStop:
            ++report.kadoka_stops;
            break;
        case BalanceOutcome::OpponentStop:
            ++report.opponent_stops;
            break;
        }
    }

    report.decided = report.kadoka_wins + report.kadoka_losses;
    report.win_rate_decided = ratio(report.kadoka_wins, report.decided);
    const WilsonBounds bounds = wilson_bounds(report.kadoka_wins, report.decided);
    report.wilson_lower_decided = bounds.lower;
    report.wilson_upper_decided = bounds.upper;
    report.black_win_rate = ratio(black_wins, report.black_decided);
    report.white_win_rate = ratio(white_wins, white_decided);
    report.distinct_seeds = seeds.size();
    report.config_hash = kadoka_config_hash(config);
    return report;
}

} // namespace kadoka::shogi::obake_kadoka
