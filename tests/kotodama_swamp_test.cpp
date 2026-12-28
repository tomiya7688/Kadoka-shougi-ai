#undef NDEBUG
#include "kadoka/kotodama_swamp/decision.hpp"
#include "kadoka/kotodama_swamp/engine.hpp"
#include "kadoka/kotodama_swamp/evaluation.hpp"
#include "kadoka/kotodama_swamp/learning.hpp"
#include "kadoka/kotodama_swamp/replay_checker.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::kotodama;

namespace {

const char* const kMateSfen = "8k/9/8P/9/9/9/9/9/4K4 b G 1";
const char* const kMateWhiteSfen = "4k4/9/9/9/9/9/p8/9/K8 w g 1";
const char* const kCaptureSfen = "4k4/9/9/9/1g7/9/9/4B4/4K4 b - 1";
const char* const kNoMoveSfen = "8k/8G/8P/9/9/9/9/9/4K4 w - 1";

/*
{ "責務": "expect_throws: 処理が例外を投げることを確かめる", "引数": { "action": "試す処理" } }
*/
template <typename Action> void expect_throws(Action&& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::exception&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{ "責務": "run: SFEN の局面で既定または指定の規則束により1手を決める", "引数": { "sfen": "局面", "bundle": "規則束", "options": "入力" }, "戻り値": "trace" }
*/
DecisionTrace run(const char* sfen, const RuleBundle& bundle, const DecisionOptions& options = {}) {
    const Position position = Position::from_sfen(sfen);
    const Position history[1] = {position};
    return decide(position, history, bundle, options);
}

/*
{ "責務": "candidate_of: trace から候補を探す", "引数": { "trace": "trace", "usi": "着手" }, "戻り値": "候補への参照(無ければ中断)" }
*/
const CandidateRecord& candidate_of(const DecisionTrace& trace, const std::string& usi) {
    for (const CandidateRecord& candidate : trace.candidates) {
        if (candidate.usi == usi) {
            return candidate;
        }
    }
    assert(false && "candidate not found");
    return trace.candidates.front();
}

/*
{ "責務": "base_with: 基礎事実を手で入れた FactBase を作る", "引数": { "facts": "述語名と引数の組", "closed": "閉世界の述語" }, "戻り値": "FactBase" }
*/
FactBase base_with(const std::vector<Atom>& facts, const std::vector<std::string>& closed) {
    FactBase base;
    for (const Atom& atom : facts) {
        fact_add(base, atom, "core:test", Truth::Exact);
    }
    base.closed_predicates.insert(closed.begin(), closed.end());
    return base;
}

/*
{ "責務": "has_atom: 事実の集合に基底の述語が確かさつきで有るか調べる", "引数": { "base": "事実", "key": "基底", "truth": "期待する確かさ" }, "戻り値": "有れば true" }
*/
bool has_atom(const FactBase& base, const std::string& key, Truth truth) {
    const auto found = base.index.find(key);
    return found != base.index.end() && base.facts[found->second].truth == truth;
}

/*
{ "責務": "test_dsl_and_validation: DSL の解析・往復・検証(範囲制限と層化)を確かめる" }
*/
void test_dsl_and_validation() {
    const RuleBundle bundle = default_bundle();
    assert(bundle.rules.size() == 10);
    const RuleBundle again = parse_rules(bundle_to_text(bundle), bundle.version);
    assert(bundle_hash(again) == bundle_hash(bundle));
    expect_throws([] { (void)parse_rules("rule X prio=1 truth=exact : supports(M) :- not a(M).", "v"); });
    expect_throws([] { (void)parse_rules("rule X prio=1 truth=exact : supports(M) :- a(N).", "v"); });
    expect_throws([] { (void)parse_rules("rule X prio=1 truth=exact : supports(M) :- a(M), not b(Z).", "v"); });
    expect_throws([] { (void)parse_rules("rule X prio=1 truth=bogus : supports(M) :- a(M).", "v"); });
    expect_throws([] {
        (void)parse_rules(
            "rule X prio=1 truth=exact : supports(M) :- a(M).\nrule X prio=1 truth=exact : opposes(M) :- a(M).", "v");
    });
    // 否定を含む循環は層化できず拒否する
    expect_throws([] {
        (void)parse_rules(
            "rule A prio=1 truth=exact : p(M) :- a(M), not q(M).\nrule B prio=1 truth=exact : q(M) :- a(M), not p(M).",
            "v");
    });
    // 正の再帰は許可する
    (void)parse_rules("rule A prio=1 truth=exact : p(M) :- a(M).\nrule B prio=1 truth=exact : p(M) :- p(M), a(M).",
                      "v");
}

/*
{ "責務": "test_inference_three_valued: 層化否定・例外・unknown≠false・再帰と停止性を確かめる" }
*/
void test_inference_three_valued() {
    // 層化否定と例外
    const RuleBundle bundle = parse_rules("rule A prio=1 truth=exact : good(X) :- item(X), not bad(X).\n"
                                          "rule B prio=1 truth=heuristic : fine(X) :- item(X) unless special(X).\n",
                                          "t");
    FactBase base = base_with({{"item", {"a"}}, {"item", {"b"}}, {"item", {"c"}}, {"bad", {"b"}}, {"special", {"c"}}},
                              {"bad", "special"});
    const InferenceReport report = infer(base, bundle);
    assert(report.complete);
    assert(has_atom(base, "good(a)", Truth::Exact));
    assert(base.index.count("good(b)") == 0);
    assert(has_atom(base, "fine(a)", Truth::Heuristic));
    assert(base.index.count("fine(c)") == 0);
    // 閉世界でない述語の否定は偽ではなく未確認: Unknown の事実になる
    FactBase open = base_with({{"item", {"a"}}}, {});
    (void)infer(open, bundle);
    assert(has_atom(open, "good(a)", Truth::Unknown));
    // 未確認の例外も断定しない
    FactBase unknown_exception = base_with({{"item", {"a"}}}, {});
    (void)infer(unknown_exception, bundle);
    assert(has_atom(unknown_exception, "fine(a)", Truth::Unknown));
    // 検討していない対象の不在も未確認
    FactBase unexamined = base_with({{"item", {"a"}}}, {"bad", "special"});
    unexamined.unexamined_keys.insert("a");
    (void)infer(unexamined, bundle);
    assert(has_atom(unexamined, "good(a)", Truth::Unknown));
    // 未確認の事実を前提にすると結論も未確認
    FactBase premise_unknown;
    fact_add(premise_unknown, Atom{"item", {"a"}}, "core:test", Truth::Unknown);
    premise_unknown.closed_predicates.insert({"bad", "special"});
    (void)infer(premise_unknown, bundle);
    assert(has_atom(premise_unknown, "good(a)", Truth::Unknown));
    // 再帰規則は固定点で止まる(循環した辺でも停止する)
    const RuleBundle reach = parse_rules("rule R1 prio=1 truth=exact : reach(X,Y) :- edge(X,Y).\n"
                                         "rule R2 prio=1 truth=exact : reach(X,Z) :- reach(X,Y), edge(Y,Z).\n",
                                         "r");
    FactBase graph = base_with({{"edge", {"a", "b"}}, {"edge", {"b", "c"}}, {"edge", {"c", "a"}}}, {});
    const InferenceReport graph_report = infer(graph, reach);
    assert(graph_report.complete);
    assert(has_atom(graph, "reach(a,a)", Truth::Exact));
    assert(has_atom(graph, "reach(b,a)", Truth::Exact));
    // 資源上限で打ち切ると不完全として記録し、不在を偽にしない
    FactBase limited = base_with({{"edge", {"a", "b"}}, {"edge", {"b", "c"}}, {"edge", {"c", "a"}}}, {});
    InferenceLimits tiny;
    tiny.max_facts = 4;
    const InferenceReport limited_report = infer(limited, reach, tiny);
    assert(!limited_report.complete && limited_report.stop == "fact_limit" && limited.incomplete);
    InferenceLimits few_rounds;
    few_rounds.max_rounds = 1;
    FactBase rounds = base_with({{"edge", {"a", "b"}}, {"edge", {"b", "c"}}, {"edge", {"c", "d"}}}, {});
    assert(!infer(rounds, reach, few_rounds).complete);
    // 休止中・撤回済みの規則は推論に使わない
    RuleBundle inactive = bundle;
    inactive.rules[0].state = RuleState::Quarantine;
    FactBase skipped = base_with({{"item", {"a"}}}, {"bad", "special"});
    (void)infer(skipped, inactive);
    assert(skipped.index.count("good(a)") == 0);
}

/*
{ "責務": "test_decision_mate_and_capture: 検証済みの詰みを最優先し、自由な駒取りを支持し、危険な手を棄却する" }
*/
void test_decision_mate_and_capture() {
    const RuleBundle bundle = default_bundle();
    const DecisionTrace mate = run(kMateSfen, bundle);
    assert(mate.selected == "G*1b" && mate.stop_reason == "decided");
    assert(candidate_of(mate, "G*1b").verdict == "accepted");
    assert(replay_trace(mate).ok);
    // 先後を反転した局面でも同じ構造の結論になる
    const DecisionTrace mirrored = run(kMateWhiteSfen, bundle);
    assert(mirrored.selected == "G*9h");
    assert(replay_trace(mirrored).ok);
    const DecisionTrace capture = run(kCaptureSfen, bundle);
    assert(capture.selected == "5h8e");
    assert(candidate_of(capture, "5h8e").verdict == "accepted");
    assert(candidate_of(capture, "5h7f").verdict == "rejected");
    assert(!candidate_of(capture, "5h7f").reason.empty());
    assert(replay_trace(capture).ok);
    // 合法手が無い局面は手を返さない
    const DecisionTrace none = run(kNoMoveSfen, bundle);
    assert(none.selected.empty() && none.stop_reason == "no_legal_move" && none.candidates.empty());
    assert(replay_trace(none).ok);
}

/*
{ "責務": "test_conflict_and_unknown: 対立の未確定・全応手未検証の強制主張拒否・空候補・全棄却を確かめる" }
*/
void test_conflict_and_unknown() {
    // 同じ優先度の支持と反対は grounded で決着せず「未確定」と表示する
    const RuleBundle conflict = parse_rules("rule A prio=50 truth=heuristic : supports(M) :- is_capture(M).\n"
                                            "rule B prio=50 truth=heuristic : opposes(M) :- is_capture(M).\n",
                                            "conflict");
    const DecisionTrace contested = run(kCaptureSfen, conflict);
    assert(candidate_of(contested, "5h8e").verdict == "contested");
    assert(contested.selected != "5h8e");
    assert(replay_trace(contested).ok);
    // 優先度が高い側が勝つ
    const RuleBundle ordered = parse_rules("rule A prio=60 truth=heuristic : supports(M) :- is_capture(M).\n"
                                           "rule B prio=50 truth=heuristic : opposes(M) :- is_capture(M).\n",
                                           "ordered");
    assert(candidate_of(run(kCaptureSfen, ordered), "5h8e").verdict == "accepted");
    // 相手の全応手を確認していない強制主張は成立させない(未確認のまま)
    const RuleBundle forcing = parse_rules(
        "rule F prio=90 truth=exact : supports(M) :- legal_move(M), not opp_has_no_defense(M).\n", "forcing");
    const DecisionTrace forced = run(kCaptureSfen, forcing);
    assert(!forced.arguments.empty());
    for (const ArgumentRecord& argument : forced.arguments) {
        assert(argument.label == "unverified" && argument.truth == Truth::Unknown);
    }
    for (const CandidateRecord& candidate : forced.candidates) {
        assert(candidate.verdict == "neutral" && candidate.has_unverified);
    }
    assert(replay_trace(forced).ok);
    // 全候補が棄却された時も合法な fallback を返し、理由を記録する
    const RuleBundle all_bad = parse_rules("rule X prio=50 truth=heuristic : opposes(M) :- legal_move(M).\n", "allbad");
    const DecisionTrace rejected = run(kCaptureSfen, all_bad);
    assert(rejected.stop_reason == "fallback_all_rejected" && !rejected.selected.empty());
    assert(replay_trace(rejected).ok);
}

/*
{ "責務": "test_budget_and_fallback: 節点・時間の上限で未検討を記録し、合法 fallback と再現性を確かめる" }
*/
void test_budget_and_fallback() {
    const RuleBundle bundle = default_bundle();
    DecisionOptions zero;
    zero.extraction.node_limit = 0;
    const DecisionTrace fallback = run(kCaptureSfen, bundle, zero);
    assert(fallback.stop_reason == "fallback_budget" && !fallback.selected.empty());
    for (const CandidateRecord& candidate : fallback.candidates) {
        assert(candidate.verdict == "unexamined" && candidate.reason.find("未検討") != std::string::npos);
    }
    assert(!fallback.unexamined.empty() && replay_trace(fallback).ok);
    DecisionOptions timeout;
    timeout.extraction.time_limit = std::chrono::milliseconds(0);
    const DecisionTrace timed = run(kCaptureSfen, bundle, timeout);
    assert(timed.extraction_stop == "time_limit" && !timed.selected.empty());
    DecisionOptions partial;
    partial.extraction.node_limit = 40;
    const DecisionTrace some = run(kCaptureSfen, bundle, partial);
    assert(some.stop_reason == "decided_partial_budget" && !some.unexamined.empty());
    assert(replay_trace(some).ok);
    // 同じ入力は同じ着手と同じ trace になる
    assert(trace_to_json(run(kCaptureSfen, bundle, partial)) == trace_to_json(some));
    // seed が同順位の決定にだけ効く
    DecisionOptions other;
    other.seed = 99;
    const DecisionTrace seeded_a = run(kCaptureSfen, bundle);
    const DecisionTrace seeded_b = run(kCaptureSfen, bundle, other);
    assert(seeded_a.selected == seeded_b.selected);
    const DecisionTrace start_a = run("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1", bundle);
    const DecisionTrace start_b = run("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1", bundle, other);
    assert(start_a.tiebreak_applied && start_a.tied.size() > 1);
    assert(replay_trace(start_a).ok && replay_trace(start_b).ok);
    // 中断旗が立つと全候補を未検討にして合法 fallback を返す
    std::atomic<bool> cancel{true};
    const Position position = Position::from_sfen(kCaptureSfen);
    const Position history[1] = {position};
    const DecisionTrace cancelled = decide(position, history, bundle, DecisionOptions{}, &cancel);
    assert(cancelled.extraction_stop == "cancel" && !cancelled.selected.empty());
}

/*
{ "責務": "test_repetition_facts: 履歴から千日手の事実を作り、同一局面の反復を避ける反対論証を作る" }
*/
void test_repetition_facts() {
    const RuleBundle bundle = default_bundle();
    Position current = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    std::vector<Position> history{current};
    const char* cycle[] = {"5i5h", "5a5b", "5h5i", "5b5a"};
    for (int step = 0; step < 11; ++step) {
        const std::optional<Move> move = move_from_usi(current, cycle[step % 4]);
        assert(move.has_value());
        current = current.after_move(*move);
        history.push_back(current);
    }
    const DecisionTrace trace = decide(current, history, bundle, DecisionOptions{});
    assert(trace.candidates.size() > 1);
    const CandidateRecord& repeat = candidate_of(trace, "5b5a");
    assert(repeat.verdict == "rejected");
    assert(trace.selected != "5b5a");
    assert(replay_trace(trace).ok);
    expect_throws([&] {
        const Position wrong = Position::startpos();
        (void)decide(wrong, history, bundle, DecisionOptions{});
    });
}

/*
{ "責務": "test_replay_checker: JSON往復後の再生と、改ざん・欠落・未確認の断定の検出を確かめる" }
*/
void test_replay_checker() {
    const DecisionTrace trace = run(kCaptureSfen, default_bundle());
    const DecisionTrace restored = trace_from_json(trace_to_json(trace));
    assert(trace_to_json(restored) == trace_to_json(trace));
    assert(replay_trace(restored).ok);
    expect_throws([] { (void)trace_from_json("{\"schema\":1"); });
    expect_throws([] { (void)trace_from_json("{}"); });
    {
        DecisionTrace bad = trace;
        bad.selected = "5h4g";
        assert(!replay_trace(bad).ok);
    }
    {
        DecisionTrace bad = trace;
        bad.rules_text += "# 改ざん\n";
        bad.rules_text.insert(0, "rule Z prio=1 truth=exact : supports(M) :- legal_move(M).\n");
        assert(!replay_trace(bad).ok);
    }
    {
        DecisionTrace bad = trace;
        for (Fact& fact : bad.facts) {
            if (fact.atom.predicate == "is_capture") {
                fact.atom.predicate = "gives_check";
            }
        }
        assert(!replay_trace(bad).ok);
    }
    {
        DecisionTrace bad = trace;
        for (std::vector<Derivation>& list : bad.derivations) {
            for (Derivation& derivation : list) {
                if (!derivation.binding.empty()) {
                    derivation.binding[0].second = "9i9h";
                }
            }
        }
        assert(!replay_trace(bad).ok);
    }
    {
        DecisionTrace bad = trace;
        bad.candidates[0].reason.clear();
        assert(!replay_trace(bad).ok);
    }
    {
        DecisionTrace bad = trace;
        for (ArgumentRecord& argument : bad.arguments) {
            argument.truth = Truth::Unknown;
        }
        assert(!replay_trace(bad).ok);
    }
    {
        DecisionTrace bad = trace;
        bad.position_sfen = kMateSfen;
        assert(!replay_trace(bad).ok);
    }
    // 説明は trace から作られ、選択手と規則を含む
    const std::string brief = explain_short(trace);
    assert(brief.find("5h8e") != std::string::npos && brief.find("R060_free_capture") != std::string::npos);
    const std::string full = explain_full(trace);
    assert(full.find("5h7f") != std::string::npos && full.find("rejected") != std::string::npos);
    assert(full.size() > brief.size());
}

/*
{ "責務": "test_counterfactual_fidelity: 規則の削除で説明の忠実性を確かめ、撤回の影響範囲を逆引きする" }
*/
void test_counterfactual_fidelity() {
    const DecisionTrace trace = run(kCaptureSfen, default_bundle());
    const FidelityReport fidelity = check_explanation_fidelity(trace);
    assert(fidelity.ok && !fidelity.cited.empty());
    const DecisionTrace without = counterfactual_without_rule(trace, "R060_free_capture");
    assert(candidate_of(without, "5h8e").verdict == "neutral");
    expect_throws([&] { (void)counterfactual_without_rule(trace, "NOPE"); });
    // 手で作った導出DAG: 代替導出が残る結論は有効のまま、循環だけの結論は自己支持にならない
    DecisionTrace dag;
    const auto add_fact = [&](const std::string& predicate, const std::string& source) {
        Fact fact;
        fact.id = dag.facts.size();
        fact.atom = Atom{predicate, {"a"}};
        fact.source = source;
        dag.facts.push_back(fact);
        dag.derivations.emplace_back();
        return fact.id;
    };
    const auto derive = [&](std::size_t fact, const std::string& rule, std::vector<std::size_t> premises) {
        Derivation derivation;
        derivation.rule_id = rule;
        derivation.premises = std::move(premises);
        dag.derivations[fact].push_back(derivation);
    };
    const std::size_t base = add_fact("base", "core:t");
    const std::size_t p = add_fact("p", "rule:R1");
    const std::size_t q = add_fact("q", "rule:R3");
    const std::size_t r = add_fact("r", "rule:R4");
    const std::size_t c1 = add_fact("c1", "rule:C1");
    const std::size_t c2 = add_fact("c2", "rule:C2");
    derive(p, "R1", {base});
    derive(p, "R2", {q});
    derive(q, "R3", {p});
    derive(r, "R4", {base});
    derive(r, "R5", {base});
    derive(c1, "C1", {c2});
    derive(c2, "C2", {c1});
    const PropagationReport first = propagate_retraction(dag, "R1");
    assert(std::find(first.invalidated.begin(), first.invalidated.end(), "p(a)") != first.invalidated.end());
    assert(std::find(first.invalidated.begin(), first.invalidated.end(), "q(a)") != first.invalidated.end());
    const PropagationReport second = propagate_retraction(dag, "R4");
    assert(std::find(second.retained.begin(), second.retained.end(), "r(a)") != second.retained.end());
    assert(std::find(second.invalidated.begin(), second.invalidated.end(), "r(a)") == second.invalidated.end());
}

/*
{ "責務": "make_features: 手で特徴を指定した学習例を作る", "引数": { "id": "ID", "game": "対局系列", "positive": "良い手か", "provenance": "出典", "features": "特徴" }, "戻り値": "学習例" }
*/
PreparedExample make_features(const std::string& id, const std::string& game, bool positive,
                              const std::string& provenance, std::set<std::string> features) {
    PreparedExample prepared;
    prepared.example = Example{id, game, "", "m", positive, provenance};
    prepared.features = std::move(features);
    prepared.features.insert("legal_move");
    return prepared;
}

/*
{ "責務": "test_learning: 規則の帰納・出典の区別・反例誘導の修復・規則操作・対局単位の分割を確かめる" }
*/
void test_learning() {
    const RuleBundle base = default_bundle();
    // Core 局面から実際に特徴を取り、強い出典の例から支持規則と反対規則を帰納する
    std::vector<PreparedExample> prepared;
    int serial = 0;
    for (const char* provenance : {"independent_search", "outcome", "teacher"}) {
        prepared.push_back(prepare_example(Example{"e" + std::to_string(serial++), "g" + std::to_string(serial),
                                                   kCaptureSfen, "5h8e", true, provenance},
                                           base));
    }
    for (const char* provenance : {"counter_attack", "outcome"}) {
        prepared.push_back(prepare_example(Example{"e" + std::to_string(serial++), "g" + std::to_string(serial),
                                                   kCaptureSfen, "5h7f", false, provenance},
                                           base));
    }
    prepared.push_back(prepare_example(
        Example{"e" + std::to_string(serial++), "g" + std::to_string(serial), kCaptureSfen, "5h6g", false, "outcome"},
        base));
    assert(prepared[0].features.count("is_capture") == 1 && prepared[3].features.count("hangs_piece") == 1);
    const std::vector<RuleRecord> records = learn_rules(prepared, LearnConfig{});
    std::size_t adopted_support = 0;
    std::size_t adopted_oppose = 0;
    for (const RuleRecord& record : records) {
        assert(!record.decision_reason.empty() && record.logical_status == "unproven" && record.origin == "ilp");
        if (record.adopted) {
            assert(record.empirical_precision_percent >= 80 && !record.support_examples.empty());
            (record.rule.head.predicate == "supports" ? adopted_support : adopted_oppose) += 1;
        }
    }
    assert(adopted_support >= 1 && adopted_oppose >= 1);
    // 採用した規則を束へ加えても検証・推論・replay が通る
    RuleBundle learned = base;
    learned.version = "learned-1";
    for (const RuleRecord& record : records) {
        if (record.adopted) {
            learned.rules.push_back(record.rule);
        }
    }
    (void)validate_bundle(learned);
    assert(replay_trace(run(kCaptureSfen, learned)).ok);
    // 教師棋譜だけの例は絶対正解にせず、強い出典が無ければ採用しない
    std::vector<PreparedExample> teacher_only;
    for (int i = 0; i < 4; ++i) {
        teacher_only.push_back(
            make_features("t" + std::to_string(i), "tg" + std::to_string(i), true, "teacher", {"is_capture"}));
    }
    teacher_only.push_back(make_features("n", "ng", false, "outcome", {"dest_attacked"}));
    for (const RuleRecord& record : learn_rules(teacher_only, LearnConfig{})) {
        assert(!record.adopted);
    }
    // 反例誘導: 反例にだけ成り立つ条件を例外か特殊化として提案し、最小の修復から並べる
    const PreparedExample good = make_features("p1", "a", true, "outcome", {"is_capture"});
    const PreparedExample counter =
        make_features("c1", "b", false, "independent_search", {"is_capture", "dest_attacked"});
    Rule capture_rule = parse_rules("rule C prio=40 truth=heuristic : supports(M) :- is_capture(M).", "c").rules[0];
    const std::vector<Rule> repairs = propose_repairs(capture_rule, {counter}, {good}, "fix");
    assert(!repairs.empty());
    for (const Rule& repair : repairs) {
        const Evaluation after = evaluate_rule(repair, {good, counter});
        assert(after.target_covered == 1 && after.counter_covered == 0);
    }
    assert(repair_size(capture_rule, repairs.front()) >= 1);
    // 反例の分類: 適用されない敗局は反証にならず、敗局は経験的、独立探索は論理的
    assert(classify_counterexample(capture_rule, counter) == CounterexampleKind::Logical);
    assert(classify_counterexample(capture_rule, make_features("c2", "b", false, "outcome", {"is_capture"})) ==
           CounterexampleKind::Empirical);
    assert(classify_counterexample(capture_rule, make_features("c3", "b", false, "independent_search",
                                                               {"gives_check"})) == CounterexampleKind::NotApplicable);
    // 一般化・特殊化・例外追加・合成・優先関係変更
    const Rule narrow = specialize(capture_rule, Literal{"dest_attacked", {Term{true, "M"}}, true}, "C2");
    assert(narrow.body.size() == 2 && narrow.version == capture_rule.version + 1);
    assert(generalize(narrow, 1, "C3").body.size() == 1);
    expect_throws([&] { (void)generalize(capture_rule, 0, "C4"); });
    const Rule excepted = add_exception(capture_rule, {Literal{"gives_check", {Term{true, "M"}}, false}}, "C5");
    assert(excepted.exceptions.size() == 1);
    const Rule other = parse_rules("rule D prio=30 truth=hypothesis : supports(M) :- gives_check(M).", "d").rules[0];
    const Rule merged = compose(capture_rule, other, "C6");
    assert(merged.body.size() == 2 && merged.priority == 30 && merged.truth == Truth::Hypothesis);
    expect_throws([&] {
        (void)compose(capture_rule,
                      parse_rules("rule E prio=1 truth=exact : opposes(M) :- is_capture(M).", "e").rules[0], "C7");
    });
    assert(change_priority(capture_rule, 70, "C8").priority == 70);
    // 学習データは対局系列単位で分割し、同じ系列が両側に入らない
    std::vector<Example> examples;
    for (int game = 0; game < 40; ++game) {
        for (int move = 0; move < 3; ++move) {
            examples.push_back(Example{"x", "game" + std::to_string(game), "", "m", true, "outcome"});
        }
    }
    const auto [train, holdout] = split_by_game(examples, 30, 7);
    assert(!train.empty() && !holdout.empty() && train.size() + holdout.size() == examples.size());
    for (const Example& a : train) {
        for (const Example& b : holdout) {
            assert(a.game_id != b.game_id);
        }
    }
    expect_throws([&] { (void)split_by_game(examples, 101, 1); });
}

/*
{ "責務": "test_rule_store: atomic な公開・旧版の再現・不正な束の拒否を確かめる" }
*/
void test_rule_store() {
    RuleStore store;
    assert(store.current() == nullptr);
    store.publish(default_bundle());
    const std::shared_ptr<const RuleBundle> first = store.current();
    const DecisionTrace old_trace = run(kCaptureSfen, *first);
    RuleBundle next = default_bundle();
    next.version = "kotodama-rules-v2";
    next.rules[4].priority = 10;
    store.publish(next);
    assert(store.current()->version == "kotodama-rules-v2" && store.get("kotodama-rules-v1") == first);
    assert(store.versions().size() == 2);
    // 公開済みの旧版で作った trace は、新版の公開後も再現できる
    assert(replay_trace(old_trace).ok);
    expect_throws([&] { store.publish(default_bundle()); });
    RuleBundle broken = default_bundle();
    broken.version = "broken";
    broken.rules[1].body[0].negated = true;
    expect_throws([&] { store.publish(broken); });
    assert(store.current()->version == "kotodama-rules-v2" && store.get("broken") == nullptr);
}

/*
{ "責務": "test_engine_and_registry: Engine の履歴つき探索・投了・中断・Registry 登録を確かめる" }
*/
void test_engine_and_registry() {
    auto bundle = std::make_shared<const RuleBundle>(default_bundle());
    KotodamaEngine engine(bundle);
    assert(engine.name() == "kotodama_poison_swamp" && engine.history_aware());
    const Position position = Position::from_sfen(kMateSfen);
    SearchResult result = engine.search(position, SearchLimits{});
    assert(move_to_usi(result.best_move) == "G*1b");
    assert(engine.last_trace() && engine.last_trace()->selected == "G*1b");
    assert(engine.decisions() == 1 && engine.replay_failures() == 0);
    assert(result.info.find("replay=ok") != std::string::npos);
    const Position none = Position::from_sfen(kNoMoveSfen);
    assert(engine.search(none, SearchLimits{}).action == EngineAction::Resign);
    engine.request_cancel();
    const SearchResult cancelled = engine.search(Position::startpos(), SearchLimits{});
    assert(cancelled.action == EngineAction::Move && cancelled.info.find("fallback_budget") != std::string::npos);
    engine.clear_cancel();
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    assert(engine.search(Position::startpos(), limits).action == EngineAction::Move);
    expect_throws([] { KotodamaEngine bad(nullptr); });
    const Position other = Position::startpos();
    const Position wrong_history[1] = {other};
    expect_throws([&] {
        (void)engine.search(
            SearchRequest{position, SearchLimits{}, SearchHistoryView{std::span<const Position>(wrong_history, 1)}});
    });
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant participant = register_kotodama_participant(registry, *bundle);
    assert(participant.family == "kotodama_poison_swamp" && registry.find(participant.id) != nullptr);
    assert(make_kotodama_participant(*bundle).id == participant.id);
    RuleBundle changed = *bundle;
    changed.version = "other";
    assert(!(make_kotodama_participant(changed).id == participant.id));
    expect_throws([&] { (void)register_kotodama_participant(registry, *bundle); });
}

/*
{ "責務": "test_evaluation_and_promotion: 同じ予算の束比較の指標と、説明契約を満たさない束の昇格拒否を確かめる" }
*/
void test_evaluation_and_promotion() {
    const std::vector<std::string> sfens{kMateSfen, kCaptureSfen, kNoMoveSfen,
                                         "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"};
    const RuleBundle fixed = default_bundle();
    const BundleMetrics metrics = evaluate_bundle("fixed", fixed, sfens, 4000, 1, true);
    assert(metrics.positions == 4 && metrics.no_move == 1 && metrics.legal_selected == 3);
    assert(metrics.trace_missing == 0 && metrics.replay_mismatch == 0 && metrics.unverified_assertions == 0);
    assert(metrics.fidelity_violations == 0 && metrics.rule_count == 10 && metrics.total_nodes > 0);
    assert(metrics.full_trace_chars > metrics.explanation_chars);
    const BundleMetrics empty = evaluate_bundle(
        "empty", parse_rules("rule X prio=1 truth=exact : supports(M) :- mate_in_one(M).", "e"), sfens, 4000, 1, false);
    assert(empty.rule_count == 1 && empty.unresolved <= empty.positions);
    HoldoutResult good{true, 200, 3.0, 100};
    assert(decide_promotion(metrics, good).allowed);
    HoldoutResult not_independent = good;
    not_independent.independent = false;
    assert(!decide_promotion(metrics, not_independent).allowed);
    HoldoutResult no_gain = good;
    no_gain.score_delta_percent = 0.0;
    assert(!decide_promotion(metrics, no_gain).allowed);
    HoldoutResult few = good;
    few.games = 10;
    assert(!decide_promotion(metrics, few).allowed);
    BundleMetrics unexplained = metrics;
    unexplained.replay_mismatch = 1;
    const PromotionDecision refused = decide_promotion(unexplained, good);
    assert(!refused.allowed && !refused.reasons.empty());
    // 規則数が増えただけでは昇格しない
    BundleMetrics more_rules = metrics;
    more_rules.rule_count = 500;
    assert(!decide_promotion(more_rules, no_gain).allowed);
}

/*
{ "責務": "test_typed_signatures: 型宣言の解析、引数の個数・定数の領域・変数の型の一貫性、未宣言の拒否を確かめる（Issue #445）" }
*/
void test_typed_signatures() {
    const char* const kEnvText = "# 型と述語の宣言\n"
                                 "type Move = m1, m2\n"
                                 "type Square = s1, s2\n"
                                 "pred supports(Move)\n"
                                 "pred opposes(Move)\n"
                                 "pred can_move(Move)\n"
                                 "pred to(Move, Square)\n"
                                 "pred ready\n";
    const TypeEnv env = parse_type_env(kEnvText);
    assert(env.domains.size() == 2);
    assert(env.predicates.at("to").size() == 2);
    assert(env.predicates.at("ready").empty());

    // 型が揃った規則は通る（引数0の述語と定数を含む）
    const RuleBundle good = parse_rules("rule G1 prio=1 truth=exact : supports(M) :- can_move(M), to(M, s1), ready.\n"
                                        "rule G2 prio=1 truth=exact : opposes(M) :- can_move(M), not to(M, s2).",
                                        "t");
    check_bundle_types(good, env);

    // 引数の個数の違い（Issue #445）
    const RuleBundle arity = parse_rules("rule A1 prio=1 truth=exact : supports(M) :- can_move(M, s1).", "t");
    expect_throws([&] { check_bundle_types(arity, env); });

    // 未宣言の述語は拒否する（Issue #445: 型未宣言の述語は推論に入れない）
    const RuleBundle undeclared =
        parse_rules("rule U1 prio=1 truth=exact : supports(M) :- can_move(M), mystery(M).", "t");
    expect_throws([&] { check_bundle_types(undeclared, env); });

    // 定数が位置の型の領域に無い（s9 は Square ではない）
    const RuleBundle constant = parse_rules("rule C1 prio=1 truth=exact : supports(M) :- can_move(M), to(M, s9).", "t");
    expect_throws([&] { check_bundle_types(constant, env); });

    // 同じ変数が Move と Square の位置に現れる（S は Move、M は Square として使われる）
    const RuleBundle conflict =
        parse_rules("rule V1 prio=1 truth=exact : supports(M) :- can_move(M), can_move(S), to(S, M).", "t");
    expect_throws([&] { check_bundle_types(conflict, env); });

    // 例外の中の型違いも拒否する
    const RuleBundle exception_bad =
        parse_rules("rule E1 prio=1 truth=exact : supports(M) :- can_move(M) unless to(M, m2).", "t");
    expect_throws([&] { check_bundle_types(exception_bad, env); });

    // 事実の検査: 宣言どおりの基底は通り、個数・領域の違いは拒否する
    check_atom_types(Atom{"to", {"m1", "s2"}}, env);
    check_atom_types(Atom{"ready", {}}, env);
    expect_throws([&] { check_atom_types(Atom{"to", {"m1"}}, env); });
    expect_throws([&] { check_atom_types(Atom{"to", {"s1", "s2"}}, env); });
    expect_throws([&] { check_atom_types(Atom{"nothing", {"m1"}}, env); });

    // 型宣言テキストの誤り
    expect_throws([] { (void)parse_type_env("type Move = X1"); });                   // 大文字で始まる定数
    expect_throws([] { (void)parse_type_env("type Move = m1, m1"); });               // 重複した定数
    expect_throws([] { (void)parse_type_env("type Move = m1\ntype Move = m2"); });   // 重複した型名
    expect_throws([] { (void)parse_type_env("pred p(Nope)"); });                     // 未宣言の型の参照
    expect_throws([] { (void)parse_type_env("type A = a\npred p(A\n"); });           // 括弧が閉じていない
    expect_throws([] { (void)parse_type_env("type A = a\npred p(A)\npred p(A)"); }); // 重複した述語
    expect_throws([] { (void)parse_type_env("rule X prio=1 truth=exact : p(a) :- q(a)."); }); // 行の種類違い

    // 既定の規則束は型宣言が無いので拒否される（型を与えない経路は検査されない）
    expect_throws([] { check_bundle_types(default_bundle(), TypeEnv{}); });
}

/*
{
  "責務": "test_rule_record_json: 規則記録のJSON往復(特殊文字・空の列・採否・版)、不正なJSONと規則DSLの拒否を検証する",
  "処理": "記録を作り、JSONにして戻し、再度JSONにして同一であることを確かめる。欠落キー・不正な規則行は例外になることを確かめる",
  "戻り値": "なし(失敗は assert で止まる)"
}
*/
void test_rule_record_json() {
    RuleRecord record;
    record.rule = default_bundle().rules.front();
    record.meaning = "駒取り \"試験\"\n改行\tタブ\\";
    record.scope = "";
    record.origin = "ilp";
    record.parents = {"R001", "R002"};
    record.support_examples = {"e1"};
    record.counterexamples = {};
    record.empirical_precision_percent = 83;
    record.adopted = true;
    record.decision_reason = "適合率が基準以上";
    record.version = 3;

    const std::string text = rule_record_to_json(record);
    const RuleRecord back = rule_record_from_json(text);
    assert(rule_to_text(back.rule) == rule_to_text(record.rule));
    assert(back.rule.state == record.rule.state && back.rule.version == record.rule.version);
    assert(back.meaning == record.meaning);
    assert(back.scope.empty());
    assert(back.origin == "ilp");
    assert((back.parents == std::vector<std::string>{"R001", "R002"}));
    assert((back.support_examples == std::vector<std::string>{"e1"}));
    assert(back.counterexamples.empty());
    assert(back.empirical_precision_percent == 83);
    assert(back.logical_status == "unproven");
    assert(back.adopted);
    assert(back.decision_reason == record.decision_reason);
    assert(back.version == 3);
    assert(rule_record_to_json(back) == text);

    // 不正な入力は std::invalid_argument になる。
    bool rejected = false;
    try {
        static_cast<void>(rule_record_from_json("{\"rule\":1}"));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    // 規則DSLの行が壊れている場合も拒否する。
    std::string broken = text;
    broken.replace(broken.find("rule "), 5, "rulx ");
    rejected = false;
    try {
        static_cast<void>(rule_record_from_json(broken));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    // 数値の欄に文字列を入れた場合も拒否する。
    std::string wrong_type = text;
    wrong_type.replace(wrong_type.find("\"version\":3"), 11, "\"version\":\"3\"");
    rejected = false;
    try {
        static_cast<void>(rule_record_from_json(wrong_type));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{ "責務": "test_default_types: 同梱規則と Core 事実が型宣言に合い、違反は拒否されることを確かめる(#445)" }
*/
void test_default_types() {
    const TypeEnv env = parse_type_env(default_type_env_text());
    check_bundle_types(default_bundle(), env);
    for (const std::string& name : core_predicate_names()) {
        assert(env.predicates.count(name) == 1);
    }
    for (const Fact& fact : run(kCaptureSfen, default_bundle()).facts) {
        check_atom_types(fact.atom, env);
    }
    expect_throws([&] { check_atom_types(Atom{"piece_moved", {"7g7f", "queen"}}, env); });
}

/*
{ "責務": "test_bounded_universal: 全称量化を「列挙済み」と層化否定で表し、未列挙を成立と断定しないことを確かめる(#445)" }
*/
void test_bounded_universal() {
    const RuleBundle bundle =
        parse_rules("rule U1 prio=1 truth=exact : unanswered(M) :- reply(M, R), not answered(M, R).\n"
                    "rule U2 prio=1 truth=exact : all_answered(M) :- replies_enumerated(M), not unanswered(M).\n",
                    "universal");
    FactBase base;
    for (const Atom& atom :
         {Atom{"replies_enumerated", {"a"}}, Atom{"replies_enumerated", {"b"}}, Atom{"reply", {"a", "r1"}},
          Atom{"reply", {"b", "r1"}}, Atom{"reply", {"b", "r2"}}, Atom{"reply", {"c", "r1"}},
          Atom{"answered", {"a", "r1"}}, Atom{"answered", {"b", "r1"}}, Atom{"answered", {"c", "r1"}}}) {
        fact_add(base, atom, "core:test", Truth::Exact);
    }
    base.closed_predicates = {"reply", "answered", "replies_enumerated"};
    assert(infer(base, bundle).complete);
    assert(base.index.count(atom_key(Atom{"all_answered", {"a"}})) == 1);
    assert(base.index.count(atom_key(Atom{"all_answered", {"b"}})) == 0);
    assert(base.index.count(atom_key(Atom{"all_answered", {"c"}})) == 0);
}

/*
{ "責務": "test_conflict_policies: 2つの対立方式の差・trace への記録・replay・改ざん検出を確かめる(#445)" }
*/
void test_conflict_policies() {
    const RuleBundle bundle = parse_rules("rule S1 prio=50 truth=exact : supports(M) :- is_capture(M).\n"
                                          "rule S2 prio=10 truth=exact : supports(M) :- is_capture(M).\n"
                                          "rule O1 prio=50 truth=exact : opposes(M) :- is_capture(M).\n",
                                          "conflict");
    const Position position = Position::from_sfen(kCaptureSfen);
    const Position history[1] = {position};
    DecisionOptions options;
    const DecisionTrace grounded = decide(position, history, bundle, options);
    options.conflict = ConflictPolicy::LexicographicSides;
    const DecisionTrace lexicographic = decide(position, history, bundle, options);
    const auto has = [](const DecisionTrace& trace, const char* verdict) {
        for (const CandidateRecord& candidate : trace.candidates) {
            if (candidate.verdict == verdict) {
                return true;
            }
        }
        return false;
    };
    assert(has(grounded, "contested") && !has(grounded, "accepted"));
    assert(has(lexicographic, "accepted") && !has(lexicographic, "contested"));
    assert(replay_trace(grounded).ok && replay_trace(lexicographic).ok);
    const DecisionTrace loaded = trace_from_json(trace_to_json(lexicographic));
    assert(loaded.conflict_policy == "lexicographic_sides" && replay_trace(loaded).ok);
    DecisionTrace forged = lexicographic;
    forged.conflict_policy = "grounded";
    assert(!replay_trace(forged).ok);
    forged.conflict_policy = "weighted_sum";
    assert(!replay_trace(forged).ok);
}

/*
{ "責務": "test_comparison_and_league_ids: 5方式の同予算比較と、方式ごとの Registry 登録を確かめる(#445)" }
*/
void test_comparison_and_league_ids() {
    const std::vector<std::string> sfens{kMateSfen, kMateWhiteSfen, kCaptureSfen, kNoMoveSfen,
                                         "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"};
    std::vector<PreparedExample> examples;
    const RuleBundle base = default_bundle();
    for (const char* id : {"e1", "e2"}) {
        examples.push_back(prepare_example(
            Example{id, std::string("g") + id, kCaptureSfen, "5h8e", true, "independent_search"}, base));
    }
    const std::vector<RuleRecord> learned = learn_rules(examples, LearnConfig{});
    const std::vector<ComparisonVariant> variants = make_comparison_variants(base, learned);
    assert(variants.size() == 5 && variants[2].bundle.rules.size() > base.rules.size());
    const std::vector<BundleMetrics> results = compare_variants(variants, sfens, 4000, 1, true);
    for (const BundleMetrics& metrics : results) {
        assert(metrics.positions == sfens.size() && metrics.replay_mismatch == 0 && metrics.trace_missing == 0);
        assert(metrics.legal_selected + metrics.no_move == metrics.positions);
        assert(metrics.total_nodes == results.front().total_nodes);
    }
    std::cout << comparison_to_text(results);
    kadoka::best::ParticipantRegistry registry;
    for (const ComparisonVariant& variant : variants) {
        KotodamaConfig config;
        config.conflict = variant.conflict;
        register_kotodama_participant(registry, variant.bundle, config);
    }
    KotodamaConfig lexicographic;
    lexicographic.conflict = ConflictPolicy::LexicographicSides;
    assert(make_kotodama_participant(base).id != make_kotodama_participant(base, lexicographic).id);
}

/*
{ "責務": "test_rule_store_files: 版と規則記録の保存・読込、改ざんと不整合の拒否を確かめる(#445)" }
*/
void test_rule_store_files() {
    const std::string path = "kotodama_rule_store_test.json";
    RuleStore store;
    RuleRecord record;
    record.rule = default_bundle().rules.front();
    record.meaning = "試験";
    record.adopted = true;
    store.publish(default_bundle(), {record});
    RuleBundle next = default_bundle();
    next.version = "kotodama-rules-v2";
    next.rules[4].priority = 10;
    store.publish(next);
    const DecisionTrace old_trace = run(kCaptureSfen, *store.get("kotodama-rules-v1"));
    store.save(path);
    RuleStore loaded;
    loaded.load(path);
    assert(loaded.versions() == store.versions() && loaded.current()->version == "kotodama-rules-v2");
    assert(bundle_hash(*loaded.get("kotodama-rules-v1")) == old_trace.bundle_hash && replay_trace(old_trace).ok);
    assert(loaded.records("kotodama-rules-v1").size() == 1 && loaded.records("kotodama-rules-v2").empty());
    expect_throws([&] { loaded.load(path); });
    std::string text;
    {
        std::ifstream file(path);
        std::getline(file, text);
    }
    text.replace(text.find("prio=100"), 8, "prio=101");
    {
        std::ofstream file(path, std::ios::trunc);
        file << text;
    }
    RuleStore tampered;
    expect_throws([&] { tampered.load(path); });
    assert(tampered.current() == nullptr);
    RuleRecord absent = record;
    absent.rule.priority = 7;
    RuleStore strict;
    expect_throws([&] { strict.publish(default_bundle(), {absent}); });
    std::remove(path.c_str());
}

} // namespace

int main() {
    test_default_types();
    test_bounded_universal();
    test_conflict_policies();
    test_comparison_and_league_ids();
    test_rule_store_files();
    test_dsl_and_validation();
    test_typed_signatures();
    test_inference_three_valued();
    test_decision_mate_and_capture();
    test_conflict_and_unknown();
    test_budget_and_fallback();
    test_repetition_facts();
    test_replay_checker();
    test_counterfactual_fidelity();
    test_learning();
    test_rule_store();
    test_rule_record_json();
    test_engine_and_registry();
    test_evaluation_and_promotion();
    std::cout << "kotodama_swamp_test ok\n";
    return 0;
}
