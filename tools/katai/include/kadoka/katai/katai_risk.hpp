#pragma once

// {
//   責務: [かたいやつの Risk Search 接続。応手評価（高いほど良い）を RiskSearchStrategy で集約し、BadMoveScore.risk（高いほど危険）へ明示的に変換する],
//   依存: [kadoka_shogi_risk_search（RiskSearchStrategy）]
// }

#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <optional>
#include <span>

namespace kadoka::katai {

// {
//   責務: [utility_to_risk: 集約済みの応手効用を、符号を反転して [0, 1] の危険度へ正規化する],
//   処理: [1: 効用と範囲の値が有限で、best_utility > worst_utility であることを検査する]
//         [2: 効用が [worst_utility, best_utility] に入ることを検査する（浮動小数の誤差 1e-12 は許す）]
//         [3: risk = (best - 効用) / (best - worst) を求め、[0, 1] に収める],
//   引数: [aggregated_utility: 集約後の効用（高いほど良い）] [best_utility: 効用の上限（最も良い値）]
//         [worst_utility: 効用の下限（最も悪い値）],
//   戻り値: [risk: 危険度。効用が best のとき 0、worst のとき 1],
//   副作用: [なし],
//   エラー: [値が非有限、範囲が不正、効用が範囲外のとき std::invalid_argument を送出する]
// }
[[nodiscard]] double utility_to_risk(double aggregated_utility, double best_utility, double worst_utility);

// {
//   責務: [risk_from_replies: 応手ごとの効用を戦略で集約し、危険度（[0, 1]）を返す],
//   処理: [1: 各応手の効用が範囲内で有限であることを検査する] [2: strategy で集約する]
//         [3: 集約結果が無ければ nullopt を返す] [4: utility_to_risk で危険度へ変換する],
//   引数: [strategy: 集約に使う危険度の方式] [replies: 相手の応手ごとの効用（高いほど良い）]
//         [best_utility: 効用の上限] [worst_utility: 効用の下限],
//   戻り値: [risk: 危険度。応手が無い場合は nullopt],
//   副作用: [なし],
//   エラー: [範囲外・非有限の効用や不正な範囲は std::invalid_argument を送出する]
// }
[[nodiscard]] std::optional<double> risk_from_replies(const risk_search::RiskSearchStrategy& strategy,
                                                      std::span<const double> replies, double best_utility,
                                                      double worst_utility);

} // namespace kadoka::katai
