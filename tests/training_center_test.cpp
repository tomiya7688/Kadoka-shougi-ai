#include "kadoka/training_center/training_center.hpp"

#include <cmath>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::training_center;

// {
//   責務: [require: Releaseでも条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_invalid: 処理が不正入力として拒否されることを確認する],
//   処理: [1: 処理を実行する] [2: invalid_argument が送出されることを確認する],
//   引数: [action: 検査する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [拒否されない場合は runtime_error]
// }
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_failure: 検査用の失敗1件を作る],
//   処理: [1: 必須項目を埋める] [2: 原因タグと種類を設定する],
//   引数: [id: 失敗ID] [state: 局面] [confidence: 失敗時の信頼度] [severity: 深刻度],
//   戻り値: [record: 失敗1件]
// }
FailureRecord make_failure(const std::string& id, const std::string& state, const double confidence,
                           const double severity) {
    FailureRecord record;
    record.failure_id = id;
    record.game = "shogi";
    record.state = state;
    record.actual_move = "7g7f";
    record.severity = severity;
    record.confidence_at_failure = confidence;
    record.kind = FailureKind::tactical_oversight;
    record.root_cause_tags = {"hanging-piece"};
    record.model_id = "lime-test";
    return record;
}

// {
//   責務: [test_schema_and_clusters: 失敗の schema・種類名・原因クラスタの追跡を検査する],
//   処理: [1: 不正な記録を拒否する] [2: 同じ原因が同じクラスタになり、違う原因は別になることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [検査が外れると runtime_error]
// }
void test_schema_and_clusters() {
    require(failure_kind_name(FailureKind::catastrophic_regression) == "catastrophic_regression", "kind name");

    auto bad = make_failure("f0", "s0", 0.5, 0.5);
    bad.severity = 1.5;
    expect_invalid([&] { validate_failure_record(bad); }, "severity out of range must be rejected");

    auto orphan = make_failure("f0", "s0", 0.5, 0.5);
    orphan.generator = "mutation:neighbor";
    expect_invalid([&] { validate_failure_record(orphan); }, "mutation without parent must be rejected");

    std::vector<FailureRecord> records;
    records.push_back(make_failure("f1", "s1", 0.5, 0.2));
    records.push_back(make_failure("f2", "s2", 0.5, 0.9));
    records.back().root_cause_tags = {"hanging-piece"};
    auto other = make_failure("f3", "s3", 0.5, 0.4);
    other.kind = FailureKind::endgame_weakness;
    records.push_back(other);

    const auto clusters = assign_clusters(records);
    require(records[0].cluster_id == records[1].cluster_id, "same cause must share a cluster");
    require(records[0].cluster_id != records[2].cluster_id, "different kind must be another cluster");
    require(clusters.size() == 2, "two clusters expected");
    for (const auto& cluster : clusters) {
        if (cluster.cluster_id == records[0].cluster_id) {
            require(cluster.member_ids.size() == 2, "cluster members");
            require(std::fabs(cluster.max_severity - 0.9) < 1e-12, "max severity");
        }
    }

    std::vector<FailureRecord> dup{make_failure("same", "s", 0.1, 0.1), make_failure("same", "t", 0.1, 0.1)};
    expect_invalid([&] { assign_clusters(dup); }, "duplicate failure_id must be rejected");
}

// {
//   責務: [test_hard_negatives: 高信頼の失敗が最優先になり、難例の性質が次に来ることを検査する],
//   処理: [1: 優先度の分類を確かめる] [2: 並びが優先度・深刻度・IDの順になることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [検査が外れると runtime_error]
// }
void test_hard_negatives() {
    auto confident = make_failure("hi", "s", 0.95, 0.1);
    auto flagged = make_failure("mid", "s", 0.2, 0.9);
    flagged.flags.close_margin = true;
    auto normal = make_failure("low", "s", 0.2, 0.9);

    require(classify_hard_negative(confident, 0.9) == HardNegativePriority::highest, "high confidence first");
    require(classify_hard_negative(flagged, 0.9) == HardNegativePriority::high, "flagged is high");
    require(classify_hard_negative(normal, 0.9) == HardNegativePriority::normal, "plain is normal");

    const std::vector<FailureRecord> records{normal, flagged, confident};
    const auto ids = mine_hard_negatives(records, 0.9);
    require(ids == std::vector<std::string>({"hi", "mid", "low"}), "mining order");
    expect_invalid([&] { mine_hard_negatives(records, 1.5); }, "threshold out of range");

    // 同点（優先度と深刻度が同じ）は失敗IDの順になり、空の入力は空の列を返す
    const std::vector<FailureRecord> tied{make_failure("hj", "s", 0.2, 0.5), make_failure("ha", "s", 0.2, 0.5)};
    require(mine_hard_negatives(tied, 0.9) == std::vector<std::string>({"ha", "hj"}), "tie broken by id");
    require(mine_hard_negatives(std::span<const FailureRecord>{}, 0.9).empty(), "empty input");
}

