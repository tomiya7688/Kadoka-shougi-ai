#include "kadoka/yuna/privilege.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::yuna {
namespace {

constexpr double kDistributionTolerance = 1e-6;
constexpr double kKlFloor = 1e-12;

/* {"責務": "require: 条件が偽なら不正入力として例外を送出する", "処理": ["1: 条件が偽なら invalid_argument を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "エラー": "期待条件が偽なら invalid_argument"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {"責務": "require_finite_nonnegative: 値が有限かつ0以上であることを確認する", "処理": ["1: 有限性と非負を検査する"], "引数": {"value": "検査する値", "name": "エラーに含める名前"}, "戻り値": {}, "エラー": "負または非有限なら invalid_argument"} */
void require_finite_nonnegative(const double value, const std::string& name) {
    require(std::isfinite(value) && value >= 0.0, name + " は0以上の有限値である必要があります");
}

/* {"責務": "require_distribution: 確率分布が空でなく、非負かつ合計1であることを確認する", "処理": ["1: 空でないかを検査する", "2: 各値の有限性と非負を検査する", "3: 合計が1に近いかを検査する"], "引数": {"distribution": "検査する分布", "name": "エラーに含める名前"}, "戻り値": {}, "エラー": "不正な分布は invalid_argument"} */
void require_distribution(const std::vector<double>& distribution, const std::string& name) {
    require(!distribution.empty(), name + " は空にできません");
    double sum = 0.0;
    for (const double p : distribution) {
        require(std::isfinite(p) && p >= 0.0, name + " の値は0以上の有限値である必要があります");
        sum += p;
    }
    require(std::abs(sum - 1.0) <= kDistributionTolerance, name + " の合計は1である必要があります");
}

/* {"責務": "weighted_average_target: 重み付きで複数の target を平均する", "処理": ["1: policy の長さが揃っているかを検査する", "2: 重みの総和で各項目を平均する", "3: wdl の各要素を平均する"], "引数": {"items": "重みと target の組", "total_weight": "重みの総和（0より大きいこと）"}, "戻り値": {"target": "平均した target（disagreement は呼び出し側が設定する）"}, "エラー": "policy の長さが揃わない場合は invalid_argument"} */
TeacherTarget weighted_average_target(const std::vector<std::pair<double, const TeacherTarget*>>& items,
                                      const double total_weight) {
    TeacherTarget result;
    result.soft_policy.assign(items.front().second->soft_policy.size(), 0.0);
    result.value = 0.0;
    result.wdl = {0.0, 0.0, 0.0};
    result.confidence = 0.0;
    result.disagreement = 0.0;
    for (const auto& [weight, target] : items) {
        require(target->soft_policy.size() == result.soft_policy.size(), "policy の長さが一致しません");
        const double w = weight / total_weight;
        for (std::size_t i = 0; i < result.soft_policy.size(); ++i)
            result.soft_policy[i] += w * target->soft_policy[i];
        result.value += w * target->value;
        for (std::size_t i = 0; i < 3; ++i)
            result.wdl[i] += w * target->wdl[i];
        result.confidence += w * target->confidence;
    }
    return result;
}

/* {"責務": "json_escape: 文字列を JSON の文字列リテラルの中身として安全にエスケープする", "処理": ["1: 引用符と円記号をエスケープする", "2: 制御文字を \\u 形式にする"], "引数": {"text": "対象の文字列"}, "戻り値": {"escaped": "エスケープ済みの文字列"}, "副作用": "なし"} */
std::string json_escape(const std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (const char c : text) {
        const auto code = static_cast<unsigned char>(c);
        if (c == '"') {
            escaped += "\\\"";
        } else if (c == '\\') {
            escaped += "\\\\";
        } else if (code < 0x20) {
            char buffer[7];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(code));
            escaped += buffer;
        } else {
            escaped += c;
        }
    }
    return escaped;
}

} /* 無名 namespace の終わり */

const std::vector<TaggedField>& DeployInput::fields() const noexcept {
    return fields_;
}

