#include "kadoka/training_center/training_center.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>

namespace kadoka::training_center {
namespace {

// {
//   責務: [require_unit: 値が有限かつ0以上1以下であることを確認する],
//   処理: [1: 有限性と範囲を検査する],
//   引数: [value: 検査する値] [name: エラーに含める項目名],
//   戻り値: [],
//   エラー: [範囲外または非有限なら invalid_argument]
// }
void require_unit(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
}

// {
//   責務: [require_nonempty: 文字列が空でないことを確認する],
//   処理: [1: 空なら拒否する],
//   引数: [value: 検査する文字列] [name: エラーに含める項目名],
//   戻り値: [],
//   エラー: [空なら invalid_argument]
// }
void require_nonempty(const std::string& value, const std::string_view name) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
}

// {
//   責務: [fnv1a64: 文字列の FNV-1a 64bit ハッシュを求める],
//   処理: [1: 各バイトを XOR してから素数を掛ける],
//   引数: [text: 対象の文字列],
//   戻り値: [hash: 64bit のハッシュ値],
//   エラー: [なし]
// }
std::uint64_t fnv1a64(const std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : text) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: [require_match_tally: 勝敗数が対局数以下であることを確認する],
//   処理: [1: 勝ち数が対局数を超えないかを検査する],
//   引数: [tally: 検査する勝敗数] [name: エラーに含める項目名],
//   戻り値: [],
//   エラー: [勝ち数が対局数を超える場合 invalid_argument]
// }
void require_match_tally(const MatchTally& tally, const std::string_view name) {
    if (tally.wins > tally.games)
        throw std::invalid_argument(std::string(name) + " wins must not exceed games");
}

// {
//   責務: [win_rate: 勝敗数から勝率を求める（対局数0なら0）],
//   処理: [1: 対局数が0なら0を返す] [2: 勝ち数÷対局数を返す],
//   引数: [tally: 勝敗数],
//   戻り値: [rate: 勝率],
//   エラー: [なし]
// }
double win_rate(const MatchTally& tally) {
    return tally.games == 0 ? 0.0 : static_cast<double>(tally.wins) / static_cast<double>(tally.games);
}

// {
//   責務: [clamp_value: 値を下限と上限の間に収める],
//   処理: [1: 下限未満なら下限、上限超えなら上限を返す],
//   引数: [value: 値] [low: 下限] [high: 上限],
//   戻り値: [clamped: 収めた値],
//   エラー: [なし]
// }
double clamp_value(const double value, const double low, const double high) {
    return std::min(std::max(value, low), high);
}

} // namespace

std::string_view failure_kind_name(const FailureKind kind) {
    switch (kind) {
    case FailureKind::tactical_oversight:
        return "tactical_oversight";
    case FailureKind::horizon_search:
        return "horizon_search";
    case FailureKind::evaluation_error:
        return "evaluation_error";
    case FailureKind::move_ordering_budget:
        return "move_ordering_budget";
    case FailureKind::opening_weakness:
        return "opening_weakness";
    case FailureKind::endgame_weakness:
        return "endgame_weakness";
    case FailureKind::time_management:
        return "time_management";
    case FailureKind::uncertainty_calibration:
        return "uncertainty_calibration";
    case FailureKind::opponent_exploit:
        return "opponent_exploit";
    case FailureKind::distribution_shift:
        return "distribution_shift";
    case FailureKind::representation:
        return "representation";
    case FailureKind::catastrophic_regression:
        return "catastrophic_regression";
    }
    throw std::invalid_argument("unknown FailureKind");
}

void validate_failure_record(const FailureRecord& record) {
    require_nonempty(record.failure_id, "failure_id");
    require_nonempty(record.game, "game");
    require_nonempty(record.state, "state");
    require_nonempty(record.actual_move, "actual_move");
    require_unit(record.severity, "severity");
    require_unit(record.confidence_at_failure, "confidence_at_failure");
    if (record.difficulty < 0)
        throw std::invalid_argument("difficulty must not be negative");
    for (const auto& tag : record.root_cause_tags)
        require_nonempty(tag, "root_cause_tags");
    // 変異の子は親を持ち、親を自分自身に指定しない
    if (record.generator.rfind("mutation", 0) == 0) {
        require_nonempty(record.parent_id, "parent_id");
        if (record.parent_id == record.failure_id)
            throw std::invalid_argument("parent_id must differ from failure_id");
    }
}

