#include "kadoka/confidence/confidence_calibration.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::confidence::CalibrationModel;
using kadoka::confidence::CalibrationSample;
using kadoka::confidence::ConformalDecision;
using kadoka::confidence::ConformalThreshold;

/* {
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "処理": ["条件を検証し、失敗時は理由を例外で通知する"],
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": [],
  "エラー": { "std::runtime_error": "条件がfalseの場合" }
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "near": "2つの浮動小数点値が許容誤差以内に一致することを検証する" },
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": { "actual": "実際の値", "expected": "期待値", "message": "失敗理由" },
  "戻り値": [],
  "エラー": { "std::runtime_error": "差が1e-9を超える場合" }
} */
void near(const double actual, const double expected, const char* message) {
    check(std::fabs(actual - expected) < 1e-9, message);
}

/* {
  "責務": { "expect_invalid_argument": "関数が std::invalid_argument を送出することを検証する" },
  "処理": ["関数を呼び、invalid_argumentなら成功として戻る", "送出されなければ失敗させる"],
  "引数": { "action": "検証する呼び出し" },
  "戻り値": [],
  "エラー": { "std::runtime_error": "invalid_argumentが送出されなかった場合" }
} */
template <typename Action> void expect_invalid_argument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

/* {
  "責務": { "make_sample": "検証用の実測結果を1件作る" },
  "処理": ["各フィールドへ値を入れて返す"],
  "引数": {
    "game": "ゲーム名",
    "confidence": "AIのconfidence",
    "correct": "正解かどうか",
    "strength": "強さの実測値"
  },
  "戻り値": { "sample": "作成した実測結果" }
} */
CalibrationSample make_sample(const std::string& game, const double confidence, const bool correct,
                              const double strength) {
    CalibrationSample sample;
    sample.game = game;
    sample.confidence = confidence;
    sample.correct = correct;
    sample.strength = strength;
    return sample;
}

/* {
  "責務": { "calibration_samples": "手計算できる5件の実測結果を返す" },
  "処理": ["confidenceが低い2件は不正解、高い3件のうち2件は正解にする"],
  "引数": [],
  "戻り値": { "samples": "5件の実測結果" }
} */
std::vector<CalibrationSample> calibration_samples() {
    return {
        make_sample("shogi", 0.2, false, 0.0), make_sample("shogi", 0.4, false, 0.0),
        make_sample("shogi", 0.6, true, 1.0),  make_sample("shogi", 0.8, true, 1.0),
        make_sample("shogi", 1.0, false, 0.0),
    };
}

} /* namespace */