std::vector<double> DeployInput::flatten() const {
    std::vector<double> values;
    for (const auto& field : fields_)
        values.insert(values.end(), field.values.begin(), field.values.end());
    return values;
}

DeployInput::DeployInput(std::vector<TaggedField> fields) : fields_(std::move(fields)) {}

DeployInput bind_deploy_input(const DeploySchema& schema, const std::vector<TaggedField>& fields) {
    require(fields.size() == schema.fields.size(), "要素数がスキーマと一致しません");
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto& field = fields[i];
        require(field.visibility == Visibility::deploy_visible,
                "DEPLOY_VISIBLE 以外の要素は本番入力に使えません: " + field.name);
    }
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto& field = fields[i];
        const auto& spec = schema.fields[i];
        require(field.name == spec.name, "要素名がスキーマの順序と一致しません: " + field.name);
        require(field.values.size() == spec.size, "要素の長さがスキーマと一致しません: " + field.name);
        for (const double v : field.values)
            require(std::isfinite(v), "要素に非有限値があります: " + field.name);
    }
    return DeployInput(fields);
}

std::string visibility_name(const Visibility visibility) {
    switch (visibility) {
    case Visibility::deploy_visible:
        return "DEPLOY_VISIBLE";
    case Visibility::train_privileged:
        return "TRAIN_PRIVILEGED";
    case Visibility::post_game_only:
        return "POST_GAME_ONLY";
    case Visibility::teacher_internal:
        return "TEACHER_INTERNAL";
    case Visibility::target_only:
        return "TARGET_ONLY";
    }
    throw std::invalid_argument("未知の可視性クラスです");
}

void validate_target(const TeacherTarget& target) {
    require_distribution(target.soft_policy, "soft_policy");
    require_distribution(std::vector<double>(target.wdl.begin(), target.wdl.end()), "wdl");
    require(std::isfinite(target.value) && target.value >= -1.0 && target.value <= 1.0,
            "value は -1 から 1 の範囲である必要があります");
    require(std::isfinite(target.confidence) && target.confidence >= 0.0 && target.confidence <= 1.0,
            "confidence は 0 から 1 の範囲である必要があります");
    require_finite_nonnegative(target.disagreement, "disagreement");
}

double normalized_entropy(const std::vector<double>& distribution) {
    require_distribution(distribution, "分布");
    if (distribution.size() <= 1)
        return 0.0;
    double entropy = 0.0;
    for (const double p : distribution) {
        if (p > 0.0)
            entropy -= p * std::log(p);
    }
    return std::clamp(entropy / std::log(static_cast<double>(distribution.size())), 0.0, 1.0);
}

double policy_kl(const std::vector<double>& teacher, const std::vector<double>& student) {
    require_distribution(teacher, "教師の分布");
    require_distribution(student, "生徒の分布");
    require(teacher.size() == student.size(), "教師と生徒の分布の長さが一致しません");
    double kl = 0.0;
    for (std::size_t i = 0; i < teacher.size(); ++i) {
        const double p = teacher[i];
        if (p > 0.0)
            kl += p * std::log(p / std::max(student[i], kKlFloor));
    }
    return std::max(kl, 0.0);
}

double confidence_weight(const TeacherTarget& target) {
    validate_target(target);
    return target.confidence / (1.0 + target.disagreement);
}

double distillation_loss(const TeacherTarget& target, const StudentOutput& student, const double policy_weight,
                         const double value_weight) {
    validate_target(target);
    require_finite_nonnegative(policy_weight, "policy_weight");
    require_finite_nonnegative(value_weight, "value_weight");
    const double kl = policy_kl(target.soft_policy, student.policy);
    const double value_error = target.value - student.value;
    const double weighted = policy_weight * kl + value_weight * value_error * value_error;
    return confidence_weight(target) * weighted;
}

double outcome_loss(const double game_value, const StudentOutput& student) {
    require(std::isfinite(game_value) && game_value >= -1.0 && game_value <= 1.0,
            "対局結果は -1 から 1 の有限値である必要があります");
    const double error = game_value - student.value;
    return error * error;
}

