#include "kadoka/kotodama_swamp/learning.hpp"

#include "kadoka/json/json_document.hpp"
#include "kadoka/kotodama_swamp/core_facts.hpp"
#include "kadoka/kotodama_swamp/replay_checker.hpp"
#include "kadoka/position.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::kotodama {

namespace {

/*
{ "責務": "feature_name: リテラル(第1引数が M)を特徴名にする", "引数": { "literal": "リテラル" }, "戻り値": "述語名、または述語名(定数,...)" }
*/
std::string feature_name(const Literal& literal) {
    std::string out = literal.predicate;
    if (literal.args.size() > 1) {
        out += "(";
        for (std::size_t i = 1; i < literal.args.size(); ++i) {
            out += (i == 1 ? "" : ",") + literal.args[i].text;
        }
        out += ")";
    }
    return out;
}

/*
{ "責務": "literal_of_feature: 特徴名から M を第1引数にしたリテラルを作る", "引数": { "feature": "特徴名", "negated": "否定にするか" }, "戻り値": "リテラル" }
*/
Literal literal_of_feature(const std::string& feature, bool negated) {
    Literal literal;
    literal.negated = negated;
    literal.args.push_back(Term{true, "M"});
    const std::size_t open = feature.find('(');
    if (open == std::string::npos) {
        literal.predicate = feature;
    } else {
        literal.predicate = feature.substr(0, open);
        std::string inner = feature.substr(open + 1, feature.size() - open - 2);
        std::size_t start = 0;
        while (start <= inner.size()) {
            const std::size_t comma = inner.find(',', start);
            literal.args.push_back(
                Term{false, inner.substr(start, comma == std::string::npos ? std::string::npos : comma - start)});
            if (comma == std::string::npos) {
                break;
            }
            start = comma + 1;
        }
    }
    return literal;
}

/*
{ "責務": "holds: リテラルが特徴の集合で成り立つか(閉世界)", "引数": { "literal": "リテラル", "features": "特徴" }, "戻り値": "成り立てば true" }
*/
bool holds(const Literal& literal, const std::set<std::string>& features) {
    return (features.count(feature_name(literal)) != 0) != literal.negated;
}

/*
{ "責務": "applies: 規則の本体が成り立ち、例外がどれも成り立たないか", "引数": { "rule": "規則", "features": "特徴" }, "戻り値": "適用されれば true" }
*/
bool applies(const Rule& rule, const std::set<std::string>& features) {
    for (const Literal& literal : rule.body) {
        if (literal.predicate != "legal_move" && !holds(literal, features)) {
            return false;
        }
    }
    for (const std::vector<Literal>& exception : rule.exceptions) {
        if (std::all_of(exception.begin(), exception.end(), [&](const Literal& l) { return holds(l, features); })) {
            return false;
        }
    }
    return true;
}

/*
{ "責務": "is_strong: 出典が teacher 以外(強い証拠)か", "引数": { "provenance": "出典の種類" }, "戻り値": "強ければ true" }
*/
bool is_strong(const std::string& provenance) {
    return provenance != "teacher";
}

/*
{ "責務": "is_target: 規則の極性から、例が狙う側かを判定する", "引数": { "rule": "規則", "example": "例" }, "戻り値": "supports は positive、opposes は negative が狙う側" }
*/
bool is_target(const Rule& rule, const PreparedExample& example) {
    return (rule.head.predicate == "supports") == example.example.positive;
}

/*
{ "責務": "make_head: M を引数に持つ頭部を作る", "引数": { "predicate": "supports または opposes" }, "戻り値": "リテラル" }
*/
Literal make_head(const std::string& predicate) {
    Literal head;
    head.predicate = predicate;
    head.args.push_back(Term{true, "M"});
    return head;
}

/*
{ "責務": "base_rule: legal_move(M) だけを本体に持つ出発点の規則を作る", "引数": { "predicate": "頭部の述語", "id": "規則ID", "config": "設定" }, "戻り値": "規則" }
*/
Rule base_rule(const std::string& predicate, const std::string& id, const LearnConfig& config) {
    Rule rule;
    rule.id = id;
    rule.head = make_head(predicate);
    rule.body.push_back(literal_of_feature("legal_move", false));
    rule.priority = config.base_priority;
    rule.truth = Truth::Heuristic;
    return rule;
}

/*
{
  "責務": "precision_percent: 適合率(%)を整数で求める",
  "引数": { "evaluation": "適用結果" },
  "戻り値": "適用が無ければ0"
}
*/
int precision_percent(const Evaluation& evaluation) {
    const std::size_t total = evaluation.target_covered + evaluation.counter_covered;
    return total == 0 ? 0 : static_cast<int>(evaluation.target_covered * 100 / total);
}

} // namespace

