#include "kadoka/bad_move/learned_bad_move_model.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::bad_move;
using kadoka::dataset::SplitName;
using kadoka::shogi::Position;

int failures = 0;

// {
//   責務: [check: 条件が偽なら失敗を記録する],
//   引数: [condition: 期待する条件] [message: 失敗の説明],
//   戻り値: []
// }
void check(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

// {
//   責務: [make_ply: 初期局面の手を使った観測 1 件を作る],
//   引数: [game: 対局ID] [number: 手数] [drop_cp: 評価急落] [observed: 後続の崩壊観測],
//   戻り値: [ply: 入力の 1 手]
// }
BadMovePly make_ply(const std::string& game, const std::uint64_t number, const double drop_cp,
                    const std::optional<bool> observed) {
    const Position start = Position::startpos();
    BadMovePly ply;
    ply.record.game_id = game;
    ply.record.ply = number;
    ply.record.eval_after_cp = -drop_cp;
    ply.record.confidence = 0.8;
    ply.record.observed_collapse = observed;
    ply.record.observed_confidence = observed ? 1.0 : 0.0;
    ply.position_sfen = start.to_sfen();
    ply.move = kadoka::shogi::generate_legal_moves(start).front();
    ply.generator_id = "gen_a";
    return ply;
}

// {
//   責務: [test_teacher_targets: 観測の優先・欠損の mask・責任配分・不一致の除外を検証する],
//   戻り値: []
// }
void test_teacher_targets() {
    std::vector<BadMovePly> plies{
        make_ply("g", 1, 0.0, std::nullopt),  // 後で崩壊する手の原因の手前
        make_ply("g", 2, 0.0, std::nullopt),  // 相手側は配分対象外
        make_ply("g", 3, 0.0, true),          // 安全判定だが崩壊
        make_ply("g", 4, 900.0, false),       // 規則は候補だが後続は安全
        make_ply("g", 5, 900.0, std::nullopt) // 未観測の候補
    };
    plies.push_back(make_ply("g", 6, 900.0, true));
    plies.back().teacher_disagreement = true;
    const TeacherDataset set = build_teacher_dataset(plies, {});
    const auto& s = set.samples;
    check(s.size() == 6, "sample count");
    check(!s[0].targets[0] && s[0].targets[2] && s[0].targets[2]->value > 0.0, "blame reaches earlier own move");
    check(!s[1].targets[0] && !s[1].targets[2], "unobserved is not a negative");
    check(s[2].targets[0] && s[2].targets[0]->value == 1.0, "missed collapse is bad");
    check(s[2].targets[2] && s[2].targets[2]->value > s[0].targets[2]->value, "nearest move gets larger blame");
    check(s[3].targets[0] && s[3].targets[0]->value == 0.0, "observation overrides rule candidate");
    check(s[4].targets[0] && s[4].targets[0]->value > 0.5 && !s[4].targets[2], "unverified candidate");
    check(!s[5].targets[0] && set.disagreement_ids.size() == 1, "disagreement is kept apart");
    check(set.unlabeled_count == 1, "unlabeled count");
    check(set.teacher.hard_mining.mistakes.size() == 2, "rule mistakes collected");
}

// {
//   責務: [test_relabel_observation: 再評価の一致・不一致・不足を検証する],
//   戻り値: []
// }
void test_relabel_observation() {
    const auto record = [](const int first, const int second) {
        kadoka::relabel::RelabelRecord result;
        int index = 0;
        for (const int score : {first, second}) {
            kadoka::relabel::RelabelEvaluation evaluation;
            evaluation.participant.value = "p" + std::to_string(index++);
            evaluation.status = kadoka::relabel::RelabelEvaluationStatus::completed;
            evaluation.search_result.emplace();
            evaluation.search_result->score_cp = score;
            result.evaluations.push_back(evaluation);
        }
        return result;
    };
    const auto agreed = observe_from_relabel(record(0, 0), record(900, 700), {});
    check(agreed.observed_collapse == true && agreed.eval_after_cp == -800.0 && agreed.confidence == 1.0,
          "agreed collapse with sign flip");
    const auto split = observe_from_relabel(record(0, 0), record(900, 0), {});
    check(split.teacher_disagreement && !split.observed_collapse, "disagreement");
    const auto none = observe_from_relabel(record(0, 0), {}, {});
    check(!none.observed_collapse && none.confidence == 0.0, "no pair");
}

// {
//   責務: [synthetic: 少数の悪手を含む再現可能な合成サンプルを作る],
//   引数: [count: 件数] [seed: 乱数初期値],
//   戻り値: [samples: 合成サンプル。10 件中 8 件が学習、残りは検証とテスト]
// }
std::vector<TrainingSample> synthetic(const std::size_t count, const unsigned seed) {
    std::mt19937 rng(seed);
    const auto unit = [&rng]() { return static_cast<double>(rng()) / 4294967295.0; };
    std::vector<TrainingSample> samples;
    for (std::size_t i = 0; i < count; ++i) {
        TrainingSample sample;
        sample.sample_id = "s" + std::to_string(i);
        sample.generator_id = i % 2 == 0 ? "gen_a" : "gen_b";
        sample.position_sfen = sample.sample_id;
        sample.split = i % 10 < 8 ? SplitName::training : (i % 10 == 8 ? SplitName::validation : SplitName::test);
        for (double& feature : sample.features)
            feature = unit();
        const double score = sample.features[5] + 0.5 * sample.features[7] + 0.3 * (unit() - 0.5);
        const double value = score > 1.1 ? 1.0 : 0.0;
        sample.targets[0] = HeadTarget{value, 1.0};
        sample.targets[2] = HeadTarget{value, 1.0};
        samples.push_back(std::move(sample));
    }
    return samples;
}

// {
//   責務: [test_training: 分割の分離・hard mining・決定性・指標・不一致収集を検証する],
//   戻り値: []
// }
void test_training() {
    std::vector<TrainingSample> samples = synthetic(2000, 7);
    const TrainResult result = train_bad_move_model(samples, {}, "synthetic-v1");

    TrainConfig plain_config;
    plain_config.false_negative_boost = 1.0;
    plain_config.false_positive_boost = 1.0;
    const TrainResult plain = train_bad_move_model(samples, plain_config, "synthetic-v1");

    const auto test = held_out_generator(unseen_positions(samples), "gen_b");
    check(!test.empty(), "held-out generator set");
    const BadMoveMetrics mined = compute_metrics(result.model, unseen_positions(samples), 0.5);
    const BadMoveMetrics base = compute_metrics(plain.model, unseen_positions(samples), 0.5);
    check(result.mined_false_negatives > 0, "false negatives mined");
    check(mined.catastrophic_false_negative_rate && base.catastrophic_false_negative_rate &&
              *mined.catastrophic_false_negative_rate < *base.catastrophic_false_negative_rate,
          "mining reduces catastrophic false negatives");
    check(mined.ranking_accuracy && *mined.ranking_accuracy > 0.9, "ranking accuracy");
    check(mined.false_positive_rate && *mined.false_positive_rate < 0.2, "false positive rate");
    check(mined.expected_calibration_error.has_value(), "calibration");

    // 検証・テストの教師を変えても重みは変わらない。
    std::vector<TrainingSample> changed = samples;
    for (auto& sample : changed)
        if (sample.split != SplitName::training)
            sample.targets[0]->value = 1.0 - sample.targets[0]->value;
    check(train_bad_move_model(changed, {}, "synthetic-v1").model.weights == result.model.weights,
          "validation does not leak into weights");
    std::vector<TrainingSample> reversed(samples.rbegin(), samples.rend());
    check(train_bad_move_model(reversed, {}, "synthetic-v1").model.weights == result.model.weights,
          "input order independent");

    check(!result.model.trained[1] && result.model.trained[2], "risk head stays untrained without targets");
    const auto mistakes = collect_model_mistakes(result.model, samples, 0.5, {}, "synthetic", "v1");
    check(!mistakes.mistakes.empty() && mistakes.agreed > mistakes.mistakes.size(), "model mistakes");

    const auto path = std::filesystem::current_path() / "bad_move_model_test.ckpt";
    std::filesystem::remove(path);
    save_model(path, result.model);
    const BadMoveModel loaded = load_model(path);
    std::filesystem::remove(path);
    check(loaded.weights == result.model.weights && loaded.reliability == result.model.reliability &&
              loaded.trained == result.model.trained && loaded.architecture_id == kArchitectureId &&
              loaded.dataset_version == "synthetic-v1" && loaded.config_hash == result.model.config_hash &&
              loaded.epochs_run == result.model.epochs_run,
          "checkpoint round trip");

    const LearnedBadMoveEvaluator evaluator(loaded);
    const Position position = Position::startpos();
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const auto first = evaluator.evaluate(position, moves);
    const auto second = evaluator.evaluate(position, moves);
    validate_evaluation(moves, first);
    bool same = first.moves.size() == second.moves.size();
    for (std::size_t i = 0; same && i < first.moves.size(); ++i)
        same = first.moves[i].badness == second.moves[i].badness &&
               first.moves[i].confidence == second.moves[i].confidence;
    check(same, "deterministic evaluation");
    check(!first.moves.front().risk && first.moves.front().collapse, "optional heads");

    BadMoveModel unknown = loaded;
    unknown.architecture_id = "other";
    try {
        const LearnedBadMoveEvaluator rejected(unknown);
        check(false, "unknown architecture must be rejected");
    } catch (const std::invalid_argument&) {
    }
    try {
        static_cast<void>(train_bad_move_model({}, {}, "empty"));
        check(false, "empty training split must be rejected");
    } catch (const std::invalid_argument&) {
    }
}

} // namespace

// {
//   責務: [main: 学習型悪手評価器の試験を実行する],
//   戻り値: [code: 失敗が無ければ 0]
// }
int main() {
    test_teacher_targets();
    test_relabel_observation();
    test_training();
    return failures == 0 ? 0 : 1;
}
