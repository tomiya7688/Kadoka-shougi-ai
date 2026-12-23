#include "kadoka/bad_move_learning/bad_move_learning.hpp"

#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::bad_move_learning {

namespace {

/* {
  "責務": "[is_unit: 値が有限かつ [0, 1] の範囲か判定する]",
  "処理": "[1: 有限でなければ false] [2: 0 以上 1 以下なら true]",
  "引数": "[value: 判定する値]",
  "戻り値": "[ok: 有限かつ [0, 1] ならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_unit(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": "[require_unit: 値が有限かつ [0, 1] でなければ例外にする]",
  "処理": "[1: is_unit で判定する] [2: 違反なら名前つきの std::invalid_argument を送出する]",
  "引数": "[value: 検査する値] [name: 例外文に出す名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[値が範囲外または非有限なら std::invalid_argument]"
} */
void require_unit(double value, const char* name) {
    if (!is_unit(value)) {
        throw std::invalid_argument(std::string(name) + " は有限かつ [0, 1] の値である必要があります");
    }
}

/* {
  "責務": "[require_text: 文字列が空でなく # を含まないことを確かめる]",
  "処理": "[1: 空なら例外にする] [2: # を含むなら例外にする]",
  "引数": "[text: 検査する文字列] [name: 例外文に出す名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[空または # を含む場合は std::invalid_argument]"
} */
void require_text(const std::string& text, const char* name) {
    if (text.empty()) {
        throw std::invalid_argument(std::string(name) + " は空にできません");
    }
    if (text.find('#') != std::string::npos) {
        throw std::invalid_argument(std::string(name) + " に # は使えません");
    }
}

/* {
  "責務": "[is_observed: 指定したヘッドが観測済みか返す]",
  "処理": "[1: HeadKind に対応するマスクの値を返す]",
  "引数": "[mask: 観測マスク] [head: 判定するヘッド]",
  "戻り値": "[observed: 観測済みならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_observed(const HeadMask& mask, HeadKind head) {
    switch (head) {
    case HeadKind::badness:
        return mask.badness;
    case HeadKind::risk:
        return mask.risk;
    case HeadKind::collapse:
        return mask.collapse;
    }
    return false;
}

/* {
  "責務": "[target_of: HeadKind に対応する教師値を返す]",
  "処理": "[1: HeadKind に対応する値を返す]",
  "引数": "[values: ヘッド値] [head: 取り出すヘッド]",
  "戻り値": "[value: 対応する値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double target_of(const HeadValues& values, HeadKind head) {
    switch (head) {
    case HeadKind::badness:
        return values.badness;
    case HeadKind::risk:
        return values.risk;
    case HeadKind::collapse:
        return values.collapse;
    }
    return 0.0;
}

/* {
  "責務": "[validate_sample: 教師と予測の組が契約を満たすか検査する]",
  "処理": "[1: 教師レコードを検査する] [2: 予測のヘッド値と予測信頼度が有限かつ [0, 1] か確かめる]",
  "引数": "[sample: 検査する組]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[契約違反があれば std::invalid_argument]"
} */
void validate_sample(const PredictedSample& sample) {
    validate_teacher_record(sample.teacher);
    require_unit(sample.prediction.badness, "予測の badness");
    require_unit(sample.prediction.risk, "予測の risk");
    require_unit(sample.prediction.collapse, "予測の collapse");
    require_unit(sample.predicted_confidence, "予測の confidence");
}

/* {
  "責務": "[is_follow_up_danger: 後続評価で危険・崩壊と判定されたか判定する]",
  "処理": "[1: 観測済みの badness が danger_threshold 以上なら危険] [2: 観測済みの collapse が danger_threshold 以上なら危険]",
  "引数": "[sample: 判定する組] [config: 閾値]",
  "戻り値": "[danger: 後続評価で危険ならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_follow_up_danger(const PredictedSample& sample, const LearningMetricsConfig& config) {
    if (sample.teacher.target.badness >= config.danger_threshold) {
        return true;
    }
    return is_observed(sample.teacher.observed_mask, HeadKind::collapse) &&
           sample.teacher.target.collapse >= config.danger_threshold;
}

/* {
  "責務": "[validate_config: 評価指標の閾値とビン数を検査する]",
  "処理": "[1: 3つの閾値が有限かつ [0, 1] か確かめる] [2: ビン数が1以上か確かめる]",
  "引数": "[config: 検査する設定]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[契約違反があれば std::invalid_argument]"
} */
void validate_config(const LearningMetricsConfig& config) {
    require_unit(config.unsafe_threshold, "unsafe_threshold");
    require_unit(config.danger_threshold, "danger_threshold");
    require_unit(config.high_confidence, "high_confidence");
    if (config.calibration_bins == 0) {
        throw std::invalid_argument("calibration_bins は1以上である必要があります");
    }
}

} /* namespace */

