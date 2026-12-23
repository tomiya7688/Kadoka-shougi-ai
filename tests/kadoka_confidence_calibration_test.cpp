#include "kadoka/confidence/calibration.hpp"
#include "kadoka/confidence/confidence_scorer.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

/* {
  "責務": {"check": "条件がfalseならテストを失敗させる"},
  "処理": ["1: 失敗理由を例外で通知する"],
  "引数": {"condition": "検証条件", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"std::runtime_error": "条件がfalseの場合"}
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"near": "2つの実数が許容誤差内で一致することを検証する"},
  "処理": ["1: 差の絶対値が1e-9以下か確かめ、違えば例外を送出する"],
  "引数": {"actual": "実測値", "expected": "期待値", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"std::runtime_error": "差が許容誤差を超える場合"}
} */
void near(const double actual, const double expected, const char* message) {
    check(std::abs(actual - expected) <= 1e-9, message);
}

/* {
  "責務": {"expect_throw_invalid": "関数がstd::invalid_argumentを送出することを検証する"},
  "処理": ["1: 関数を呼び、invalid_argumentが出なければ失敗させる"],
  "引数": {"action": "検証する処理", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"std::runtime_error": "例外が出ない、または別の型の例外の場合"}
} */
template <typename Action> void expect_throw_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {"test_bins_and_rates": "区間への振り分けと、区間ごとの実測の割合と平均を検証する"},
  "処理": [
    "1: 0.55の予測を40件（当たり30件）、0.95の予測を40件（当たり20件）与える",
    "2: 区間の件数・実測割合・予測平均・使用可否を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "期待と異なる場合"}
} */
void test_bins_and_rates() {
    std::vector<kadoka::confidence::CalibrationSample> samples;
    for (int i = 0; i < 40; ++i)
        samples.push_back({0.55, i < 30});
    for (int i = 0; i < 40; ++i)
        samples.push_back({0.95, i < 20});

    const auto table = kadoka::confidence::fit_calibration(samples);
    check(table.bins.size() == 10, "default bin_count must be 10");
    check(table.sample_count == 80, "sample_count must be 80");
    const auto& middle = table.bins[5];
    check(middle.count == 40, "0.55 must fall in bin 5");
    near(middle.observed_rate, 0.75, "observed rate of bin 5");
    near(middle.mean_predicted, 0.55, "mean predicted of bin 5");
    check(middle.usable, "bin 5 has 40 samples and must be usable");
    const auto& last = table.bins[9];
    check(last.count == 40, "0.95 must fall in bin 9");
    near(last.observed_rate, 0.5, "observed rate of bin 9");
    check(table.bins[0].count == 0 && !table.bins[0].usable, "empty bin must not be usable");
}

/* {
  "責務": {"test_expected_error": "件数で重み付けした期待誤差を検証する"},
  "処理": [
    "1: 0.95の予測を2件（1件当たり）与え、区間の期待誤差を求める",
    "2: 期待誤差が |0.95 - 0.5| と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "期待と異なる場合"}
} */
void test_expected_error() {
    const std::vector<kadoka::confidence::CalibrationSample> samples{{0.95, true}, {0.95, false}};
    const auto table = kadoka::confidence::fit_calibration(samples, {10, 1});
    near(table.expected_calibration_error, 0.45, "expected calibration error");
}

/* {
  "責務": {"test_minimum_count": "最小件数未満の区間は補正せず、最小件数以上の区間は実測の割合で補正することを検証する"},
  "処理": [
    "1: 最小件数3で、0.25の予測を2件（未満）、0.85の予測を3件（以上）与える",
    "2: 未満の区間は予測値を返し、以上の区間は実測の割合を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "期待と異なる場合"}
} */
void test_minimum_count() {
    const std::vector<kadoka::confidence::CalibrationSample> samples{
        {0.25, true}, {0.25, true}, {0.85, true}, {0.85, false}, {0.85, false}};
    const auto table = kadoka::confidence::fit_calibration(samples, {10, 3});
    check(!table.bins[2].usable, "2 samples must be below min_bin_count 3");
    near(kadoka::confidence::calibrate_confidence(table, 0.27), 0.27, "unusable bin must return the predicted value");
    check(table.bins[8].usable, "3 samples must reach min_bin_count 3");
    near(kadoka::confidence::calibrate_confidence(table, 0.85), 1.0 / 3.0, "usable bin must return the observed rate");
}

