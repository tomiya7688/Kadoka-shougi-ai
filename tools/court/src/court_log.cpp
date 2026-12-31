#include "kadoka/court/court_log.hpp"

#include "kadoka/json/json_document.hpp"

#include <array>
#include <cstdio>
#include <fstream>
#include <map>
#include <stdexcept>

namespace kadoka::court {
namespace {

namespace json = kadoka::shogi::json;

/* 保存形式の列挙名。添字が列挙値に対応する */
constexpr std::array<std::string_view, 5> kVerdicts{"ACCEPT", "EXPLANATION_REMAND", "MOVE_REMAND", "ESCALATE",
                                                    "DEADLINE_ACCEPT_BEST_SO_FAR"};
constexpr std::array<std::string_view, 4> kTiers{"summary_judgment", "one_hearing", "full_trial", "appeal"};
constexpr std::array<std::string_view, 3> kRoles{"worker", "explainer", "critic"};
constexpr std::array<std::string_view, 7> kRepresentations{
    "structured_claims", "pv_variation", "tactical_certificate", "causal_relation", "value_decomposition",
    "latent_rationale",  "hybrid"};
constexpr std::array<std::string_view, 8> kObjections{"false_premise",       "omitted_reply",  "tactical_refutation",
                                                      "horizon_failure",     "counterexample", "rule_history_oversight",
                                                      "value_inconsistency", "overconfidence"};
constexpr std::array<std::string_view, 3> kClaimStatuses{"verified", "refuted", "unverifiable"};
constexpr std::array<std::string_view, 3> kRefutationStatuses{"proven", "unproven", "invalid"};
constexpr std::array<std::string_view, 2> kTargets{"explainer", "worker"};
constexpr std::size_t kFailureCount = 15;

/*
{
  "責務": { "quote": "文字列をJSON文字列リテラルへ変換する" },
  "引数": { "text": "変換する文字列" },
  "戻り値": { "literal": "引用符付きの文字列" }
}
*/
std::string quote(const std::string_view text) {
    std::string out = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (static_cast<unsigned char>(ch) < 0x20U) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(ch)));
            out += buffer;
        } else {
            out += ch;
        }
    }
    return out + '"';
}

/*
{
  "責務": { "array_of": "要素列を変換関数でJSON配列にする" },
  "引数": { "items": "要素列", "convert": "1要素をJSONにする関数" },
  "戻り値": { "array": "JSON配列" }
}
*/
template <typename Items, typename Convert> std::string array_of(const Items& items, const Convert& convert) {
    std::string out = "[";
    for (const auto& item : items) {
        if (out.size() > 1)
            out += ',';
        out += convert(item);
    }
    return out + ']';
}

/*
{
  "責務": { "name_of": "列挙値を保存名にする" },
  "引数": { "names": "保存名の表", "value": "列挙値" },
  "戻り値": { "literal": "引用符付きの保存名" },
  "エラー": { "std::invalid_argument": "表の範囲外" }
}
*/
template <typename Names, typename Enum> std::string name_of(const Names& names, const Enum value) {
    const auto index = static_cast<std::size_t>(value);
    if (index >= names.size())
        throw std::invalid_argument("unknown enum value");
    return quote(names[index]);
}

/*
{
  "責務": { "member": "オブジェクトの必須項目を型を確認して取り出す" },
  "引数": { "object": "親", "key": "項目名", "kind": "期待する型" },
  "戻り値": { "node": "項目" },
  "エラー": { "std::runtime_error": "欠落または型の不一致" }
}
*/
const json::Node& member(const json::Node& object, const std::string_view key, const json::Kind kind) {
    const json::Node* node = object.find(key);
    if (node == nullptr || node->kind != kind)
        throw std::runtime_error("case record field missing or mistyped: " + std::string(key));
    return *node;
}

/*
{
  "責務": { "text_of": "必須の文字列項目を返す" },
  "引数": { "object": "親", "key": "項目名" },
  "戻り値": { "text": "値" }
}
*/
const std::string& text_of(const json::Node& object, const std::string_view key) {
    return member(object, key, json::Kind::String).text;
}

/*
{
  "責務": { "number_of": "必須の非負整数項目を返す" },
  "引数": { "object": "親", "key": "項目名" },
  "戻り値": { "value": "値" },
  "エラー": { "std::runtime_error": "整数でない" }
}
*/
std::uint64_t number_of(const json::Node& object, const std::string_view key) {
    const std::string& text = member(object, key, json::Kind::Number).text;
    if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error("case record field must be a nonnegative integer: " + std::string(key));
    return std::stoull(text);
}

