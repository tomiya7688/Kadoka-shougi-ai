#include "kadoka/ai_technique/learning_family.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ai_technique::checked_learning_evaluate;
using kadoka::ai_technique::checked_learning_train;
using kadoka::ai_technique::Experience;
using kadoka::ai_technique::ExperienceSource;
using kadoka::ai_technique::kLearningFamilies;
using kadoka::ai_technique::learning_family_from_name;
using kadoka::ai_technique::learning_family_name;
using kadoka::ai_technique::LearningFamily;
using kadoka::ai_technique::LearningFamilyConfig;
using kadoka::ai_technique::LearningRecord;
using kadoka::ai_technique::MeanOutcomeTrainer;
using kadoka::ai_technique::Split;
using kadoka::ai_technique::teacher_weight;
using kadoka::ai_technique::weighted_mean_outcome;
using kadoka::ai_technique::TeacherAnnotation;
using kadoka::ai_technique::TrainerLike;
using kadoka::ai_technique::TrainingConfig;
using kadoka::ai_technique::validate_learning_family_config;
using kadoka::ai_technique::validate_learning_records;
using kadoka::ai_technique::validate_teacher_annotation;

// 観測された手の型。試験では手の値を変えて、教師に使われないことを確かめる。
using Move = int;

static_assert(TrainerLike<MeanOutcomeTrainer, Move>);

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <class Exception, class Fn> void expect_throw(Fn&& fn, const char* message) {
    try {
        fn();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-12;
}

// 試験用の学習記録を作る。move は観測された手、outcome は教師値。
LearningRecord<Move> make_record(const std::string& game_id, Move move, double outcome, Split split) {
    LearningRecord<Move> record;
    record.experience.game_id = game_id;
    record.experience.ply = 1;
    record.experience.state_key = "state-" + game_id;
    record.experience.side = 1;
    record.experience.move = move;
    record.experience.outcome = outcome;
    record.experience.source = ExperienceSource::self_play;
    record.experience.split = split;
    record.annotation.source_id = "dataset-v1";
    return record;
}

LearningFamilyConfig make_config() {
    LearningFamilyConfig config;
    config.family = LearningFamily::value;
    config.training = TrainingConfig{1.0, 0.0, 0.0, 7};
    config.dataset_version = "dataset-v1";
    return config;
}

void test_family_names() {
    // 全ての系統の名前が往復し、既知でない名前は拒否（empty）されること
    for (const LearningFamily family : kLearningFamilies) {
        const auto name = learning_family_name(family);
        const auto back = learning_family_from_name(name);
        expect(back.has_value() && *back == family, "family name must round-trip");
    }
    expect(std::size(kLearningFamilies) == 12, "the issue families must be listed as 12 entries");
    expect(!learning_family_from_name("unknown").has_value(), "unknown family name must be empty");
    expect(learning_family_name(LearningFamily::n_step_td) == "n_step_td", "n_step_td name");
}

void test_annotation_defaults_and_rejections() {
    // 既定値は中立の 0.5 で、source_id が空の注釈は出所の付け忘れとして拒否されること
    const TeacherAnnotation defaults;
    expect(near(defaults.source_strength, 0.5) && near(defaults.confidence, 0.5),
           "default strength and confidence are 0.5");
    expect_throw<std::invalid_argument>([&] { validate_teacher_annotation(defaults); },
                                        "empty source_id must be rejected");

    TeacherAnnotation ok;
    ok.source_id = "teacher-1";
    validate_teacher_annotation(ok);
    expect(near(teacher_weight(ok), 0.25), "weight is the product of strength and confidence");

    TeacherAnnotation out_of_range = ok;
    out_of_range.confidence = 1.5;
    expect_throw<std::invalid_argument>([&] { validate_teacher_annotation(out_of_range); },
                                        "confidence above 1 must be rejected");

    TeacherAnnotation nan_strength = ok;
    nan_strength.source_strength = std::nan("");
    expect_throw<std::invalid_argument>([&] { validate_teacher_annotation(nan_strength); },
                                        "NaN strength must be rejected");

    TeacherAnnotation empty_relabel = ok;
    empty_relabel.relabel_history = {"fixed", ""};
    expect_throw<std::invalid_argument>([&] { validate_teacher_annotation(empty_relabel); },
                                        "empty relabel entry must be rejected");
}

void test_teacher_target_is_outcome_not_move() {
    // 観測された手が違っても、教師値が同じなら学習の結果と checkpoint は一致すること（手を教師にしない）
    std::vector<LearningRecord<Move>> first{make_record("g1", 10, 0.2, Split::train),
                                            make_record("g2", 11, 0.6, Split::train)};
    std::vector<LearningRecord<Move>> second{make_record("g1", 99, 0.2, Split::train),
                                             make_record("g2", 42, 0.6, Split::train)};

    MeanOutcomeTrainer a;
    MeanOutcomeTrainer b;
    const auto report_a = checked_learning_train(a, make_config(), std::span<const LearningRecord<Move>>(first));
    const auto report_b = checked_learning_train(b, make_config(), std::span<const LearningRecord<Move>>(second));
    expect(report_a.samples == 2 && report_b.samples == 2, "sample counts");

    std::ostringstream out_a;
    std::ostringstream out_b;
    a.save_checkpoint(out_a);
    b.save_checkpoint(out_b);
    expect(out_a.str() == out_b.str(), "changing only the observed move must not change the trained state");
}

void test_mean_and_validation_by_hand() {
    // 手計算と一致すること: 学習の平均 0.4、検証 {0.4, 1.0} の平均二乗誤差 0.36 / 2 = 0.18
    std::vector<LearningRecord<Move>> train{make_record("g1", 1, 0.2, Split::train),
                                            make_record("g2", 2, 0.6, Split::train)};
    std::vector<LearningRecord<Move>> heldout{make_record("g3", 3, 0.4, Split::heldout),
                                              make_record("g4", 4, 1.0, Split::heldout)};

    MeanOutcomeTrainer trainer;
    const auto report = checked_learning_train(trainer, make_config(), std::span<const LearningRecord<Move>>(train));
    expect(report.checkpoint_id == "mean-outcome@v1", "checkpoint id");
    expect(near(report.loss, 0.04), "training loss is the mean squared error of the train targets");

    const auto metrics = checked_learning_evaluate(trainer, std::span<const LearningRecord<Move>>(heldout));
    expect(metrics.contains("mse") && near(metrics.at("mse"), 0.18), "validation mse must match the hand calculation");
}

void test_checkpoint_round_trip() {
    // checkpoint を書いて読み直すと、評価の値が一致し、壊れた見出しと未学習の書き出しは拒否されること
    std::vector<LearningRecord<Move>> train{make_record("g1", 1, 0.1, Split::train),
                                            make_record("g2", 2, 0.7, Split::train)};
    std::vector<LearningRecord<Move>> heldout{make_record("g3", 3, 0.5, Split::heldout)};

    MeanOutcomeTrainer trainer;
    checked_learning_train(trainer, make_config(), std::span<const LearningRecord<Move>>(train));
    std::stringstream stream;
    trainer.save_checkpoint(stream);

    MeanOutcomeTrainer restored;
    restored.load_checkpoint(stream);
    const auto before = checked_learning_evaluate(trainer, std::span<const LearningRecord<Move>>(heldout));
    const auto after = checked_learning_evaluate(restored, std::span<const LearningRecord<Move>>(heldout));
    expect(near(before.at("mse"), after.at("mse")), "restored trainer must evaluate the same");

    std::istringstream bad("other-format-v9\n0.5 2\n");
    MeanOutcomeTrainer rejects;
    expect_throw<std::runtime_error>([&] { rejects.load_checkpoint(bad); }, "wrong checkpoint header must be rejected");

    MeanOutcomeTrainer untrained;
    std::ostringstream never;
    expect_throw<std::logic_error>([&] { untrained.save_checkpoint(never); },
                                   "untrained trainer must not write a checkpoint");
}

void test_weighted_mean_by_hand() {
    // 重み 0.25（0.5 × 0.5）の教師値 1.0 と、重み 1.0 の教師値 0.0。重み付き平均は 0.25 / 1.25 = 0.2（非重み付きは 0.5）
    std::vector<LearningRecord<Move>> records{make_record("w1", 1, 1.0, Split::train),
                                              make_record("w2", 2, 0.0, Split::train)};
    records[1].annotation.source_strength = 1.0;
    records[1].annotation.confidence = 1.0;
    expect(near(weighted_mean_outcome<Move>(std::span<const LearningRecord<Move>>(records)), 0.2),
           "weighted mean must match the hand calculation");

    // 重みが全て 0 の記録は平均を決められないため拒否する
    std::vector<LearningRecord<Move>> zero{make_record("z1", 1, 0.3, Split::train)};
    zero[0].annotation.source_strength = 0.0;
    expect_throw<std::invalid_argument>(
        [&] { weighted_mean_outcome<Move>(std::span<const LearningRecord<Move>>(zero)); },
        "zero total weight must be rejected");

    std::vector<LearningRecord<Move>> empty;
    expect_throw<std::invalid_argument>(
        [&] { weighted_mean_outcome<Move>(std::span<const LearningRecord<Move>>(empty)); },
        "empty weighted mean input must be rejected");
}

void test_rejections() {
    // 学習の系統の設定、教師値の無い記録、heldout の混入は学習の前に拒否されること
    std::vector<LearningRecord<Move>> train{make_record("g1", 1, 0.2, Split::train)};

    LearningFamilyConfig no_dataset = make_config();
    no_dataset.dataset_version.clear();
    expect_throw<std::invalid_argument>([&] { validate_learning_family_config(no_dataset); },
                                        "empty dataset_version must be rejected");

    LearningFamilyConfig bad_ratio = make_config();
    bad_ratio.training = TrainingConfig{0.5, 0.2, 0.2, 1};
    MeanOutcomeTrainer trainer;
    expect_throw<std::invalid_argument>(
        [&] { checked_learning_train(trainer, bad_ratio, std::span<const LearningRecord<Move>>(train)); },
        "ratios that do not sum to 1 must be rejected");

    std::vector<LearningRecord<Move>> no_target{make_record("g1", 1, 0.2, Split::train)};
    no_target[0].experience.outcome.reset();
    expect_throw<std::invalid_argument>(
        [&] { validate_learning_records(std::span<const LearningRecord<Move>>(no_target)); },
        "record without teacher target must be rejected");

    std::vector<LearningRecord<Move>> mixed{make_record("g1", 1, 0.2, Split::train),
                                            make_record("g2", 2, 0.4, Split::heldout)};
    expect_throw<std::invalid_argument>(
        [&] { checked_learning_train(trainer, make_config(), std::span<const LearningRecord<Move>>(mixed)); },
        "heldout record must not enter training");

    MeanOutcomeTrainer evaluator;
    std::vector<LearningRecord<Move>> heldout{make_record("g3", 3, 0.5, Split::heldout)};
    expect_throw<std::logic_error>(
        [&] { checked_learning_evaluate(evaluator, std::span<const LearningRecord<Move>>(heldout)); },
        "evaluate before train must be rejected");
}

} // namespace

int main() {
    try {
        test_family_names();
        test_annotation_defaults_and_rejections();
        test_teacher_target_is_outcome_not_move();
        test_mean_and_validation_by_hand();
        test_weighted_mean_by_hand();
        test_checkpoint_round_trip();
        test_rejections();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_ai_technique_learning_family_test passed\n";
    return 0;
}
