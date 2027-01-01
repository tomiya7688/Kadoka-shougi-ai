#include "kadoka/confidence/confidence_calibration.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::confidence {

namespace {

/* 件数の少ない区間を全体の正解率へ寄せる擬似件数。1件分の全体正解率を加える */
constexpr double kPriorWeight = 1.0;

/* ceil((n + 1)(1 - alpha)) の浮動小数点誤差を吸収する許容。番号が1つ増えないようにする */
constexpr double kQuantileEpsilon = 1e-12;

/* {
  "責務": { "require_unit": "値が有限で0から1の範囲にあることを検証する" },
  "処理": ["有限性を検証する", "0以上1以下かを検証する"],
  "引数": { "value": "検査する値", "name": "エラーへ含める入力名" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "値が有限でない、または0から1の外にある場合" }
} */
void require_unit(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
}

/* {
  "責務": { "require_samples": "実測結果の一覧が使えることを検証する" },
  "処理": ["件数が0でないことを検証する", "各予測のconfidenceと強さを検証する"],
  "引数": { "samples": "検証する実測結果の一覧" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "件数が0、または値が無効な場合" }
} */
void require_samples(const std::vector<CalibrationSample>& samples) {
    if (samples.empty())
        throw std::invalid_argument("samples must not be empty");
    for (const CalibrationSample& sample : samples) {
        require_unit(sample.confidence, "confidence");
        require_unit(sample.strength, "strength");
    }
}

/* {
  "責務": { "require_bin_count": "区間数が1以上であることを検証する" },
  "処理": ["区間数が0でないことを検証する"],
  "引数": { "bin_count": "検証する区間数" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "区間数が0の場合" }
} */
void require_bin_count(const std::size_t bin_count) {
    if (bin_count == 0)
        throw std::invalid_argument("bin_count must be at least 1");
}

/* {
  "責務": { "bin_index": "confidenceが属する等幅の区間番号を求める" },
  "処理": ["confidenceに区間数を掛けて切り捨てる", "1.0の場合は最後の区間へ入れる"],
  "引数": {
    "confidence": "0から1の値",
    "bin_count": "区間数（1以上）"
  },
  "戻り値": { "index": "区間番号（0からbin_count - 1）" }
} */
std::size_t bin_index(const double confidence, const std::size_t bin_count) {
    const auto raw = static_cast<std::size_t>(std::floor(confidence * static_cast<double>(bin_count)));
    return std::min(raw, bin_count - 1);
}

/* {
  "責務": { "nonconformity": "予測の校正後の正解率と結果の差を非適合度として求める" },
  "処理": ["校正後の正解率を求める", "結果を0か1にして差の絶対値を返す"],
  "引数": {
    "model": "confidenceを校正する対応表",
    "sample": "評価する実測結果"
  },
  "戻り値": { "score": "非適合度（0から1）" }
} */
double nonconformity(const CalibrationModel& model, const CalibrationSample& sample) {
    const double probability = calibrate(model, sample.confidence);
    const double outcome = sample.correct ? 1.0 : 0.0;
    return std::fabs(outcome - probability);
}

} /* namespace */

