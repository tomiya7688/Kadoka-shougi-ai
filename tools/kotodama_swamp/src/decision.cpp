#include "kadoka/kotodama_swamp/decision.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::kotodama {

namespace {

/*
{ "責務": "escape_json: JSON文字列として安全にエスケープする", "引数": { "text": "文字列" }, "戻り値": "引用符つきのJSON文字列" }
*/
std::string escape_json(const std::string& text) {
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
{ "責務": "json_strings: 文字列の列をJSON配列にする", "引数": { "items": "文字列の列" }, "戻り値": "JSON配列" }
*/
std::string json_strings(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        out += (i == 0 ? "" : ",") + escape_json(items[i]);
    }
    return out + "]";
}

/*
{ "責務": "json_numbers: 整数の列をJSON配列にする", "引数": { "items": "整数の列" }, "戻り値": "JSON配列" }
*/
template <typename T> std::string json_numbers(const std::vector<T>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        out += (i == 0 ? "" : ",") + std::to_string(items[i]);
    }
    return out + "]";
}

/*
{ "責務": "member: JSONオブジェクトの必須キーを得る", "引数": { "node": "オブジェクト", "key": "キー" }, "戻り値": "値", "エラー": "無ければ std::invalid_argument" }
*/
const json::Node& member(const json::Node& node, const char* key) {
    const json::Node* found = node.find(key);
    if (found == nullptr) {
        throw std::invalid_argument(std::string("trace json lacks key: ") + key);
    }
    return *found;
}

/*
{ "責務": "string_list: JSON配列を文字列の列にする", "引数": { "node": "配列" }, "戻り値": "文字列の列" }
*/
std::vector<std::string> string_list(const json::Node& node) {
    std::vector<std::string> out;
    for (const json::Node& item : node.values) {
        out.push_back(item.text);
    }
    return out;
}

/*
{ "責務": "size_list: JSON配列を添字の列にする", "引数": { "node": "配列" }, "戻り値": "添字の列" }
*/
std::vector<std::size_t> size_list(const json::Node& node) {
    std::vector<std::size_t> out;
    for (const json::Node& item : node.values) {
        out.push_back(static_cast<std::size_t>(std::stoull(item.text)));
    }
    return out;
}

/*
{ "責務": "verdict_class: 判定名を順位の階級にする", "引数": { "verdict": "判定名" }, "戻り値": "大きいほど良い階級" }
*/
int verdict_class(const std::string& verdict) {
    if (verdict == "accepted") {
        return 4;
    }
    if (verdict == "neutral") {
        return 3;
    }
    if (verdict == "contested") {
        return 2;
    }
    if (verdict == "unexamined") {
        return 1;
    }
    return 0;
}

/*
{
  "責務": "better_than: 候補aが候補bより上位か比べる(階級→支持の優先度の辞書式→未確認なし→同順位は false)",
  "引数": { "a": "候補", "b": "候補" },
  "戻り値": "aが厳密に上位なら true"
}
*/
bool better_than(const CandidateRecord& a, const CandidateRecord& b) {
    if (verdict_class(a.verdict) != verdict_class(b.verdict)) {
        return verdict_class(a.verdict) > verdict_class(b.verdict);
    }
    if (a.support_key != b.support_key) {
        return std::lexicographical_compare(b.support_key.begin(), b.support_key.end(), a.support_key.begin(),
                                            a.support_key.end());
    }
    return !a.has_unverified && b.has_unverified;
}

} // namespace

const std::string& default_rules_text() {
    static const std::string text = R"(# 言霊の毒の沼 初期規則 v1。優先度は明示的な比較にだけ使う。
rule D01_hangs prio=0 truth=exact : hangs_piece(M) :- dest_attacked(M), not dest_defended(M).
rule R100_mate prio=100 truth=exact : supports(M) :- mate_in_one(M).
rule R090_perpetual prio=90 truth=exact : opposes(M) :- perpetual_check_loss(M).
rule R080_repetition_win prio=80 truth=exact : supports(M) :- repetition_win(M).
rule R060_free_capture prio=60 truth=heuristic : supports(M) :- is_capture(M), not recapture_possible(M).
rule R055_hangs prio=55 truth=heuristic : opposes(M) :- hangs_piece(M) unless is_capture(M), captured_ge_mover(M).
rule R050_even_trade prio=50 truth=heuristic : supports(M) :- is_capture(M), captured_ge_mover(M).
rule R040_safe_check prio=40 truth=heuristic : supports(M) :- gives_check(M), not dest_attacked(M).
rule R030_safe_promotion prio=30 truth=heuristic : supports(M) :- is_promotion(M), not hangs_piece(M).
rule R015_draw_repeat prio=15 truth=hypothesis : opposes(M) :- repeats_draw(M).
)";
    return text;
}