PreparedExample prepare_example(const Example& example, const RuleBundle& base) {
    const Position position = Position::from_sfen(example.position_sfen);
    const Position history[1] = {position};
    ExtractionLimits limits;
    limits.reply_facts = uses_reply_predicates(base);
    ExtractionResult extraction = extract_core_facts(position, history, limits);
    if (std::find(extraction.usi.begin(), extraction.usi.end(), example.move) == extraction.usi.end()) {
        throw std::invalid_argument("example move is not legal: " + example.id);
    }
    RuleBundle derive_only;
    derive_only.version = base.version;
    for (const Rule& rule : base.rules) {
        if (rule.head.predicate != "supports" && rule.head.predicate != "opposes") {
            derive_only.rules.push_back(rule);
        }
    }
    infer(extraction.base, derive_only);
    PreparedExample prepared;
    prepared.example = example;
    for (const Fact& fact : extraction.base.facts) {
        // 応手ごとの事実は局面固有の応手名を含むため、帰納の特徴にしない（Issue #445）
        const std::vector<std::string>& replies = reply_predicate_names();
        if (std::find(replies.begin(), replies.end(), fact.atom.predicate) == replies.end() &&
            fact.truth != Truth::Unknown && !fact.atom.args.empty() && fact.atom.args[0] == example.move) {
            std::string name = fact.atom.predicate;
            if (fact.atom.args.size() > 1) {
                name += "(";
                for (std::size_t i = 1; i < fact.atom.args.size(); ++i) {
                    name += (i == 1 ? "" : ",") + fact.atom.args[i];
                }
                name += ")";
            }
            prepared.features.insert(name);
        }
    }
    return prepared;
}

std::pair<std::vector<Example>, std::vector<Example>> split_by_game(const std::vector<Example>& examples,
                                                                    int holdout_percent, std::uint64_t seed) {
    if (holdout_percent < 0 || holdout_percent > 100) {
        throw std::invalid_argument("holdout_percent must be within 0..100");
    }
    std::pair<std::vector<Example>, std::vector<Example>> out;
    for (const Example& example : examples) {
        const bool holdout = static_cast<int>(tiebreak_hash(seed, example.game_id) % 100) < holdout_percent;
        (holdout ? out.second : out.first).push_back(example);
    }
    return out;
}

Evaluation evaluate_rule(const Rule& rule, const std::vector<PreparedExample>& examples) {
    Evaluation evaluation;
    for (const PreparedExample& example : examples) {
        const bool target = is_target(rule, example);
        evaluation.target_total += target ? 1 : 0;
        if (!applies(rule, example.features)) {
            continue;
        }
        if (target) {
            ++evaluation.target_covered;
            evaluation.strong_target += is_strong(example.example.provenance) ? 1 : 0;
        } else {
            ++evaluation.counter_covered;
        }
    }
    return evaluation;
}

Rule specialize(const Rule& rule, const Literal& literal, const std::string& new_id) {
    Rule next = rule;
    next.id = new_id;
    next.version = rule.version + 1;
    next.body.push_back(literal);
    return next;
}

Rule add_exception(const Rule& rule, const std::vector<Literal>& exception, const std::string& new_id) {
    Rule next = rule;
    next.id = new_id;
    next.version = rule.version + 1;
    next.exceptions.push_back(exception);
    return next;
}

Rule generalize(const Rule& rule, std::size_t drop_index, const std::string& new_id) {
    if (drop_index >= rule.body.size()) {
        throw std::invalid_argument("drop_index is out of range");
    }
    Rule next = rule;
    next.id = new_id;
    next.version = rule.version + 1;
    next.body.erase(next.body.begin() + static_cast<std::ptrdiff_t>(drop_index));
    const bool has_positive =
        std::any_of(next.body.begin(), next.body.end(), [](const Literal& l) { return !l.negated; });
    if (!has_positive) {
        throw std::invalid_argument("generalization would leave no positive literal");
    }
    return next;
}