// {
//   責務: [test_variants_and_split: 変異の子が親の原因を引き継ぎ、親単位で区分され、重複局面を除くことを検査する],
//   処理: [1: 親と同じ局面・既出の局面を除く] [2: 子の親IDと区分の一致を確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [検査が外れると runtime_error]
// }
void test_variants_and_split() {
    const auto parent = make_failure("p-1", "base", 0.8, 0.5);
    const std::vector<MutationCandidate> candidates{
        {"base", "1g1f", "neighbor"},
        {"alt", "2g2f", "neighbor"},
        {"alt", "3g3f", "symmetry"},
        {"alt2", "9g9f", "symmetry"},
    };
    const auto children = generate_adversarial_variants(parent, candidates);
    require(children.size() == 2, "same-state and duplicate candidates must be removed");
    for (const auto& child : children) {
        require(child.parent_id == "p-1", "parent id");
        require(child.split == split_of_parent("p-1"), "split must follow the parent");
        require(child.root_cause_tags == parent.root_cause_tags, "cause inherited");
        require(child.difficulty == 1, "difficulty up by one");
        validate_failure_record(child);
    }
    require(children[0].failure_id == "p-1-m1", "child id");

    // 空候補は子を作らない（空の列を返す）
    require(generate_adversarial_variants(parent, std::span<const MutationCandidate>{}).empty(), "empty candidates");
}

// {
//   責務: [test_curriculum: 比率の合計・成功率による変化・難易度の上下・下限・不正な数値の拒否を検査する],
//   処理: [1: 比率が合計1で下限を守ることを確かめる] [2: 成功率が上がると敵対的比率が増えることを確かめる]
//        [3: 難易度が閾値で上下し上限で止まることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [検査が外れると runtime_error]
// }
void test_curriculum() {
    const CurriculumTuning tuning;
    const auto low = compute_curriculum_mix(0.1, tuning);
    const auto high = compute_curriculum_mix(0.9, tuning);
    const double sum =
        low.general_replay + low.recent_failures + low.historical_hard + low.generated_adversarial + low.random_audit;
    require(std::fabs(sum - 1.0) < 1e-9, "mix sums to 1");
    require(low.general_replay >= tuning.general_floor - 1e-12, "general floor kept");
    require(low.random_audit >= tuning.audit_floor - 1e-12, "audit floor kept");
    require(high.generated_adversarial > low.generated_adversarial, "adversarial grows with success");

    require(next_difficulty(2, 0.9, tuning) == 3, "difficulty up");
    require(next_difficulty(2, 0.1, tuning) == 1, "difficulty down");
    require(next_difficulty(0, 0.0, tuning) == 0, "difficulty floor");
    require(next_difficulty(tuning.max_difficulty, 1.0, tuning) == tuning.max_difficulty, "difficulty cap");

    CurriculumTuning bad;
    bad.down_threshold = 0.9;
    expect_invalid([&] { compute_curriculum_mix(0.5, bad); }, "down must be below up");
}