double student_uncertainty(const std::vector<double>& policy, const double disagreement) {
    require_finite_nonnegative(disagreement, "disagreement");
    const double entropy_part = normalized_entropy(policy);
    const double disagreement_part = std::min(1.0, disagreement);
    return 0.5 * (entropy_part + disagreement_part);
}

bool should_consult_expert(const StudentOutput& output, const double threshold) {
    require(std::isfinite(threshold) && threshold >= 0.0 && threshold <= 1.0,
            "閾値は 0 から 1 の有限値である必要があります");
    return output.uncertainty > threshold;
}

TeacherTarget committee_target(const std::vector<TeacherVote>& votes) {
    require(!votes.empty(), "合議には1つ以上の Teacher が必要です");
    std::vector<double> weights;
    weights.reserve(votes.size());
    double total_weight = 0.0;
    for (const auto& vote : votes) {
        validate_target(vote.target);
        require(vote.target.soft_policy.size() == votes.front().target.soft_policy.size(),
                "Teacher 間で policy の長さが一致しません");
        require_finite_nonnegative(vote.calibration, "calibration");
        require_finite_nonnegative(vote.historical_strength, "historical_strength");
        require_finite_nonnegative(vote.domain_specialization, "domain_specialization");
        /* 探索量（search_budget）は記録用であり重みには使わない。重みの扱いは #316 の実測後に決める。 */
        const double weight =
            vote.calibration * vote.historical_strength * vote.domain_specialization * vote.target.confidence;
        weights.push_back(weight);
        total_weight += weight;
    }
    require(total_weight > 0.0, "全 Teacher の重みの総和が0です");

    std::vector<std::pair<double, const TeacherTarget*>> items;
    items.reserve(votes.size());
    for (std::size_t i = 0; i < votes.size(); ++i)
        items.emplace_back(weights[i], &votes[i].target);
    TeacherTarget combined = weighted_average_target(items, total_weight);

    /* 不一致は、policy の L1 距離の半分（0から1）と value の平均的な散らばり（0から1）の和として残す。 */
    double policy_spread = 0.0;
    double value_spread = 0.0;
    for (std::size_t i = 0; i < votes.size(); ++i) {
        const double w = weights[i] / total_weight;
        double l1 = 0.0;
        for (std::size_t j = 0; j < combined.soft_policy.size(); ++j)
            l1 += std::abs(votes[i].target.soft_policy[j] - combined.soft_policy[j]);
        policy_spread += w * 0.5 * l1;
        value_spread += w * std::abs(votes[i].target.value - combined.value) * 0.5;
    }
    combined.disagreement = policy_spread + value_spread;
    return combined;
}

PrivilegedSample reanalyze_sample(const PrivilegedSample& original, const TeacherTarget& new_target,
                                  const std::string& relabel_teacher_id, const std::string& relabel_version) {
    const bool has_outcome = std::any_of(original.fields.begin(), original.fields.end(), [](const TaggedField& f) {
        return f.name == "final_result" && f.visibility == Visibility::post_game_only;
    });
    require(has_outcome, "再解析には POST_GAME_ONLY の final_result が必要です");
    require(!relabel_teacher_id.empty(), "relabel の教師 ID は空にできません");
    require(!relabel_version.empty(), "relabel の版は空にできません");
    validate_target(new_target);

    PrivilegedSample relabeled = original;
    relabeled.target = new_target;
    if (relabeled.metadata.provenance.empty())
        relabeled.metadata.provenance.push_back("original:" + original.metadata.teacher_id);
    relabeled.metadata.provenance.push_back("relabel:" + relabel_teacher_id + "@" + relabel_version);
    return relabeled;
}

double target_difficulty(const TeacherTarget& target) {
    validate_target(target);
    return normalized_entropy(target.soft_policy) + target.disagreement;
}