/*
{
  "責務": { "enum_of": "保存名を列挙値へ戻す" },
  "引数": { "names": "保存名の表", "text": "保存名" },
  "戻り値": { "value": "列挙値" },
  "エラー": { "std::runtime_error": "未知の名前" }
}
*/
template <typename Enum, typename Names> Enum enum_of(const Names& names, const std::string_view text) {
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (names[index] == text)
            return static_cast<Enum>(index);
    }
    throw std::runtime_error("unknown enum name: " + std::string(text));
}

/*
{
  "責務": { "strings_of": "文字列配列を読む" },
  "引数": { "object": "親", "key": "項目名" },
  "戻り値": { "values": "文字列列" }
}
*/
std::vector<std::string> strings_of(const json::Node& object, const std::string_view key) {
    std::vector<std::string> out;
    for (const auto& value : member(object, key, json::Kind::Array).values) {
        if (value.kind != json::Kind::String)
            throw std::runtime_error("expected string array: " + std::string(key));
        out.push_back(value.text);
    }
    return out;
}

/*
{
  "責務": { "failure_from": "失敗分類名を列挙値へ戻す" },
  "引数": { "text": "失敗分類名" },
  "戻り値": { "kind": "失敗分類" },
  "エラー": { "std::runtime_error": "未知の名前" }
}
*/
FailureKind failure_from(const std::string& text) {
    for (std::size_t index = 0; index < kFailureCount; ++index) {
        const auto kind = static_cast<FailureKind>(index);
        if (to_string(kind) == text)
            return kind;
    }
    throw std::runtime_error("unknown failure kind: " + text);
}

} /* namespace */

/*
{
  "責務": { "case_to_json": "Case Record をJSON1件へ直列化する" },
  "引数": { "record": "直列化する記録" },
  "戻り値": { "json": "JSON" }
}
*/
std::string case_to_json(const CaseRecord& record) {
    const auto candidates = array_of(record.candidates, [](const Candidate& value) {
        /* 確信度は往復で一致する桁数で出力する */
        char confidence[32];
        std::snprintf(confidence, sizeof(confidence), "%.17g", value.confidence);
        return "{\"move\":" + quote(value.move) + ",\"confidence\":" + confidence +
               ",\"alternatives\":" + array_of(value.alternatives, [](const std::string& m) { return quote(m); }) + "}";
    });
    const auto explanations = array_of(record.explanations, [](const Explanation& value) {
        return "{\"representation\":" + name_of(kRepresentations, value.representation) +
               ",\"can_explain\":" + (value.can_explain ? "true" : "false") + ",\"claims\":" +
               array_of(value.claims,
                        [](const Claim& claim) {
                            return "{\"claim_id\":" + quote(claim.claim_id) +
                                   ",\"statement\":" + quote(claim.statement) +
                                   ",\"evidence_ref\":" + quote(claim.evidence_ref) + "}";
                        }) +
               "}";
    });
    const auto checks = array_of(record.claim_checks, [](const ClaimCheck& value) {
        return "{\"claim_id\":" + quote(value.claim_id) + ",\"status\":" + name_of(kClaimStatuses, value.status) + "}";
    });
    const auto objections = array_of(record.objections, [](const ObjectionRecord& value) {
        return "{\"objection_id\":" + quote(value.objection.objection_id) +
               ",\"kind\":" + name_of(kObjections, value.objection.kind) +
               ",\"target_claim_id\":" + quote(value.objection.target_claim_id) +
               ",\"refutation_line\":" + quote(value.objection.refutation_line) +
               ",\"status\":" + name_of(kRefutationStatuses, value.status) + "}";
    });
    const auto remands = array_of(record.remands, [](const RemandRecord& value) {
        return "{\"kind\":" + name_of(kVerdicts, value.kind) + ",\"target\":" + name_of(kTargets, value.target) +
               ",\"attempt\":" + std::to_string(value.attempt) + ",\"revision\":" + std::to_string(value.revision) +
               "}";
    });
    const auto roles = array_of(record.roles, [](const RoleIdentity& value) {
        return "{\"role\":" + name_of(kRoles, value.role) + ",\"role_id\":" + quote(value.role_id) +
               ",\"version\":" + quote(value.version) + ",\"checkpoint_id\":" + quote(value.checkpoint_id) +
               ",\"historical\":" + (value.historical ? "true" : "false") +
               ",\"held_out\":" + (value.held_out ? "true" : "false") + "}";
    });
    const auto tags = array_of(record.failure_tags, [](const FailureKind value) { return quote(to_string(value)); });
    return "{\"schema\":\"kadoka.court.case.v1\",\"position_key\":" + quote(record.position_key) +
           ",\"tier\":" + name_of(kTiers, record.tier) + ",\"candidates\":" + candidates +
           ",\"explanations\":" + explanations + ",\"claim_checks\":" + checks + ",\"objections\":" + objections +
           ",\"remands\":" + remands + ",\"roles\":" + roles + ",\"verdict\":" + name_of(kVerdicts, record.verdict) +
           ",\"final_move\":" + quote(record.final_move) +
           ",\"fallback_used\":" + (record.fallback_used ? "true" : "false") +
           ",\"appeal_used\":" + (record.appeal_used ? "true" : "false") +
           ",\"compute_ms\":" + std::to_string(record.compute_ms) +
           ",\"deadline_ms\":" + std::to_string(record.deadline_ms) + ",\"failure_tags\":" + tags +
           ",\"later_outcome\":" + quote(record.later_outcome) + "}";
}