std::vector<FailureCluster> assign_clusters(std::span<FailureRecord> records) {
    // 1: 全件を検査し、失敗IDの重複を拒否する
    std::set<std::string> ids;
    for (const auto& record : records) {
        validate_failure_record(record);
        if (!ids.insert(record.failure_id).second)
            throw std::invalid_argument("duplicate failure_id: " + record.failure_id);
    }

    // 2: ゲーム名・種類・整列済みの原因タグからクラスタIDを決め、クラスタに集める
    std::map<std::string, FailureCluster> clusters;
    for (auto& record : records) {
        std::vector<std::string> tags = record.root_cause_tags;
        std::sort(tags.begin(), tags.end());
        std::string key = record.game + "\n" + std::string(failure_kind_name(record.kind));
        for (const auto& tag : tags)
            key += "\n" + tag;

        record.cluster_id = "cluster-" + fnv1a_hex(key);
        auto& cluster = clusters[record.cluster_id];
        cluster.cluster_id = record.cluster_id;
        cluster.kind = record.kind;
        cluster.member_ids.push_back(record.failure_id);
        cluster.max_severity = std::max(cluster.max_severity, record.severity);
    }

    // 3: 所属IDを整列し、クラスタIDの順に返す
    std::vector<FailureCluster> result;
    result.reserve(clusters.size());
    for (auto& [id, cluster] : clusters) {
        std::sort(cluster.member_ids.begin(), cluster.member_ids.end());
        result.push_back(std::move(cluster));
    }
    return result;
}

HardNegativePriority classify_hard_negative(const FailureRecord& record, const double high_confidence) {
    require_unit(high_confidence, "high_confidence");
    if (record.confidence_at_failure >= high_confidence)
        return HardNegativePriority::highest;
    const auto& flags = record.flags;
    if (flags.close_margin || flags.look_alike || flags.shallow_wrong || flags.experts_disagree)
        return HardNegativePriority::high;
    return HardNegativePriority::normal;
}

std::vector<std::string> mine_hard_negatives(std::span<const FailureRecord> records, const double high_confidence) {
    require_unit(high_confidence, "high_confidence");

    // 1: 各失敗の優先度を決める。優先度が高いほど先、同じなら深刻度が大きいほど先
    std::vector<std::tuple<int, double, std::string>> ranked;
    ranked.reserve(records.size());
    for (const auto& record : records) {
        const auto priority = classify_hard_negative(record, high_confidence);
        ranked.emplace_back(static_cast<int>(priority), -record.severity, record.failure_id);
    }

    // 2: 優先度・深刻度・IDの順に整列し、IDの列を返す
    std::sort(ranked.begin(), ranked.end());
    std::vector<std::string> ids;
    ids.reserve(ranked.size());
    for (const auto& entry : ranked)
        ids.push_back(std::get<2>(entry));
    return ids;
}

SplitKind split_of_parent(const std::string_view parent_id) {
    return fnv1a64(parent_id) % 5 == 0 ? SplitKind::heldout : SplitKind::training;
}

std::vector<FailureRecord> generate_adversarial_variants(const FailureRecord& parent,
                                                         std::span<const MutationCandidate> candidates) {
    validate_failure_record(parent);

    // 1: 候補を順に見て、親と同じ局面・既出の局面を除く
    std::set<std::string> seen{parent.state};
    std::vector<FailureRecord> children;
    const auto split = split_of_parent(parent.failure_id);
    for (const auto& candidate : candidates) {
        require_nonempty(candidate.state, "mutation state");
        require_nonempty(candidate.move, "mutation move");
        require_nonempty(candidate.mutation_tag, "mutation_tag");
        if (!seen.insert(candidate.state).second)
            continue;

        // 2: 子は親の原因と種類を引き継ぎ、親IDと変異の種類を記録する。区分は親から決める
        FailureRecord child = parent;
        child.failure_id = parent.failure_id + "-m" + std::to_string(children.size() + 1);
        child.cluster_id.clear();
        child.state = candidate.state;
        child.actual_move = candidate.move;
        child.generator = "mutation:" + candidate.mutation_tag;
        child.parent_id = parent.failure_id;
        child.difficulty = parent.difficulty + 1;
        child.split = split;
        child.status = FailureStatus::unresolved;
        children.push_back(std::move(child));
    }
    return children;
}

