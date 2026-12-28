#pragma once

// 大工の血税のベンチマークの入口。攻撃路 ON と OFF の対局結果から、Rating の差、
// 計画と実際の支払い（planned vs paid）、相手玉への到達率を集計する。

#include <cstddef>
#include <span>

namespace kadoka::attack_route {

/* {"責務": {"BenchmarkGame": "1局ぶんの結果（攻撃路 ON/OFF・結果・計画と支払い・到達）を保持する"}, "フィールド": {"route_enabled": "攻撃路を使ったか（OFF の対照群なら false）", "score": "この対局の結果（勝ち1・引き分け0.5・負け0）", "planned_cost": "計画した総工事費", "paid_cost": "BloodTax の実際の支払い合計", "route_switches": "工事現場を変えた回数", "king_zone_reached": "相手玉の GoalSet に到達したか", "gain_samples, predicted_gain, realized_gain, gain_abs_error": "RouteGain の予測と次の手番での実現（件数・合計・絶対誤差の合計）", "attacker_moves, breakthroughs": "攻撃側の手数と突破した手数", "sacrifices, unnecessary_sacrifices": "駒を取られ得る手と、そのうち工事も突破も進まない手", "bottleneck_attempts, bottleneck_removed": "障害物のあるボトルネックの手番数と次の手番で消えた数", "blocked, recovered": "相手の応手で費用が上がった回数と次の手番で戻した回数", "completion_ply": "詰ませた手数（詰ませていなければ0）"}, "処理": ["なし（保持のみ）"]} */
struct BenchmarkGame {
    bool route_enabled = false;
    double score = 0.0;
    double planned_cost = 0.0;
    double paid_cost = 0.0;
    std::size_t route_switches = 0;
    bool king_zone_reached = false;
    std::size_t gain_samples = 0;
    double predicted_gain = 0.0;
    double realized_gain = 0.0;
    double gain_abs_error = 0.0;
    std::size_t attacker_moves = 0;
    std::size_t breakthroughs = 0;
    std::size_t sacrifices = 0;
    std::size_t unnecessary_sacrifices = 0;
    std::size_t bottleneck_attempts = 0;
    std::size_t bottleneck_removed = 0;
    std::size_t blocked = 0;
    std::size_t recovered = 0;
    std::size_t completion_ply = 0;
};

/* {"責務": {"BenchmarkReport": "ベンチマークの集計結果（Rating の差・計画と支払い・ON と OFF の比較・到達率）を保持する"}, "フィールド": {"on_games": "攻撃路 ON の対局数", "off_games": "攻撃路 OFF の対局数", "on_score_rate": "ON の平均結果", "off_score_rate": "OFF の平均結果", "score_difference": "ON と OFF の平均結果の差（ON - OFF）", "rating_difference": "ON の平均結果から求めた Elo 式の差（0.5 なら0）", "planned_total": "ON の計画費用の合計", "paid_total": "ON の支払いの合計", "planned_paid_gap": "支払い合計から計画合計を引いた差", "paid_over_planned": "支払い合計 / 計画合計（計画が0なら0）", "king_zone_reach_rate": "ON の対局のうち玉の GoalSet に到達した割合", "route_switches_per_game": "ON の対局あたりの工事現場の変更回数", "gain_prediction_mae": "RouteGain の予測の平均絶対誤差", "gain_realization": "実現 RouteGain の合計 / 予測の合計（予測が0以下なら0）", "breakthrough_rate": "突破した手の割合", "unnecessary_sacrifice_rate": "手のうち不要な駒捨ての割合", "bottleneck_removal_rate": "ボトルネック除去の成功率", "recovery_rate": "封鎖後の代替路回復率", "completion_rate": "詰ませた対局の割合", "mean_completion_ply": "詰ませた対局の平均手数", "off_king_zone_reach_rate": "OFF の到達率"}, "処理": ["なし（保持のみ）"]} */
struct BenchmarkReport {
    std::size_t on_games = 0;
    std::size_t off_games = 0;
    double on_score_rate = 0.0;
    double off_score_rate = 0.0;
    double score_difference = 0.0;
    double rating_difference = 0.0;
    double planned_total = 0.0;
    double paid_total = 0.0;
    double planned_paid_gap = 0.0;
    double paid_over_planned = 0.0;
    double king_zone_reach_rate = 0.0;
    double route_switches_per_game = 0.0;
    double gain_prediction_mae = 0.0;
    double gain_realization = 0.0;
    double breakthrough_rate = 0.0;
    double unnecessary_sacrifice_rate = 0.0;
    double bottleneck_removal_rate = 0.0;
    double recovery_rate = 0.0;
    double completion_rate = 0.0;
    double mean_completion_ply = 0.0;
    double off_king_zone_reach_rate = 0.0;
};

/* {"責務": {"score_to_rating_difference": "平均結果（0から1）を Elo 式の Rating の差へ換算する"}, "処理": ["1: 結果を 0.001 から 0.999 の範囲に収める", "2: -400 * log10(1/p - 1) を返す"], "引数": {"score_rate": "平均結果（0〜1）"}, "戻り値": {"difference": "Rating の差（0.5 なら0、大きいほど強い）"}, "副作用": "なし", "エラー": "有限でない値は invalid_argument", "補足": ["範囲外の結果は 0.001 か 0.999 に丸める（無限大の Rating を避ける）"]} */
[[nodiscard]] double score_to_rating_difference(double score_rate);

/* {"責務": {"summarize_benchmark": "攻撃路 ON と OFF の対局結果を集計し、Rating・planned vs paid・OFF との比較・到達率を求める"}, "処理": ["1: 各対局の結果と費用を検査する", "2: ON と OFF の平均結果を求める", "3: ON の平均結果から Rating の差を求める", "4: ON の計画と支払いの合計・到達率・工事現場の変更回数を求める"], "引数": {"games": "対局結果の列"}, "戻り値": {"report": "集計結果。ON または OFF の対局が無い群の平均は0"}, "副作用": "なし", "エラー": "結果が0〜1の外、費用が負または非有限で invalid_argument"} */
[[nodiscard]] BenchmarkReport summarize_benchmark(std::span<const BenchmarkGame> games);

} // namespace kadoka::attack_route
