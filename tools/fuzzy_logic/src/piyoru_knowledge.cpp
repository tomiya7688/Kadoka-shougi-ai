// {
//   責務: [長老ピヨルの学習、構造改善、知恵袋archive、Champion管理の実装（#440）],
//   依存: [kadoka/fuzzy/piyoru_knowledge.hpp]
// }

#include "kadoka/fuzzy/piyoru_knowledge.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::fuzzy::piyoru {
namespace {

constexpr const char* kArchiveHeader = "kadoka.piyoru_archive.v1";

// {
//   責務: [shift_variable: 入力変数の全概念を同じ量だけ平行移動する],
//   引数: [variable: 変更する変数] [delta: 移動量]
// }
void shift_variable(Variable& variable, double delta) {
    for (LabeledSet& set : variable.sets) {
        set.membership.a += delta;
        set.membership.b += delta;
        set.membership.c += delta;
        set.membership.d += delta;
    }
}

// {
//   責務: [antecedent_key: 前件を順序に依らない比較用の形にする],
//   引数: [rule: 規則],
//   戻り値: [並べ替えた(入力番号, 概念番号)の列]
// }
std::vector<std::pair<std::size_t, std::size_t>> antecedent_key(const Rule& rule) {
    std::vector<std::pair<std::size_t, std::size_t>> key;
    for (const RuleAntecedent& antecedent : rule.antecedents) {
        key.emplace_back(antecedent.input_index, antecedent.set_index);
    }
    std::sort(key.begin(), key.end());
    return key;
}

// {
//   責務: [plain_field: 区切り文字を含まない文字列かを返す],
//   引数: [text: 検査する文字列],
//   戻り値: [タブ・改行・カンマが無ければtrue]
// }
bool plain_field(const std::string& text) {
    return text.find_first_of("\t\n\r,") == std::string::npos;
}

// {
//   責務: [split_text: 文字列を区切り文字で分ける],
//   引数: [text: 対象] [separator: 区切り],
//   戻り値: [語の列。空文字列なら空の列]
// }
std::vector<std::string> split_text(const std::string& text, char separator) {
    std::vector<std::string> fields;
    std::istringstream stream(text);
    std::string field;
    while (std::getline(stream, field, separator)) {
        fields.push_back(field);
    }
    return fields;
}

} // namespace

DataSplit split_by_game(const std::vector<Sample>& samples) {
    DataSplit split;
    for (const Sample& sample : samples) {
        // 実装に依存しないFNV-1aで対局ごとの組を決める。
        std::uint64_t hash = 14695981039346656037ULL;
        for (const char c : sample.game_id) {
            hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
        }
        const auto bucket = hash % 5;
        (bucket < 3 ? split.train : bucket == 3 ? split.validation : split.test).push_back(sample);
    }
    return split;
}

std::optional<double> mean_squared_error(const RuleSet& set, const std::vector<Sample>& samples, InferenceKind kind) {
    if (samples.empty()) {
        return std::nullopt;
    }
    double sum = 0.0;
    for (const Sample& sample : samples) {
        const double error = infer_evaluation(set, sample.values, kind).value - sample.target;
        sum += error * error;
    }
    return sum / static_cast<double>(samples.size());
}

RuleSet tune_parameters(const RuleSet& base, const std::vector<Sample>& train, const TuneConfig& config) {
    RuleSet best = base;
    best.version += "+weights";
    auto best_loss = mean_squared_error(best, train, InferenceKind::mamdani);
    if (!best_loss || !(config.weight_step > 0.0) || !(config.shift_step > 0.0)) {
        return best;
    }
    const auto try_set = [&](const RuleSet& candidate) {
        const auto loss = mean_squared_error(candidate, train, InferenceKind::mamdani);
        if (loss && *loss < *best_loss - 1e-12) {
            best = candidate;
            best_loss = loss;
        }
    };
    std::vector<double> shifts(best.inputs.size(), 0.0);
    for (int pass = 0; pass < config.passes; ++pass) {
        for (std::size_t i = 0; i < best.rules.size(); ++i) {
            for (const double delta : {-config.weight_step, config.weight_step}) {
                RuleSet candidate = best;
                double& weight = candidate.rules[i].rule.weight;
                weight = std::clamp(weight + delta, config.min_weight, 1.0);
                try_set(candidate);
            }
        }
        for (std::size_t i = 0; i < best.inputs.size(); ++i) {
            for (const double delta : {-config.shift_step, config.shift_step}) {
                if (std::abs(shifts[i] + delta) > config.max_shift + 1e-12) {
                    continue;
                }
                RuleSet candidate = best;
                shift_variable(candidate.inputs[i], delta);
                const double before = *best_loss;
                try_set(candidate);
                if (*best_loss < before) {
                    shifts[i] += delta;
                }
            }
        }
    }
    return best;
}