void validate_exploiter(const ExploiterSpec& spec) {
    require_nonempty(spec.exploiter_id, "exploiter_id");
    require_nonempty(spec.target_ai_id, "target_ai_id");
    if (spec.lifetime_rounds < 1)
        throw std::invalid_argument("lifetime_rounds must be at least 1");
}

bool may_join_league(const ExploiterSpec& spec) {
    validate_exploiter(spec);
    return spec.promoted;
}

void validate_tuning(const CurriculumTuning& tuning) {
    require_unit(tuning.adversarial_base, "adversarial_base");
    require_unit(tuning.adversarial_gain, "adversarial_gain");
    require_unit(tuning.adversarial_min, "adversarial_min");
    require_unit(tuning.adversarial_max, "adversarial_max");
    require_unit(tuning.general_floor, "general_floor");
    require_unit(tuning.audit_floor, "audit_floor");
    require_unit(tuning.up_threshold, "up_threshold");
    require_unit(tuning.down_threshold, "down_threshold");
    if (tuning.adversarial_min > tuning.adversarial_max)
        throw std::invalid_argument("adversarial_min must not exceed adversarial_max");
    // 下限の和が1未満でないと、残りの配分ができない
    if (tuning.adversarial_max + tuning.general_floor + tuning.audit_floor >= 1.0)
        throw std::invalid_argument("floors and adversarial_max must sum to less than 1");
    if (tuning.down_threshold >= tuning.up_threshold)
        throw std::invalid_argument("down_threshold must be below up_threshold");
    if (tuning.max_difficulty < 0)
        throw std::invalid_argument("max_difficulty must not be negative");
}

CurriculumMix compute_curriculum_mix(const double success_rate, const CurriculumTuning& tuning) {
    require_unit(success_rate, "success_rate");
    validate_tuning(tuning);

    // 1: 敵対的比率を基準と成功率の一次式で求め、上下限で挟む
    const double adversarial = clamp_value(tuning.adversarial_base + tuning.adversarial_gain * success_rate,
                                           tuning.adversarial_min, tuning.adversarial_max);
    const double remaining = 1.0 - adversarial;

    // 2: 通常リプレイと監査には下限を置き、残りを固定の配分で分ける（最近の失敗 25 : 過去の難例 20）
    CurriculumMix mix;
    mix.generated_adversarial = adversarial;
    mix.general_replay = std::max(tuning.general_floor, 0.40 * remaining);
    mix.random_audit = std::max(tuning.audit_floor, 0.15 * remaining);
    const double rest = 1.0 - adversarial - mix.general_replay - mix.random_audit;
    if (rest < 0.0)
        throw std::invalid_argument("curriculum shares exceed the whole batch");
    mix.recent_failures = rest * 0.25 / 0.45;
    mix.historical_hard = rest * 0.20 / 0.45;

    // 3: 合計が1になることを確かめる
    const double total =
        mix.general_replay + mix.recent_failures + mix.historical_hard + mix.generated_adversarial + mix.random_audit;
    if (std::fabs(total - 1.0) > 1e-9)
        throw std::logic_error("curriculum mix must sum to 1");
    return mix;
}

int next_difficulty(const int current, const double success_rate, const CurriculumTuning& tuning) {
    require_unit(success_rate, "success_rate");
    validate_tuning(tuning);
    if (current < 0)
        throw std::invalid_argument("current difficulty must not be negative");

    // 1: 成功率が上の閾値以上なら上げ、下の閾値未満なら下げる
    int next = current;
    if (success_rate >= tuning.up_threshold)
        next = current + 1;
    else if (success_rate < tuning.down_threshold)
        next = current - 1;

    // 2: 0以上、上限以下に収める
    return std::clamp(next, 0, tuning.max_difficulty);
}