std::vector<std::size_t> select_curriculum_indices(const std::vector<TeacherTarget>& targets,
                                                   const CurriculumStage& stage) {
    require(std::isfinite(stage.max_difficulty), "max_difficulty は有限値である必要があります");
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        if (target_difficulty(targets[i]) <= stage.max_difficulty)
            indices.push_back(i);
    }
    return indices;
}

double curriculum_limit(const std::size_t stage, const std::size_t total_stages, const double start, const double end) {
    require(total_stages >= 1, "総段階数は1以上である必要があります");
    require(stage <= total_stages, "段階番号が総段階数を超えています");
    require(std::isfinite(start) && std::isfinite(end), "上限の値は有限値である必要があります");
    const double ratio = static_cast<double>(stage) / static_cast<double>(total_stages);
    return start + (end - start) * ratio;
}

TeacherTarget belief_target(const std::vector<HiddenStateSample>& samples) {
    require(!samples.empty(), "belief target には標本が1つ以上必要です");
    std::vector<std::pair<double, const TeacherTarget*>> items;
    double total_weight = 0.0;
    double disagreement_sum = 0.0;
    for (const auto& sample : samples) {
        require(sample.consistent_with_observation, "公開情報と整合しない標本は belief target に混ぜられません");
        require_finite_nonnegative(sample.weight, "標本の重み");
        validate_target(sample.target);
        items.emplace_back(sample.weight, &sample.target);
        total_weight += sample.weight;
        disagreement_sum += sample.weight * sample.target.disagreement;
    }
    require(total_weight > 0.0, "標本の重みの総和が0です");
    TeacherTarget belief = weighted_average_target(items, total_weight);
    belief.disagreement = disagreement_sum / total_weight;
    return belief;
}

std::vector<AblationRow> privilege_ablation(const double baseline_elo, const std::vector<AblationEntry>& entries) {
    require(std::isfinite(baseline_elo), "基準 Elo は有限値である必要があります");
    std::vector<AblationRow> rows;
    rows.reserve(entries.size());
    for (const auto& entry : entries) {
        require(!entry.name.empty(), "構成名は空にできません");
        require(std::isfinite(entry.elo), "Elo は有限値である必要があります: " + entry.name);
        require(std::isfinite(entry.teacher_compute_hours) && entry.teacher_compute_hours > 0.0,
                "teacher_compute_hours は正の有限値である必要があります: " + entry.name);
        const double gain = entry.elo - baseline_elo;
        rows.push_back(AblationRow{entry.name, gain, gain / entry.teacher_compute_hours});
    }
    return rows;
}

GateResult evaluate_strength_gate(const GateInput& input) {
    require(std::isfinite(input.student_elo) && std::isfinite(input.baseline_elo), "Elo は有限値である必要があります");
    require(std::isfinite(input.student_latency_ms) && input.student_latency_ms >= 0.0,
            "Student の推論時間は0以上の有限値である必要があります");
    require(std::isfinite(input.baseline_latency_ms) && input.baseline_latency_ms >= 0.0,
            "基準 AI の推論時間は0以上の有限値である必要があります");
    require(std::isfinite(input.deploy_latency_budget_ms) && input.deploy_latency_budget_ms > 0.0,
            "本番の時間上限は正の有限値である必要があります");
    require(std::isfinite(input.min_elo_gain), "Elo 増分の下限は有限値である必要があります");

    if (!input.leakage_passed)
        return GateResult{false, "リーク検査に不合格"};
    if (input.student_latency_ms > input.deploy_latency_budget_ms)
        return GateResult{false, "Student の推論時間が本番の上限を超えています"};
    if (input.baseline_latency_ms > input.deploy_latency_budget_ms)
        return GateResult{false, "基準 AI の推論時間が本番の上限を超えています（同一計算量の比較になりません）"};
    if (input.student_elo - input.baseline_elo < input.min_elo_gain)
        return GateResult{false, "同一計算量の基準に対する Elo 増分が下限未満です"};
    return GateResult{true, ""};
}

