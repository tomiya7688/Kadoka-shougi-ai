#include "kadoka/game_discovery/discovery_benchmark.hpp"

#include <cmath>
#include <cstdio>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::game_discovery {

LegalityScore legality_score(const std::vector<DiscoveryRecord>& records) {
    std::uint64_t true_positive = 0;
    std::uint64_t predicted = 0;
    std::uint64_t actual = 0;
    for (const DiscoveryRecord& record : records) {
        if (!record.predicted_legal || !record.actual_legal)
            continue;
        predicted += *record.predicted_legal ? 1 : 0;
        actual += *record.actual_legal ? 1 : 0;
        true_positive += *record.predicted_legal && *record.actual_legal ? 1 : 0;
    }
    LegalityScore score;
    if (predicted != 0)
        score.precision = static_cast<double>(true_positive) / static_cast<double>(predicted);
    if (actual != 0)
        score.recall = static_cast<double>(true_positive) / static_cast<double>(actual);
    return score;
}

BenchmarkRow make_benchmark_row(std::string agent_id, std::string game_id, RuleKnowledgeLevel level,
                                LearnerOrigin origin, const EpisodeResult& result, const DiscoveryCostLedger& ledger) {
    if (agent_id.empty() || game_id.empty())
        throw std::invalid_argument("agent_id と game_id が必要です");
    BenchmarkRow row;
    row.agent_id = std::move(agent_id);
    row.game_id = std::move(game_id);
    row.level = level;
    row.origin = origin;
    row.interactions = result.interactions;
    row.illegal_attempts = result.illegal_attempts;
    row.total_reward = result.total_reward;
    row.legality = legality_score(result.records);
    double confidence = 0.0;
    std::uint64_t predictions = 0;
    for (const DiscoveryRecord& record : result.records) {
        if (record.predicted_legal) {
            confidence += record.confidence;
            ++predictions;
        }
    }
    if (predictions != 0)
        row.mean_confidence = confidence / static_cast<double>(predictions);
    row.total_compute = ledger.total_compute();
    row.rule_discovery_share = ledger.rule_discovery_share();
    for (const DiscoveryMilestone& milestone : ledger.milestones()) {
        if (milestone.name == "first_legal_action")
            row.first_legal_interactions = milestone.interactions;
        else if (milestone.name == "first_win")
            row.first_win_interactions = milestone.interactions;
    }
    return row;
}

double probe_accuracy(const IRuleModel& rules, const std::vector<RuleProbe>& probes) {
    if (probes.empty())
        throw std::invalid_argument("探査集合が空です");
    std::size_t correct = 0;
    for (const RuleProbe& probe : probes) {
        const bool predicted = rules.predict(probe.state_key, probe.action).legal_probability >= 0.5;
        correct += predicted == probe.legal ? 1 : 0;
    }
    return static_cast<double>(correct) / static_cast<double>(probes.size());
}

VariantAdaptation
run_variant_adaptation(const std::function<std::unique_ptr<IDiscoveryEnvironment>()>& make_environment,
                       IRuleModel& rules, IStrategy& strategy, const EpisodeOptions& options,
                       const std::vector<RuleProbe>& probes, std::uint64_t max_episodes, double threshold,
                       DiscoveryCostLedger& ledger) {
    if (!make_environment || max_episodes == 0 || !(threshold > 0.0 && threshold <= 1.0))
        throw std::invalid_argument("環境、エピソード数、閾値の指定が不正です");
    VariantAdaptation adaptation;
    const double initial = probe_accuracy(rules, probes);
    double best = initial;
    std::uint64_t interactions = 0;
    adaptation.curve.push_back({0, initial});
    if (initial >= threshold)
        adaptation.recovery_interactions = 0;
    for (std::uint64_t episode = 0; episode < max_episodes && !adaptation.recovery_interactions; ++episode) {
        const auto environment = make_environment();
        if (!environment)
            throw std::invalid_argument("環境を作れませんでした");
        const EpisodeResult result = run_episode(*environment, rules, strategy, options, ledger);
        if (result.interactions == 0)
            break;
        interactions += result.interactions;
        const double accuracy = probe_accuracy(rules, probes);
        adaptation.curve.push_back({interactions, accuracy});
        best = accuracy > best ? accuracy : best;
        if (accuracy >= threshold)
            adaptation.recovery_interactions = interactions;
    }
    if (!adaptation.recovery_interactions)
        adaptation.failure =
            best > initial ? DiscoveryFailure::VariantAdaptationFailure : DiscoveryFailure::CatastrophicRulePersistence;
    return adaptation;
}

