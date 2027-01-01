#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/bad_move_learning/bad_move_learning.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move_learning::BadMoveCheckpointMetadata;
using kadoka::bad_move_learning::HeadMask;
using kadoka::bad_move_learning::HeadValues;
using kadoka::bad_move_learning::LearnedBadMoveEvaluator;
using kadoka::bad_move_learning::LearningMetrics;
using kadoka::bad_move_learning::LearningMetricsConfig;
using kadoka::bad_move_learning::PredictedSample;
using kadoka::bad_move_learning::TeacherRecord;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

/* {
  "責務": "[require: 条件が偽なら失敗理由つきで例外にする]",
  "処理": "[1: 条件が偽なら runtime_error を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "[make_record: 観測が badness だけの教師レコードを作る]",
  "処理": "[1: 各フィールドを設定する]",
  "引数": "[game_id: 対局ID] [ply: 手数] [move: 着手] [badness: 教師の悪さ] [confidence: 信頼度]",
  "戻り値": "[record: 作った教師レコード]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
TeacherRecord make_record(const std::string& game_id, std::uint64_t ply, const std::string& move, double badness,
                          double confidence) {
    TeacherRecord record;
    record.game_id = game_id;
    record.ply = ply;
    record.move = move;
    record.source = "league";
    record.version = "teacher_v1";
    record.horizon = 3;
    record.observed_mask = HeadMask{true, false, false};
    record.target.badness = badness;
    record.confidence = confidence;
    return record;
}

/* {
  "責務": "[make_sample: 教師と予測の組を作る]",
  "処理": "[1: 教師と予測の badness・信頼度を設定する]",
  "引数": "[teacher: 教師レコード] [predicted_badness: 予測の悪さ] [predicted_confidence: 予測の信頼度]",
  "戻り値": "[sample: 作った組]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
PredictedSample make_sample(const TeacherRecord& teacher, double predicted_badness, double predicted_confidence) {
    PredictedSample sample;
    sample.teacher = teacher;
    sample.prediction.badness = predicted_badness;
    sample.predicted_confidence = predicted_confidence;
    return sample;
}

/* {
  "責務": "[expect_invalid: 処理が invalid_argument を送出することを確かめる]",
  "処理": "[1: 処理を実行する] [2: invalid_argument なら成功、他の結果なら失敗にする]",
  "引数": "[action: 実行する処理] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[処理の副作用に従う]",
  "エラー": "[送出されなかった場合は runtime_error]"
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[test_teacher_contract: 教師レコードの契約違反を拒否し、正しい値は通す]",
  "処理": "[1: 正しいレコードを通す] [2: horizon・badness 未観測・値域外・空ID・# を含むIDを拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_teacher_contract() {
    const TeacherRecord good = make_record("g1", 1, "7g7f", 0.4, 0.8);
    kadoka::bad_move_learning::validate_teacher_record(good);

    TeacherRecord horizon_zero = good;
    horizon_zero.horizon = 0;
    expect_invalid([&] { kadoka::bad_move_learning::validate_teacher_record(horizon_zero); }, "horizon 0 を拒否しない");

    TeacherRecord no_badness = good;
    no_badness.observed_mask.badness = false;
    expect_invalid([&] { kadoka::bad_move_learning::validate_teacher_record(no_badness); },
                   "badness 未観測を拒否しない");

    TeacherRecord out_of_range = good;
    out_of_range.target.badness = 1.2;
    expect_invalid([&] { kadoka::bad_move_learning::validate_teacher_record(out_of_range); },
                   "範囲外の教師値を拒否しない");

    TeacherRecord empty_game = good;
    empty_game.game_id.clear();
    expect_invalid([&] { kadoka::bad_move_learning::validate_teacher_record(empty_game); },
                   "空の game_id を拒否しない");

    TeacherRecord hash_move = good;
    hash_move.move = "7g#7f";
    expect_invalid([&] { kadoka::bad_move_learning::validate_teacher_record(hash_move); },
                   "# を含む move を拒否しない");

    /* 未観測の risk は値が範囲外でも損失の契約違反にしない。 */
    TeacherRecord unobserved_risk = good;
    unobserved_risk.target.risk = 9.0;
    kadoka::bad_move_learning::validate_teacher_record(unobserved_risk);
}