StructureIssues inspect_structure(const RuleSet& set) {
    StructureIssues issues;
    for (std::size_t i = 0; i < set.rules.size(); ++i) {
        for (std::size_t j = i + 1; j < set.rules.size(); ++j) {
            const Rule& a = set.rules[i].rule;
            const Rule& b = set.rules[j].rule;
            if (antecedent_key(a) != antecedent_key(b)) {
                continue;
            }
            auto& list = a.output_set == b.output_set ? issues.duplicates : issues.contradictions;
            list.emplace_back(a.id, b.id);
        }
    }
    return issues;
}

std::vector<RuleSet> propose_structures(const RuleSet& base, std::size_t max_rules) {
    std::vector<RuleSet> candidates;
    const auto push = [&](RuleSet candidate) {
        if (!candidate.rules.empty() && candidate.rules.size() <= max_rules &&
            inspect_structure(candidate).contradictions.empty()) {
            candidate.version += "+structure";
            candidates.push_back(std::move(candidate));
        }
    };
    for (std::size_t i = 0; i < base.rules.size(); ++i) {
        // 削除候補。前件と後件が同じ規則の後者を消すことが統合になる。
        if (!base.rules[i].protected_rule) {
            RuleSet candidate = base;
            candidate.rules.erase(candidate.rules.begin() + static_cast<std::ptrdiff_t>(i));
            push(std::move(candidate));
        }
    }
    for (std::size_t input = 0; input < base.inputs.size(); ++input) {
        // low と high の単独条件に、bad か good の後件を付けた追加候補。
        for (const std::size_t set_index : {std::size_t{0}, std::size_t{2}}) {
            for (const std::size_t output : {std::size_t{1}, std::size_t{3}}) {
                KnowledgeRule added;
                added.rule = Rule{"gen_" + base.inputs[input].name + "_" + std::to_string(set_index) + "_" +
                                      std::to_string(output),
                                  {{input, set_index}},
                                  output,
                                  0.25 * static_cast<double>(output),
                                  1.0};
                added.source = "generated";
                const bool exists = std::any_of(base.rules.begin(), base.rules.end(), [&](const KnowledgeRule& rule) {
                    return antecedent_key(rule.rule) == antecedent_key(added.rule);
                });
                if (!exists) {
                    RuleSet candidate = base;
                    candidate.rules.push_back(std::move(added));
                    push(std::move(candidate));
                }
            }
        }
    }
    return candidates;
}

std::size_t KnowledgeArchive::append(ArchiveEntry entry) {
    entry.generation = entries_.size() + 1;
    bool valid = entry.parent < entry.generation && plain_field(entry.reason) && plain_field(entry.rules.version) &&
                 std::isfinite(entry.validation_loss);
    for (const std::string& id : entry.game_ids) {
        valid = valid && !id.empty() && plain_field(id);
    }
    for (const KnowledgeRule& rule : entry.rules.rules) {
        valid = valid && plain_field(rule.rule.id) && plain_field(rule.source) && plain_field(rule.validation);
    }
    if (!valid) {
        throw std::invalid_argument("invalid archive entry");
    }
    entries_.push_back(std::move(entry));
    return entries_.size();
}

const std::vector<ArchiveEntry>& KnowledgeArchive::entries() const noexcept {
    return entries_;
}

std::string serialize_archive(const KnowledgeArchive& archive) {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<double>::max_digits10) << kArchiveHeader << '\n';
    for (const ArchiveEntry& entry : archive.entries()) {
        out << "entry\t" << entry.parent << '\t' << static_cast<int>(entry.stage) << '\t' << entry.accepted << '\t'
            << entry.validation_loss << '\t' << entry.rules.version << '\t' << entry.reason << '\t';
        for (std::size_t i = 0; i < entry.game_ids.size(); ++i) {
            out << (i ? "," : "") << entry.game_ids[i];
        }
        out << "\t.\n";
        for (const Variable& input : entry.rules.inputs) {
            out << "input";
            for (const LabeledSet& set : input.sets) {
                const Membership& m = set.membership;
                out << '\t' << m.a << '\t' << m.b << '\t' << m.c << '\t' << m.d;
            }
            out << '\n';
        }
        for (const KnowledgeRule& knowledge : entry.rules.rules) {
            const Rule& rule = knowledge.rule;
            out << "rule\t" << rule.id << '\t' << rule.output_set << '\t' << rule.constant_output << '\t' << rule.weight
                << '\t' << knowledge.source << '\t' << knowledge.version << '\t' << knowledge.support << '\t'
                << knowledge.validation << '\t' << knowledge.protected_rule;
            for (const RuleAntecedent& antecedent : rule.antecedents) {
                out << '\t' << antecedent.input_index << '\t' << antecedent.set_index;
            }
            out << '\n';
        }
        out << "end\n";
    }
    return out.str();
}

