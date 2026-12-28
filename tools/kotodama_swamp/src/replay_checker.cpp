#include "kadoka/kotodama_swamp/replay_checker.hpp"

#include "kadoka/position.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace kadoka::shogi::kotodama {

namespace {

/*
{
  "責務": "TraceView: trace の事実を引く検査用の索引",
  "フィールド": { "by_key": "基底の述語から事実IDへの対応", "closed": "閉世界の述語", "unexamined": "未検討の対象" }
}
*/
struct TraceView {
    std::map<std::string, std::size_t> by_key;
    std::set<std::string> closed;
    std::set<std::string> unexamined;
};

/*
{
  "責務": "ground_text: リテラルを束縛で基底の文字列にする(検査用の独立実装)",
  "引数": { "literal": "リテラル", "binding": "束縛" },
  "戻り値": "基底の文字列。束縛が足りなければ nullopt の代わりに空文字列"
}
*/
std::string ground_text(const Literal& literal, const std::map<std::string, std::string>& binding) {
    Atom atom;
    atom.predicate = literal.predicate;
    for (const Term& term : literal.args) {
        if (term.variable) {
            const auto found = binding.find(term.text);
            if (found == binding.end()) {
                return "";
            }
            atom.args.push_back(found->second);
        } else {
            atom.args.push_back(term.text);
        }
    }
    return atom_key(atom);
}

/*
{
  "責務": "lookup3: 基底の文字列を3値で引く(検査用の独立実装)",
  "引数": { "trace": "trace", "view": "索引", "key": "基底の文字列", "predicate": "述語名", "first": "第1引数(無ければ空)" },
  "戻り値": "0=偽 1=真 2=未確認"
}
*/
int lookup3(const DecisionTrace& trace, const TraceView& view, const std::string& key, const std::string& predicate,
            const std::string& first) {
    const auto found = view.by_key.find(key);
    if (found != view.by_key.end()) {
        return trace.facts[found->second].truth == Truth::Unknown ? 2 : 1;
    }
    if (!trace.inference_complete || view.closed.count(predicate) == 0 ||
        (!first.empty() && view.unexamined.count(first) != 0)) {
        return 2;
    }
    return 0;
}

/*
{
  "責務": "check_derivation: 導出1件が規則の適用として正しいか検査する",
  "引数": { "trace": "trace", "view": "索引", "rule": "適用した規則", "fact": "結論の事実", "derivation": "導出", "out": "不一致の追加先" }
}
*/
void check_derivation(const DecisionTrace& trace, const TraceView& view, const Rule& rule, const Fact& fact,
                      const Derivation& derivation, std::vector<std::string>& out) {
    const std::string where = "fact " + atom_key(fact.atom) + " via " + rule.id + ": ";
    std::map<std::string, std::string> binding(derivation.binding.begin(), derivation.binding.end());
    if (ground_text(rule.head, binding) != atom_key(fact.atom)) {
        out.push_back(where + "head does not match the binding");
        return;
    }
    std::size_t next_premise = 0;
    Truth truth = rule.truth;
    bool unknown = false;
    for (const Literal& literal : rule.body) {
        if (literal.negated) {
            continue;
        }
        if (next_premise >= derivation.premises.size() || derivation.premises[next_premise] >= trace.facts.size()) {
            out.push_back(where + "premise missing");
            return;
        }
        const Fact& premise = trace.facts[derivation.premises[next_premise++]];
        if (ground_text(literal, binding) != atom_key(premise.atom)) {
            out.push_back(where + "premise " + atom_key(premise.atom) + " does not match the body");
        }
        truth = static_cast<int>(premise.truth) < static_cast<int>(truth) ? premise.truth : truth;
        unknown = unknown || premise.truth == Truth::Unknown;
    }
    for (const Literal& literal : rule.body) {
        if (!literal.negated) {
            continue;
        }
        const std::string key = ground_text(literal, binding);
        const std::string first =
            literal.args.empty() ? ""
                                 : (literal.args[0].variable ? binding[literal.args[0].text] : literal.args[0].text);
        const int value = lookup3(trace, view, key, literal.predicate, first);
        if (value == 1) {
            out.push_back(where + "negated literal " + key + " is actually present");
        }
        unknown = unknown || value == 2;
    }
    for (const std::vector<Literal>& exception : rule.exceptions) {
        bool all_true = true;
        for (const Literal& literal : exception) {
            const std::string key = ground_text(literal, binding);
            const std::string first = literal.args.empty() ? ""
                                                           : (literal.args[0].variable ? binding[literal.args[0].text]
                                                                                       : literal.args[0].text);
            int value = lookup3(trace, view, key, literal.predicate, first);
            if (literal.negated && value != 2) {
                value = value == 1 ? 0 : 1;
            }
            all_true = all_true && value == 1;
            unknown = unknown || value == 2;
        }
        if (all_true) {
            out.push_back(where + "an exception holds but the rule was applied");
        }
    }
    const Truth expected = unknown ? Truth::Unknown : truth;
    if (derivation.truth != expected) {
        out.push_back(where + "derivation truth differs from recomputation");
    }
}

/*
{
  "責務": "independent_labels: grounded ラベルを特性関数の最小不動点として独立に計算する",
  "引数": { "arguments": "論証(attackers は使わず、この関数が優先度から再計算する)", "lexicographic": "両陣営の優先度列を比べる方式なら true" },
  "戻り値": "論証ごとの in / out / undec / unverified"
}
*/
std::vector<std::string> independent_labels(const std::vector<ArgumentRecord>& arguments, bool lexicographic) {
    const std::size_t count = arguments.size();
    std::vector<std::vector<std::size_t>> attackers(count);
    const auto side = [&](std::size_t index) {
        std::vector<int> priorities;
        for (const ArgumentRecord& item : arguments) {
            if (item.truth != Truth::Unknown && item.move == arguments[index].move &&
                item.support == arguments[index].support) {
                priorities.push_back(item.priority);
            }
        }
        std::sort(priorities.rbegin(), priorities.rend());
        return priorities;
    };
    for (std::size_t target = 0; target < count; ++target) {
        for (std::size_t other = 0; other < count; ++other) {
            if (arguments[other].truth != Truth::Unknown && arguments[target].truth != Truth::Unknown &&
                arguments[other].move == arguments[target].move &&
                arguments[other].support != arguments[target].support &&
                (lexicographic ? side(other) >= side(target)
                               : arguments[other].priority >= arguments[target].priority)) {
                attackers[target].push_back(other);
            }
        }
    }
    std::vector<bool> in(count, false);
    std::vector<bool> out(count, false);
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; i < count; ++i) {
            if (arguments[i].truth == Truth::Unknown || in[i]) {
                continue;
            }
            if (std::all_of(attackers[i].begin(), attackers[i].end(), [&](std::size_t a) { return out[a]; })) {
                in[i] = true;
                changed = true;
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (!out[i] &&
                std::any_of(attackers[i].begin(), attackers[i].end(), [&](std::size_t a) { return in[a]; })) {
                out[i] = true;
                changed = true;
            }
        }
    }
    std::vector<std::string> labels(count);
    for (std::size_t i = 0; i < count; ++i) {
        labels[i] = arguments[i].truth == Truth::Unknown ? "unverified" : (in[i] ? "in" : (out[i] ? "out" : "undec"));
    }
    return labels;
}