const std::string& default_type_env_text() {
    static const std::string text = R"(# 同梱の型宣言(#445)。列挙できない領域は * で開く。
type move = *
type square = *
type count = *
type piece = pawn, lance, knight, silver, gold, bishop, rook, king, pro_pawn, pro_lance, pro_knight, pro_silver, horse, dragon
pred legal_move(move)
pred piece_moved(move, piece)
pred dest_square(move, square)
pred is_drop(move)
pred is_capture(move)
pred captured_piece(move, piece)
pred is_promotion(move)
pred king_move(move)
pred gives_check(move)
pred mate_in_one(move)
pred opp_reply_count(move, count)
pred dest_attacked(move)
pred dest_defended(move)
pred recapture_possible(move)
pred captured_ge_mover(move)
pred repeats_draw(move)
pred perpetual_check_loss(move)
pred repetition_win(move)
pred in_check_now(move)
pred hangs_piece(move)
pred supports(move)
pred opposes(move)
)";
    return text;
}

RuleBundle default_bundle() {
    RuleBundle bundle = parse_rules(default_rules_text(), "kotodama-rules-v1");
    check_bundle_types(bundle, parse_type_env(default_type_env_text()));
    return bundle;
}

const char* conflict_policy_name(ConflictPolicy policy) {
    return policy == ConflictPolicy::LexicographicSides ? "lexicographic_sides" : "grounded";
}

ConflictPolicy conflict_policy_from_name(const std::string& name) {
    for (const ConflictPolicy policy : {ConflictPolicy::Grounded, ConflictPolicy::LexicographicSides}) {
        if (name == conflict_policy_name(policy)) {
            return policy;
        }
    }
    throw std::invalid_argument("unknown conflict policy: " + name);
}

std::uint64_t tiebreak_hash(std::uint64_t seed, const std::string& usi) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (int shift = 0; shift < 64; shift += 8) {
        hash ^= (seed >> shift) & 0xffU;
        hash *= 1099511628211ULL;
    }
    for (const char ch : usi) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::vector<ArgumentRecord> build_arguments(const std::vector<Fact>& facts,
                                            const std::vector<std::vector<Derivation>>& derivations,
                                            const RuleBundle& bundle, ConflictPolicy policy) {
    std::map<std::string, const Rule*> rules;
    for (const Rule& rule : bundle.rules) {
        rules[rule.id] = &rule;
    }
    std::vector<ArgumentRecord> arguments;
    for (const Fact& fact : facts) {
        const bool support = fact.atom.predicate == "supports";
        if ((!support && fact.atom.predicate != "opposes") || fact.atom.args.size() != 1) {
            continue;
        }
        for (std::size_t index = 0; index < derivations[fact.id].size(); ++index) {
            const Derivation& derivation = derivations[fact.id][index];
            const auto rule = rules.find(derivation.rule_id);
            if (rule == rules.end()) {
                throw std::invalid_argument("derivation refers to unknown rule: " + derivation.rule_id);
            }
            ArgumentRecord argument;
            argument.id = arguments.size();
            argument.rule_id = derivation.rule_id;
            argument.support = support;
            argument.move = fact.atom.args[0];
            argument.priority = rule->second->priority;
            argument.truth = derivation.truth;
            argument.conclusion_fact = fact.id;
            argument.derivation_index = index;
            argument.label = derivation.truth == Truth::Unknown ? "unverified" : "undec";
            arguments.push_back(std::move(argument));
        }
    }
    // 着手と陣営ごとの優先度の降順列(辞書式の方式だけが使う)
    std::map<std::pair<std::string, bool>, std::vector<int>> sides;
    for (const ArgumentRecord& argument : arguments) {
        if (argument.label != "unverified") {
            sides[{argument.move, argument.support}].push_back(argument.priority);
        }
    }
    for (auto& [side, priorities] : sides) {
        std::sort(priorities.begin(), priorities.end(), std::greater<int>());
    }
    for (ArgumentRecord& target : arguments) {
        if (target.label == "unverified") {
            continue;
        }
        for (const ArgumentRecord& other : arguments) {
            if (other.label != "unverified" && other.move == target.move && other.support != target.support &&
                (policy == ConflictPolicy::Grounded
                     ? other.priority >= target.priority
                     : sides[{other.move, other.support}] >= sides[{target.move, target.support}])) {
                target.attackers.push_back(other.id);
            }
        }
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (ArgumentRecord& argument : arguments) {
            if (argument.label != "undec") {
                continue;
            }
            const bool all_out = std::all_of(argument.attackers.begin(), argument.attackers.end(),
                                             [&](std::size_t id) { return arguments[id].label == "out"; });
            const bool any_in = std::any_of(argument.attackers.begin(), argument.attackers.end(),
                                            [&](std::size_t id) { return arguments[id].label == "in"; });
            if (all_out) {
                argument.label = "in";
                changed = true;
            } else if (any_in) {
                argument.label = "out";
                changed = true;
            }
        }
    }
    return arguments;
}