/* {
  "責務": "validate_teacher_record の実装。ID・horizon・必須ヘッド・値域を検査する"
} */
void validate_teacher_record(const TeacherRecord& record) {
    require_text(record.game_id, "game_id");
    require_text(record.move, "move");
    if (record.source.empty() || record.version.empty()) {
        throw std::invalid_argument("source と version は空にできません");
    }
    if (record.horizon == 0) {
        throw std::invalid_argument("horizon は1以上である必要があります");
    }
    if (!record.observed_mask.badness) {
        throw std::invalid_argument("badness は必須のヘッドで、観測済みである必要があります");
    }
    for (HeadKind head : {HeadKind::badness, HeadKind::risk, HeadKind::collapse}) {
        if (is_observed(record.observed_mask, head)) {
            require_unit(target_of(record.target, head), "教師の値");
        }
    }
    require_unit(record.confidence, "confidence");
}

/* {
  "責務": "teacher_record_key の実装。game_id#ply#move を作る"
} */
std::string teacher_record_key(const TeacherRecord& record) {
    return record.game_id + "#" + std::to_string(record.ply) + "#" + record.move;
}

/* {
  "責務": "masked_head_loss の実装。観測済みのヘッドだけを二乗誤差に入れる"
} */
MaskedLossReport masked_head_loss(std::span<const PredictedSample> samples) {
    std::array<double, 3> sums{};
    MaskedLossReport report{};
    for (const PredictedSample& sample : samples) {
        validate_sample(sample);
        for (HeadKind head : {HeadKind::badness, HeadKind::risk, HeadKind::collapse}) {
            if (!is_observed(sample.teacher.observed_mask, head)) {
                continue;
            }
            const auto index = static_cast<std::size_t>(head);
            const double diff = target_of(sample.prediction, head) - target_of(sample.teacher.target, head);
            sums[index] += diff * diff;
            report.heads[index].observed_count += 1;
        }
    }
    for (std::size_t index = 0; index < report.heads.size(); ++index) {
        const std::size_t count = report.heads[index].observed_count;
        if (count > 0) {
            report.heads[index].mean_squared_error = sums[index] / static_cast<double>(count);
        }
    }
    return report;
}

/* {
  "責務": "assign_game_splits の実装。一意キーを record_id にして対局単位で分割する"
} */
dataset::SplitResult assign_game_splits(std::span<const TeacherRecord> records, std::uint64_t seed,
                                        const dataset::SplitRatios& ratios) {
    std::vector<dataset::SplitRecord> split_records;
    split_records.reserve(records.size());
    for (const TeacherRecord& record : records) {
        validate_teacher_record(record);
        split_records.push_back(dataset::SplitRecord{teacher_record_key(record), record.game_id});
    }
    return dataset::split_by_game(split_records, seed, ratios);
}