KnowledgeArchive deserialize_archive(const std::string& text) {
    const auto lines = split_text(text, '\n');
    if (lines.empty() || lines.front() != kArchiveHeader) {
        throw std::invalid_argument("unknown archive format");
    }
    KnowledgeArchive archive;
    const RuleSet base = initial_rule_set();
    std::optional<ArchiveEntry> entry;
    std::size_t input_index = 0;
    for (std::size_t line = 1; line < lines.size(); ++line) {
        const auto f = split_text(lines[line], '\t');
        if (f.size() == 9 && f[0] == "entry" && !entry) {
            entry.emplace();
            const int stage = std::stoi(f[2]);
            if (stage < 0 || stage > 2) {
                throw std::invalid_argument("unknown archive stage");
            }
            entry->parent = std::stoull(f[1]);
            entry->stage = static_cast<KnowledgeStage>(stage);
            entry->accepted = f[3] == "1";
            entry->validation_loss = std::stod(f[4]);
            entry->rules = base;
            entry->rules.version = f[5];
            entry->rules.rules.clear();
            entry->reason = f[6];
            entry->game_ids = split_text(f[7], ',');
            input_index = 0;
        } else if (entry && !f.empty() && f[0] == "input" && input_index < entry->rules.inputs.size()) {
            auto& sets = entry->rules.inputs[input_index++].sets;
            if (f.size() != 1 + sets.size() * 4) {
                throw std::invalid_argument("broken archive input");
            }
            for (std::size_t i = 0; i < sets.size(); ++i) {
                const auto membership = Membership::trapezoid(std::stod(f[1 + i * 4]), std::stod(f[2 + i * 4]),
                                                              std::stod(f[3 + i * 4]), std::stod(f[4 + i * 4]));
                if (!membership) {
                    throw std::invalid_argument("broken archive membership");
                }
                sets[i].membership = *membership;
            }
        } else if (entry && f.size() >= 12 && f.size() % 2 == 0 && f[0] == "rule") {
            KnowledgeRule knowledge;
            knowledge.rule = Rule{f[1], {}, std::stoull(f[2]), std::stod(f[3]), std::stod(f[4])};
            knowledge.source = f[5];
            knowledge.version = std::stoi(f[6]);
            knowledge.support = std::stoull(f[7]);
            knowledge.validation = f[8];
            knowledge.protected_rule = f[9] == "1";
            for (std::size_t i = 10; i + 1 < f.size(); i += 2) {
                knowledge.rule.antecedents.push_back({std::stoull(f[i]), std::stoull(f[i + 1])});
            }
            entry->rules.rules.push_back(std::move(knowledge));
        } else if (entry && lines[line] == "end" && input_index == entry->rules.inputs.size() &&
                   validate_rules(plain_rules(entry->rules), entry->rules.inputs, entry->rules.output.sets.size(),
                                  true)) {
            archive.append(std::move(*entry));
            entry.reset();
        } else {
            throw std::invalid_argument("broken archive line");
        }
    }
    if (entry) {
        throw std::invalid_argument("truncated archive");
    }
    return archive;
}

RuleSet improve_structure(const RuleSet& base, const DataSplit& split, std::size_t max_rules, double min_gain,
                          std::size_t parent, KnowledgeArchive& archive) {
    std::optional<RuleSet> chosen;
    double chosen_loss = std::numeric_limits<double>::infinity();
    for (RuleSet& candidate : propose_structures(base, max_rules)) {
        const auto loss = mean_squared_error(candidate, split.train, InferenceKind::mamdani);
        if (loss && *loss < chosen_loss) {
            chosen_loss = *loss;
            chosen = std::move(candidate);
        }
    }
    const auto before = mean_squared_error(base, split.validation, InferenceKind::mamdani);
    if (!chosen || !before) {
        return base;
    }
    const auto after = mean_squared_error(*chosen, split.validation, InferenceKind::mamdani);
    ArchiveEntry entry;
    entry.parent = parent;
    entry.stage = KnowledgeStage::structure;
    entry.accepted = *before - *after > min_gain;
    entry.reason = entry.accepted ? "validation_improved" : "validation_not_improved";
    entry.validation_loss = *after;
    for (const Sample& sample : split.train) {
        if (std::find(entry.game_ids.begin(), entry.game_ids.end(), sample.game_id) == entry.game_ids.end()) {
            entry.game_ids.push_back(sample.game_id);
        }
    }
    entry.rules = *chosen;
    const bool accepted = entry.accepted;
    archive.append(std::move(entry));
    return accepted ? *chosen : base;
}

ChampionLine::ChampionLine(std::size_t initial) : line_{initial} {}

std::size_t ChampionLine::champion() const noexcept {
    return line_.back();
}

bool ChampionLine::apply(std::size_t candidate, const best::GateInput& input) {
    const auto evaluation = best::evaluate_champion_gate(input);
    if (!evaluation.decision || evaluation.decision->decision != best::GateDecisionKind::promote) {
        return false;
    }
    line_.push_back(candidate);
    return true;
}

bool ChampionLine::rollback() noexcept {
    if (line_.size() < 2) {
        return false;
    }
    line_.pop_back();
    return true;
}

} // namespace kadoka::fuzzy::piyoru
