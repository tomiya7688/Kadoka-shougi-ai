#include "kadoka/opponent_model/evaluation.hpp"

#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::opponent_model::CalibrationSample;
using kadoka::opponent_model::compute_calibration;
using kadoka::opponent_model::evaluate_trap_risk;
using kadoka::opponent_model::HeldOutSplit;
using kadoka::opponent_model::MatchupMatrix;
using kadoka::opponent_model::measure_exploit_gain;
using kadoka::opponent_model::model_fingerprint;
using kadoka::opponent_model::ModelConfig;
using kadoka::opponent_model::PairedGame;
using kadoka::opponent_model::split_held_out;
using kadoka::opponent_model::TrapResult;

/* {
  "責務": "回帰条件を評価し、失敗時は理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "Release でも検証を外さないために assert を使わない"
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "2つの実数が許容誤差内で等しいかを検証する",
  "処理": ["差の絶対値が tolerance 以下かを確認する"],
  "引数": {"actual": "実測値", "expected": "期待値", "tolerance": "許容誤差", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "許容誤差を超えると std::runtime_error",
  "補足": "浮動小数の比較に使う"
} */
void require_near(double actual, double expected, double tolerance, const std::string& message) {
    require(std::fabs(actual - expected) <= tolerance, message);
}

/* {
  "責務": "関数が std::invalid_argument を送出することを検証する",
  "処理": ["引数の関数を実行し、例外の種類を確認する"],
  "引数": {"action": "実行する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "処理を1回実行する",
  "エラー": "例外が無い、または別の例外なら std::runtime_error",
  "補足": "不正入力の拒否を確かめる"
} */
template <typename Action> void require_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

void test_calibration() {
    // 区間2つ: [0,0.5) は予測平均0.2・実測0.5、[0.5,1] は予測平均0.9・実測1.0
    const std::vector<CalibrationSample> samples = {{0.2, false}, {0.2, true}, {0.8, true}, {1.0, true}};
    const auto report = compute_calibration(samples, 2);
    require(report.sample_count == 4, "標本数は4であること");
    require(report.bins.size() == 2, "区間数は2であること");
    require(report.bins[0].count == 2 && report.bins[1].count == 2, "各区間の標本数は2であること");
    require_near(report.bins[0].observed_rate, 0.5, 1e-12, "区間0の実測割合は0.5");
    require_near(report.bins[1].mean_predicted, 0.9, 1e-12, "区間1の平均予測は0.9");
    require_near(report.expected_calibration_error, 0.2, 1e-12, "ECE は 0.5*0.3 + 0.5*0.1 = 0.2");
    require_near(report.max_calibration_error, 0.3, 1e-12, "最大誤差は0.3");

    const auto empty = compute_calibration({}, 5);
    require(empty.sample_count == 0, "空の標本は標本数0");
    require_near(empty.expected_calibration_error, 0.0, 1e-12, "空の標本の ECE は0");
    require_invalid([] { compute_calibration({{1.5, true}}, 2); }, "予測が1を超えると拒否すること");
    require_invalid([] { compute_calibration({}, 0); }, "区間数0は拒否すること");
}

void test_exploit_gain() {
    // 利得は +0.5, 0, +0.5, +0.5 で平均0.375、不偏分散0.0625、標準誤差は 0.125
    const std::vector<PairedGame> games = {{"a", 0.0, 0.5}, {"b", 0.5, 0.5}, {"a", 0.0, 0.5}, {"c", 0.5, 1.0}};
    const auto report = measure_exploit_gain(games);
    require(report.games == 4, "対局数は4");
    require_near(report.mean_gain, 0.375, 1e-12, "平均利得は0.375");
    require_near(report.standard_error, 0.125, 1e-12, "標準誤差は0.125");
    require_near(report.ci_low, 0.375 - 1.96 * 0.125, 1e-12, "信頼区間の下端");
    require_near(report.ci_high, 0.375 + 1.96 * 0.125, 1e-12, "信頼区間の上端");

    require_invalid([] { measure_exploit_gain({{"a", 0.0, 1.0}}); }, "1局では統計量を出さないこと");
    require_invalid([] { measure_exploit_gain({{"", 0.0, 1.0}, {"b", 0.0, 1.0}}); }, "相手IDが空は拒否");
    require_invalid([] { measure_exploit_gain({{"a", -0.1, 1.0}, {"b", 0.0, 1.0}}); }, "得点の範囲外は拒否");
}

