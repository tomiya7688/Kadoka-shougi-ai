#include "kadoka/attack_metrics/attack_metrics.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::attack_metrics::AttackMetrics;
using kadoka::attack_metrics::AttackRecord;
using kadoka::attack_metrics::compute_attack_metrics;
using kadoka::attack_metrics::Outcome;
using kadoka::attack_metrics::wilson_interval_95;

/* {
  "責務": "条件が偽なら失敗理由つきの例外を送出する",
  "処理": ["条件を確かめ、偽なら runtime_error を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error",
  "補足": ["Release ビルドでも検査を有効にするため assert を使わない"]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "2つの浮動小数が許容誤差内で等しいかを判定する",
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": "許容誤差内なら true",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["Wilson 区間の参照値は小数 4 桁で与えるため許容誤差を 1e-3 にする"]
} */
bool near(const double lhs, const double rhs, const double tolerance = 1e-9) {
    return std::abs(lhs - rhs) < tolerance;
}

/* {
  "責務": "テスト用の攻撃性能の記録を1件作る",
  "処理": ["各フィールドを引数の値で埋める"],
  "引数": {
    "known_win": "勝ちが確認された局面か",
    "outcome": "攻撃側の結果",
    "plies": "手数",
    "mate_claimed": "詰みと主張したか",
    "mate_truth": "詰みの真偽（未確認は nullopt）",
    "nodes": "探索ノード数",
    "time_ms": "探索時間（ミリ秒）"
  },
  "戻り値": "AttackRecord",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["id は呼び出し順の番号を使わず、テストの説明文字列を与える"]
} */
AttackRecord make_record(const std::string& id, const bool known_win, const Outcome outcome, const int plies,
                         const bool mate_claimed, const std::optional<bool> mate_truth, const std::int64_t nodes,
                         const double time_ms) {
    AttackRecord record;
    record.id = id;
    record.known_win = known_win;
    record.outcome = outcome;
    record.plies = plies;
    record.mate_claimed = mate_claimed;
    record.mate_truth = mate_truth;
    record.nodes = nodes;
    record.time_ms = time_ms;
    return record;
}

/* {
  "責務": "空の記録の列では件数 0 と、データの無い比率が nullopt になることを確かめる",
  "処理": ["空の列を集計する", "件数と各比率が nullopt であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_empty_records_have_no_rates() {
    const AttackMetrics metrics = compute_attack_metrics(std::span<const AttackRecord>{});
    require(metrics.n_records == 0, "empty n_records must be 0");
    require(!metrics.win_conversion_rate.has_value(), "empty win conversion must be nullopt");
    require(!metrics.win_conversion_ci95.has_value(), "empty ci must be nullopt");
    require(!metrics.mate_accuracy.has_value(), "empty mate accuracy must be nullopt");
    require(!metrics.mate_detection_rate.has_value(), "empty mate detection must be nullopt");
    require(!metrics.false_proof_rate.has_value(), "empty false proof must be nullopt");
    require(!metrics.attack_failure_rate.has_value(), "empty failure rate must be nullopt");
    require(!metrics.mean_win_plies.has_value(), "empty mean win plies must be nullopt");
    require(!metrics.mean_nodes.has_value(), "empty mean nodes must be nullopt");
    require(!metrics.mean_time_ms.has_value(), "empty mean time must be nullopt");
}

/* {
  "責務": "手計算で決めた4件の記録で、各指標の期待値と一致することを確かめる",
  "処理": [
    "勝ち・負け・unknown・誤証明を含む4件を作る",
    "勝ち切り率の分母と unknown の別集計を確かめる",
    "詰み発見率・詰み正答率・誤証明率を確かめる",
    "攻撃失敗率・寄せ手数・平均ノード・平均時間を確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error",
  "補足": ["期待値: 勝ち切り 1/3、詰み正答 1/3、詰み発見 1/2、誤証明 1/2、攻撃失敗 1/4、寄せ手数 30、平均ノード 150、平均時間 1.5"]
} */
void test_known_records_match_hand_calculation() {
    const std::vector<AttackRecord> records{
        make_record("r1", true, Outcome::Win, 40, true, true, 100, 1.0),
        make_record("r2", true, Outcome::Loss, 80, false, true, 300, 3.0),
        make_record("r3", false, Outcome::Win, 20, true, false, 200, 2.0),
        make_record("r4", true, Outcome::Unknown, 0, false, std::nullopt, 0, 0.0),
    };
    const AttackMetrics metrics = compute_attack_metrics(records);

    require(metrics.n_records == 4, "n_records");
    require(metrics.win_count == 2 && metrics.loss_count == 1, "win and loss counts");
    require(metrics.draw_count == 0 && metrics.unknown_count == 1, "draw and unknown counts");
    require(metrics.known_win_count == 3, "known win denominator");
    require(metrics.known_win_win_count == 1, "known win conversion count");
    require(metrics.known_win_unknown_count == 1, "known win unknown is counted separately");
    require(metrics.win_conversion_rate.has_value() && near(*metrics.win_conversion_rate, 1.0 / 3.0),
            "win conversion rate must be 1/3");
    require(metrics.win_conversion_ci95.has_value(), "win conversion interval must exist");
    require(metrics.win_conversion_ci95->low > 0.0 && metrics.win_conversion_ci95->high < 1.0,
            "interval must lie strictly inside (0, 1) for 1 of 3");
    require(metrics.win_conversion_ci95->low < 1.0 / 3.0 && 1.0 / 3.0 < metrics.win_conversion_ci95->high,
            "interval must contain the point estimate");

    require(metrics.mate_accuracy.has_value() && near(*metrics.mate_accuracy, 1.0 / 3.0), "mate accuracy must be 1/3");
    require(metrics.mate_detection_rate.has_value() && near(*metrics.mate_detection_rate, 0.5),
            "mate detection rate must be 1/2");
    require(metrics.false_proof_rate.has_value() && near(*metrics.false_proof_rate, 0.5),
            "false proof rate must be 1/2");

    require(metrics.attack_failure_rate.has_value() && near(*metrics.attack_failure_rate, 0.25),
            "attack failure rate must be 1/4");
    require(metrics.mean_win_plies.has_value() && near(*metrics.mean_win_plies, 30.0), "mean win plies must be 30");
    require(metrics.mean_nodes.has_value() && near(*metrics.mean_nodes, 150.0), "mean nodes must be 150");
    require(metrics.mean_time_ms.has_value() && near(*metrics.mean_time_ms, 1.5), "mean time must be 1.5");
}