/*
{
  "責務": "rebuild_base: trace のCore事実だけから基礎事実の集合を作り直す",
  "引数": { "trace": "trace" },
  "戻り値": "Core出典の事実・閉世界の述語・未検討の対象を戻した FactBase"
}
*/
FactBase rebuild_base(const DecisionTrace& trace) {
    FactBase base;
    for (const Fact& fact : trace.facts) {
        if (fact.source.rfind("core:", 0) == 0) {
            fact_add(base, fact.atom, fact.source, fact.truth);
        }
    }
    base.closed_predicates.insert(trace.closed_predicates.begin(), trace.closed_predicates.end());
    // 規則の導出で閉世界に加わった述語は infer が加えるため、Core の述語だけを戻す
    for (const std::string& name : core_predicate_names()) {
        base.closed_predicates.insert(name);
    }
    base.unexamined_keys.insert(trace.unexamined.begin(), trace.unexamined.end());
    return base;
}

/*
{
  "責務": "recompute_trace: 規則束と trace のCore事実から、推論・論証・判定をやり直した trace を作る",
  "引数": { "trace": "元の trace", "bundle": "使う規則束" },
  "戻り値": "再計算した trace"
}
*/
DecisionTrace recompute_trace(const DecisionTrace& trace, const RuleBundle& bundle) {
    FactBase base = rebuild_base(trace);
    const InferenceReport report = infer(base, bundle);
    DecisionTrace again = trace;
    again.facts = base.facts;
    again.derivations = base.derivations;
    again.inference_complete = report.complete;
    again.inference_stop = report.stop;
    again.arguments =
        build_arguments(again.facts, again.derivations, bundle, conflict_policy_from_name(trace.conflict_policy));
    for (CandidateRecord& candidate : again.candidates) {
        candidate.reason.clear();
        candidate.verdict.clear();
    }
    judge_candidates(again);
    return again;
}

} // namespace