/* {
  "責務": "[test_masked_loss: 未観測のヘッドを負例にせず、観測済みの二乗誤差だけを平均する]",
  "処理": "[1: badness の観測2件の平均二乗誤差を確かめる] [2: 未観測の risk は件数0で nullopt になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_masked_loss() {
    std::vector<PredictedSample> samples;
    samples.push_back(make_sample(make_record("g1", 1, "a", 0.5, 0.9), 0.5, 0.9));
    samples.push_back(make_sample(make_record("g1", 1, "b", 0.0, 0.9), 0.4, 0.9));
    /* 未観測の risk に 0.9 を入れても損失に入らないことを確かめる。 */
    samples.back().prediction.risk = 0.9;

    const auto report = kadoka::bad_move_learning::masked_head_loss(samples);
    const auto& badness = report.heads[static_cast<std::size_t>(kadoka::bad_move_learning::HeadKind::badness)];
    require(badness.observed_count == 2, "badness の観測件数が一致しない");
    require(badness.mean_squared_error.has_value() && std::abs(*badness.mean_squared_error - 0.08) < 1e-12,
            "badness の平均二乗誤差が一致しない");

    const auto& risk = report.heads[static_cast<std::size_t>(kadoka::bad_move_learning::HeadKind::risk)];
    require(risk.observed_count == 0 && !risk.mean_squared_error.has_value(), "未観測の risk が損失に入っている");
}

/* {
  "責務": "[test_game_split: 同じ対局の手が同じ分割に入り、同じ seed で同じ結果になることを確かめる]",
  "処理": "[1: 3対局・各2手を分割する] [2: 同じ game_id の割り当てが一致することを確かめる] [3: 同じ seed の再実行で一致することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_game_split() {
    std::vector<TeacherRecord> records;
    for (const std::string game : {"g1", "g2", "g3"}) {
        records.push_back(make_record(game, 1, "a", 0.3, 0.9));
        records.push_back(make_record(game, 2, "b", 0.6, 0.9));
    }
    const kadoka::dataset::SplitRatios ratios{0.5, 0.25, 0.25};
    const auto first = kadoka::bad_move_learning::assign_game_splits(records, 7, ratios);
    const auto second = kadoka::bad_move_learning::assign_game_splits(records, 7, ratios);
    require(first.assignments.size() == records.size(), "割り当ての件数が入力と一致しない");
    /* 割り当ては record_id 順なので、対局ごとに分割が1種類に定まるかを確かめる。 */
    std::map<std::string, kadoka::dataset::SplitName> game_split;
    for (std::size_t index = 0; index < first.assignments.size(); ++index) {
        require(first.assignments[index].split == second.assignments[index].split, "同じ seed で割り当てが変わった");
        const auto& assignment = first.assignments[index];
        const auto found = game_split.find(assignment.game_id);
        if (found == game_split.end()) {
            game_split.emplace(assignment.game_id, assignment.split);
        } else {
            require(found->second == assignment.split, "同じ対局が別の分割に入った");
        }
    }
    require(game_split.size() == 3, "対局の数が一致しない");
}