/* {
  "責務": "evaluate_learning_metrics の実装。順位一致・高信頼の安全予測の割合・安全に対する危険予測の割合・校正誤差を求める"
} */
LearningMetrics evaluate_learning_metrics(std::span<const PredictedSample> samples,
                                          const LearningMetricsConfig& config) {
    validate_config(config);
    LearningMetrics metrics{};
    metrics.sample_count = samples.size();

    /* 同一局面（game_id と ply が同じ）の手どうしだけを順位比較する。 */
    std::map<std::pair<std::string, std::uint64_t>, std::vector<std::size_t>> positions;
    std::size_t catastrophic_misses = 0;
    std::size_t false_positives = 0;
    std::vector<std::size_t> bin_counts(config.calibration_bins, 0);
    std::vector<double> bin_confidence_sums(config.calibration_bins, 0.0);
    std::vector<double> bin_correct_counts(config.calibration_bins, 0.0);

    for (std::size_t index = 0; index < samples.size(); ++index) {
        const PredictedSample& sample = samples[index];
        validate_sample(sample);
        positions[{sample.teacher.game_id, sample.teacher.ply}].push_back(index);

        const bool predicted_unsafe = sample.prediction.badness >= config.unsafe_threshold;
        const bool observed_unsafe = sample.teacher.target.badness >= config.unsafe_threshold;

        /* 高信頼の後続評価で危険・崩壊なのに安全と予測した件数（catastrophic false negative）。 */
        if (is_follow_up_danger(sample, config) && sample.teacher.confidence >= config.high_confidence) {
            metrics.catastrophic_denominator += 1;
            if (!predicted_unsafe) {
                catastrophic_misses += 1;
            }
        }

        /* 教師上安全なのに危険と予測した件数（false positive）。 */
        if (!observed_unsafe) {
            metrics.safe_observed_count += 1;
            if (predicted_unsafe) {
                false_positives += 1;
            }
        }

        /* 予測信頼度をビンに分け、二値判定の正答率と比べる。 */
        auto bin = static_cast<std::size_t>(sample.predicted_confidence * static_cast<double>(config.calibration_bins));
        if (bin >= config.calibration_bins) {
            bin = config.calibration_bins - 1;
        }
        bin_counts[bin] += 1;
        bin_confidence_sums[bin] += sample.predicted_confidence;
        bin_correct_counts[bin] += (predicted_unsafe == observed_unsafe) ? 1.0 : 0.0;
    }

    /* 順位一致: 教師の badness が異なる手対について、高い方を高く予測できたかを数える（同点は0.5）。 */
    double ranking_score = 0.0;
    std::size_t ranking_pairs = 0;
    for (const auto& [position, indices] : positions) {
        (void)position;
        for (std::size_t a = 0; a < indices.size(); ++a) {
            for (std::size_t b = a + 1; b < indices.size(); ++b) {
                const PredictedSample& lhs = samples[indices[a]];
                const PredictedSample& rhs = samples[indices[b]];
                if (lhs.teacher.target.badness == rhs.teacher.target.badness) {
                    continue;
                }
                const PredictedSample& higher = lhs.teacher.target.badness > rhs.teacher.target.badness ? lhs : rhs;
                const PredictedSample& lower = lhs.teacher.target.badness > rhs.teacher.target.badness ? rhs : lhs;
                ranking_pairs += 1;
                if (higher.prediction.badness > lower.prediction.badness) {
                    ranking_score += 1.0;
                } else if (higher.prediction.badness == lower.prediction.badness) {
                    ranking_score += 0.5;
                }
            }
        }
    }
    if (ranking_pairs > 0) {
        metrics.badness_ranking_accuracy = ranking_score / static_cast<double>(ranking_pairs);
    }

    if (metrics.catastrophic_denominator > 0) {
        metrics.catastrophic_false_negative_rate =
            static_cast<double>(catastrophic_misses) / static_cast<double>(metrics.catastrophic_denominator);
    }
    if (metrics.safe_observed_count > 0) {
        metrics.false_positive_rate =
            static_cast<double>(false_positives) / static_cast<double>(metrics.safe_observed_count);
    }

    if (!samples.empty()) {
        double ece = 0.0;
        const auto total = static_cast<double>(samples.size());
        for (std::size_t bin = 0; bin < config.calibration_bins; ++bin) {
            if (bin_counts[bin] == 0) {
                continue;
            }
            const auto count = static_cast<double>(bin_counts[bin]);
            const double mean_confidence = bin_confidence_sums[bin] / count;
            const double accuracy = bin_correct_counts[bin] / count;
            ece += (count / total) * std::abs(accuracy - mean_confidence);
        }
        metrics.calibration_ece = ece;
    }
    return metrics;
}