/*
{
  "責務": { "case_from_json": "JSONから Case Record を復元する" },
  "引数": { "text": "JSON1件" },
  "戻り値": { "record": "記録" },
  "エラー": { "std::runtime_error": "不正な入力" }
}
*/
CaseRecord case_from_json(const std::string_view text) {
    const json::Node root = json::detail::Parser(text, json::ParseOptions{}).parse();
    if (root.kind != json::Kind::Object || text_of(root, "schema") != "kadoka.court.case.v1")
        throw std::runtime_error("not a kadoka.court.case.v1 record");
    const auto items = [&root](const std::string_view key) -> const std::vector<json::Node>& {
        return member(root, key, json::Kind::Array).values;
    };
    CaseRecord record;
    record.position_key = text_of(root, "position_key");
    record.tier = enum_of<CourtTier>(kTiers, text_of(root, "tier"));
    for (const auto& node : items("candidates")) {
        record.candidates.push_back(Candidate{text_of(node, "move"),
                                              std::stod(member(node, "confidence", json::Kind::Number).text),
                                              strings_of(node, "alternatives")});
    }
    for (const auto& node : items("explanations")) {
        Explanation explanation;
        explanation.representation =
            enum_of<ExplanationRepresentation>(kRepresentations, text_of(node, "representation"));
        explanation.can_explain = member(node, "can_explain", json::Kind::Boolean).boolean;
        for (const auto& claim : member(node, "claims", json::Kind::Array).values)
            explanation.claims.push_back(
                Claim{text_of(claim, "claim_id"), text_of(claim, "statement"), text_of(claim, "evidence_ref")});
        record.explanations.push_back(std::move(explanation));
    }
    for (const auto& node : items("claim_checks"))
        record.claim_checks.push_back(
            ClaimCheck{text_of(node, "claim_id"), enum_of<ClaimStatus>(kClaimStatuses, text_of(node, "status"))});
    for (const auto& node : items("objections"))
        record.objections.push_back(ObjectionRecord{
            Objection{text_of(node, "objection_id"), enum_of<ObjectionKind>(kObjections, text_of(node, "kind")),
                      text_of(node, "target_claim_id"), text_of(node, "refutation_line")},
            enum_of<RefutationStatus>(kRefutationStatuses, text_of(node, "status"))});
    for (const auto& node : items("remands"))
        record.remands.push_back(RemandRecord{enum_of<Verdict>(kVerdicts, text_of(node, "kind")),
                                              enum_of<RemandTarget>(kTargets, text_of(node, "target")),
                                              static_cast<std::size_t>(number_of(node, "attempt")),
                                              static_cast<std::size_t>(number_of(node, "revision"))});
    for (const auto& node : items("roles"))
        record.roles.push_back(RoleIdentity{enum_of<Role>(kRoles, text_of(node, "role")), text_of(node, "role_id"),
                                            text_of(node, "version"), text_of(node, "checkpoint_id"),
                                            member(node, "historical", json::Kind::Boolean).boolean,
                                            member(node, "held_out", json::Kind::Boolean).boolean});
    record.verdict = enum_of<Verdict>(kVerdicts, text_of(root, "verdict"));
    record.final_move = text_of(root, "final_move");
    record.fallback_used = member(root, "fallback_used", json::Kind::Boolean).boolean;
    record.appeal_used = member(root, "appeal_used", json::Kind::Boolean).boolean;
    record.compute_ms = number_of(root, "compute_ms");
    record.deadline_ms = number_of(root, "deadline_ms");
    for (const auto& tag : strings_of(root, "failure_tags"))
        record.failure_tags.push_back(failure_from(tag));
    record.later_outcome = text_of(root, "later_outcome");
    return record;
}