/* {
  "責務": { "measure_calibration": "実測結果に対してconfidenceの誤差を区間ごとに測る" },
  "処理": [
    "入力を検証する",
    "confidenceを等幅の区間へ振り分ける",
    "区間ごとの平均confidenceと正解率を求める",
    "区間の差を件数で重み付けして期待誤差を求める",
    "Brier scoreと全体の正解率を求める"
  ],
  "引数": {
    "samples": "実測結果の一覧（空は不可）",
    "bin_count": "confidenceを分ける区間の数（1以上）"
  },
  "戻り値": { "report": "区間ごとと全体の校正誤差" },
  "エラー": { "std::invalid_argument": "件数0、bin_count 0、confidenceや強さが有限でないか0から1の外にある場合" }
} */
CalibrationReport measure_calibration(const std::vector<CalibrationSample>& samples, const std::size_t bin_count) {
    require_samples(samples);
    require_bin_count(bin_count);

    std::vector<std::size_t> counts(bin_count, 0);
    std::vector<double> confidence_sums(bin_count, 0.0);
    std::vector<std::size_t> correct_counts(bin_count, 0);
    std::size_t correct_total = 0;
    double brier_sum = 0.0;

    /* 区間ごとの件数・合計を数え、全体の正解数とBrierの和も同時に求める */
    for (const CalibrationSample& sample : samples) {
        const std::size_t index = bin_index(sample.confidence, bin_count);
        const double outcome = sample.correct ? 1.0 : 0.0;
        counts[index] += 1;
        confidence_sums[index] += sample.confidence;
        if (sample.correct) {
            correct_counts[index] += 1;
            correct_total += 1;
        }
        brier_sum += (sample.confidence - outcome) * (sample.confidence - outcome);
    }

    CalibrationReport report;
    report.sample_count = samples.size();
    report.accuracy = static_cast<double>(correct_total) / static_cast<double>(samples.size());
    report.brier_score = brier_sum / static_cast<double>(samples.size());

    double calibration_error = 0.0;
    for (std::size_t index = 0; index < bin_count; ++index) {
        CalibrationBin bin;
        bin.lower = static_cast<double>(index) / static_cast<double>(bin_count);
        bin.upper = static_cast<double>(index + 1) / static_cast<double>(bin_count);
        bin.count = counts[index];
        /* 件数0の区間は平均と正解率を定義しないため、空のまま残す */
        if (counts[index] > 0) {
            const double mean_confidence = confidence_sums[index] / static_cast<double>(counts[index]);
            const double observed = static_cast<double>(correct_counts[index]) / static_cast<double>(counts[index]);
            bin.mean_confidence = mean_confidence;
            bin.observed_accuracy = observed;
            const double weight = static_cast<double>(counts[index]) / static_cast<double>(samples.size());
            calibration_error += weight * std::fabs(observed - mean_confidence);
        }
        report.bins.push_back(bin);
    }
    report.expected_calibration_error = calibration_error;
    return report;
}

/* {
  "責務": { "fit_calibration": "過去の実測結果から、区間ごとの校正後の正解率を学習する" },
  "処理": [
    "入力を検証し、全体の正解率を求める",
    "区間ごとに正解数と件数を数える",
    "件数の少ない区間は全体の正解率を1件分の擬似件数として加えて平均する"
  ],
  "引数": {
    "samples": "較正に使う実測結果の一覧（空は不可）",
    "bin_count": "confidenceを分ける区間の数（1以上）"
  },
  "戻り値": { "model": "区間ごとの校正後の正解率の対応表" },
  "エラー": { "std::invalid_argument": "件数0、bin_count 0、または値が無効な場合" }
} */
CalibrationModel fit_calibration(const std::vector<CalibrationSample>& samples, const std::size_t bin_count) {
    require_samples(samples);
    require_bin_count(bin_count);

    std::vector<std::size_t> counts(bin_count, 0);
    std::vector<std::size_t> correct_counts(bin_count, 0);
    std::size_t correct_total = 0;
    for (const CalibrationSample& sample : samples) {
        const std::size_t index = bin_index(sample.confidence, bin_count);
        counts[index] += 1;
        if (sample.correct) {
            correct_counts[index] += 1;
            correct_total += 1;
        }
    }

    CalibrationModel model;
    model.sample_count = samples.size();
    model.prior_accuracy = static_cast<double>(correct_total) / static_cast<double>(samples.size());
    model.bin_accuracy.reserve(bin_count);
    for (std::size_t index = 0; index < bin_count; ++index) {
        /* 件数が0の区間は全体の正解率に一致し、件数が少ない区間は全体の値へ寄る */
        const double numerator = static_cast<double>(correct_counts[index]) + kPriorWeight * model.prior_accuracy;
        const double denominator = static_cast<double>(counts[index]) + kPriorWeight;
        model.bin_accuracy.push_back(numerator / denominator);
    }
    return model;
}

/* {
  "責務": { "calibrate": "confidenceを学習済みの対応表で実測正解率へ写す" },
  "処理": ["confidenceの有限性と範囲を検証する", "所属する区間の校正後の正解率を返す"],
  "引数": {
    "model": "学習済みの対応表（空は不可）",
    "confidence": "AIのconfidence（0から1）"
  },
  "戻り値": { "probability": "校正後の正解率（0から1）" },
  "エラー": { "std::invalid_argument": "対応表が空、またはconfidenceが無効な場合" }
} */
double calibrate(const CalibrationModel& model, const double confidence) {
    require_unit(confidence, "confidence");
    if (model.bin_accuracy.empty())
        throw std::invalid_argument("calibration model must not be empty");
    return model.bin_accuracy[bin_index(confidence, model.bin_accuracy.size())];
}