/* {
  "責務": "collect_hard_samples の実装。予測と後続評価の不一致を mistake collector の判定に変換して渡す"
} */
mining::CollectionResult collect_hard_samples(std::span<const PredictedSample> samples, std::string_view dataset_id,
                                              std::string_view dataset_revision, const LearningMetricsConfig& config,
                                              const mining::MistakeThresholds& thresholds) {
    validate_config(config);
    std::vector<mining::JudgementCase> cases;
    cases.reserve(samples.size());
    for (const PredictedSample& sample : samples) {
        validate_sample(sample);
        mining::JudgementCase judgement{};
        judgement.provenance.dataset_id = std::string(dataset_id);
        judgement.provenance.dataset_revision = std::string(dataset_revision);
        judgement.provenance.sample_id = teacher_record_key(sample.teacher);
        judgement.predicted = sample.prediction.badness >= config.unsafe_threshold ? mining::SafetyVerdict::unsafe
                                                                                   : mining::SafetyVerdict::safe;
        judgement.observed =
            is_follow_up_danger(sample, config) ? mining::SafetyVerdict::unsafe : mining::SafetyVerdict::safe;
        judgement.observed_confidence = sample.teacher.confidence;
        cases.push_back(std::move(judgement));
    }
    return mining::collect_mistakes(cases, thresholds);
}

/* {
  "責務": "validate_checkpoint_metadata の実装。再現に必要な識別子・件数・必須ヘッドを検査する"
} */
void validate_checkpoint_metadata(const BadMoveCheckpointMetadata& metadata) {
    if (metadata.architecture_id.empty() || metadata.teacher_version.empty() || metadata.dataset_recipe_id.empty() ||
        metadata.dataset_revision.empty()) {
        throw std::invalid_argument(
            "architecture_id・teacher_version・dataset_recipe_id・dataset_revision は空にできません");
    }
    if (!metadata.enabled_heads.badness) {
        throw std::invalid_argument("badness ヘッドは必ず有効にする必要があります");
    }
    if (metadata.training_record_count == 0) {
        throw std::invalid_argument("学習件数は1以上である必要があります");
    }
}

/* {
  "責務": "LearnedBadMoveEvaluator のコンストラクタ実装。metadata と推論関数を検査して保持する"
} */
LearnedBadMoveEvaluator::LearnedBadMoveEvaluator(BadMoveCheckpointMetadata metadata, BadMovePredictor predictor)
    : metadata_(std::move(metadata)), name_(), predictor_(std::move(predictor)) {
    validate_checkpoint_metadata(metadata_);
    if (!predictor_) {
        throw std::invalid_argument("推論関数は空にできません");
    }
    name_ = "learned_bad_move:" + metadata_.architecture_id;
}

/* {
  "責務": "LearnedBadMoveEvaluator::name の実装。表示名を返す"
} */
std::string_view LearnedBadMoveEvaluator::name() const noexcept {
    return name_;
}

/* {
  "責務": "LearnedBadMoveEvaluator::evaluate の実装。推論結果を契約で検査してから返す"
} */
bad_move::BadMoveEvaluation LearnedBadMoveEvaluator::evaluate(const shogi::Position& position,
                                                              std::span<const shogi::Move> legal_moves) const {
    bad_move::BadMoveEvaluation evaluation = predictor_(position, legal_moves);
    bad_move::validate_evaluation(legal_moves, evaluation);
    return evaluation;
}

/* {
  "責務": "LearnedBadMoveEvaluator::metadata の実装。保持している metadata を返す"
} */
const BadMoveCheckpointMetadata& LearnedBadMoveEvaluator::metadata() const noexcept {
    return metadata_;
}

} /* namespace kadoka::bad_move_learning */