ReplayReport replay_trace(const DecisionTrace& trace, bool verify_core) {
    ReplayReport report;
    const auto fail = [&](const std::string& text) { report.mismatches.push_back(text); };
    if (trace.schema != "kotodama_trace_v1") {
        fail("unknown trace schema: " + trace.schema);
    }
    if (trace.conflict_policy != "grounded" && trace.conflict_policy != "lexicographic_sides") {
        fail("unknown conflict policy: " + trace.conflict_policy);
        report.ok = false;
        return report;
    }
    if (trace.facts.size() != trace.derivations.size()) {
        fail("facts and derivations differ in size");
        report.ok = false;
        return report;
    }
    RuleBundle bundle;
    try {
        bundle = parse_rules(trace.rules_text, trace.bundle_version);
    } catch (const std::exception& error) {
        fail(std::string("rules_text cannot be parsed: ") + error.what());
        report.ok = false;
        return report;
    }
    if (bundle_hash(bundle) != trace.bundle_hash) {
        fail("bundle hash does not match rules_text");
    }
    TraceView view;
    for (const Fact& fact : trace.facts) {
        view.by_key[atom_key(fact.atom)] = fact.id;
    }
    view.closed.insert(trace.closed_predicates.begin(), trace.closed_predicates.end());
    view.unexamined.insert(trace.unexamined.begin(), trace.unexamined.end());
    std::map<std::string, const Rule*> rules;
    for (const Rule& rule : bundle.rules) {
        rules[rule.id] = &rule;
    }
    for (const Fact& fact : trace.facts) {
        for (const Derivation& derivation : trace.derivations[fact.id]) {
            const auto rule = rules.find(derivation.rule_id);
            if (rule == rules.end()) {
                fail("derivation uses a rule that is not in the bundle: " + derivation.rule_id);
            } else if (rule->second->state != RuleState::Active) {
                fail("derivation uses an inactive rule: " + derivation.rule_id);
            } else {
                check_derivation(trace, view, *rule->second, fact, derivation, report.mismatches);
            }
        }
        if (fact.source.rfind("rule:", 0) == 0 && trace.derivations[fact.id].empty()) {
            fail("derived fact has no derivation: " + atom_key(fact.atom));
        }
    }
    // 論証とラベルの独立再計算
    std::vector<ArgumentRecord> arguments = trace.arguments;
    const std::vector<std::string> labels =
        independent_labels(arguments, trace.conflict_policy == "lexicographic_sides");
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        if (arguments[i].label != labels[i]) {
            fail("argument #" + std::to_string(i) + " label differs: trace=" + arguments[i].label +
                 " recomputed=" + labels[i]);
        }
        if (arguments[i].truth == Truth::Unknown && arguments[i].label == "in") {
            fail("argument #" + std::to_string(i) + " asserts an unverified conclusion");
        }
    }
    // 論証が導出と一致するか(導出が無い論証・論証にならない導出が無いか)
    std::size_t expected_arguments = 0;
    for (const Fact& fact : trace.facts) {
        if ((fact.atom.predicate == "supports" || fact.atom.predicate == "opposes") && fact.atom.args.size() == 1) {
            expected_arguments += trace.derivations[fact.id].size();
        }
    }
    if (expected_arguments != arguments.size()) {
        fail("argument count differs from derivations of supports/opposes");
    }
    // 推論の完全性: 同じ規則束で推論をやり直し、事実の集合と確かさが一致するか
    {
        FactBase base = rebuild_base(trace);
        const InferenceReport inferred = infer(base, bundle);
        if (inferred.complete != trace.inference_complete) {
            fail("inference completeness differs from recomputation");
        }
        std::map<std::string, Truth> redone;
        for (const Fact& fact : base.facts) {
            redone[atom_key(fact.atom)] = fact.truth;
        }
        std::map<std::string, Truth> recorded;
        for (const Fact& fact : trace.facts) {
            recorded[atom_key(fact.atom)] = fact.truth;
        }
        if (redone != recorded) {
            fail("fact set differs from recomputation");
        }
    }
    // 判定と最終着手の独立再計算
    std::map<std::string, int> class_of;
    std::map<std::string, std::vector<int>> key_of;
    std::map<std::string, bool> unverified_of;
    std::map<std::string, int> worst_oppose;
    for (const CandidateRecord& candidate : trace.candidates) {
        bool in_oppose = false;
        bool undec = false;
        bool unverified = false;
        std::vector<int> key;
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            if (arguments[i].move != candidate.usi) {
                continue;
            }
            if (labels[i] == "unverified") {
                unverified = true;
            } else if (labels[i] == "undec") {
                undec = true;
            } else if (labels[i] == "in" && arguments[i].support) {
                key.push_back(arguments[i].priority);
            } else if (labels[i] == "in") {
                in_oppose = true;
                worst_oppose[candidate.usi] = std::max(worst_oppose[candidate.usi], arguments[i].priority);
            }
        }
        std::sort(key.begin(), key.end(), std::greater<int>());
        const int cls = !candidate.examined ? 1 : (in_oppose ? 0 : (undec ? 2 : (!key.empty() ? 4 : 3)));
        class_of[candidate.usi] = cls;
        key_of[candidate.usi] = key;
        unverified_of[candidate.usi] = unverified;
        static const char* names[] = {"rejected", "unexamined", "contested", "neutral", "accepted"};
        if (candidate.verdict != names[cls]) {
            fail("candidate " + candidate.usi + " verdict differs: trace=" + candidate.verdict +
                 " recomputed=" + names[cls]);
        }
        if (candidate.verdict.empty() || candidate.reason.empty()) {
            fail("candidate " + candidate.usi + " lacks a verdict or reason");
        }
        if (candidate.has_unverified != unverified) {
            fail("candidate " + candidate.usi + " unverified flag differs");
        }
        if (!candidate.examined && trace.extraction_stop.empty()) {
            fail("candidate " + candidate.usi + " is unexamined without a recorded stop reason");
        }
    }
    if (trace.candidates.empty()) {
        if (!trace.selected.empty() || trace.stop_reason != "no_legal_move") {
            fail("empty candidate set must give no move with stop_reason no_legal_move");
        }
    } else {
        int best_class = 0;
        for (const auto& [usi, cls] : class_of) {
            best_class = std::max(best_class, cls);
        }
        std::vector<std::string> pool;
        if (best_class == 0) {
            int lowest = 0x7fffffff;
            for (const CandidateRecord& candidate : trace.candidates) {
                lowest = std::min(lowest, worst_oppose[candidate.usi]);
            }
            for (const CandidateRecord& candidate : trace.candidates) {
                if (worst_oppose[candidate.usi] == lowest) {
                    pool.push_back(candidate.usi);
                }
            }
        } else {
            std::vector<int> best_key;
            bool best_unverified = true;
            bool first = true;
            for (const CandidateRecord& candidate : trace.candidates) {
                if (class_of[candidate.usi] != best_class) {
                    continue;
                }
                const std::vector<int>& key = key_of[candidate.usi];
                const bool unverified = unverified_of[candidate.usi];
                const bool better =
                    first || std::lexicographical_compare(best_key.begin(), best_key.end(), key.begin(), key.end()) ||
                    (key == best_key && best_unverified && !unverified);
                if (better) {
                    best_key = key;
                    best_unverified = unverified;
                    first = false;
                }
            }
            for (const CandidateRecord& candidate : trace.candidates) {
                if (class_of[candidate.usi] == best_class && key_of[candidate.usi] == best_key &&
                    unverified_of[candidate.usi] == best_unverified) {
                    pool.push_back(candidate.usi);
                }
            }
        }
        std::string chosen;
        std::uint64_t chosen_hash = 0;
        for (const std::string& usi : pool) {
            const std::uint64_t hash = tiebreak_hash(trace.seed, usi);
            if (chosen.empty() || hash < chosen_hash) {
                chosen = usi;
                chosen_hash = hash;
            }
        }
        if (chosen != trace.selected) {
            fail("selected move differs: trace=" + trace.selected + " recomputed=" + chosen);
        }
        if ((pool.size() > 1) != trace.tiebreak_applied) {
            fail("tie-break record differs from recomputation");
        }
    }
    // 局面から Core 事実を再確認する
    if (verify_core) {
        try {
            const Position position = Position::from_sfen(trace.position_sfen);
            std::vector<Position> history;
            for (const std::string& sfen : trace.history_sfens) {
                history.push_back(Position::from_sfen(sfen));
            }
            const ExtractionResult fresh = extract_core_facts(position, history, ExtractionLimits{});
            if (fresh.usi.size() != trace.candidates.size()) {
                fail("legal move count differs from the position");
            } else {
                for (std::size_t i = 0; i < fresh.usi.size(); ++i) {
                    if (fresh.usi[i] != trace.candidates[i].usi) {
                        fail("candidate list differs from legal moves at index " + std::to_string(i));
                    }
                }
            }
            std::set<std::string> fresh_keys;
            for (const Fact& fact : fresh.base.facts) {
                if (!fact.atom.args.empty() && view.unexamined.count(fact.atom.args[0]) == 0) {
                    fresh_keys.insert(atom_key(fact.atom));
                }
            }
            std::set<std::string> trace_keys;
            for (const Fact& fact : trace.facts) {
                if (fact.source.rfind("core:", 0) == 0 && !fact.atom.args.empty() &&
                    view.unexamined.count(fact.atom.args[0]) == 0) {
                    trace_keys.insert(atom_key(fact.atom));
                }
            }
            if (fresh_keys != trace_keys) {
                fail("core facts differ from re-extraction of the position");
            }
        } catch (const std::exception& error) {
            fail(std::string("core fact verification failed: ") + error.what());
        }
    }
    report.ok = report.mismatches.empty();
    return report;
}