/* {
  "責務": "Wilson 95% 区間が既知の参照値と一致することを確かめる",
  "処理": [
    "50 勝 100 試行の区間が約 [0.4038, 0.5962] になることを確かめる",
    "0 勝と全勝で区間が [0, 1] の端に収まることを確かめる",
    "試行数 0 が nullopt になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_wilson_interval_reference_values() {
    const auto half = wilson_interval_95(50, 100);
    require(half.has_value(), "50/100 interval must exist");
    require(near(half->low, 0.4038, 1e-3) && near(half->high, 0.5962, 1e-3),
            "50/100 Wilson interval must be about [0.4038, 0.5962]");

    const auto none = wilson_interval_95(0, 10);
    require(none.has_value() && near(none->low, 0.0) && none->high > 0.0 && none->high < 1.0,
            "0/10 interval must start at 0 and stay below 1");
    const auto all = wilson_interval_95(10, 10);
    require(all.has_value() && near(all->high, 1.0) && all->low > 0.0 && all->low < 1.0,
            "10/10 interval must end at 1 and stay above 0");
    require(!wilson_interval_95(0, 0).has_value(), "0 trials must give nullopt");
}

/* {
  "責務": "勝ち切り率に分母が無い（勝ちが確認された局面が無い）場合の扱いを確かめる",
  "処理": ["known_win が全て false の記録を集計する", "勝ち切り率と信頼区間が nullopt になり、寄せ手数は残ることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_no_known_win_gives_no_conversion_rate() {
    const std::vector<AttackRecord> records{
        make_record("n1", false, Outcome::Win, 12, false, std::nullopt, 10, 0.5),
    };
    const AttackMetrics metrics = compute_attack_metrics(records);
    require(!metrics.win_conversion_rate.has_value(), "no known win must give nullopt conversion rate");
    require(!metrics.win_conversion_ci95.has_value(), "no known win must give nullopt interval");
    require(metrics.mean_win_plies.has_value() && near(*metrics.mean_win_plies, 12.0),
            "win plies are still counted outside the known-win denominator");
    require(!metrics.false_proof_rate.has_value(), "no claim must give nullopt false proof rate");
}

/* {
  "責務": "範囲外の入力が例外で拒否されることを確かめる",
  "処理": [
    "負の手数、負のノード数、負と非有限の時間を拒否する",
    "成功数が試行数を超える区間計算を拒否する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void test_invalid_inputs_are_rejected() {
    const auto reject = [](const AttackRecord& record) {
        const std::vector<AttackRecord> records{record};
        try {
            (void)compute_attack_metrics(records);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(reject(make_record("p", true, Outcome::Win, -1, false, std::nullopt, 0, 0.0)), "negative plies");
    require(reject(make_record("q", true, Outcome::Win, 1, false, std::nullopt, -1, 0.0)), "negative nodes");
    require(reject(make_record("t", true, Outcome::Win, 1, false, std::nullopt, 0, -0.5)), "negative time");
    require(reject(make_record("u", true, Outcome::Win, 1, false, std::nullopt, 0,
                               std::numeric_limits<double>::quiet_NaN())),
            "NaN time");

    bool rejected = false;
    try {
        (void)wilson_interval_95(3, 2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "successes above trials must be rejected");
}

/* {
  "責務": "同一局面の攻撃側と基準側の対応づけと、2x2 表の件数を手計算の値で検証する",
  "処理": ["4組の記録（両勝ち・攻撃側のみ勝ち・基準側のみ勝ち・両不勝）と unknown の1組を作り、件数と勝率を比べる", "件数の不一致と id の不一致が拒否されることを確かめる"],
  "引数": {},
  "戻り値": "なし（不一致なら runtime_error を送出する）",
  "副作用": "なし",
  "エラー": "期待値と違えば runtime_error",
  "補足": ["unknown の組は 2x2 表に入らず unknown_pairs に数えることを確かめる"]
} */
void test_paired_comparison_counts_discordant_pairs() {
    const std::vector<AttackRecord> attacker = {
        make_record("p1", true, Outcome::Win, 9, false, std::nullopt, 10, 1.0),
        make_record("p2", true, Outcome::Win, 11, false, std::nullopt, 10, 1.0),
        make_record("p3", true, Outcome::Loss, 0, false, std::nullopt, 10, 1.0),
        make_record("p4", false, Outcome::Draw, 0, false, std::nullopt, 10, 1.0),
        make_record("p5", false, Outcome::Unknown, 0, false, std::nullopt, 10, 1.0),
    };
    const std::vector<AttackRecord> baseline = {
        make_record("p1", true, Outcome::Win, 15, false, std::nullopt, 10, 1.0),
        make_record("p2", true, Outcome::Loss, 0, false, std::nullopt, 10, 1.0),
        make_record("p3", true, Outcome::Win, 20, false, std::nullopt, 10, 1.0),
        make_record("p4", false, Outcome::Loss, 0, false, std::nullopt, 10, 1.0),
        make_record("p5", false, Outcome::Win, 20, false, std::nullopt, 10, 1.0),
    };

    const auto result = kadoka::attack_metrics::compare_paired_outcomes(attacker, baseline);
    require(result.n_pairs == 5, "n_pairs must be 5");
    require(result.unknown_pairs == 1, "unknown pair must be counted separately");
    require(result.both_win == 1, "both_win must be 1");
    require(result.attacker_only_win == 1, "attacker_only_win must be 1");
    require(result.baseline_only_win == 1, "baseline_only_win must be 1");
    require(result.both_not_win == 1, "both_not_win must be 1");
    // known の組は 4 件、攻撃側の勝ちは 2 件、基準側の勝ちは 2 件
    require(result.attacker_win_rate.has_value() && near(*result.attacker_win_rate, 0.5), "attacker rate 0.5");
    require(result.baseline_win_rate.has_value() && near(*result.baseline_win_rate, 0.5), "baseline rate 0.5");

    bool size_rejected = false;
    try {
        (void)kadoka::attack_metrics::compare_paired_outcomes(std::span<const AttackRecord>(attacker).first(4),
                                                              baseline);
    } catch (const std::invalid_argument&) {
        size_rejected = true;
    }
    require(size_rejected, "different sizes must be rejected");

    std::vector<AttackRecord> reordered = baseline;
    std::swap(reordered[0], reordered[1]);
    bool id_rejected = false;
    try {
        (void)kadoka::attack_metrics::compare_paired_outcomes(attacker, reordered);
    } catch (const std::invalid_argument&) {
        id_rejected = true;
    }
    require(id_rejected, "mismatched ids must be rejected");

    // 空の組の列は勝率を持たない
    const auto empty = kadoka::attack_metrics::compare_paired_outcomes({}, {});
    require(empty.n_pairs == 0 && !empty.attacker_win_rate.has_value(), "empty pairs have no rate");
}

} // namespace

int main() {
    try {
        test_empty_records_have_no_rates();
        test_known_records_match_hand_calculation();
        test_wilson_interval_reference_values();
        test_no_known_win_gives_no_conversion_rate();
        test_invalid_inputs_are_rejected();
        test_paired_comparison_counts_discordant_pairs();
    } catch (const std::exception& error) {
        std::cerr << "attack_metrics_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "attack_metrics_test passed\n";
    return 0;
}
