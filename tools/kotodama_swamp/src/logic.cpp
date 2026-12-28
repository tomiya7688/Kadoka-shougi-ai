#include "kadoka/kotodama_swamp/logic.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::kotodama {

namespace {

/*
{ "責務": "trim: 前後の空白を除く", "引数": { "text": "文字列" }, "戻り値": "空白を除いた文字列" }
*/
std::string trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

/*
{ "責務": "split_top: 括弧の外のカンマで分割する", "引数": { "text": "文字列" }, "戻り値": "分割して trim した列(空要素は残す)" }
*/
std::vector<std::string> split_top(std::string_view text) {
    std::vector<std::string> parts;
    int depth = 0;
    std::string current;
    for (const char ch : text) {
        if (ch == '(') {
            ++depth;
        } else if (ch == ')') {
            --depth;
        }
        if (ch == ',' && depth == 0) {
            parts.push_back(trim(current));
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    parts.push_back(trim(current));
    return parts;
}

/*
{ "責務": "is_variable_name: 変数名(先頭が英大文字か下線)か判定する", "引数": { "text": "語" }, "戻り値": "変数なら true" }
*/
bool is_variable_name(const std::string& text) {
    return !text.empty() && (std::isupper(static_cast<unsigned char>(text[0])) != 0 || text[0] == '_');
}

/*
{ "責務": "parse_literal: 1つのリテラルを解析する", "引数": { "raw": "not p(A,b) 形式の文字列" }, "戻り値": "リテラル", "エラー": "構文違反は std::invalid_argument" }
*/
Literal parse_literal(const std::string& raw) {
    Literal literal;
    std::string text = trim(raw);
    if (text.rfind("not ", 0) == 0) {
        literal.negated = true;
        text = trim(text.substr(4));
    }
    const std::size_t open = text.find('(');
    if (open == std::string::npos) {
        literal.predicate = text;
    } else {
        if (text.back() != ')') {
            throw std::invalid_argument("literal must end with ')': " + raw);
        }
        literal.predicate = trim(text.substr(0, open));
        const std::string inner = text.substr(open + 1, text.size() - open - 2);
        if (!trim(inner).empty()) {
            for (const std::string& arg : split_top(inner)) {
                if (arg.empty()) {
                    throw std::invalid_argument("empty argument in literal: " + raw);
                }
                literal.args.push_back(Term{is_variable_name(arg), arg});
            }
        }
    }
    if (literal.predicate.empty()) {
        throw std::invalid_argument("literal has no predicate: " + raw);
    }
    for (const char ch : literal.predicate) {
        if (std::isalnum(static_cast<unsigned char>(ch)) == 0 && ch != '_') {
            throw std::invalid_argument("bad predicate name: " + literal.predicate);
        }
    }
    return literal;
}

/*
{ "責務": "literal_to_text: リテラルを DSL 文字列にする", "引数": { "literal": "リテラル" }, "戻り値": "DSL 文字列" }
*/
std::string literal_to_text(const Literal& literal) {
    std::string out = literal.negated ? "not " : "";
    out += literal.predicate;
    if (!literal.args.empty()) {
        out += "(";
        for (std::size_t i = 0; i < literal.args.size(); ++i) {
            out += (i == 0 ? "" : ",") + literal.args[i].text;
        }
        out += ")";
    }
    return out;
}

/*
{ "責務": "conjunction_to_text: リテラルの連言を DSL 文字列にする", "引数": { "literals": "連言" }, "戻り値": "カンマ区切りの文字列" }
*/
std::string conjunction_to_text(const std::vector<Literal>& literals) {
    std::string out;
    for (std::size_t i = 0; i < literals.size(); ++i) {
        out += (i == 0 ? "" : ", ") + literal_to_text(literals[i]);
    }
    return out;
}

/*
{ "責務": "collect_vars: リテラル中の変数名を集める", "引数": { "literal": "リテラル", "vars": "追加先" } }
*/
void collect_vars(const Literal& literal, std::set<std::string>& vars) {
    for (const Term& term : literal.args) {
        if (term.variable) {
            vars.insert(term.text);
        }
    }
}

/*
{ "責務": "Look: 基底の述語を3値で引いた結果", "フィールド": { "value": "0=偽 1=真 2=未確認", "truth": "真の時の確かさ", "id": "真の時の事実ID" } }
*/
struct Look {
    int value{0};
    Truth truth{Truth::Exact};
    std::size_t id{0};
};

/*
{
  "責務": "look: 基底の述語を3値で引く",
  "処理": "存在すれば真(確かさが Unknown なら未確認)。不在は閉世界かつ検討済みなら偽、それ以外は未確認",
  "引数": { "base": "事実の集合", "atom": "基底の述語" },
  "戻り値": "3値の結果"
}
*/
Look look(const FactBase& base, const Atom& atom) {
    const auto found = base.index.find(atom_key(atom));
    if (found != base.index.end()) {
        const Fact& fact = base.facts[found->second];
        if (fact.truth == Truth::Unknown) {
            return Look{2, Truth::Unknown, fact.id};
        }
        return Look{1, fact.truth, fact.id};
    }
    if (base.incomplete || base.closed_predicates.count(atom.predicate) == 0) {
        return Look{2, Truth::Unknown, 0};
    }
    if (!atom.args.empty() && base.unexamined_keys.count(atom.args[0]) != 0) {
        return Look{2, Truth::Unknown, 0};
    }
    return Look{0, Truth::Exact, 0};
}

using Binding = std::map<std::string, std::string>;

/*
{ "責務": "ground: リテラルを束縛で基底にする", "引数": { "literal": "リテラル", "binding": "束縛" }, "戻り値": "基底の述語" }
*/
Atom ground(const Literal& literal, const Binding& binding) {
    Atom atom;
    atom.predicate = literal.predicate;
    for (const Term& term : literal.args) {
        atom.args.push_back(term.variable ? binding.at(term.text) : term.text);
    }
    return atom;
}

/*
{
  "責務": "eval_conjunction: 例外の連言を3値で評価する",
  "引数": { "base": "事実の集合", "literals": "連言", "binding": "束縛" },
  "戻り値": "0=偽 1=真 2=未確認(偽が1つでもあれば偽)"
}
*/
int eval_conjunction(const FactBase& base, const std::vector<Literal>& literals, const Binding& binding) {
    bool unknown = false;
    for (const Literal& literal : literals) {
        const Look result = look(base, ground(literal, binding));
        int value = result.value;
        if (literal.negated && value != 2) {
            value = value == 1 ? 0 : 1;
        }
        if (value == 0) {
            return 0;
        }
        unknown = unknown || value == 2;
    }
    return unknown ? 2 : 1;
}

} // namespace

std::string atom_key(const Atom& atom) {
    std::string out = atom.predicate + "(";
    for (std::size_t i = 0; i < atom.args.size(); ++i) {
        out += (i == 0 ? "" : ",") + atom.args[i];
    }
    return out + ")";
}

const char* truth_name(Truth truth) {
    switch (truth) {
    case Truth::Exact:
        return "exact";
    case Truth::Heuristic:
        return "heuristic";
    case Truth::Hypothesis:
        return "hypothesis";
    case Truth::Unknown:
        return "unknown";
    }
    return "unknown";
}

Truth truth_from_name(std::string_view name) {
    for (const Truth truth : {Truth::Exact, Truth::Heuristic, Truth::Hypothesis, Truth::Unknown}) {
        if (name == truth_name(truth)) {
            return truth;
        }
    }
    throw std::invalid_argument("unknown truth name: " + std::string(name));
}

const char* state_name(RuleState state) {
    switch (state) {
    case RuleState::Active:
        return "active";
    case RuleState::Quarantine:
        return "quarantine";
    case RuleState::Retired:
        return "retired";
    }
    return "active";
}

RuleState state_from_name(std::string_view name) {
    for (const RuleState state : {RuleState::Active, RuleState::Quarantine, RuleState::Retired}) {
        if (name == state_name(state)) {
            return state;
        }
    }
    throw std::invalid_argument("unknown rule state name: " + std::string(name));
}

std::string rule_to_text(const Rule& rule) {
    std::string out = "rule " + rule.id + " prio=" + std::to_string(rule.priority) +
                      " truth=" + truth_name(rule.truth) + " state=" + state_name(rule.state) +
                      " ver=" + std::to_string(rule.version) + " : " + literal_to_text(rule.head) + " :- " +
                      conjunction_to_text(rule.body);
    for (const std::vector<Literal>& exception : rule.exceptions) {
        out += " unless " + conjunction_to_text(exception);
    }
    return out + ".";
}

std::string bundle_to_text(const RuleBundle& bundle) {
    std::string out;
    for (const Rule& rule : bundle.rules) {
        out += rule_to_text(rule) + "\n";
    }
    return out;
}

std::string bundle_hash(const RuleBundle& bundle) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char ch : bundle.version + "\n" + bundle_to_text(bundle)) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ULL;
    }
    std::ostringstream stream;
    stream << std::hex << hash;
    return stream.str();
}