void judge_candidates(DecisionTrace& trace) {
    std::map<std::string, std::vector<const ArgumentRecord*>> by_move;
    for (const ArgumentRecord& argument : trace.arguments) {
        by_move[argument.move].push_back(&argument);
    }
    for (CandidateRecord& candidate : trace.candidates) {
        candidate.tiebreak_hash = tiebreak_hash(trace.seed, candidate.usi);
        candidate.support_key.clear();
        candidate.has_unverified = false;
        std::string in_supports;
        std::string in_opposes;
        std::string undecided;
        bool any_undec = false;
        for (const ArgumentRecord* argument : by_move[candidate.usi]) {
            const std::string label = argument->rule_id + "(" + std::to_string(argument->priority) + ")";
            if (argument->label == "unverified") {
                candidate.has_unverified = true;
            } else if (argument->label == "in" && argument->support) {
                candidate.support_key.push_back(argument->priority);
                in_supports += " " + label;
            } else if (argument->label == "in") {
                in_opposes += " " + label;
            } else if (argument->label == "undec") {
                any_undec = true;
                undecided += " " + label;
            }
        }
        std::sort(candidate.support_key.begin(), candidate.support_key.end(), std::greater<int>());
        if (!candidate.examined) {
            candidate.verdict = "unexamined";
            candidate.reason =
                "未検討: 資源上限(" + trace.extraction_stop + ")で事実を抽出していない。偽ではなく未確認として扱う";
        } else if (!in_opposes.empty()) {
            candidate.verdict = "rejected";
            candidate.reason = "反対論証が成立:" + in_opposes;
        } else if (any_undec) {
            candidate.verdict = "contested";
            candidate.reason = "未確定: 同じ優先度などで論証が対立したまま解けない:" + undecided;
        } else if (!candidate.support_key.empty()) {
            candidate.verdict = "accepted";
            candidate.reason = "支持論証が成立:" + in_supports;
        } else {
            candidate.verdict = "neutral";
            candidate.reason =
                candidate.has_unverified ? "成立した論証なし。未確認の論証のみ(断定しない)" : "適用された規則なし";
        }
    }
    trace.tied.clear();
    trace.tiebreak_applied = false;
    trace.selected.clear();
    if (trace.candidates.empty()) {
        trace.stop_reason = "no_legal_move";
        trace.selection_reason = "合法手が無いため手を返さない";
        return;
    }
    const std::string best_class_name = [&] {
        const CandidateRecord* best = &trace.candidates[0];
        for (const CandidateRecord& candidate : trace.candidates) {
            if (better_than(candidate, *best)) {
                best = &candidate;
            }
        }
        return best->verdict;
    }();
    std::vector<const CandidateRecord*> pool;
    if (verdict_class(best_class_name) == 0) {
        // 全候補が棄却された時は、成立した反対の優先度が最も低い手を残す
        std::map<std::string, int> worst;
        for (const ArgumentRecord& argument : trace.arguments) {
            if (!argument.support && argument.label == "in") {
                worst[argument.move] = std::max(worst[argument.move], argument.priority);
            }
        }
        int lowest = 0x7fffffff;
        for (const CandidateRecord& candidate : trace.candidates) {
            lowest = std::min(lowest, worst[candidate.usi]);
        }
        for (const CandidateRecord& candidate : trace.candidates) {
            if (worst[candidate.usi] == lowest) {
                pool.push_back(&candidate);
            }
        }
        trace.stop_reason = "fallback_all_rejected";
        trace.selection_reason = "全候補が棄却されたため、成立した反対の優先度が最も低い手(" + std::to_string(lowest) +
                                 ")の中から選ぶ。合法手の返却を優先する";
    } else {
        const CandidateRecord* top = nullptr;
        for (const CandidateRecord& candidate : trace.candidates) {
            if (top == nullptr || better_than(candidate, *top)) {
                top = &candidate;
            }
        }
        for (const CandidateRecord& candidate : trace.candidates) {
            if (!better_than(*top, candidate)) {
                pool.push_back(&candidate);
            }
        }
        const bool any_examined = std::any_of(trace.candidates.begin(), trace.candidates.end(),
                                              [](const CandidateRecord& c) { return c.examined; });
        if (!trace.extraction_stop.empty() && !any_examined) {
            trace.stop_reason = "fallback_budget";
            trace.selection_reason =
                "資源上限(" + trace.extraction_stop + ")で検討できた候補が無いため、合法手を同順位の規則で選ぶ";
        } else if (!trace.extraction_stop.empty()) {
            trace.stop_reason = "decided_partial_budget";
            trace.selection_reason =
                "資源上限(" + trace.extraction_stop + ")までに検討した範囲で、判定 " + top->verdict + " の最上位を選ぶ";
        } else {
            trace.stop_reason = "decided";
            trace.selection_reason = "判定 " + top->verdict + " の最上位を選ぶ";
        }
    }
    const CandidateRecord* chosen = pool.front();
    for (const CandidateRecord* candidate : pool) {
        if (candidate->tiebreak_hash < chosen->tiebreak_hash) {
            chosen = candidate;
        }
    }
    if (pool.size() > 1) {
        trace.tiebreak_applied = true;
        for (const CandidateRecord* candidate : pool) {
            trace.tied.push_back(candidate->usi);
        }
        trace.selection_reason += "。同順位が" + std::to_string(pool.size()) + "手あり、seed " +
                                  std::to_string(trace.seed) + " 由来の値が最小の手を選ぶ(tie-break)";
    }
    trace.selected = chosen->usi;
    for (CandidateRecord& candidate : trace.candidates) {
        if (candidate.usi != trace.selected && candidate.verdict == "accepted") {
            candidate.reason += "。選択された手より順位が低いか同順位の決定で敗れた";
        }
    }
}