Rule compose(const Rule& first, const Rule& second, const std::string& new_id) {
    if (first.head.predicate != second.head.predicate) {
        throw std::invalid_argument("compose needs rules with the same head predicate");
    }
    Rule next = first;
    next.id = new_id;
    next.version = std::max(first.version, second.version) + 1;
    for (const Literal& literal : second.body) {
        const bool duplicate = std::any_of(next.body.begin(), next.body.end(), [&](const Literal& l) {
            return feature_name(l) == feature_name(literal) && l.negated == literal.negated &&
                   l.predicate == literal.predicate;
        });
        if (!duplicate) {
            next.body.push_back(literal);
        }
    }
    next.exceptions.insert(next.exceptions.end(), second.exceptions.begin(), second.exceptions.end());
    next.priority = std::min(first.priority, second.priority);
    next.truth = static_cast<int>(first.truth) < static_cast<int>(second.truth) ? first.truth : second.truth;
    return next;
}

Rule change_priority(const Rule& rule, int priority, const std::string& new_id) {
    Rule next = rule;
    next.id = new_id;
    next.version = rule.version + 1;
    next.priority = priority;
    return next;
}

std::vector<RuleRecord> learn_rules(const std::vector<PreparedExample>& examples, const LearnConfig& config) {
    std::vector<RuleRecord> records;
    std::set<std::string> vocabulary;
    for (const PreparedExample& example : examples) {
        vocabulary.insert(example.features.begin(), example.features.end());
    }
    vocabulary.erase("legal_move");
    std::size_t serial = 0;
    for (const char* predicate : {"supports", "opposes"}) {
        std::vector<PreparedExample> remaining = examples;
        for (std::size_t round = 0; round < config.max_rules; ++round) {
            const std::string id = config.id_prefix + std::to_string(++serial);
            Rule rule = base_rule(predicate, id, config);
            Evaluation current = evaluate_rule(rule, remaining);
            if (current.target_total == 0) {
                break;
            }
            // 貪欲な特殊化: 適合率が最も上がる条件を足す
            while (rule.body.size() < config.max_body && current.counter_covered > 0) {
                Rule best_rule = rule;
                Evaluation best = current;
                for (const std::string& feature : vocabulary) {
                    for (const bool negated : {false, true}) {
                        const Rule trial = specialize(rule, literal_of_feature(feature, negated), id);
                        const Evaluation value = evaluate_rule(trial, remaining);
                        if (value.target_covered == 0) {
                            continue;
                        }
                        const int gain = precision_percent(value) - precision_percent(best);
                        if (gain > 0 || (gain == 0 && value.target_covered > best.target_covered)) {
                            best = value;
                            best_rule = trial;
                        }
                    }
                }
                if (best_rule.body.size() == rule.body.size()) {
                    break;
                }
                rule = best_rule;
                current = best;
            }
            // 反例誘導: 正例に適用されず反例にだけ成り立つ単独の条件を例外として足す
            for (int attempt = 0; attempt < 2 && current.counter_covered > 0; ++attempt) {
                Rule best_rule = rule;
                Evaluation best = current;
                for (const std::string& feature : vocabulary) {
                    const Rule trial = add_exception(rule, {literal_of_feature(feature, false)}, id);
                    const Evaluation value = evaluate_rule(trial, remaining);
                    if (value.target_covered == current.target_covered &&
                        value.counter_covered < best.counter_covered) {
                        best = value;
                        best_rule = trial;
                    }
                }
                if (best_rule.exceptions.size() == rule.exceptions.size()) {
                    break;
                }
                rule = best_rule;
                current = best;
            }
            // 一般化: 適合率と反例数を保てる条件は外す
            for (std::size_t index = rule.body.size(); index-- > 0;) {
                if (rule.body[index].predicate == "legal_move") {
                    continue;
                }
                try {
                    const Rule trial = generalize(rule, index, id);
                    const Evaluation value = evaluate_rule(trial, remaining);
                    if (value.counter_covered <= current.counter_covered &&
                        value.target_covered >= current.target_covered) {
                        rule = trial;
                        current = value;
                    }
                } catch (const std::invalid_argument&) {
                    continue;
                }
            }
            RuleRecord record;
            record.rule = rule;
            record.origin = "ilp";
            record.version = rule.version;
            record.empirical_precision_percent = precision_percent(current);
            record.scope = "合法手M1つに対する " + std::string(predicate) + "(M) の判定。有限領域の型付き事実のみ";
            record.meaning = rule_to_text(rule);
            for (const PreparedExample& example : remaining) {
                if (!applies(rule, example.features)) {
                    continue;
                }
                (is_target(rule, example) ? record.support_examples : record.counterexamples)
                    .push_back(example.example.id);
            }
            if (current.target_covered < config.min_support) {
                record.decision_reason = "不採用: 支持例が最小数(" + std::to_string(config.min_support) + ")未満";
            } else if (current.strong_target < config.min_strong_support) {
                record.decision_reason = "不採用: teacher 以外の出典の支持例が不足(教師棋譜の着手は絶対正解にしない)";
            } else if (record.empirical_precision_percent < config.precision_percent) {
                record.decision_reason = "不採用: 適合率が基準(" + std::to_string(config.precision_percent) + "%)未満";
            } else {
                record.adopted = true;
                record.decision_reason = "採用: 適合率 " + std::to_string(record.empirical_precision_percent) +
                                         "% で支持例と強い出典の支持例が基準以上。論理的妥当性は未証明(unproven)";
            }
            records.push_back(record);
            if (current.target_covered == 0) {
                break;
            }
            // 被覆した狙う側の例を除いて次の規則を探す
            std::vector<PreparedExample> next;
            for (const PreparedExample& example : remaining) {
                if (!(applies(rule, example.features) && is_target(rule, example))) {
                    next.push_back(example);
                }
            }
            remaining = std::move(next);
        }
    }
    return records;
}