/* {
  "責務": { "fit_conformal": "較正データの非適合度から、許容誤り率に対応する分位点を求める" },
  "処理": [
    "alphaと入力を検証する",
    "各予測の校正後の正解率と結果の差を非適合度スコアとして求める",
    "スコアを昇順に並べ、ceil((n + 1)(1 - alpha))番目の値を分位点とする",
    "その番号が件数を超える時は分位点を1にする"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "samples": "較正データ（空は不可）",
    "alpha": "許容する誤り率（0より大きく1未満）"
  },
  "戻り値": { "threshold": "分位点と許容誤り率" },
  "エラー": { "std::invalid_argument": "alphaが範囲外、件数0、または値が無効な場合" },
  "補足": [
    "較正データと評価データが交換可能であることを前提とする分割conformal predictionの有限標本補正を使う",
    "ceilの計算には1e-12の許容を入れ、浮動小数点の誤差で番号が1つ増えないようにする"
  ]
} */
ConformalThreshold fit_conformal(const CalibrationModel& model, const std::vector<CalibrationSample>& samples,
                                 const double alpha) {
    if (!std::isfinite(alpha) || alpha <= 0.0 || alpha >= 1.0)
        throw std::invalid_argument("alpha must be finite and within (0, 1)");
    require_samples(samples);

    std::vector<double> scores;
    scores.reserve(samples.size());
    for (const CalibrationSample& sample : samples)
        scores.push_back(nonconformity(model, sample));
    std::sort(scores.begin(), scores.end());

    const std::size_t n = scores.size();
    /* 有限標本補正の番号。(n + 1)(1 - alpha) を切り上げる */
    const double exact_rank = static_cast<double>(n + 1) * (1.0 - alpha);
    auto rank = static_cast<std::size_t>(std::ceil(exact_rank - kQuantileEpsilon));
    rank = std::max<std::size_t>(rank, 1);

    ConformalThreshold threshold;
    threshold.alpha = alpha;
    threshold.calibration_count = n;
    /* 番号が件数を超える時は、集合が両方の結果を含む最も安全な値1を使う */
    threshold.quantile = rank > n ? 1.0 : scores[rank - 1];
    return threshold;
}

/* {
  "責務": { "decide_conformal": "confidenceの予測集合から採用・保留・却下を決める" },
  "処理": [
    "校正後の正解率を求める",
    "非適合度が分位点以下となる結果（0と1）を集める",
    "集合が正解だけならaccept、不正解だけならreject、それ以外はabstainを返す"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "threshold": "fit_conformalで得た分位点",
    "confidence": "AIのconfidence（0から1）"
  },
  "戻り値": { "decision": "採用・保留・却下の判定" },
  "エラー": { "std::invalid_argument": "対応表が空、またはconfidenceが無効な場合" }
} */
ConformalDecision decide_conformal(const CalibrationModel& model, const ConformalThreshold& threshold,
                                   const double confidence) {
    const double probability = calibrate(model, confidence);
    /* 結果が正解（1）と不正解（0）それぞれについて、予測集合に含まれるかを判定する */
    const bool correct_in_set = std::fabs(1.0 - probability) <= threshold.quantile;
    const bool wrong_in_set = std::fabs(0.0 - probability) <= threshold.quantile;
    if (correct_in_set && !wrong_in_set)
        return ConformalDecision::accept;
    if (wrong_in_set && !correct_in_set)
        return ConformalDecision::reject;
    return ConformalDecision::abstain;
}

/* {
  "責務": { "measure_conformal_coverage": "予測集合が実測結果を含んだ割合を測る" },
  "処理": [
    "入力を検証する",
    "各予測の非適合度が分位点以下なら、その結果は予測集合に含まれると数える",
    "含まれた割合を返す"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "threshold": "fit_conformalで得た分位点",
    "samples": "評価に使う実測結果（較正と別のデータが望ましい。空は不可）"
  },
  "戻り値": { "coverage": "予測集合が正解を含んだ割合（0から1）" },
  "エラー": { "std::invalid_argument": "件数0、対応表が空、または値が無効な場合" }
} */
double measure_conformal_coverage(const CalibrationModel& model, const ConformalThreshold& threshold,
                                  const std::vector<CalibrationSample>& samples) {
    require_samples(samples);
    std::size_t covered = 0;
    for (const CalibrationSample& sample : samples) {
        if (nonconformity(model, sample) <= threshold.quantile)
            covered += 1;
    }
    return static_cast<double>(covered) / static_cast<double>(samples.size());
}