DecisionTrace decide(const Position& position, std::span<const Position> history, const RuleBundle& bundle,
                     const DecisionOptions& options, const std::atomic<bool>* cancel) {
    ExtractionResult extraction = extract_core_facts(position, history, options.extraction, cancel);
    FactBase base = std::move(extraction.base);
    const InferenceReport report = infer(base, bundle, options.inference);
    DecisionTrace trace;
    trace.position_sfen = position.to_sfen();
    for (const Position& past : history) {
        trace.history_sfens.push_back(past.to_sfen());
    }
    trace.bundle_version = bundle.version;
    trace.bundle_hash = bundle_hash(bundle);
    trace.rules_text = bundle_to_text(bundle);
    trace.seed = options.seed;
    trace.node_limit = options.extraction.node_limit;
    if (options.extraction.time_limit) {
        trace.time_limit_ms = options.extraction.time_limit->count();
    }
    trace.facts = base.facts;
    trace.derivations = base.derivations;
    trace.closed_predicates.assign(base.closed_predicates.begin(), base.closed_predicates.end());
    trace.inference_complete = report.complete;
    trace.inference_stop = report.stop;
    trace.extraction_stop = extraction.stop;
    trace.nodes = extraction.nodes;
    trace.conflict_policy = conflict_policy_name(options.conflict);
    trace.arguments = build_arguments(trace.facts, trace.derivations, bundle, options.conflict);
    for (std::size_t index = 0; index < extraction.usi.size(); ++index) {
        CandidateRecord candidate;
        candidate.usi = extraction.usi[index];
        candidate.examined = extraction.examined[index];
        if (!candidate.examined) {
            trace.unexamined.push_back(candidate.usi);
        }
        trace.candidates.push_back(std::move(candidate));
    }
    trace.unexplored.push_back("探索は1手先(相手の全合法応手の列挙)までで、2手先以降は未探索");
    if (!trace.unexamined.empty()) {
        trace.unexplored.push_back("資源上限(" + extraction.stop + ")により " +
                                   std::to_string(trace.unexamined.size()) + " 手を未検討");
    }
    if (!report.complete) {
        trace.unexplored.push_back("推論が上限(" + report.stop + ")で途中終了。導出されなかった事実は偽でなく未確認");
    }
    judge_candidates(trace);
    return trace;
}