std::optional<double> transfer_gain(std::optional<std::uint64_t> scratch,
                                    std::optional<std::uint64_t> transferred) noexcept {
    if (!scratch || !transferred || *scratch == 0)
        return std::nullopt;
    return 1.0 - static_cast<double>(*transferred) / static_cast<double>(*scratch);
}

namespace {

/* {
  "責務": {"json_string": "文字列を引用符つきの JSON 文字列にする"},
  "処理": ["引用符、逆斜線、制御文字をエスケープする"],
  "引数": {"text": "元の文字列"},
  "戻り値": {"json": "JSON 文字列"}
} */
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char character : text) {
        const auto code = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            out += '\\';
            out += character;
        } else if (code < 0x20) {
            char buffer[7];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", code);
            out += buffer;
        } else {
            out += character;
        }
    }
    return out + "\"";
}

/* {
  "責務": {"json_number": "数値または空を JSON の値にする"},
  "処理": ["空は null、有限でない値は拒否、小数点はロケールに依らずピリオドにする"],
  "引数": {"value": "数値"},
  "戻り値": {"json": "JSON の値"},
  "エラー": {"std::invalid_argument": "有限でない"}
} */
template <typename T> std::string json_number(const std::optional<T>& value) {
    if (!value)
        return "null";
    if (!std::isfinite(static_cast<double>(*value)))
        throw std::invalid_argument("JSON には有限値が必要です");
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << *value;
    return out.str();
}

} // namespace

std::string to_json_line(const BenchmarkRow& row) {
    static const char* const origins[] = {"scratch", "pretrained", "transferred"};
    const auto number = [](auto value) { return json_number(std::optional<decltype(value)>(value)); };
    return "{\"agent_id\":" + json_string(row.agent_id) + ",\"game_id\":" + json_string(row.game_id) +
           ",\"level\":" + json_string(std::string(to_string(row.level))) +
           ",\"origin\":" + json_string(origins[static_cast<std::size_t>(row.origin)]) +
           ",\"interactions\":" + number(row.interactions) + ",\"illegal_attempts\":" + number(row.illegal_attempts) +
           ",\"total_reward\":" + number(row.total_reward) + ",\"precision\":" + json_number(row.legality.precision) +
           ",\"recall\":" + json_number(row.legality.recall) + ",\"total_compute\":" + number(row.total_compute) +
           ",\"rule_discovery_share\":" + number(row.rule_discovery_share) +
           ",\"first_legal_interactions\":" + json_number(row.first_legal_interactions) +
           ",\"first_win_interactions\":" + json_number(row.first_win_interactions) +
           ",\"rule_accuracy\":" + json_number(row.rule_accuracy) +
           ",\"mean_confidence\":" + json_number(row.mean_confidence) +
           ",\"transfer_gain\":" + json_number(row.transfer_gain) + "}";
}

std::vector<std::string> missing_full_rules_controls(const std::vector<BenchmarkRow>& rows) {
    std::set<std::pair<std::string, std::string>> controlled;
    for (const BenchmarkRow& row : rows) {
        if (row.level == RuleKnowledgeLevel::R0)
            controlled.insert({row.agent_id, row.game_id});
    }
    std::set<std::string> missing;
    for (const BenchmarkRow& row : rows) {
        if (controlled.count({row.agent_id, row.game_id}) == 0)
            missing.insert(row.agent_id + "/" + row.game_id);
    }
    return {missing.begin(), missing.end()};
}

} // namespace kadoka::game_discovery
