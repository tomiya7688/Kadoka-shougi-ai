#include "kadoka/fuzzy/learning.hpp"

#include "kadoka/fuzzy/rule_audit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>

namespace kadoka::fuzzy {

namespace {

// 評価出力の番号。
constexpr std::size_t kEvaluation = static_cast<std::size_t>(OutputKind::Evaluation);

// {
//   責務: [antecedent_set: 前件を順序に依らない集合にする],
//   引数: [rule: 規則],
//   戻り値: [（特徴番号, ラベル番号）の集合]
// }
std::set<std::pair<std::size_t, std::size_t>> antecedent_set(const Rule& rule) {
    std::set<std::pair<std::size_t, std::size_t>> result;
    for (const RuleAntecedent& antecedent : rule.antecedents) {
        result.emplace(antecedent.input_index, antecedent.set_index);
    }
    return result;
}

// {
//   責務: [audit_evaluation: 評価出力の推論を監査する],
//   引数: [knowledge: 知識] [samples: 標本] [min_support: 低支持の下限],
//   戻り値: [監査結果]
// }
RuleAudit audit_evaluation(const KnowledgeSet& knowledge, const std::vector<Sample>& samples, std::size_t min_support) {
    std::vector<InferenceResult> results;
    results.reserve(samples.size());
    for (const Sample& sample : samples) {
        results.push_back(infer_knowledge(knowledge, sample.features, InferenceMethod::Mamdani).outputs[kEvaluation]);
    }
    return audit_rules(results, min_support);
}

// {
//   責務: [added_rules: 学習標本から1前件の規則と前件を足した規則の候補を作る],
//   引数: [base: 元の知識] [train: 学習標本] [config: 上限],
//   戻り値: [候補の知識の列],
//   処理: [1: 特徴とラベルごとに所属度0.5以上の標本の目標平均を段階にする] [2: 未使用の形を追加候補にする] [3: 保護していない評価規則に前件を足す]
// }
std::vector<KnowledgeSet> added_rules(const KnowledgeSet& base, const std::vector<Sample>& train,
                                      const LearningConfig& config) {
    std::vector<KnowledgeSet> candidates;
    for (std::size_t feature = 0; feature < kShogiFeatureCount; ++feature) {
        const auto& p = base.points[feature];
        const Membership sets[3] = {{0.0, 0.0, p[0], p[1]}, {p[0], p[1], p[1], p[2]}, {p[1], p[2], 1.0, 1.0}};
        for (std::size_t label = 0; label < 3; ++label) {
            double sum = 0.0;
            std::size_t count = 0;
            for (const Sample& sample : train) {
                if (sample.features[feature] && sets[label].degree(*sample.features[feature]).value_or(0.0) >= 0.5) {
                    sum += sample.target;
                    ++count;
                }
            }
            if (count < config.min_support || count == 0) {
                continue;
            }
            const auto level = static_cast<std::size_t>(std::lround(sum / static_cast<double>(count) * 4.0));
            const RuleAntecedent extra{feature, label};
            const std::string suffix = std::to_string(feature) + "_" + std::to_string(label);
            const bool exists = std::any_of(base.rules.begin(), base.rules.end(), [&](const KnowledgeRule& entry) {
                return entry.output == OutputKind::Evaluation &&
                       antecedent_set(entry.rule) == std::set<std::pair<std::size_t, std::size_t>>{{feature, label}};
            });
            if (!exists && base.rules.size() < config.max_rules) {
                KnowledgeRule added;
                added.rule = {"learned_g" + std::to_string(base.generation + 1) + "_" + suffix,
                              {extra},
                              level,
                              0.25 * static_cast<double>(level),
                              1.0};
                added.source = "learned";
                KnowledgeSet candidate = base;
                candidate.rules.push_back(added);
                candidates.push_back(std::move(candidate));
            }
            for (std::size_t i = 0; i < base.rules.size(); ++i) {
                const KnowledgeRule& entry = base.rules[i];
                const bool used = std::any_of(entry.rule.antecedents.begin(), entry.rule.antecedents.end(),
                                              [&](const RuleAntecedent& a) { return a.input_index == feature; });
                if (entry.protected_rule || used || entry.output != OutputKind::Evaluation ||
                    entry.rule.antecedents.size() >= config.max_antecedents) {
                    continue;
                }
                KnowledgeSet candidate = base;
                candidate.rules[i].rule.antecedents.push_back(extra);
                ++candidate.rules[i].version;
                candidates.push_back(std::move(candidate));
            }
        }
    }
    return candidates;
}

// {
//   責務: [removed_rules: 低支持の規則と、重複・矛盾の片方を削除する候補を作る],
//   引数: [base: 元の知識] [train: 学習標本] [config: 低支持の下限],
//   戻り値: [候補の知識の列。保護した規則は削除しない]
// }
std::vector<KnowledgeSet> removed_rules(const KnowledgeSet& base, const std::vector<Sample>& train,
                                        const LearningConfig& config) {
    std::set<std::string> removable;
    for (const RuleAuditCount& count : audit_evaluation(base, train, config.min_support).rules) {
        if (count.low_support) {
            removable.insert(count.id);
        }
    }
    for (const RulePair& pair : find_rule_pairs(base)) {
        removable.insert(pair.first);
        removable.insert(pair.second);
    }
    std::vector<KnowledgeSet> candidates;
    for (std::size_t i = 0; i < base.rules.size(); ++i) {
        if (base.rules[i].protected_rule || !removable.contains(base.rules[i].rule.id)) {
            continue;
        }
        KnowledgeSet candidate = base;
        candidate.rules.erase(candidate.rules.begin() + static_cast<std::ptrdiff_t>(i));
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

} // namespace

// {
//   責務: [collect_samples: 局面列を標本にする],
//   引数: [positions: 局面列] [winner: 勝者] [game_id: 対局ID],
//   戻り値: [標本]
// }
std::vector<Sample> collect_samples(const std::vector<shogi::Position>& positions, std::optional<shogi::Color> winner,
                                    const std::string& game_id) {
    std::vector<Sample> samples;
    samples.reserve(positions.size());
    for (const shogi::Position& position : positions) {
        const double target = !winner ? 0.5 : (*winner == position.side_to_move() ? 1.0 : 0.0);
        samples.push_back({extract_shogi_features(position), target, game_id});
    }
    return samples;
}

// {
//   責務: [split_by_game: 対局単位で3組に分ける],
//   引数: [samples: 標本],
//   戻り値: [分割],
//   処理: [1: 対局IDの FNV-1a を求める] [2: 剰余で組を決める]
// }
SampleSplit split_by_game(const std::vector<Sample>& samples) {
    SampleSplit split;
    for (const Sample& sample : samples) {
        std::uint64_t hash = 1469598103934665603ULL;
        for (const char c : sample.game_id) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ULL;
        }
        const std::uint64_t bucket = hash % 10;
        (bucket < 6 ? split.train : bucket < 8 ? split.validation : split.holdout).push_back(sample);
    }
    return split;
}

// {
//   責務: [mean_squared_error: 誤差を求める],
//   引数: [knowledge: 知識] [samples: 標本] [method: 方式],
//   戻り値: [誤差、空なら nullopt]
// }
std::optional<double> mean_squared_error(const KnowledgeSet& knowledge, const std::vector<Sample>& samples,
                                         InferenceMethod method) {
    if (samples.empty()) {
        return std::nullopt;
    }
    double sum = 0.0;
    for (const Sample& sample : samples) {
        const double value = infer_knowledge(knowledge, sample.features, method).outputs[kEvaluation].value;
        sum += (value - sample.target) * (value - sample.target);
    }
    return sum / static_cast<double>(samples.size());
}

// {
//   責務: [learn_parameters: 重みと区切りを調整する],
//   引数: [base: 元の知識] [train: 標本] [config: 設定] [version: 版名],
//   戻り値: [調整した知識],
//   処理: [1: 重みを動かす] [2: 区切りを動かす] [3: 改善が無ければ終える]
// }
KnowledgeSet learn_parameters(const KnowledgeSet& base, const std::vector<Sample>& train, const LearningConfig& config,
                              const std::string& version) {
    KnowledgeSet best = base;
    best.version = version;
    best.parent = base.version;
    best.kind = KnowledgeKind::Parameter;
    best.generation = base.generation + 1;
    auto best_loss = mean_squared_error(best, train);
    if (!best_loss) {
        return best;
    }
    const auto attempt = [&](const KnowledgeSet& candidate) {
        if (!validate_knowledge(candidate)) {
            return false;
        }
        const auto loss = mean_squared_error(candidate, train);
        if (*loss < *best_loss - 1e-12) {
            best = candidate;
            best_loss = loss;
            return true;
        }
        return false;
    };
    for (std::size_t round = 0; round < config.max_rounds; ++round) {
        bool changed = false;
        for (std::size_t i = 0; i < best.rules.size(); ++i) {
            if (best.rules[i].output != OutputKind::Evaluation) {
                continue;
            }
            for (const double delta : {config.weight_step, -config.weight_step}) {
                KnowledgeSet candidate = best;
                double& weight = candidate.rules[i].rule.weight;
                weight = std::clamp(weight + delta, 0.0, 1.0);
                changed = attempt(candidate) || changed;
            }
        }
        for (std::size_t feature = 0; feature < kShogiFeatureCount; ++feature) {
            for (std::size_t point = 0; point < 3; ++point) {
                for (const double delta : {config.point_step, -config.point_step}) {
                    KnowledgeSet candidate = best;
                    auto& p = candidate.points[feature];
                    p[point] += delta;
                    if (p[1] - p[0] < config.min_gap || p[2] - p[1] < config.min_gap) {
                        continue;
                    }
                    changed = attempt(candidate) || changed;
                }
            }
        }
        if (!changed) {
            break;
        }
    }
    return best;
}

// {
//   責務: [find_rule_pairs: 重複と矛盾を探す],
//   引数: [knowledge: 知識],
//   戻り値: [組の列]
// }
std::vector<RulePair> find_rule_pairs(const KnowledgeSet& knowledge) {
    std::vector<RulePair> pairs;
    for (std::size_t i = 0; i < knowledge.rules.size(); ++i) {
        for (std::size_t j = i + 1; j < knowledge.rules.size(); ++j) {
            const KnowledgeRule& a = knowledge.rules[i];
            const KnowledgeRule& b = knowledge.rules[j];
            if (a.output == b.output && antecedent_set(a.rule) == antecedent_set(b.rule)) {
                pairs.push_back({a.rule.id, b.rule.id, a.rule.output_set != b.rule.output_set});
            }
        }
    }
    return pairs;
}

// {
//   責務: [improve_structure: 貪欲に構造を改善する],
//   引数: [base: 元の知識] [train: 学習標本] [validation: 選抜標本] [config: 設定] [version: 版名],
//   戻り値: [改善した知識],
//   処理: [1: 候補を作る] [2: 最良の候補が下限以上改善すれば採る] [3: 繰り返す]
// }
KnowledgeSet improve_structure(const KnowledgeSet& base, const std::vector<Sample>& train,
                               const std::vector<Sample>& validation, const LearningConfig& config,
                               const std::string& version) {
    KnowledgeSet best = base;
    best.version = version;
    best.parent = base.version;
    best.kind = KnowledgeKind::Structure;
    best.generation = base.generation + 1;
    auto best_loss = mean_squared_error(best, validation);
    for (std::size_t round = 0; best_loss && round < config.max_rounds; ++round) {
        std::vector<KnowledgeSet> candidates = removed_rules(best, train, config);
        for (KnowledgeSet& candidate : added_rules(best, train, config)) {
            candidates.push_back(std::move(candidate));
        }
        const KnowledgeSet* chosen = nullptr;
        double chosen_loss = *best_loss - config.min_improvement;
        for (const KnowledgeSet& candidate : candidates) {
            if (candidate.rules.size() > config.max_rules || !validate_knowledge(candidate)) {
                continue;
            }
            const auto loss = mean_squared_error(candidate, validation);
            if (*loss <= chosen_loss) {
                chosen = &candidate;
                chosen_loss = *loss;
            }
        }
        if (chosen == nullptr) {
            break;
        }
        best = *chosen;
        best_loss = chosen_loss;
    }
    return best;
}

// {
//   責務: [evaluate_knowledge: 独立標本で測る],
//   引数: [knowledge: 知識] [holdout: 標本] [method: 方式],
//   戻り値: [測定値]
// }
KnowledgeReport evaluate_knowledge(const KnowledgeSet& knowledge, const std::vector<Sample>& holdout,
                                   InferenceMethod method) {
    KnowledgeReport report;
    report.loss = mean_squared_error(knowledge, holdout, method);
    std::vector<InferenceResult> results;
    for (const Sample& sample : holdout) {
        results.push_back(infer_knowledge(knowledge, sample.features, method).outputs[kEvaluation]);
    }
    const RuleAudit audit = audit_rules(results, 0);
    report.uncovered_ratio = uncovered_ratio(audit);
    report.fallback_ratio = fallback_ratio(audit);
    report.rule_count = knowledge.rules.size();
    for (const RulePair& pair : find_rule_pairs(knowledge)) {
        ++(pair.conflict ? report.conflicts : report.duplicates);
    }
    return report;
}

} // namespace kadoka::fuzzy