DecisionTrace counterfactual_without_rule(const DecisionTrace& trace, const std::string& rule_id) {
    RuleBundle bundle = parse_rules(trace.rules_text, trace.bundle_version);
    const auto found =
        std::find_if(bundle.rules.begin(), bundle.rules.end(), [&](const Rule& r) { return r.id == rule_id; });
    if (found == bundle.rules.end()) {
        throw std::invalid_argument("rule not found: " + rule_id);
    }
    found->state = RuleState::Retired;
    return recompute_trace(trace, bundle);
}

FidelityReport check_explanation_fidelity(const DecisionTrace& trace) {
    FidelityReport report;
    if (trace.selected.empty()) {
        return report;
    }
    // 選択手の in の支持論証から、導出DAGをたどって引用された規則を集める
    std::set<std::string> cited;
    std::set<std::size_t> seen;
    std::vector<std::size_t> stack;
    bool has_alternative = false;
    for (const ArgumentRecord& argument : trace.arguments) {
        if (argument.move == trace.selected && argument.support && argument.label == "in") {
            stack.push_back(argument.conclusion_fact);
            cited.insert(argument.rule_id);
        }
    }
    while (!stack.empty()) {
        const std::size_t id = stack.back();
        stack.pop_back();
        if (!seen.insert(id).second) {
            continue;
        }
        has_alternative = has_alternative || trace.derivations[id].size() > 1;
        for (const Derivation& derivation : trace.derivations[id]) {
            cited.insert(derivation.rule_id);
            for (const std::size_t premise : derivation.premises) {
                stack.push_back(premise);
            }
        }
    }
    report.cited.assign(cited.begin(), cited.end());
    const RuleBundle bundle = parse_rules(trace.rules_text, trace.bundle_version);
    const auto record_of = [&](const DecisionTrace& source) {
        for (const CandidateRecord& candidate : source.candidates) {
            if (candidate.usi == trace.selected) {
                return std::make_pair(candidate.verdict, candidate.support_key);
            }
        }
        return std::make_pair(std::string("missing"), std::vector<int>{});
    };
    const auto baseline = record_of(recompute_trace(trace, bundle));
    for (const Rule& rule : bundle.rules) {
        if (rule.state != RuleState::Active) {
            continue;
        }
        const bool changed = record_of(counterfactual_without_rule(trace, rule.id)) != baseline;
        if (cited.count(rule.id) != 0) {
            if (changed) {
                continue;
            }
            if (has_alternative) {
                report.alternatives.push_back(rule.id);
            } else {
                report.violations.push_back("cited rule " + rule.id +
                                            " can be removed without changing the selected move record");
            }
        } else if (changed) {
            report.violations.push_back("uncited rule " + rule.id + " changes the selected move record when removed");
        }
    }
    report.ok = report.violations.empty();
    return report;
}

} // namespace kadoka::shogi::kotodama