std::map<std::string, int> validate_bundle(const RuleBundle& bundle) {
    std::map<std::string, int> strata;
    std::set<std::string> ids;
    for (const Rule& rule : bundle.rules) {
        if (rule.id.empty() || !ids.insert(rule.id).second) {
            throw std::invalid_argument("rule id must be unique and non-empty: " + rule.id);
        }
        if (rule.head.negated || rule.body.empty() || rule.truth == Truth::Unknown) {
            throw std::invalid_argument("rule must have positive head, body and known truth: " + rule.id);
        }
        std::set<std::string> positive_vars;
        bool has_positive = false;
        for (const Literal& literal : rule.body) {
            if (!literal.negated) {
                has_positive = true;
                collect_vars(literal, positive_vars);
            }
        }
        if (!has_positive) {
            throw std::invalid_argument("rule needs a positive body literal: " + rule.id);
        }
        std::set<std::string> used;
        collect_vars(rule.head, used);
        for (const Literal& literal : rule.body) {
            if (literal.negated) {
                collect_vars(literal, used);
            }
        }
        for (const std::vector<Literal>& exception : rule.exceptions) {
            for (const Literal& literal : exception) {
                collect_vars(literal, used);
            }
        }
        for (const std::string& var : used) {
            if (positive_vars.count(var) == 0) {
                throw std::invalid_argument("variable " + var + " is not bound by a positive literal in rule " +
                                            rule.id);
            }
        }
        strata[rule.head.predicate];
        for (const Literal& literal : rule.body) {
            strata[literal.predicate];
        }
        for (const std::vector<Literal>& exception : rule.exceptions) {
            for (const Literal& literal : exception) {
                strata[literal.predicate];
            }
        }
    }
    const std::size_t limit = strata.size() + 1;
    for (std::size_t round = 0; round <= limit; ++round) {
        bool changed = false;
        const auto raise = [&](const std::string& head, int value) {
            if (strata[head] < value) {
                strata[head] = value;
                changed = true;
            }
        };
        for (const Rule& rule : bundle.rules) {
            for (const Literal& literal : rule.body) {
                raise(rule.head.predicate, strata[literal.predicate] + (literal.negated ? 1 : 0));
            }
            for (const std::vector<Literal>& exception : rule.exceptions) {
                for (const Literal& literal : exception) {
                    raise(rule.head.predicate, strata[literal.predicate] + 1);
                }
            }
        }
        if (!changed) {
            return strata;
        }
    }
    throw std::invalid_argument("rule bundle is not stratifiable: negation or exception inside a cycle");
}