/* {
  "責務": "[test_metrics: 順位一致・高信頼の安全予測・安全に対する危険予測・校正誤差を、手計算の値と比べる]",
  "処理": "[1: 同一局面の手対2組で順位一致 0.5 を確かめる] [2: 高信頼の後続危険2件のうち1件を安全と予測し 0.5 を確かめる] [3: 安全4件のうち2件を危険と予測し 0.5 を確かめる] [4: 同じ入力で結果が一致することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_metrics() {
    std::vector<PredictedSample> samples;
    /* 局面 g1:1 は順位が一致（正しい）。 */
    samples.push_back(make_sample(make_record("g1", 1, "a", 0.9, 0.5), 0.8, 0.7));
    samples.push_back(make_sample(make_record("g1", 1, "b", 0.1, 0.5), 0.2, 0.7));
    /* 局面 g2:2 は順位が逆（誤り）。 */
    samples.push_back(make_sample(make_record("g2", 2, "c", 0.2, 0.5), 0.9, 0.6));
    samples.push_back(make_sample(make_record("g2", 2, "d", 0.8, 0.5), 0.1, 0.6));
    /* 高信頼の後続危険（崩壊）を安全と予測（false negative）。 */
    TeacherRecord collapse_miss = make_record("g3", 3, "e", 0.2, 0.95);
    collapse_miss.observed_mask.collapse = true;
    collapse_miss.target.collapse = 0.7;
    samples.push_back(make_sample(collapse_miss, 0.1, 0.8));
    /* 高信頼の後続危険を危険と予測（一致）。 */
    samples.push_back(make_sample(make_record("g4", 4, "f", 0.8, 0.95), 0.9, 0.9));

    LearningMetricsConfig config;
    const LearningMetrics metrics = kadoka::bad_move_learning::evaluate_learning_metrics(samples, config);
    require(metrics.sample_count == 6, "件数が一致しない");
    require(metrics.badness_ranking_accuracy.has_value() && std::abs(*metrics.badness_ranking_accuracy - 0.5) < 1e-12,
            "順位一致が 0.5 にならない");
    require(metrics.catastrophic_denominator == 2, "高信頼の後続危険の分母が一致しない");
    require(metrics.catastrophic_false_negative_rate.has_value() &&
                std::abs(*metrics.catastrophic_false_negative_rate - 0.5) < 1e-12,
            "catastrophic false-negative rate が 0.5 にならない");
    /* 教師上安全は b(0.1)・c(0.2)・e(0.2) の3件。c を危険と予測したので 1/3。 */
    require(metrics.safe_observed_count == 3, "安全の分母が一致しない");
    require(metrics.false_positive_rate.has_value() && std::abs(*metrics.false_positive_rate - 1.0 / 3.0) < 1e-12,
            "false-positive rate が一致しない");

    const LearningMetrics again = kadoka::bad_move_learning::evaluate_learning_metrics(samples, config);
    require(again.badness_ranking_accuracy == metrics.badness_ranking_accuracy &&
                again.calibration_ece == metrics.calibration_ece &&
                again.catastrophic_false_negative_rate == metrics.catastrophic_false_negative_rate,
            "同じ入力で評価指標が一致しない");
}