std::string trace_to_json(const DecisionTrace& trace) {
    std::ostringstream out;
    out << "{\"schema\":" << escape_json(trace.schema) << ",\"position_sfen\":" << escape_json(trace.position_sfen)
        << ",\"history_sfens\":" << json_strings(trace.history_sfens)
        << ",\"bundle_version\":" << escape_json(trace.bundle_version)
        << ",\"bundle_hash\":" << escape_json(trace.bundle_hash) << ",\"rules_text\":" << escape_json(trace.rules_text)
        << ",\"seed\":" << trace.seed
        << ",\"node_limit\":" << (trace.node_limit ? std::to_string(*trace.node_limit) : "null")
        << ",\"time_limit_ms\":" << (trace.time_limit_ms ? std::to_string(*trace.time_limit_ms) : "null")
        << ",\"facts\":[";
    for (std::size_t i = 0; i < trace.facts.size(); ++i) {
        const Fact& fact = trace.facts[i];
        out << (i == 0 ? "" : ",") << "{\"id\":" << fact.id << ",\"predicate\":" << escape_json(fact.atom.predicate)
            << ",\"args\":" << json_strings(fact.atom.args) << ",\"source\":" << escape_json(fact.source)
            << ",\"truth\":" << escape_json(truth_name(fact.truth)) << ",\"derivations\":[";
        for (std::size_t d = 0; d < trace.derivations[i].size(); ++d) {
            const Derivation& derivation = trace.derivations[i][d];
            out << (d == 0 ? "" : ",") << "{\"rule\":" << escape_json(derivation.rule_id) << ",\"binding\":[";
            for (std::size_t b = 0; b < derivation.binding.size(); ++b) {
                out << (b == 0 ? "" : ",") << "[" << escape_json(derivation.binding[b].first) << ","
                    << escape_json(derivation.binding[b].second) << "]";
            }
            out << "],\"premises\":" << json_numbers(derivation.premises)
                << ",\"absent\":" << json_strings(derivation.absent)
                << ",\"exceptions\":" << json_strings(derivation.exceptions)
                << ",\"truth\":" << escape_json(truth_name(derivation.truth)) << "}";
        }
        out << "]}";
    }
    out << "],\"closed_predicates\":" << json_strings(trace.closed_predicates)
        << ",\"unexamined\":" << json_strings(trace.unexamined)
        << ",\"inference_complete\":" << (trace.inference_complete ? "true" : "false")
        << ",\"inference_stop\":" << escape_json(trace.inference_stop)
        << ",\"extraction_stop\":" << escape_json(trace.extraction_stop) << ",\"arguments\":[";
    for (std::size_t i = 0; i < trace.arguments.size(); ++i) {
        const ArgumentRecord& a = trace.arguments[i];
        out << (i == 0 ? "" : ",") << "{\"id\":" << a.id << ",\"rule\":" << escape_json(a.rule_id)
            << ",\"support\":" << (a.support ? "true" : "false") << ",\"move\":" << escape_json(a.move)
            << ",\"priority\":" << a.priority << ",\"truth\":" << escape_json(truth_name(a.truth))
            << ",\"conclusion\":" << a.conclusion_fact << ",\"derivation\":" << a.derivation_index
            << ",\"attackers\":" << json_numbers(a.attackers) << ",\"label\":" << escape_json(a.label) << "}";
    }
    out << "],\"candidates\":[";
    for (std::size_t i = 0; i < trace.candidates.size(); ++i) {
        const CandidateRecord& c = trace.candidates[i];
        out << (i == 0 ? "" : ",") << "{\"usi\":" << escape_json(c.usi)
            << ",\"examined\":" << (c.examined ? "true" : "false") << ",\"verdict\":" << escape_json(c.verdict)
            << ",\"reason\":" << escape_json(c.reason) << ",\"support_key\":" << json_numbers(c.support_key)
            << ",\"has_unverified\":" << (c.has_unverified ? "true" : "false") << ",\"tiebreak_hash\":\""
            << c.tiebreak_hash << "\"}";
    }
    out << "],\"tied\":" << json_strings(trace.tied)
        << ",\"tiebreak_applied\":" << (trace.tiebreak_applied ? "true" : "false")
        << ",\"stop_reason\":" << escape_json(trace.stop_reason) << ",\"selected\":" << escape_json(trace.selected)
        << ",\"selection_reason\":" << escape_json(trace.selection_reason)
        << ",\"unexplored\":" << json_strings(trace.unexplored) << ",\"nodes\":" << trace.nodes
        << ",\"conflict_policy\":" << escape_json(trace.conflict_policy) << "}";
    return out.str();
}