RegressionReport check_regression(std::span<const RegressionEntry> entries, const std::map<std::string, bool>& overcome,
                                  const double max_forgetting_rate) {
    require_unit(max_forgetting_rate, "max_forgetting_rate");

    // 1: 各回帰項目の結果を探し、無い項目は拒否する。克服できなかった項目を再発とする
    RegressionReport report;
    for (const auto& entry : entries) {
        const auto found = overcome.find(entry.failure_id);
        if (found == overcome.end())
            throw std::invalid_argument("missing regression result: " + entry.failure_id);
        if (!found->second)
            report.reopened.push_back(entry.failure_id);
    }

    // 2: 忘却率を再発数÷件数で求め、上限を超えたら警告する
    report.checked = entries.size();
    report.forgetting_rate =
        report.checked == 0 ? 0.0 : static_cast<double>(report.reopened.size()) / static_cast<double>(report.checked);
    report.alarm = report.forgetting_rate > max_forgetting_rate;
    return report;
}

GateDecision evaluate_generalization_gate(const GateInput& input, const GateThresholds& thresholds) {
    require_unit(thresholds.min_rate, "min_rate");
    require_unit(thresholds.normal_min_rate, "normal_min_rate");
    require_unit(thresholds.regression_min_rate, "regression_min_rate");
    require_match_tally(input.adversarial_train, "adversarial_train");
    require_match_tally(input.heldout_mutation, "heldout_mutation");
    require_match_tally(input.unseen_opponent, "unseen_opponent");
    require_match_tally(input.normal_league, "normal_league");
    require_match_tally(input.regression_suite, "regression_suite");

    // 1: 5 項目それぞれについて、対局数と勝率の下限を見る。通常リーグと回帰は別の下限を使う
    GateDecision decision;
    const auto check = [&](const std::string& name, const MatchTally& tally, const double min_rate) {
        if (tally.games < thresholds.min_games || win_rate(tally) < min_rate)
            decision.failed.push_back(name);
    };
    check("adversarial_train", input.adversarial_train, thresholds.min_rate);
    check("heldout_mutation", input.heldout_mutation, thresholds.min_rate);
    check("unseen_opponent", input.unseen_opponent, thresholds.min_rate);
    check("normal_league", input.normal_league, thresholds.normal_min_rate);
    check("regression_suite", input.regression_suite, thresholds.regression_min_rate);

    // 2: 不合格が1つも無い時だけ昇格とする
    decision.promote = decision.failed.empty();
    return decision;
}

AbDecision decide_ab(const MatchTally candidate, const MatchTally baseline, const GateDecision& gate,
                     const std::size_t min_games) {
    require_match_tally(candidate, "candidate");
    require_match_tally(baseline, "baseline");

    // 1: 両方の対局数が足りなければ採らない
    if (candidate.games < min_games || baseline.games < min_games)
        return {false, "対局数が最小数に届かないため採用しない"};

    // 2: 候補の勝率が基準を下回る改善は採らない
    if (win_rate(candidate) < win_rate(baseline))
        return {false, "候補の勝率が基準を下回るため採用しない"};

    // 3: 一般化検査が昇格でなければ採らない
    if (!gate.promote) {
        std::string reason = "一般化検査で不合格:";
        for (const auto& name : gate.failed)
            reason += " " + name;
        return {false, reason};
    }
    return {true, "勝率が基準以上で、一般化検査を通過したため採用する"};
}

CurriculumTuning apply_manual_tuning(const OfficialAiManifest& manifest, const CurriculumTuning& current,
                                     const CurriculumTuning& proposed, const AbDecision& decision) {
    // 1: 学習・調整しない AI へは数値の更新入口を使わせない
    validate_manifest(manifest);
    if (!manifest.learns)
        throw std::invalid_argument("apply_manual_tuning is only for AIs that learn or adjust from results");

    // 2: 両方の数値を検査する
    validate_tuning(current);
    validate_tuning(proposed);

    // 3: 採用されていなければ現在の数値を保つ。採用された時だけ提案を返す（自動では呼ばない）
    return decision.accept ? proposed : current;
}