/*
{
  "責務": "validate_types: 規則の全リテラルを型宣言に照らして検査する",
  "処理": "宣言の重複、未宣言述語、引数の個数、規則内の変数の型の食い違い、許容集合外の定数を順に調べる",
  "引数": { "bundle": "規則束", "decls": "型宣言の列", "domains": "型名から許容定数集合への対応" },
  "エラー": "違反は std::invalid_argument(規則IDを含む)"
}
*/
void validate_types(const RuleBundle& bundle, const std::vector<PredicateDecl>& decls,
                    const std::map<std::string, std::set<std::string>>& domains) {
    std::map<std::string, const PredicateDecl*> by_name;
    for (const PredicateDecl& decl : decls) {
        if (decl.name.empty() || !by_name.emplace(decl.name, &decl).second) {
            throw std::invalid_argument("predicate declaration must be unique and named: " + decl.name);
        }
    }
    for (const Rule& rule : bundle.rules) {
        // 規則の中で変数に与えた型。同じ変数を別の型の位置に使うと拒否する
        std::map<std::string, std::string> var_types;
        const auto check = [&](const Literal& literal) {
            const auto found = by_name.find(literal.predicate);
            if (found == by_name.end()) {
                throw std::invalid_argument("undeclared predicate " + literal.predicate + " in rule " + rule.id);
            }
            const PredicateDecl& decl = *found->second;
            if (decl.arg_types.size() != literal.args.size()) {
                throw std::invalid_argument("arity mismatch for " + literal.predicate + " in rule " + rule.id);
            }
            for (std::size_t index = 0; index < literal.args.size(); ++index) {
                const Term& term = literal.args[index];
                const std::string& type = decl.arg_types[index];
                if (term.variable) {
                    const auto bound = var_types.emplace(term.text, type);
                    if (!bound.second && bound.first->second != type) {
                        throw std::invalid_argument("variable " + term.text + " has conflicting types in rule " +
                                                    rule.id);
                    }
                    continue;
                }
                const auto domain = domains.find(type);
                if (domain != domains.end() && !domain->second.empty() && domain->second.count(term.text) == 0) {
                    throw std::invalid_argument("constant " + term.text + " is outside type " + type + " in rule " +
                                                rule.id);
                }
            }
        };
        check(rule.head);
        for (const Literal& literal : rule.body) {
            check(literal);
        }
        for (const std::vector<Literal>& exception : rule.exceptions) {
            for (const Literal& literal : exception) {
                check(literal);
            }
        }
    }
}