DecisionTrace trace_from_json(const std::string& text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("trace json is invalid: ") + error.what());
    }
    DecisionTrace trace;
    trace.schema = member(root, "schema").text;
    trace.position_sfen = member(root, "position_sfen").text;
    trace.history_sfens = string_list(member(root, "history_sfens"));
    trace.bundle_version = member(root, "bundle_version").text;
    trace.bundle_hash = member(root, "bundle_hash").text;
    trace.rules_text = member(root, "rules_text").text;
    trace.seed = std::stoull(member(root, "seed").text);
    if (member(root, "node_limit").kind == json::Kind::Number) {
        trace.node_limit = std::stoull(member(root, "node_limit").text);
    }
    if (member(root, "time_limit_ms").kind == json::Kind::Number) {
        trace.time_limit_ms = std::stoll(member(root, "time_limit_ms").text);
    }
    for (const json::Node& item : member(root, "facts").values) {
        Fact fact;
        fact.id = std::stoull(member(item, "id").text);
        fact.atom.predicate = member(item, "predicate").text;
        fact.atom.args = string_list(member(item, "args"));
        fact.source = member(item, "source").text;
        fact.truth = truth_from_name(member(item, "truth").text);
        std::vector<Derivation> derivations;
        for (const json::Node& node : member(item, "derivations").values) {
            Derivation derivation;
            derivation.rule_id = member(node, "rule").text;
            for (const json::Node& pair : member(node, "binding").values) {
                derivation.binding.emplace_back(pair.values.at(0).text, pair.values.at(1).text);
            }
            derivation.premises = size_list(member(node, "premises"));
            derivation.absent = string_list(member(node, "absent"));
            derivation.exceptions = string_list(member(node, "exceptions"));
            derivation.truth = truth_from_name(member(node, "truth").text);
            derivations.push_back(std::move(derivation));
        }
        trace.facts.push_back(std::move(fact));
        trace.derivations.push_back(std::move(derivations));
    }
    trace.closed_predicates = string_list(member(root, "closed_predicates"));
    trace.unexamined = string_list(member(root, "unexamined"));
    trace.inference_complete = member(root, "inference_complete").boolean;
    trace.inference_stop = member(root, "inference_stop").text;
    trace.extraction_stop = member(root, "extraction_stop").text;
    for (const json::Node& node : member(root, "arguments").values) {
        ArgumentRecord a;
        a.id = std::stoull(member(node, "id").text);
        a.rule_id = member(node, "rule").text;
        a.support = member(node, "support").boolean;
        a.move = member(node, "move").text;
        a.priority = std::stoi(member(node, "priority").text);
        a.truth = truth_from_name(member(node, "truth").text);
        a.conclusion_fact = std::stoull(member(node, "conclusion").text);
        a.derivation_index = std::stoull(member(node, "derivation").text);
        a.attackers = size_list(member(node, "attackers"));
        a.label = member(node, "label").text;
        trace.arguments.push_back(std::move(a));
    }
    for (const json::Node& node : member(root, "candidates").values) {
        CandidateRecord c;
        c.usi = member(node, "usi").text;
        c.examined = member(node, "examined").boolean;
        c.verdict = member(node, "verdict").text;
        c.reason = member(node, "reason").text;
        for (const json::Node& item : member(node, "support_key").values) {
            c.support_key.push_back(std::stoi(item.text));
        }
        c.has_unverified = member(node, "has_unverified").boolean;
        c.tiebreak_hash = std::stoull(member(node, "tiebreak_hash").text);
        trace.candidates.push_back(std::move(c));
    }
    trace.tied = string_list(member(root, "tied"));
    trace.tiebreak_applied = member(root, "tiebreak_applied").boolean;
    trace.stop_reason = member(root, "stop_reason").text;
    trace.selected = member(root, "selected").text;
    trace.selection_reason = member(root, "selection_reason").text;
    trace.unexplored = string_list(member(root, "unexplored"));
    trace.nodes = std::stoull(member(root, "nodes").text);
    // 方式の記録が無い旧 trace は grounded で作られている
    if (const json::Node* policy = root.find("conflict_policy"); policy != nullptr) {
        trace.conflict_policy = policy->text;
    }
    return trace;
}