/* {
  "責務": { "measure_conformal_coverage_by_game": "予測集合が実測結果を含んだ割合を、ゲームごとに測る" },
  "処理": [
    "入力を検証する",
    "ゲーム名の順に予測を分ける",
    "各予測の非適合度が分位点以下なら、そのゲームの被覆件数として数える",
    "ゲームごとの被覆件数と割合を返す"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "threshold": "fit_conformalで得た分位点",
    "samples": "評価に使う実測結果（空は不可）"
  },
  "戻り値": { "coverages": "ゲーム名の順に並んだ被覆率の一覧" },
  "エラー": { "std::invalid_argument": "件数0、または値が無効な場合" }
} */
std::vector<ConformalGameCoverage> measure_conformal_coverage_by_game(const CalibrationModel& model,
                                                                      const ConformalThreshold& threshold,
                                                                      const std::vector<CalibrationSample>& samples) {
    require_samples(samples);

    /* std::mapでゲーム名の順に並べ、各ゲームの件数と被覆件数を数える */
    std::map<std::string, ConformalGameCoverage> by_game;
    for (const CalibrationSample& sample : samples) {
        ConformalGameCoverage& entry = by_game[sample.game];
        entry.game = sample.game;
        entry.total_count += 1;
        if (nonconformity(model, sample) <= threshold.quantile)
            entry.covered_count += 1;
    }

    std::vector<ConformalGameCoverage> coverages;
    coverages.reserve(by_game.size());
    for (auto& item : by_game) {
        item.second.coverage =
            static_cast<double>(item.second.covered_count) / static_cast<double>(item.second.total_count);
        coverages.push_back(item.second);
    }
    return coverages;
}

/* {
  "責務": { "tradeoff_by_game": "ゲームごと・閾値ごとに回答率、正解率、強さの関係を測る" },
  "処理": [
    "入力を検証する",
    "ゲーム名の順に予測を分ける",
    "閾値ごとに、confidenceが閾値以上の予測を回答として数える",
    "回答率、回答の正解率、回答の強さの平均を求める"
  ],
  "引数": {
    "samples": "実測結果の一覧（空は不可）",
    "thresholds": "比較する閾値の一覧（空は不可。各値は0から1）"
  },
  "戻り値": { "points": "ゲーム名の順、閾値は引数の順に並んだ点の一覧" },
  "エラー": { "std::invalid_argument": "件数0、閾値が空、または値が無効な場合" },
  "補足": ["閾値はconfidenceに対して直接掛ける。校正後の値を使う場合は呼び出し側で校正してから渡す"]
} */
std::vector<GameTradeoffPoint> tradeoff_by_game(const std::vector<CalibrationSample>& samples,
                                                const std::vector<double>& thresholds) {
    require_samples(samples);
    if (thresholds.empty())
        throw std::invalid_argument("thresholds must not be empty");
    for (const double threshold : thresholds)
        require_unit(threshold, "threshold");

    /* std::mapでゲーム名の順に並べ、各ゲームの予測の添字を集める */
    std::map<std::string, std::vector<std::size_t>> by_game;
    for (std::size_t index = 0; index < samples.size(); ++index)
        by_game[samples[index].game].push_back(index);

    std::vector<GameTradeoffPoint> points;
    for (const auto& [game, indices] : by_game) {
        for (const double threshold : thresholds) {
            GameTradeoffPoint point;
            point.game = game;
            point.threshold = threshold;
            point.total_count = indices.size();

            std::size_t answered = 0;
            std::size_t answered_correct = 0;
            double strength_sum = 0.0;
            for (const std::size_t index : indices) {
                const CalibrationSample& sample = samples[index];
                if (sample.confidence < threshold)
                    continue;
                answered += 1;
                strength_sum += sample.strength;
                if (sample.correct)
                    answered_correct += 1;
            }

            point.answered_count = answered;
            point.coverage = static_cast<double>(answered) / static_cast<double>(indices.size());
            /* 回答が0件の時は正解率と強さを定義しないため、空のまま残す */
            if (answered > 0) {
                point.accuracy = static_cast<double>(answered_correct) / static_cast<double>(answered);
                point.mean_strength = strength_sum / static_cast<double>(answered);
            }
            points.push_back(point);
        }
    }
    return points;
}

} /* namespace kadoka::confidence */