RuleBundle parse_rules(std::string_view text, const std::string& version) {
    RuleBundle bundle;
    bundle.version = version;
    std::istringstream stream{std::string(text)};
    std::string raw;
    while (std::getline(stream, raw)) {
        const std::size_t comment = raw.find('#');
        const std::string line = trim(comment == std::string::npos ? raw : raw.substr(0, comment));
        if (line.empty()) {
            continue;
        }
        if (line.rfind("rule ", 0) != 0) {
            throw std::invalid_argument("rule line must start with 'rule ': " + line);
        }
        std::size_t colon = std::string::npos;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (line[i] == ':' && (i + 1 >= line.size() || line[i + 1] != '-')) {
                colon = i;
                break;
            }
        }
        if (colon == std::string::npos) {
            throw std::invalid_argument("rule line needs ' : ': " + line);
        }
        std::istringstream header(line.substr(5, colon - 5));
        Rule rule;
        header >> rule.id;
        std::string item;
        while (header >> item) {
            const std::size_t eq = item.find('=');
            if (eq == std::string::npos) {
                throw std::invalid_argument("bad rule attribute: " + item);
            }
            const std::string key = item.substr(0, eq);
            const std::string value = item.substr(eq + 1);
            if (key == "prio") {
                rule.priority = std::stoi(value);
            } else if (key == "truth") {
                rule.truth = truth_from_name(value);
            } else if (key == "state") {
                rule.state = state_from_name(value);
            } else if (key == "ver") {
                rule.version = static_cast<std::uint32_t>(std::stoul(value));
            } else {
                throw std::invalid_argument("unknown rule attribute: " + key);
            }
        }
        std::string rest = trim(line.substr(colon + 1));
        if (!rest.empty() && rest.back() == '.') {
            rest.pop_back();
        }
        const std::size_t arrow = rest.find(":-");
        if (arrow == std::string::npos) {
            throw std::invalid_argument("rule needs ':-': " + line);
        }
        rule.head = parse_literal(rest.substr(0, arrow));
        std::string body_text = rest.substr(arrow + 2);
        std::vector<std::string> segments;
        std::size_t position = 0;
        while (true) {
            const std::size_t next = body_text.find(" unless ", position);
            if (next == std::string::npos) {
                segments.push_back(body_text.substr(position));
                break;
            }
            segments.push_back(body_text.substr(position, next - position));
            position = next + 8;
        }
        for (const std::string& part : split_top(segments[0])) {
            rule.body.push_back(parse_literal(part));
        }
        for (std::size_t i = 1; i < segments.size(); ++i) {
            std::vector<Literal> exception;
            for (const std::string& part : split_top(segments[i])) {
                exception.push_back(parse_literal(part));
            }
            rule.exceptions.push_back(std::move(exception));
        }
        bundle.rules.push_back(std::move(rule));
    }
    (void)validate_bundle(bundle);
    return bundle;
}

std::size_t fact_add(FactBase& base, const Atom& atom, const std::string& source, Truth truth) {
    const std::string key = atom_key(atom);
    const auto found = base.index.find(key);
    if (found != base.index.end()) {
        Fact& fact = base.facts[found->second];
        if (static_cast<int>(truth) > static_cast<int>(fact.truth)) {
            fact.truth = truth;
            fact.source = source;
        }
        return fact.id;
    }
    Fact fact;
    fact.id = base.facts.size();
    fact.atom = atom;
    fact.source = source;
    fact.truth = truth;
    base.facts.push_back(std::move(fact));
    base.derivations.emplace_back();
    base.index[key] = base.facts.size() - 1;
    return base.facts.size() - 1;
}