/* {
  "責務": { "main": "校正誤差、校正対応表、分割conformal、ゲーム別の回答率を検査する" },
  "処理": [
    "手計算のECEとBrier scoreを確認する",
    "区間の正解率を件数で補正した値を確認する",
    "分位点と予測集合による採用・却下・保留を確認する",
    "ゲーム別・閾値別の回答率、正解率、強さを確認する",
    "不正な入力が拒否されることを確認する"
  ],
  "引数": [],
  "戻り値": { "exit_code": "全検査が通れば0" }
} */
int main() {
    const auto samples = calibration_samples();

    /* 区間0は正解率0・平均0.3、区間1は正解率2/3・平均0.8。ECEは 2/5*0.3 + 3/5*2/15 = 0.2 */
    const auto report = kadoka::confidence::measure_calibration(samples, 2);
    check(report.sample_count == 5, "sample_count should be 5");
    near(report.accuracy, 0.4, "accuracy should be 0.4");
    near(report.expected_calibration_error, 0.2, "ECE should be 0.2");
    /* Brier = (0.04 + 0.16 + 0.16 + 0.04 + 1.0) / 5 */
    near(report.brier_score, 0.28, "Brier score should be 0.28");
    check(report.bins.size() == 2, "bin count should be 2");
    check(report.bins[0].count == 2, "bin 0 should hold 2 samples");
    near(*report.bins[0].observed_accuracy, 0.0, "bin 0 accuracy should be 0");
    near(*report.bins[0].mean_confidence, 0.3, "bin 0 mean confidence should be 0.3");
    check(report.bins[1].count == 3, "bin 1 should hold 3 samples");
    near(*report.bins[1].observed_accuracy, 2.0 / 3.0, "bin 1 accuracy should be 2/3");

    /* 件数0の区間は平均と正解率を空にする */
    const auto sparse = kadoka::confidence::measure_calibration({make_sample("shogi", 0.1, true, 1.0)}, 4);
    check(sparse.bins[1].count == 0 && !sparse.bins[1].observed_accuracy.has_value(),
          "empty bin should not report accuracy");

    /* 校正対応表は区間の正解率を全体の正解率(0.4)へ1件分寄せる */
    const CalibrationModel model = kadoka::confidence::fit_calibration(samples, 2);
    check(model.sample_count == 5, "model sample_count should be 5");
    near(model.prior_accuracy, 0.4, "prior accuracy should be 0.4");
    near(model.bin_accuracy[0], 0.4 / 3.0, "bin 0 calibrated accuracy should be 0.4/3");
    near(model.bin_accuracy[1], 0.6, "bin 1 calibrated accuracy should be 0.6");
    near(kadoka::confidence::calibrate(model, 0.3), 0.4 / 3.0, "calibrate(0.3) should use bin 0");
    near(kadoka::confidence::calibrate(model, 1.0), 0.6, "calibrate(1.0) should use the last bin");

    /* 非適合度は 0.1333, 0.1333, 0.4, 0.4, 0.6。alpha=0.4 の番号は ceil(6 * 0.6) = 4 番目の 0.4 */
    const auto threshold = kadoka::confidence::fit_conformal(model, samples, 0.4);
    check(threshold.calibration_count == 5, "calibration_count should be 5");
    near(threshold.quantile, 0.4, "quantile should be the 4th nonconformity score");
    /* 較正データに対しては有限標本補正により被覆率が1 - alpha以上になる */
    const double coverage = kadoka::confidence::measure_conformal_coverage(model, threshold, samples);
    check(coverage >= 0.6, "coverage should reach 1 - alpha");
    near(coverage, 0.8, "coverage on the calibration set should be 4/5");

    check(kadoka::confidence::decide_conformal(model, threshold, 0.2) == ConformalDecision::reject,
          "low confidence should be rejected");
    check(kadoka::confidence::decide_conformal(model, threshold, 0.9) == ConformalDecision::accept,
          "high confidence should be accepted");
    /* 分位点が0.6のとき、正解も不正解も集合に入るため保留になる */
    const ConformalThreshold wide{0.2, 0.6, 5};
    check(kadoka::confidence::decide_conformal(model, wide, 0.9) == ConformalDecision::abstain,
          "ambiguous set should abstain");
    /* 分位点が1のとき、集合は常に両方を含むため保留になる */
    const ConformalThreshold full = kadoka::confidence::fit_conformal(model, samples, 0.01);
    near(full.quantile, 1.0, "rank beyond the sample count should give quantile 1");

    /* 同じ入力から同じ結果を返すことを確認する */
    const auto repeated = kadoka::confidence::fit_conformal(model, samples, 0.4);
    check(repeated.quantile == threshold.quantile, "conformal fit should be deterministic");

    /* ゲーム名の順に並び、閾値は引数の順に並ぶ */
    auto all = samples;
    all.push_back(make_sample("gomoku", 0.9, true, 1.0));
    all.push_back(make_sample("gomoku", 0.3, false, 0.0));
    const auto points = kadoka::confidence::tradeoff_by_game(all, {0.0, 0.5, 1.0});
    check(points.size() == 6, "two games with three thresholds should give six points");
    check(points[0].game == "gomoku" && points[3].game == "shogi", "points should be ordered by game");
    near(points[0].coverage, 1.0, "gomoku coverage at 0 should be 1");
    near(*points[0].accuracy, 0.5, "gomoku accuracy at 0 should be 0.5");
    near(points[1].coverage, 0.5, "gomoku coverage at 0.5 should be 0.5");
    near(*points[1].accuracy, 1.0, "gomoku accuracy at 0.5 should be 1");
    check(points[2].answered_count == 0 && !points[2].accuracy.has_value() && !points[2].mean_strength.has_value(),
          "no answers should leave accuracy and strength empty");
    near(points[4].coverage, 0.6, "shogi coverage at 0.5 should be 0.6");
    near(*points[4].accuracy, 2.0 / 3.0, "shogi accuracy at 0.5 should be 2/3");
    near(*points[4].mean_strength, 2.0 / 3.0, "shogi strength at 0.5 should be 2/3");
    near(*points[3].mean_strength, 0.4, "shogi strength at 0 should be 0.4");

    /* ゲーム別の被覆率は、ゲーム名の順に並び、件数の合計が全体の被覆率と一致する */
    const auto by_game = kadoka::confidence::measure_conformal_coverage_by_game(model, threshold, all);
    check(by_game.size() == 2 && by_game[0].game == "gomoku" && by_game[1].game == "shogi",
          "coverage should be ordered by game");
    check(by_game[0].total_count == 2 && by_game[1].total_count == 5, "per-game counts should be 2 and 5");
    const double overall = kadoka::confidence::measure_conformal_coverage(model, threshold, all);
    const auto covered_total = by_game[0].covered_count + by_game[1].covered_count;
    check(std::llround(overall * 7.0) == static_cast<long long>(covered_total),
          "per-game covered counts should sum to the overall coverage");
    /* shogi の5件は較正データと同じなので、被覆率は全体と同じ4/5になる */
    near(by_game[1].coverage, 0.8, "shogi coverage on the calibration set should be 4/5");

    /* 不正な入力は拒否する */
    expect_invalid_argument([] { kadoka::confidence::measure_calibration({}, 2); });
    expect_invalid_argument(
        [&model, &threshold] { kadoka::confidence::measure_conformal_coverage_by_game(model, threshold, {}); });
    expect_invalid_argument([&samples] { kadoka::confidence::measure_calibration(samples, 0); });
    expect_invalid_argument([] {
        kadoka::confidence::measure_calibration(
            {make_sample("shogi", std::numeric_limits<double>::quiet_NaN(), true, 1.0)}, 2);
    });
    expect_invalid_argument([&samples] { kadoka::confidence::fit_conformal(CalibrationModel{}, samples, 0.4); });
    expect_invalid_argument([&samples, &model] { kadoka::confidence::fit_conformal(model, samples, 1.0); });
    expect_invalid_argument([&model] { kadoka::confidence::calibrate(model, 1.5); });
    expect_invalid_argument([] { kadoka::confidence::calibrate(CalibrationModel{}, 0.5); });
    expect_invalid_argument([&samples] { kadoka::confidence::tradeoff_by_game(samples, {}); });
    expect_invalid_argument([&samples] { kadoka::confidence::tradeoff_by_game(samples, {1.2}); });
    expect_invalid_argument([] { kadoka::confidence::measure_calibration({make_sample("shogi", 0.5, true, 1.5)}, 2); });
    return 0;
}
