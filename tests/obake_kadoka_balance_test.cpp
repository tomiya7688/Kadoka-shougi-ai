#undef NDEBUG
#include "kadoka/obake_kadoka/kadoka_balance.hpp"

#include <cassert>
#include <cmath>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi::obake_kadoka;

int main() {
    // --- Wilson 区間（既知の値との照合）---
    // 50 勝 / 100 決着の 95% Wilson 区間は約 0.4038〜0.5962（既知の値）
    const WilsonBounds half = wilson_bounds(50, 100);
    assert(std::abs(half.lower - 0.4038) < 1e-3);
    assert(std::abs(half.upper - 0.5962) < 1e-3);
    const WilsonBounds empty = wilson_bounds(0, 0);
    assert(empty.lower == 0.0 && empty.upper == 0.0);
    // 全勝でも上限は 1 を超えない
    assert(wilson_bounds(10, 10).upper <= 1.0);

    // --- 集計（件数、決着、先後別の勝率、停止と再対局の内訳）---
    std::vector<BalanceGame> games;
    // 先手で 3 勝 1 敗、後手で 1 勝 2 敗
    games.push_back({1U, true, BalanceOutcome::KadokaWin});
    games.push_back({2U, true, BalanceOutcome::KadokaWin});
    games.push_back({3U, true, BalanceOutcome::KadokaWin});
    games.push_back({4U, true, BalanceOutcome::KadokaLoss});
    games.push_back({5U, false, BalanceOutcome::KadokaWin});
    games.push_back({6U, false, BalanceOutcome::KadokaLoss});
    games.push_back({7U, false, BalanceOutcome::KadokaLoss});
    // 決着しない結果（勝敗に数えない）
    games.push_back({8U, true, BalanceOutcome::Replay});
    games.push_back({9U, false, BalanceOutcome::PlyLimit});
    games.push_back({10U, true, BalanceOutcome::KadokaStop});
    games.push_back({11U, false, BalanceOutcome::OpponentStop});
    games.push_back({11U, true, BalanceOutcome::Draw});

    const KadokaConfig config{};
    const BalanceReport report = compute_balance_report(games, config);
    assert(report.games == 12U);
    assert(report.kadoka_wins == 4U);
    assert(report.kadoka_losses == 3U);
    assert(report.draws == 1U);
    assert(report.replays == 1U);
    assert(report.ply_limits == 1U);
    assert(report.kadoka_stops == 1U);
    assert(report.opponent_stops == 1U);
    assert(report.decided == 7U);
    // 決着の内訳: 先手 4 局（3 勝 1 敗）、後手 3 局（1 勝 2 敗）
    assert(report.black_decided == 4U);
    assert(std::abs(report.black_win_rate - 0.75) < 1e-9);
    assert(std::abs(report.white_win_rate - 1.0 / 3.0) < 1e-9);
    assert(std::abs(report.win_rate_decided - 4.0 / 7.0) < 1e-9);
    assert(report.wilson_lower_decided < report.win_rate_decided);
    assert(report.wilson_upper_decided > report.win_rate_decided);
    // seed は 1〜11 の 11 種類（11 が 2 回）
    assert(report.distinct_seeds == 11U);
    // 設定の識別値は SHA-256 の 64 桁の 16 進
    assert(report.config_hash.size() == 64U);

    // --- 入力が空なら例外 ---
    bool thrown = false;
    try {
        static_cast<void>(compute_balance_report({}, config));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    return 0;
}