std::string explain_short(const DecisionTrace& trace) {
    std::ostringstream out;
    if (trace.selected.empty()) {
        out << "手を返しませんでした(" << trace.stop_reason << ")。" << trace.selection_reason;
        return out.str();
    }
    out << "選んだ手は " << trace.selected << " です(" << trace.stop_reason << ")。" << trace.selection_reason << "。";
    for (const CandidateRecord& candidate : trace.candidates) {
        if (candidate.usi == trace.selected) {
            out << "この手の根拠: " << candidate.reason << "。";
        }
    }
    if (!trace.unexplored.empty()) {
        out << "未探索: " << trace.unexplored.front() << "。";
    }
    return out.str();
}

std::string explain_full(const DecisionTrace& trace) {
    std::ostringstream out;
    out << "規則版 " << trace.bundle_version << "(" << trace.bundle_hash << ") seed=" << trace.seed
        << " 対立方式=" << trace.conflict_policy << " 停止理由=" << trace.stop_reason
        << "\n選択: " << (trace.selected.empty() ? "なし" : trace.selected) << " 理由: " << trace.selection_reason
        << "\n";
    for (const CandidateRecord& candidate : trace.candidates) {
        out << "- " << candidate.usi << " [" << candidate.verdict << "] " << candidate.reason << "\n";
    }
    for (const ArgumentRecord& argument : trace.arguments) {
        out << "論証#" << argument.id << " " << argument.rule_id << (argument.support ? " 支持 " : " 反対 ")
            << argument.move << " 優先度=" << argument.priority << " 確かさ=" << truth_name(argument.truth)
            << " ラベル=" << argument.label;
        const Derivation& derivation = trace.derivations[argument.conclusion_fact][argument.derivation_index];
        out << " 前提:";
        for (const std::size_t id : derivation.premises) {
            out << " " << atom_key(trace.facts[id].atom) << "<" << trace.facts[id].source << ">";
        }
        for (const std::string& absent : derivation.absent) {
            out << " not " << absent;
        }
        out << "\n";
    }
    for (const std::string& note : trace.unexplored) {
        out << "未探索: " << note << "\n";
    }
    if (trace.tiebreak_applied) {
        out << "同順位の決定: " << trace.tied.size() << "手から seed 由来の値で決定\n";
    }
    return out.str();
}

} // namespace kadoka::shogi::kotodama