/*
{
  "責務": { "append_case": "記録を1行追記する" },
  "引数": { "path": "保存先", "record": "記録" },
  "戻り値": {}
}
*/
void append_case(const std::string& path, const CaseRecord& record) {
    std::ofstream out(path, std::ios::app | std::ios::binary);
    out << case_to_json(record) << '\n';
    out.flush();
    if (!out)
        throw std::runtime_error("failed to append case record: " + path);
}

/*
{
  "責務": { "load_cases": "全記録を読む" },
  "引数": { "path": "読み込み元" },
  "戻り値": { "records": "記録" }
}
*/
std::vector<CaseRecord> load_cases(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("failed to open case log: " + path);
    std::vector<CaseRecord> records;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty())
            records.push_back(case_from_json(line));
    }
    return records;
}

/*
{
  "責務": { "court_report_json": "審理の集計と時系列をJSONで作る" },
  "引数": { "records": "記録" },
  "戻り値": { "json": "集計JSON" }
}
*/
std::string court_report_json(const std::vector<CaseRecord>& records) {
    std::uint64_t candidates = 0, hearings = 0, accepted = 0, move_remands = 0, explanation_remands = 0;
    std::uint64_t appeals = 0, fallbacks = 0, compute = 0;
    std::map<std::string, std::uint64_t> verdicts, tiers, reasons;
    /* 役割の版の組ごとの {審理数, 採用数} */
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> matchups;
    for (const auto& record : records) {
        candidates += record.candidates.size();
        hearings += record.explanations.size();
        accepted += record.verdict == Verdict::accept ? 1 : 0;
        appeals += record.appeal_used ? 1 : 0;
        fallbacks += record.fallback_used ? 1 : 0;
        compute += record.compute_ms;
        ++verdicts[std::string(to_string(record.verdict))];
        ++tiers[std::string(kTiers.at(static_cast<std::size_t>(record.tier)))];
        for (const auto& remand : record.remands)
            ++(remand.kind == Verdict::move_remand ? move_remands : explanation_remands);
        for (const auto& objection : record.objections) {
            if (objection.status == RefutationStatus::proven)
                ++reasons[std::string(kObjections.at(static_cast<std::size_t>(objection.objection.kind)))];
        }
        std::string matchup;
        for (const auto& role : record.roles)
            matchup += (matchup.empty() ? "" : " / ") + role.role_id + "@" + role.version + ":" + role.checkpoint_id +
                       (role.historical ? " (historical)" : "") + (role.held_out ? " (held_out)" : "");
        ++matchups[matchup].first;
        matchups[matchup].second += record.verdict == Verdict::accept ? 1 : 0;
    }
    const auto counts = [](const std::map<std::string, std::uint64_t>& values) {
        std::string out = "{";
        for (const auto& [key, value] : values)
            out += (out.size() > 1 ? "," : "") + quote(key) + ":" + std::to_string(value);
        return out + "}";
    };
    const auto matchup_json = array_of(matchups, [](const auto& entry) {
        return "{\"roles\":" + quote(entry.first) + ",\"cases\":" + std::to_string(entry.second.first) +
               ",\"accepted\":" + std::to_string(entry.second.second) + "}";
    });
    const auto timeline = array_of(records, [](const CaseRecord& record) { return case_to_json(record); });
    return "{\"schema\":\"kadoka.court.report.v1\",\"cases\":" + std::to_string(records.size()) +
           ",\"funnel\":{\"candidates\":" + std::to_string(candidates) + ",\"hearings\":" + std::to_string(hearings) +
           ",\"accepted\":" + std::to_string(accepted) + ",\"move_remands\":" + std::to_string(move_remands) +
           ",\"explanation_remands\":" + std::to_string(explanation_remands) + "},\"verdicts\":" + counts(verdicts) +
           ",\"tiers\":" + counts(tiers) + ",\"refutation_reasons\":" + counts(reasons) +
           ",\"appeals\":" + std::to_string(appeals) + ",\"fallbacks\":" + std::to_string(fallbacks) +
           ",\"compute_ms\":" + std::to_string(compute) + ",\"matchups\":" + matchup_json +
           ",\"timeline\":" + timeline + "}";
}

} /* namespace kadoka::court */