CounterexampleKind classify_counterexample(const Rule& rule, const PreparedExample& example) {
    if (!applies(rule, example.features)) {
        return CounterexampleKind::NotApplicable;
    }
    const std::string& provenance = example.example.provenance;
    return (provenance == "independent_search" || provenance == "core_exact") ? CounterexampleKind::Logical
                                                                              : CounterexampleKind::Empirical;
}

std::vector<Rule> propose_repairs(const Rule& rule, const std::vector<PreparedExample>& counterexamples,
                                  const std::vector<PreparedExample>& positives, const std::string& id_prefix) {
    std::vector<Rule> repairs;
    std::set<std::string> vocabulary;
    for (const PreparedExample& example : counterexamples) {
        vocabulary.insert(example.features.begin(), example.features.end());
    }
    for (const PreparedExample& example : positives) {
        vocabulary.insert(example.features.begin(), example.features.end());
    }
    vocabulary.erase("legal_move");
    std::vector<PreparedExample> all = positives;
    all.insert(all.end(), counterexamples.begin(), counterexamples.end());
    const Evaluation before = evaluate_rule(rule, all);
    std::size_t serial = 0;
    const auto keep = [&](const Rule& candidate) {
        const Evaluation after = evaluate_rule(candidate, all);
        if (after.target_covered >= before.target_covered && after.counter_covered < before.counter_covered) {
            repairs.push_back(candidate);
        }
    };
    for (const std::string& feature : vocabulary) {
        const std::string id = id_prefix + std::to_string(++serial);
        keep(specialize(rule, literal_of_feature(feature, false), id));
        keep(specialize(rule, literal_of_feature(feature, true), id + "n"));
        keep(add_exception(rule, {literal_of_feature(feature, false)}, id + "x"));
    }
    std::sort(repairs.begin(), repairs.end(), [&](const Rule& a, const Rule& b) {
        return std::make_pair(repair_size(rule, a), a.id) < std::make_pair(repair_size(rule, b), b.id);
    });
    return repairs;
}