/* {
  "責務": "[test_calibration: 予測信頼度と正答率の差を重み付き平均で求める]",
  "処理": "[1: 信頼度 0.9 で2件とも誤った予測の ECE が 0.9 になることを確かめる] [2: 件数0で指標が nullopt になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_calibration() {
    std::vector<PredictedSample> samples;
    samples.push_back(make_sample(make_record("g1", 1, "a", 0.9, 0.5), 0.1, 0.9));
    samples.push_back(make_sample(make_record("g2", 1, "b", 0.9, 0.5), 0.1, 0.9));
    const LearningMetrics metrics =
        kadoka::bad_move_learning::evaluate_learning_metrics(samples, LearningMetricsConfig{});
    require(metrics.calibration_ece.has_value() && std::abs(*metrics.calibration_ece - 0.9) < 1e-12,
            "校正誤差が 0.9 にならない");

    const LearningMetrics empty = kadoka::bad_move_learning::evaluate_learning_metrics({}, LearningMetricsConfig{});
    require(!empty.calibration_ece.has_value() && !empty.badness_ranking_accuracy.has_value(),
            "空の入力で指標が nullopt にならない");
}

/* {
  "責務": "[test_hard_mining: 高信頼の後続危険を安全と予測した件を false negative の高優先度候補として集める]",
  "処理": "[1: 不一致の件数と種類を確かめる] [2: false negative が高優先度になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_hard_mining() {
    TeacherRecord collapse_miss = make_record("g3", 3, "e", 0.2, 0.95);
    collapse_miss.observed_mask.collapse = true;
    collapse_miss.target.collapse = 0.7;
    std::vector<PredictedSample> samples;
    samples.push_back(make_sample(collapse_miss, 0.1, 0.8));
    samples.push_back(make_sample(make_record("g4", 4, "f", 0.1, 0.95), 0.1, 0.9));

    const auto result = kadoka::bad_move_learning::collect_hard_samples(
        samples, "katai_teacher", "rev1", LearningMetricsConfig{}, kadoka::mining::MistakeThresholds{});
    require(result.mistakes.size() == 1, "不一致の件数が一致しない");
    require(result.mistakes[0].kind == kadoka::mining::MistakeKind::false_negative, "種類が false negative でない");
    require(result.mistakes[0].priority == kadoka::mining::MistakePriority::high, "false negative が高優先度でない");
    require(result.agreed == 1, "一致件数が一致しない");
}

/* {
  "責務": "[test_checkpoint_metadata: checkpoint metadata の必須項目と badness の有効化を検査する]",
  "処理": "[1: 正しい metadata を通す] [2: badness 無効・件数0・空の識別子を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_checkpoint_metadata() {
    BadMoveCheckpointMetadata metadata;
    metadata.architecture_id = "multi_head_v1";
    metadata.teacher_version = "teacher_v1";
    metadata.dataset_recipe_id = "katai_punished_moves";
    metadata.dataset_revision = "rev1";
    metadata.training_record_count = 10;
    kadoka::bad_move_learning::validate_checkpoint_metadata(metadata);

    BadMoveCheckpointMetadata no_badness = metadata;
    no_badness.enabled_heads.badness = false;
    expect_invalid([&] { kadoka::bad_move_learning::validate_checkpoint_metadata(no_badness); },
                   "badness 無効を拒否しない");

    BadMoveCheckpointMetadata no_records = metadata;
    no_records.training_record_count = 0;
    expect_invalid([&] { kadoka::bad_move_learning::validate_checkpoint_metadata(no_records); },
                   "学習件数0を拒否しない");

    BadMoveCheckpointMetadata no_architecture = metadata;
    no_architecture.architecture_id.clear();
    expect_invalid([&] { kadoka::bad_move_learning::validate_checkpoint_metadata(no_architecture); },
                   "空の architecture_id を拒否しない");
}

/* {
  "責務": "[test_learned_evaluator: 学習済み予測器を BadMoveEvaluator の契約に通し、契約違反の出力を拒否する]",
  "処理": "[1: 合法手ごとに評価を返す予測器の結果が入力と同じ件数・順序になることを確かめる] [2: 件数を欠く予測器を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なる場合は runtime_error]"
} */
void test_learned_evaluator() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);

    BadMoveCheckpointMetadata metadata;
    metadata.architecture_id = "multi_head_v1";
    metadata.teacher_version = "teacher_v1";
    metadata.dataset_recipe_id = "katai_punished_moves";
    metadata.dataset_revision = "rev1";
    metadata.training_record_count = 1;

    LearnedBadMoveEvaluator good(metadata, [](const Position&, std::span<const Move> moves) {
        BadMoveEvaluation evaluation;
        for (const Move& move : moves) {
            BadMoveScore score;
            score.move = move;
            score.badness = 0.3;
            score.confidence = 0.8;
            evaluation.moves.push_back(score);
        }
        return evaluation;
    });
    require(good.name() == "learned_bad_move:multi_head_v1", "表示名が一致しない");
    const BadMoveEvaluation evaluation = good.evaluate(position, legal);
    require(evaluation.moves.size() == legal.size(), "評価件数が合法手と一致しない");

    LearnedBadMoveEvaluator short_output(metadata,
                                         [](const Position&, std::span<const Move>) { return BadMoveEvaluation{}; });
    expect_invalid([&] { (void)short_output.evaluate(position, legal); }, "件数を欠く予測器の結果を拒否しない");

    expect_invalid([&] { LearnedBadMoveEvaluator empty(metadata, nullptr); }, "推論関数の空を拒否しない");
}

} /* namespace */

int main() {
    try {
        test_teacher_contract();
        test_masked_loss();
        test_game_split();
        test_metrics();
        test_calibration();
        test_hard_mining();
        test_checkpoint_metadata();
        test_learned_evaluator();
    } catch (const std::exception& error) {
        std::cerr << "bad_move_learning_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "bad_move_learning_test passed\n";
    return 0;
}