/* {
  "責務": {"test_boundaries": "予測確率0と1の区間振り分けと、補正の境界値を検証する"},
  "処理": [
    "1: 予測確率0は先頭区間、1.0は末尾区間に入ることを確かめる",
    "2: 末尾区間が使える場合に1.0の補正値が実測の割合になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "期待と異なる場合"}
} */
void test_boundaries() {
    const std::vector<kadoka::confidence::CalibrationSample> samples{{0.0, false}, {1.0, true}, {1.0, true}};
    const auto table = kadoka::confidence::fit_calibration(samples, {10, 1});
    check(table.bins[0].count == 1, "0.0 must fall in the first bin");
    check(table.bins[9].count == 2, "1.0 must fall in the last bin");
    near(kadoka::confidence::calibrate_confidence(table, 1.0), 1.0, "1.0 must calibrate to the observed rate");
}

/* {
  "責務": {"test_invalid_inputs": "不正な入力を invalid_argument で拒否することを検証する"},
  "処理": [
    "1: 空の較正データ、区間数0、最小件数0を拒否する",
    "2: 予測確率のNaN、1超、負の値を拒否する",
    "3: 区間が空の較正表と、無効な予測確率での補正を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "不正入力が受理された場合"}
} */
void test_invalid_inputs() {
    const std::vector<kadoka::confidence::CalibrationSample> empty;
    expect_throw_invalid([&] { (void)kadoka::confidence::fit_calibration(empty); }, "empty samples must be rejected");
    const std::vector<kadoka::confidence::CalibrationSample> one{{0.5, true}};
    expect_throw_invalid([&] { (void)kadoka::confidence::fit_calibration(one, {0, 1}); },
                         "bin_count 0 must be rejected");
    expect_throw_invalid([&] { (void)kadoka::confidence::fit_calibration(one, {10, 0}); },
                         "min_bin_count 0 must be rejected");
    const std::vector<double> invalid{std::numeric_limits<double>::quiet_NaN(), 1.2, -0.1};
    for (const double value : invalid) {
        const std::vector<kadoka::confidence::CalibrationSample> bad{{value, true}};
        expect_throw_invalid([&] { (void)kadoka::confidence::fit_calibration(bad); },
                             "invalid predicted must be rejected");
    }
    const kadoka::confidence::CalibrationTable none;
    expect_throw_invalid([&] { (void)kadoka::confidence::calibrate_confidence(none, 0.5); },
                         "empty table must be rejected");
    const auto table = kadoka::confidence::fit_calibration(one, {10, 1});
    expect_throw_invalid([&] { (void)kadoka::confidence::calibrate_confidence(table, 1.5); },
                         "invalid predicted must be rejected");
}

/* {
  "責務": {"test_with_default_scorer": "既存のDefaultConfidenceScorerの出力を較正の入力に使えることを検証する"},
  "処理": [
    "1: 探索深さを変えた根拠からDefaultConfidenceScorerで信頼度を求める",
    "2: その信頼度を予測確率として較正表を作り、補正値が0以上1以下になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "期待と異なる場合"}
} */
void test_with_default_scorer() {
    const kadoka::confidence::DefaultConfidenceScorer scorer;
    std::vector<kadoka::confidence::CalibrationSample> samples;
    for (std::uint32_t depth = 1; depth <= 60; ++depth) {
        kadoka::confidence::ConfidenceInputs inputs;
        inputs.search_depth = depth;
        const double predicted = scorer.score(inputs).confidence;
        samples.push_back({predicted, depth % 2 == 0});
    }
    const auto table = kadoka::confidence::fit_calibration(samples);
    const double calibrated = kadoka::confidence::calibrate_confidence(table, samples.front().predicted);
    check(calibrated >= 0.0 && calibrated <= 1.0, "calibrated value must be within [0, 1]");
}

} // namespace

/* {
  "責務": {"main": "区間の実測割合・期待誤差・最小件数・境界・不正入力・既存scorerとの接続を検証する"},
  "処理": [
    "1: 各検証関数を順に呼ぶ",
    "2: いずれかが失敗すれば1を返す"
  ],
  "引数": {},
  "戻り値": {"exit_code": "全検証が通れば0"},
  "エラー": {"std::exception": "検証に失敗した場合は捕捉して1を返す"}
} */
int main() {
    try {
        test_bins_and_rates();
        test_expected_error();
        test_minimum_count();
        test_boundaries();
        test_invalid_inputs();
        test_with_default_scorer();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
