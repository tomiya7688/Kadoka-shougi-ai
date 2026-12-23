#include "kadoka/confidence/calibration.hpp"

#include <cmath>
#include <stdexcept>

namespace {

/* {
  "責務": {"require_probability": "予測確率が有限かつ0以上1以下であることを検証する"},
  "処理": ["1: 有限性と範囲を確かめ、違反があれば例外を送出する"],
  "引数": {"predicted": "検査する予測確率"},
  "戻り値": {},
  "エラー": {"std::invalid_argument": "予測確率が無効な場合"}
} */
void require_probability(const double predicted) {
    if (!std::isfinite(predicted) || predicted < 0.0 || predicted > 1.0)
        throw std::invalid_argument("predicted must be finite and within [0, 1]");
}

/* {
  "責務": {"bin_index_of": "予測確率が入る等幅区間の添字を求める"},
  "処理": [
    "1: floor(predicted * bin_count) を求める",
    "2: 予測確率 1.0 が末尾の外に出ないよう、最後の区間に丸める"
  ],
  "引数": {
    "predicted": "0以上1以下の予測確率",
    "bin_count": "区間数（0より大きい）"
  },
  "戻り値": {"index": "0以上bin_count未満の区間添字"},
  "補足": ["予測確率の検証は呼び出し側で済ませる"]
} */
std::size_t bin_index_of(const double predicted, const std::size_t bin_count) {
    const auto index = static_cast<std::size_t>(predicted * static_cast<double>(bin_count));
    // 1.0 は添字 bin_count になるため、最後の区間へ入れる。
    return index < bin_count ? index : bin_count - 1;
}

} // namespace

namespace kadoka::confidence {

/* {
  "責務": {"fit_calibration": "予測確率と実際の結果の組から、区間ごとの実測の割合を求めて較正表を作る"},
  "処理": [
    "1: 区間数と最小件数を検証し、入力が空でないことを確かめる",
    "2: 各組の予測確率を検証し、区間ごとの件数と当たりの数と予測和を数える",
    "3: 件数0でない区間の予測平均と実測の割合を求め、min_bin_count 以上なら usable にする",
    "4: 件数で重み付けした |予測平均 - 実測割合| の和を期待誤差として求める"
  ],
  "引数": {
    "samples": "較正データ（予測確率と結果の組）",
    "options": "区間数と最小件数"
  },
  "戻り値": {"table": "区間ごとの実測の割合と期待誤差を含む較正表"},
  "エラー": {"std::invalid_argument": "samples が空、bin_count または min_bin_count が0、予測確率が無効な場合"}
} */
CalibrationTable fit_calibration(std::span<const CalibrationSample> samples, const CalibrationOptions& options) {
    if (samples.empty())
        throw std::invalid_argument("calibration samples must not be empty");
    if (options.bin_count == 0)
        throw std::invalid_argument("bin_count must be greater than 0");
    if (options.min_bin_count == 0)
        throw std::invalid_argument("min_bin_count must be greater than 0");

    CalibrationTable table;
    table.options = options;
    table.sample_count = samples.size();
    table.bins.resize(options.bin_count);

    // 区間ごとの件数・当たりの数・予測の和を、後で平均に直すために集計する。
    std::vector<std::size_t> hits(options.bin_count, 0);
    std::vector<double> predicted_sum(options.bin_count, 0.0);
    for (const auto& sample : samples) {
        require_probability(sample.predicted);
        const std::size_t index = bin_index_of(sample.predicted, options.bin_count);
        ++table.bins[index].count;
        if (sample.observed)
            ++hits[index];
        predicted_sum[index] += sample.predicted;
    }

    const double width = 1.0 / static_cast<double>(options.bin_count);
    double weighted_error = 0.0;
    for (std::size_t index = 0; index < options.bin_count; ++index) {
        CalibrationBin& bin = table.bins[index];
        bin.lower = static_cast<double>(index) * width;
        bin.upper = static_cast<double>(index + 1) * width;
        if (bin.count == 0)
            continue;
        const auto count = static_cast<double>(bin.count);
        bin.mean_predicted = predicted_sum[index] / count;
        bin.observed_rate = static_cast<double>(hits[index]) / count;
        // 件数が最小件数に届かない区間は、実測の割合が不安定なので補正に使わない。
        bin.usable = bin.count >= options.min_bin_count;
        weighted_error += count * std::abs(bin.mean_predicted - bin.observed_rate);
    }
    table.expected_calibration_error = weighted_error / static_cast<double>(samples.size());
    return table;
}

/* {
  "責務": {"calibrate_confidence": "較正表を使って予測確率を実測の割合へ補正する"},
  "処理": [
    "1: 較正表の区間が空でなく、予測確率が有効であることを検証する",
    "2: 予測確率が入る区間を求める",
    "3: 区間が usable なら実測の割合を返し、使えなければ予測確率をそのまま返す"
  ],
  "引数": {
    "table": "fit_calibration が作った較正表",
    "predicted": "補正前の予測確率（0以上1以下）"
  },
  "戻り値": {"calibrated": "補正後の確率（0以上1以下）"},
  "エラー": {"std::invalid_argument": "区間が空、または予測確率が無効な場合"}
} */
double calibrate_confidence(const CalibrationTable& table, const double predicted) {
    if (table.bins.empty())
        throw std::invalid_argument("calibration table must have bins");
    require_probability(predicted);
    const CalibrationBin& bin = table.bins[bin_index_of(predicted, table.bins.size())];
    // 件数不足の区間は、信用できない実測の割合を使わず予測値をそのまま返す。
    return bin.usable ? bin.observed_rate : predicted;
}

} // namespace kadoka::confidence