LeakageReport check_privilege_leakage(const RawPredictor& predictor, const std::vector<TaggedField>& fields,
                                      const std::uint64_t seed, const std::size_t trials) {
    require(trials >= 1, "試行回数は1以上である必要があります");
    const std::vector<double> baseline = predictor(fields);
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> uniform(-1.0, 1.0);

    const Visibility non_deploy[] = {Visibility::train_privileged, Visibility::post_game_only,
                                     Visibility::teacher_internal, Visibility::target_only};
    LeakageReport report;
    for (const Visibility visibility : non_deploy) {
        const bool present = std::any_of(fields.begin(), fields.end(),
                                         [visibility](const TaggedField& f) { return f.visibility == visibility; });
        if (!present)
            continue;

        bool leaking = false;
        /* 乱数化の試行: 同じ長さの乱数で置き換えたとき、出力が変わるかを見る。 */
        for (std::size_t t = 0; t < trials && !leaking; ++t) {
            std::vector<TaggedField> mutated = fields;
            for (auto& field : mutated) {
                if (field.visibility != visibility)
                    continue;
                for (double& v : field.values)
                    v = uniform(rng);
            }
            ++report.trials;
            if (predictor(mutated) != baseline)
                leaking = true;
        }
        /* 消去の試行: 値を空にしたとき、出力が変わるかを見る。 */
        if (!leaking) {
            std::vector<TaggedField> removed = fields;
            for (auto& field : removed) {
                if (field.visibility == visibility)
                    field.values.clear();
            }
            ++report.trials;
            if (predictor(removed) != baseline)
                leaking = true;
        }
        if (leaking) {
            report.passed = false;
            report.leaking_visibilities.push_back(visibility_name(visibility));
        }
    }
    return report;
}

DeployDataset export_deploy_only(const std::vector<PrivilegedSample>& samples, const DeploySchema& schema) {
    DeployDataset dataset;
    dataset.schema = schema;
    dataset.records.reserve(samples.size());
    for (const auto& sample : samples) {
        validate_target(sample.target);
        std::vector<TaggedField> deploy_fields;
        for (const auto& field : sample.fields) {
            if (field.visibility == Visibility::deploy_visible)
                deploy_fields.push_back(field);
            else
                ++dataset.dropped_fields;
        }
        dataset.records.push_back(
            DeployRecord{bind_deploy_input(schema, deploy_fields), sample.target, sample.metadata.provenance});
    }
    return dataset;
}

OfficialAiManifest yuna_manifest() {
    OfficialAiManifest manifest;
    manifest.official_id = "yuna";
    manifest.display_name = "神意ゼミの劣等生 ユナ";
    manifest.technique_ids = {"privileged_teacher_distillation", "rich_target_distillation", "deploy_only_student",
                              "post_game_reanalysis", "teacher_committee"};
    manifest.issue = 316;
    return manifest;
}

void validate_manifest(const OfficialAiManifest& manifest) {
    require(!manifest.official_id.empty(), "公式 AI の ID は空にできません");
    require(!manifest.display_name.empty(), "表示名は空にできません");
    for (const auto& technique_id : manifest.technique_ids) {
        require(!technique_id.empty(), "Technique ID は空にできません");
        require(technique_id != manifest.official_id,
                "公式 AI の ID を Technique ID として使うことはできません: " + technique_id);
    }
}

std::string manifest_to_json(const OfficialAiManifest& manifest) {
    validate_manifest(manifest);
    std::string json = "{\"official_id\":\"" + json_escape(manifest.official_id) + "\",\"display_name\":\"" +
                       json_escape(manifest.display_name) + "\",\"technique_ids\":[";
    for (std::size_t i = 0; i < manifest.technique_ids.size(); ++i) {
        if (i > 0)
            json += ",";
        json += "\"" + json_escape(manifest.technique_ids[i]) + "\"";
    }
    json += "],\"issue\":" + std::to_string(manifest.issue) + "}";
    return json;
}

} /* namespace kadoka::yuna の終わり */