InferenceReport infer(FactBase& base, const RuleBundle& bundle, const InferenceLimits& limits) {
    const std::map<std::string, int> strata = validate_bundle(bundle);
    InferenceReport report;
    std::vector<const Rule*> active;
    for (const Rule& rule : bundle.rules) {
        if (rule.state == RuleState::Active) {
            active.push_back(&rule);
            base.closed_predicates.insert(rule.head.predicate);
        }
    }
    int max_stratum = 0;
    for (const Rule* rule : active) {
        max_stratum = std::max(max_stratum, strata.at(rule->head.predicate));
    }
    for (int stratum = 0; stratum <= max_stratum && report.complete; ++stratum) {
        std::size_t rounds = 0;
        bool changed = true;
        while (changed && report.complete) {
            changed = false;
            if (++rounds > limits.max_rounds) {
                report.complete = false;
                report.stop = "round_limit";
                break;
            }
            ++report.rounds;
            for (const Rule* rule : active) {
                if (strata.at(rule->head.predicate) != stratum || !report.complete) {
                    continue;
                }
                std::vector<const Literal*> positives;
                for (const Literal& literal : rule->body) {
                    if (!literal.negated) {
                        positives.push_back(&literal);
                    }
                }
                const std::size_t snapshot = base.facts.size();
                std::function<void(std::size_t, Binding&, std::vector<std::size_t>&)> join =
                    [&](std::size_t depth, Binding& binding, std::vector<std::size_t>& premises) {
                        if (!report.complete) {
                            return;
                        }
                        if (depth == positives.size()) {
                            Derivation derivation;
                            derivation.rule_id = rule->id;
                            derivation.premises = premises;
                            derivation.binding.assign(binding.begin(), binding.end());
                            Truth truth = rule->truth;
                            bool unknown = false;
                            for (const std::size_t id : premises) {
                                truth = static_cast<int>(base.facts[id].truth) < static_cast<int>(truth)
                                            ? base.facts[id].truth
                                            : truth;
                                unknown = unknown || base.facts[id].truth == Truth::Unknown;
                            }
                            for (const Literal& literal : rule->body) {
                                if (!literal.negated) {
                                    continue;
                                }
                                const Atom atom = ground(literal, binding);
                                const Look result = look(base, atom);
                                if (result.value == 1) {
                                    return;
                                }
                                unknown = unknown || result.value == 2;
                                derivation.absent.push_back(atom_key(atom));
                            }
                            for (std::size_t i = 0; i < rule->exceptions.size(); ++i) {
                                const int value = eval_conjunction(base, rule->exceptions[i], binding);
                                if (value == 1) {
                                    return;
                                }
                                unknown = unknown || value == 2;
                                derivation.exceptions.push_back("unless#" + std::to_string(i) +
                                                                (value == 2 ? ":unknown" : ":false"));
                            }
                            derivation.truth = unknown ? Truth::Unknown : truth;
                            const Atom head = ground(rule->head, binding);
                            if (base.facts.size() >= limits.max_facts && base.index.count(atom_key(head)) == 0) {
                                report.complete = false;
                                report.stop = "fact_limit";
                                return;
                            }
                            const std::size_t before_facts = base.facts.size();
                            const auto existing = base.index.find(atom_key(head));
                            const Truth before_truth =
                                existing == base.index.end() ? Truth::Unknown : base.facts[existing->second].truth;
                            const std::size_t id = fact_add(base, head, "rule:" + rule->id, derivation.truth);
                            std::vector<Derivation>& list = base.derivations[id];
                            const bool duplicate = std::any_of(list.begin(), list.end(), [&](const Derivation& other) {
                                return other.rule_id == derivation.rule_id && other.binding == derivation.binding;
                            });
                            if (!duplicate && list.size() < limits.max_alternatives) {
                                list.push_back(std::move(derivation));
                                changed = true;
                            }
                            if (base.facts.size() != before_facts || base.facts[id].truth != before_truth) {
                                changed = true;
                            }
                            return;
                        }
                        const Literal& literal = *positives[depth];
                        for (std::size_t id = 0; id < snapshot; ++id) {
                            const Atom& atom = base.facts[id].atom;
                            if (atom.predicate != literal.predicate || atom.args.size() != literal.args.size()) {
                                continue;
                            }
                            Binding next = binding;
                            bool ok = true;
                            for (std::size_t i = 0; i < literal.args.size() && ok; ++i) {
                                const Term& term = literal.args[i];
                                if (!term.variable) {
                                    ok = term.text == atom.args[i];
                                } else {
                                    const auto bound = next.find(term.text);
                                    if (bound == next.end()) {
                                        next[term.text] = atom.args[i];
                                    } else {
                                        ok = bound->second == atom.args[i];
                                    }
                                }
                            }
                            if (!ok) {
                                continue;
                            }
                            premises.push_back(id);
                            join(depth + 1, next, premises);
                            premises.pop_back();
                        }
                    };
                Binding binding;
                std::vector<std::size_t> premises;
                join(0, binding, premises);
            }
        }
    }
    if (!report.complete) {
        base.incomplete = true;
    }
    return report;
}

} // namespace kadoka::shogi::kotodama