void test_matchup_matrix() {
    MatchupMatrix matrix;
    require(!matrix.win_rate("A", "B").has_value(), "記録の無い組は未記録を返す");
    matrix.record("A", "B", 1.0);
    matrix.record("A", "B", 0.0);
    require_near(*matrix.win_rate("A", "B"), 0.5, 1e-12, "A対Bは平均0.5");
    require_near(*matrix.win_rate("B", "A"), 0.5, 1e-12, "B対Aは反対側の補完で0.5");
    matrix.record("B", "A", 1.0);
    // B対Aの記録は (1 + 0 + 1) / 3 = 2/3、A対Bは (1 + 0 + 0) / 3 = 1/3
    require_near(*matrix.win_rate("B", "A"), 2.0 / 3.0, 1e-12, "B対Aは2/3");
    require_near(*matrix.win_rate("A", "B"), 1.0 / 3.0, 1e-12, "A対Bは1/3");
    require_near(*matrix.win_rate("A", "B") + *matrix.win_rate("B", "A"), 1.0, 1e-12, "両者の和は1");
    matrix.record("A", "C", 0.5);
    const std::vector<std::string> expected = {"A", "B", "C"};
    require(matrix.opponent_ids() == expected, "相手IDは昇順で重複なし");
    require_invalid([&matrix] { matrix.record("A", "A", 0.5); }, "同一の相手どうしは拒否");
    require_invalid([&matrix] { matrix.record("A", "D", 1.5); }, "得点の範囲外は拒否");
}

void test_held_out_split() {
    const std::vector<std::string> ids = {"p0", "p1", "p2", "p3", "p4", "p5", "p6", "p7", "p8", "p9"};
    const HeldOutSplit first = split_held_out(ids, 3, 7);
    const HeldOutSplit second = split_held_out(ids, 3, 7);
    require(first.heldout.size() == 3 && first.train.size() == 7, "分割の大きさは3と7");
    require(first.heldout == second.heldout && first.train == second.train, "同じ種なら同じ分割");

    std::set<std::string> merged(first.train.begin(), first.train.end());
    for (const std::string& id : first.heldout) {
        require(merged.insert(id).second, "学習用と held-out は互いに素であること");
    }
    require(merged.size() == ids.size(), "分割の和は全IDであること");

    require_invalid([&ids] { split_held_out(ids, 0, 1); }, "held-out が0件は拒否");
    require_invalid([&ids] { split_held_out(ids, 10, 1); }, "held-out が総数以上は拒否");
    require_invalid([] { split_held_out({"a", "a", "b"}, 1, 1); }, "重複IDは拒否");
    require_invalid([] { split_held_out({"", "b"}, 1, 1); }, "空のIDは拒否");
}

void test_trap_risk() {
    const std::vector<TrapResult> results = {
        {true, 0.6, 0.4},  // 搾取で失敗し、差は -0.2
        {true, 0.5, 0.6},  // 搾取で成功
        {false, 0.5, 0.5}, // 搾取を選ばず
        {true, 0.7, 0.2},  // 搾取で失敗し、差は -0.5
    };
    const auto report = evaluate_trap_risk(results, 0.1);
    require(report.applied_count == 3, "搾取を選んだ局は3");
    require_near(report.trap_failure_rate, 2.0 / 3.0, 1e-12, "失敗率は2/3");
    require_near(report.worst_case_regression, -0.5, 1e-12, "最悪の回帰は -0.5");
    require(report.regression_count == 2, "閾値0.1を下回る局は2");

    const auto empty = evaluate_trap_risk({}, 0.1);
    require_near(empty.trap_failure_rate, 0.0, 1e-12, "空の入力の失敗率は0");
    require_near(empty.worst_case_regression, 0.0, 1e-12, "空の入力の回帰は0");
    require_invalid([] { evaluate_trap_risk({}, -1.0); }, "負の閾値は拒否");
}

void test_fingerprint() {
    const ModelConfig config;
    const std::uint64_t base = model_fingerprint(config, "v1");
    require(base == model_fingerprint(config, "v1"), "同じ設定と版なら同じ指紋");
    require(base != model_fingerprint(config, "v2"), "版が違えば指紋も違う");
    ModelConfig changed = config;
    changed.prior_strength = 21.0;
    require(base != model_fingerprint(changed, "v1"), "設定が違えば指紋も違う");
    require_invalid([&config] { model_fingerprint(config, ""); }, "空の版名は拒否");
}

} // namespace

int main() {
    try {
        test_calibration();
        test_exploit_gain();
        test_matchup_matrix();
        test_held_out_split();
        test_trap_risk();
        test_fingerprint();
    } catch (const std::exception& error) {
        std::cerr << "opponent_model_evaluation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "opponent_model_evaluation_test passed\n";
    return 0;
}