std::size_t repair_size(const Rule& before, const Rule& after) {
    std::size_t size = 0;
    const auto count = [](const Rule& rule) {
        std::size_t total = rule.body.size();
        for (const std::vector<Literal>& exception : rule.exceptions) {
            total += exception.size();
        }
        return total;
    };
    const std::size_t a = count(before);
    const std::size_t b = count(after);
    size += a > b ? a - b : b - a;
    size += before.priority != after.priority ? 1 : 0;
    return size;
}

void RuleStore::publish(RuleBundle bundle) {
    (void)validate_bundle(bundle);
    if (bundle.version.empty()) {
        throw std::invalid_argument("bundle version must not be empty");
    }
    auto shared = std::make_shared<const RuleBundle>(std::move(bundle));
    const std::lock_guard<std::mutex> lock(mutex_);
    if (bundles_.count(shared->version) != 0) {
        throw std::invalid_argument("bundle version already published: " + shared->version);
    }
    bundles_[shared->version] = shared;
    order_.push_back(shared->version);
}

std::shared_ptr<const RuleBundle> RuleStore::current() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return order_.empty() ? nullptr : bundles_.at(order_.back());
}

std::shared_ptr<const RuleBundle> RuleStore::get(const std::string& version) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto found = bundles_.find(version);
    return found == bundles_.end() ? nullptr : found->second;
}

std::vector<std::string> RuleStore::versions() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return order_;
}

void RuleStore::quarantine(const std::string& rule_id, const std::string& version) {
    const std::shared_ptr<const RuleBundle> now = current();
    if (!now) {
        throw std::invalid_argument("no published bundle");
    }
    RuleBundle next = *now;
    next.version = version;
    bool found = false;
    for (Rule& rule : next.rules) {
        if (rule.id == rule_id || rule.id.rfind(rule_id + "__forall", 0) == 0) {
            rule.state = RuleState::Quarantine;
            found = true;
        }
    }
    if (!found) {
        throw std::invalid_argument("rule not found: " + rule_id);
    }
    publish(std::move(next));
}

PropagationReport propagate_retraction(const DecisionTrace& trace, const std::string& rule_id) {
    PropagationReport report;
    std::vector<bool> valid(trace.facts.size(), false);
    for (const Fact& fact : trace.facts) {
        valid[fact.id] = fact.source.rfind("core:", 0) == 0;
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (const Fact& fact : trace.facts) {
            if (valid[fact.id]) {
                continue;
            }
            for (const Derivation& derivation : trace.derivations[fact.id]) {
                if (derivation.rule_id == rule_id || derivation.truth == Truth::Unknown) {
                    continue;
                }
                if (std::all_of(derivation.premises.begin(), derivation.premises.end(),
                                [&](std::size_t p) { return valid[p]; })) {
                    valid[fact.id] = true;
                    changed = true;
                    break;
                }
            }
        }
    }
    for (const Fact& fact : trace.facts) {
        if (fact.truth == Truth::Unknown || fact.source.rfind("rule:", 0) != 0) {
            continue;
        }
        const bool used_rule = std::any_of(trace.derivations[fact.id].begin(), trace.derivations[fact.id].end(),
                                           [&](const Derivation& d) { return d.rule_id == rule_id; });
        if (!valid[fact.id]) {
            report.invalidated.push_back(atom_key(fact.atom));
        } else if (used_rule) {
            report.retained.push_back(atom_key(fact.atom));
        }
    }
    // 否定・例外を介した影響は、規則を撤回した再推論との差で求める
    const RuleBundle bundle = parse_rules(trace.rules_text, trace.bundle_version);
    if (std::any_of(bundle.rules.begin(), bundle.rules.end(), [&](const Rule& r) { return r.id == rule_id; })) {
        const DecisionTrace after = counterfactual_without_rule(trace, rule_id);
        std::set<std::string> after_keys;
        std::set<std::string> before_keys;
        for (const Fact& fact : after.facts) {
            after_keys.insert(atom_key(fact.atom));
        }
        for (const Fact& fact : trace.facts) {
            before_keys.insert(atom_key(fact.atom));
        }
        std::vector<std::string> still;
        for (const std::string& key : report.retained) {
            (after_keys.count(key) != 0 ? still : report.invalidated).push_back(key);
        }
        report.retained = std::move(still);
        for (const std::string& key : before_keys) {
            if (after_keys.count(key) == 0 &&
                std::find(report.invalidated.begin(), report.invalidated.end(), key) == report.invalidated.end()) {
                report.invalidated.push_back(key);
            }
        }
        for (const std::string& key : after_keys) {
            if (before_keys.count(key) == 0) {
                report.newly_derived.push_back(key);
            }
        }
    }
    return report;
}