void validate_manifest(const OfficialAiManifest& manifest) {
    require_nonempty(manifest.ai_id, "ai_id");
    require_nonempty(manifest.display_name, "display_name");
    require_nonempty(manifest.parent_issue, "parent_issue");
    require_nonempty(manifest.base_component, "base_component");
}

std::string fnv1a_hex(const std::string_view text) {
    static constexpr char digits[] = "0123456789abcdef";
    const std::uint64_t hash = fnv1a64(text);
    std::string hex(16, '0');
    for (int i = 0; i < 16; ++i)
        hex[static_cast<std::size_t>(15 - i)] = digits[(hash >> (4 * i)) & 0xF];
    return hex;
}

std::string tuning_hash(const CurriculumTuning& tuning) {
    // 固定の書式で並べ、同じ数値なら同じ文字列にする
    char buffer[512];
    std::snprintf(buffer, sizeof(buffer),
                  "adv_base=%.9g;adv_gain=%.9g;adv_min=%.9g;adv_max=%.9g;gen_floor=%.9g;audit_floor=%.9g;"
                  "up=%.9g;down=%.9g;max_diff=%d",
                  tuning.adversarial_base, tuning.adversarial_gain, tuning.adversarial_min, tuning.adversarial_max,
                  tuning.general_floor, tuning.audit_floor, tuning.up_threshold, tuning.down_threshold,
                  tuning.max_difficulty);
    return fnv1a_hex(buffer);
}

ExpertFeedback build_expert_feedback(const std::string_view query_state, std::span<const FailureRecord> records) {
    if (query_state.empty())
        throw std::invalid_argument("query_state must not be empty");

    // 1: 局面が完全に一致する失敗を集める。類似度は一致の有無（1か0）
    ExpertFeedback feedback;
    std::set<std::string> signatures;
    std::set<std::string> warnings;
    for (const auto& record : records) {
        if (record.status == FailureStatus::reopened)
            warnings.insert(record.failure_id);
        if (record.state != query_state)
            continue;
        feedback.similarity = 1.0;
        feedback.hard_confidence = std::max(feedback.hard_confidence, record.confidence_at_failure);
        for (const auto& tag : record.root_cause_tags)
            signatures.insert(tag);
    }

    // 2: 署名と警告を整列済みの列にする
    feedback.known_signatures.assign(signatures.begin(), signatures.end());
    feedback.regression_warnings.assign(warnings.begin(), warnings.end());
    return feedback;
}

std::vector<AppliedArtifact> select_artifacts(std::span<const TrainingArtifact> artifacts,
                                              const ConsumerPolicy& policy) {
    if (!std::isfinite(policy.weight) || policy.weight <= 0.0 || policy.weight > 1.0)
        throw std::invalid_argument("policy weight must be finite and within (0, 1]");

    // 1: 生成物のIDの重複を拒否し、方針の種類に合うものだけを残す
    std::set<std::string> ids;
    std::vector<AppliedArtifact> applied;
    for (const auto& artifact : artifacts) {
        require_nonempty(artifact.artifact_id, "artifact_id");
        if (!ids.insert(artifact.artifact_id).second)
            throw std::invalid_argument("duplicate artifact_id: " + artifact.artifact_id);
        const bool allowed =
            std::find(policy.allowed.begin(), policy.allowed.end(), artifact.kind) != policy.allowed.end();
        if (allowed)
            applied.push_back(AppliedArtifact{artifact.artifact_id, policy.weight});
    }

    // 2: IDの順に整列して返す
    std::sort(applied.begin(), applied.end(),
              [](const AppliedArtifact& a, const AppliedArtifact& b) { return a.artifact_id < b.artifact_id; });
    return applied;
}

} // namespace kadoka::training_center