// {
//   責務: [test_regression_and_gate: 忘却の警告、一般化検査の全項目判定、A/B の採否を検査する],
//   処理: [1: 再発の数と警告を確かめる] [2: 1項目でも不合格なら昇格しないことを確かめる] [3: 基準を下回る改善を採らないことを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [検査が外れると runtime_error]
// }
void test_regression_and_gate() {
    const std::vector<RegressionEntry> entries{{"a", "c1", "v1"}, {"b", "c1", "v1"}, {"c", "c2", "v1"}};
    const std::map<std::string, bool> overcome{{"a", true}, {"b", false}, {"c", true}};
    const auto report = check_regression(entries, overcome, 0.2);
    require(report.reopened == std::vector<std::string>({"b"}), "reopened id");
    require(report.alarm, "forgetting alarm above limit");

    expect_invalid([&] { check_regression(entries, std::map<std::string, bool>{}, 0.2); },
                   "missing regression result must be rejected");

    GateInput input;
    input.adversarial_train = {90, 100};
    input.heldout_mutation = {70, 100};
    input.unseen_opponent = {60, 100};
    input.normal_league = {55, 100};
    input.regression_suite = {95, 100};
    const auto pass = evaluate_generalization_gate(input, GateThresholds{});
    require(pass.promote && pass.failed.empty(), "all five pass");

    input.heldout_mutation = {40, 100};
    const auto fail = evaluate_generalization_gate(input, GateThresholds{});
    require(!fail.promote, "one failure blocks promotion");
    require(fail.failed == std::vector<std::string>({"heldout_mutation"}), "failed item name");

    const auto accepted = decide_ab({60, 100}, {50, 100}, pass, 100);
    require(accepted.accept, "better and gated candidate is accepted");
    const auto worse = decide_ab({40, 100}, {50, 100}, pass, 100);
    require(!worse.accept, "candidate below baseline is rejected");
    const auto blocked = decide_ab({70, 100}, {50, 100}, fail, 100);
    require(!blocked.accept, "gate failure blocks A/B acceptance");
}

// {
//   責務: [test_manual_tuning_and_entries: 手動更新の入口、学習しない AI への拒否、探索・共有の I/F を検査する],
//   処理: [1: 採用された時だけ提案を反映し、学習しない AI は拒否する] [2: 仕様・生成物・Expert 情報の規則を確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [検査が外れると runtime_error]
// }
void test_manual_tuning_and_entries() {
    OfficialAiManifest manifest{"lime", "ライムちゃん", "310", "kadoka-base", true};
    CurriculumTuning current;
    CurriculumTuning proposed;
    proposed.adversarial_gain = 0.3;
    const AbDecision reject{false, "no"};
    const AbDecision accept{true, "yes"};
    require(apply_manual_tuning(manifest, current, proposed, reject).adversarial_gain == current.adversarial_gain,
            "rejected keeps current");
    require(apply_manual_tuning(manifest, current, proposed, accept).adversarial_gain == 0.3, "accepted applies");

    OfficialAiManifest fixed = manifest;
    fixed.learns = false;
    expect_invalid([&] { apply_manual_tuning(fixed, current, proposed, accept); },
                   "AI without learning must not take tuning");

    ExploiterSpec spec{"ex1", "rival", 2, false};
    require(!may_join_league(spec), "exploiter must not join without approval");
    spec.promoted = true;
    require(may_join_league(spec), "approved exploiter may join");

    std::vector<FailureRecord> records{make_failure("r1", "S", 0.8, 0.5), make_failure("r2", "T", 0.3, 0.5)};
    records[1].status = FailureStatus::reopened;
    const auto feedback = build_expert_feedback("S", records);
    require(feedback.similarity == 1.0, "exact match similarity");
    require(feedback.hard_confidence == 0.8, "max confidence");
    require(feedback.regression_warnings == std::vector<std::string>({"r2"}), "regression warning");

    const std::vector<TrainingArtifact> artifacts{
        {"art-b", ArtifactKind::regression_test, "lime", "1", "h1", 2, {}},
        {"art-a", ArtifactKind::hard_position_pack, "lime", "1", "h2", 3, {}},
    };
    const auto applied = select_artifacts(artifacts, ConsumerPolicy{{ArtifactKind::hard_position_pack}, 0.1});
    require(applied.size() == 1 && applied[0].artifact_id == "art-a", "only allowed kinds are applied");

    const auto hash1 = tuning_hash(current);
    require(hash1 == tuning_hash(current), "hash is stable");
    require(hash1 != tuning_hash(proposed), "hash changes with values");
}

} // namespace

int main() {
    try {
        test_schema_and_clusters();
        test_hard_negatives();
        test_variants_and_split();
        test_curriculum();
        test_regression_and_gate();
        test_manual_tuning_and_entries();
    } catch (const std::exception& error) {
        std::cerr << "training_center_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