namespace {

/*
{ "責務": "record_quote: 文字列をJSON文字列にする(制御文字と引用符・バックスラッシュをエスケープ)", "引数": { "text": "文字列" }, "戻り値": "引用符つきのJSON文字列" }
*/
std::string record_quote(const std::string& text) {
    std::string out = "\"";
    for (const char ch : text) {
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\r':
            out += "\\r";
            break;
        default:
            if (static_cast<unsigned char>(ch) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(ch));
                out += buffer;
            } else {
                out.push_back(ch);
            }
        }
    }
    return out + "\"";
}

/*
{ "責務": "record_member: JSONオブジェクトの必須キーを得る", "引数": { "node": "オブジェクト", "key": "キー" }, "戻り値": "値", "エラー": "無ければ std::invalid_argument" }
*/
const json::Node& record_member(const json::Node& node, const char* key) {
    const json::Node* found = node.find(key);
    if (found == nullptr) {
        throw std::invalid_argument(std::string("rule record json lacks key: ") + key);
    }
    return *found;
}

/*
{ "責務": "record_text: JSONオブジェクトの必須の文字列キーを得る", "引数": { "node": "オブジェクト", "key": "キー" }, "戻り値": "復号済みの文字列", "エラー": "キーが無い、または文字列でない場合は std::invalid_argument" }
*/
std::string record_text(const json::Node& node, const char* key) {
    const json::Node& value = record_member(node, key);
    if (value.kind != json::Kind::String) {
        throw std::invalid_argument(std::string("rule record json: string expected for key: ") + key);
    }
    return value.text;
}

/*
{ "責務": "record_number: JSONオブジェクトの必須の整数キーを得る", "引数": { "node": "オブジェクト", "key": "キー" }, "戻り値": "整数の字句", "エラー": "キーが無い、または数値でない場合は std::invalid_argument" }
*/
const std::string& record_number(const json::Node& node, const char* key) {
    const json::Node& value = record_member(node, key);
    if (value.kind != json::Kind::Number) {
        throw std::invalid_argument(std::string("rule record json: number expected for key: ") + key);
    }
    return value.text;
}

/*
{ "責務": "record_strings: JSON配列を文字列の列にする(要素が文字列でなければ拒否)", "引数": { "node": "配列" }, "戻り値": "文字列の列", "エラー": "要素が文字列でない場合は std::invalid_argument" }
*/
std::vector<std::string> record_strings(const json::Node& node) {
    if (node.kind != json::Kind::Array) {
        throw std::invalid_argument("rule record json: array expected");
    }
    std::vector<std::string> out;
    for (const json::Node& item : node.values) {
        if (item.kind != json::Kind::String) {
            throw std::invalid_argument("rule record json: string expected in array");
        }
        out.push_back(item.text);
    }
    return out;
}

} // namespace

std::string rule_record_to_json(const RuleRecord& record) {
    std::string out = "{\"rule\":" + record_quote(rule_to_text(record.rule));
    if (!record.helpers.empty()) {
        out += ",\"helpers\":[";
        for (std::size_t i = 0; i < record.helpers.size(); ++i) {
            out += (i == 0 ? "" : ",") + record_quote(rule_to_text(record.helpers[i]));
        }
        out += "]";
    }
    out += ",\"meaning\":" + record_quote(record.meaning);
    out += ",\"scope\":" + record_quote(record.scope);
    out += ",\"origin\":" + record_quote(record.origin);
    out += ",\"parents\":[";
    for (std::size_t i = 0; i < record.parents.size(); ++i) {
        out += (i == 0 ? "" : ",") + record_quote(record.parents[i]);
    }
    out += "],\"support_examples\":[";
    for (std::size_t i = 0; i < record.support_examples.size(); ++i) {
        out += (i == 0 ? "" : ",") + record_quote(record.support_examples[i]);
    }
    out += "],\"counterexamples\":[";
    for (std::size_t i = 0; i < record.counterexamples.size(); ++i) {
        out += (i == 0 ? "" : ",") + record_quote(record.counterexamples[i]);
    }
    out += "],\"empirical_precision_percent\":" + std::to_string(record.empirical_precision_percent);
    out += ",\"logical_status\":" + record_quote(record.logical_status);
    out += std::string(",\"adopted\":") + (record.adopted ? "true" : "false");
    out += ",\"decision_reason\":" + record_quote(record.decision_reason);
    out += ",\"version\":" + std::to_string(record.version) + "}";
    return out;
}

RuleRecord rule_record_from_json(const std::string& text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("rule record json is invalid: ") + error.what());
    }
    if (root.kind != json::Kind::Object) {
        throw std::invalid_argument("rule record json: object expected");
    }

    const json::Node& rule_node = record_member(root, "rule");
    if (rule_node.kind != json::Kind::String) {
        throw std::invalid_argument("rule record json: rule must be a string");
    }
    // 規則DSLの1行と量化の補助規則をまとめて読み直す。1行に1規則でなければ拒否する。
    std::vector<std::string> lines{rule_node.text};
    if (const json::Node* helpers = root.find("helpers")) {
        const std::vector<std::string> extra = record_strings(*helpers);
        lines.insert(lines.end(), extra.begin(), extra.end());
    }
    std::string source;
    for (const std::string& line : lines) {
        if (line.find('\n') != std::string::npos) {
            throw std::invalid_argument("rule record json: rule must be exactly one rule line");
        }
        source += line + "\n";
    }
    const RuleBundle bundle = parse_rules(source, "record");
    if (bundle.rules.size() != lines.size()) {
        throw std::invalid_argument("rule record json: rule must be exactly one rule line");
    }

    RuleRecord record;
    record.rule = bundle.rules.front();
    record.helpers.assign(bundle.rules.begin() + 1, bundle.rules.end());
    for (const Rule& helper : record.helpers) {
        // 補助規則の枠で無関係な規則を持ち込ませない
        if (helper.id.rfind(record.rule.id + "__forall", 0) != 0) {
            throw std::invalid_argument("rule record json: helper does not belong to the rule: " + helper.id);
        }
    }
    record.meaning = record_text(root, "meaning");
    record.scope = record_text(root, "scope");
    record.origin = record_text(root, "origin");
    record.parents = record_strings(record_member(root, "parents"));
    record.support_examples = record_strings(record_member(root, "support_examples"));
    record.counterexamples = record_strings(record_member(root, "counterexamples"));
    record.empirical_precision_percent = std::stoi(record_number(root, "empirical_precision_percent"));
    record.logical_status = record_text(root, "logical_status");
    const json::Node& adopted = record_member(root, "adopted");
    if (adopted.kind != json::Kind::Boolean) {
        throw std::invalid_argument("rule record json: adopted must be a boolean");
    }
    record.adopted = adopted.boolean;
    record.decision_reason = record_member(root, "decision_reason").text;
    record.version = static_cast<std::uint32_t>(std::stoul(record_number(root, "version")));
    return record;
}

void save_rule_records(const std::string& path, const std::vector<RuleRecord>& records) {
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        for (const RuleRecord& record : records) {
            out << rule_record_to_json(record) << '\n';
        }
        out.flush();
        if (!out) {
            throw std::runtime_error("cannot write rule records: " + temporary);
        }
    }
    std::filesystem::rename(temporary, path);
}

std::vector<RuleRecord> load_rule_records(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open rule records: " + path);
    }
    std::vector<RuleRecord> records;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty()) {
            records.push_back(rule_record_from_json(line));
        }
    }
    return records;
}

RuleBundle bundle_from_records(const RuleBundle& base, const std::vector<RuleRecord>& records,
                               const std::string& version) {
    RuleBundle bundle = base;
    bundle.version = version;
    for (const RuleRecord& record : records) {
        if (record.adopted) {
            bundle.rules.push_back(record.rule);
            bundle.rules.insert(bundle.rules.end(), record.helpers.begin(), record.helpers.end());
        }
    }
    (void)validate_bundle(bundle);
    return bundle;
}

} // namespace kadoka::shogi::kotodama
