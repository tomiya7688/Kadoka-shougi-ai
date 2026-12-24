#include "kadoka/kotodama_swamp/rule_records.hpp"

#include "kadoka/json/json_document.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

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
{ "責務": "member: JSONオブジェクトの必須キーを得る", "引数": { "node": "オブジェクト", "key": "キー" }, "戻り値": "値", "エラー": "無ければ std::invalid_argument" }
*/
const json::Node& member(const json::Node& node, const char* key) {
    const json::Node* found = node.find(key);
    if (found == nullptr) {
        throw std::invalid_argument(std::string("rule record json lacks key: ") + key);
    }
    return *found;
}

/*
{ "責務": "string_list: JSON配列を文字列の列にする", "引数": { "node": "配列" }, "戻り値": "文字列の列", "エラー": "配列でなければ std::invalid_argument" }
*/
std::vector<std::string> string_list(const json::Node& node) {
    if (node.kind != json::Kind::Array) {
        throw std::invalid_argument("rule record json: expected an array of strings");
    }
    std::vector<std::string> out;
    for (const json::Node& item : node.values) {
        out.push_back(item.text);
    }
    return out;
}

/*
{ "責務": "record_to_json: 規則記録1件をJSONオブジェクトの文字列にする", "引数": { "record": "規則記録" }, "戻り値": "JSONオブジェクト" }
*/
std::string record_to_json(const RuleRecord& record) {
    std::string out = "{\"rule\":" + escape_json(rule_to_text(record.rule));
    out += ",\"meaning\":" + escape_json(record.meaning);
    out += ",\"scope\":" + escape_json(record.scope);
    out += ",\"origin\":" + escape_json(record.origin);
    out += ",\"parents\":" + json_strings(record.parents);
    out += ",\"support_examples\":" + json_strings(record.support_examples);
    out += ",\"counterexamples\":" + json_strings(record.counterexamples);
    out += ",\"empirical_precision_percent\":" + std::to_string(record.empirical_precision_percent);
    out += ",\"logical_status\":" + escape_json(record.logical_status);
    out += std::string(",\"adopted\":") + (record.adopted ? "true" : "false");
    out += ",\"decision_reason\":" + escape_json(record.decision_reason);
    out += ",\"version\":" + std::to_string(record.version) + "}";
    return out;
}

/*
{ "責務": "record_from_json: JSONオブジェクト1件から規則記録を復元する", "引数": { "node": "オブジェクト" }, "戻り値": "規則記録", "エラー": "規則が1件でない場合などは std::invalid_argument" }
*/
RuleRecord record_from_json(const json::Node& node) {
    RuleRecord record;
    const RuleBundle parsed = parse_rules(member(node, "rule").text, "");
    if (parsed.rules.size() != 1) {
        throw std::invalid_argument("rule record json: rule must be exactly one rule");
    }
    record.rule = parsed.rules.front();
    record.meaning = member(node, "meaning").text;
    record.scope = member(node, "scope").text;
    record.origin = member(node, "origin").text;
    record.parents = string_list(member(node, "parents"));
    record.support_examples = string_list(member(node, "support_examples"));
    record.counterexamples = string_list(member(node, "counterexamples"));
    record.empirical_precision_percent = std::stoi(member(node, "empirical_precision_percent").text);
    record.logical_status = member(node, "logical_status").text;
    record.adopted = member(node, "adopted").boolean;
    record.decision_reason = member(node, "decision_reason").text;
    record.version = static_cast<std::uint32_t>(std::stoul(member(node, "version").text));
    return record;
}

} // namespace

/*
{
  "責務": "rule_records_to_json: 規則記録の列を、版管理用の JSON 文書(1記録1行)にする",
  "処理": "規則は rule_to_text の DSL 文字列で保存する。形式名 kotodama-rule-records-v1 を先頭に持つ",
  "引数": { "records": "規則記録の列" },
  "戻り値": "JSON 文字列。末尾に改行は付けない",
  "補足": "parse 側と往復すると、規則・由来・適用範囲・採否理由・版がすべて保たれる"
}
*/
std::string rule_records_to_json(const std::vector<RuleRecord>& records) {
    std::string out = "{\"format\":\"kotodama-rule-records-v1\",\"records\":[";
    for (std::size_t i = 0; i < records.size(); ++i) {
        out += (i == 0 ? "\n" : ",\n") + record_to_json(records[i]);
    }
    return out + (records.empty() ? "]}" : "\n]}");
}

/*
{
  "責務": "rule_records_from_json: JSON 文書から規則記録の列を復元する",
  "処理": "形式名を確かめ、各記録の rule を parse_rules で1規則に戻す。規則が1件でなければ不正とする",
  "引数": { "text": "rule_records_to_json の出力" },
  "戻り値": "規則記録の列",
  "エラー": "JSON が不正、形式名が違う、キーが無い、規則が1件でない場合は std::invalid_argument"
}
*/
std::vector<RuleRecord> rule_records_from_json(std::string_view text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("rule record json is invalid: ") + error.what());
    }
    if (member(root, "format").text != "kotodama-rule-records-v1") {
        throw std::invalid_argument("rule record json: unknown format");
    }
    const json::Node& items = member(root, "records");
    if (items.kind != json::Kind::Array) {
        throw std::invalid_argument("rule record json: records must be an array");
    }
    std::vector<RuleRecord> records;
    for (const json::Node& item : items.values) {
        records.push_back(record_from_json(item));
    }
    return records;
}

/*
{
  "責務": "save_rule_records: 規則記録をファイルへ atomic に保存する",
  "処理": "同じ場所の一時ファイルへ書き、フラッシュ後に rename で置き換える。途中で失敗した時は既存のファイルを壊さない",
  "引数": { "path": "保存先のパス", "records": "規則記録の列" },
  "副作用": "ファイルを作成・置換する。一時ファイルは失敗時に削除する",
  "エラー": "書込みや rename に失敗した時は std::runtime_error"
}
*/
void save_rule_records(const std::string& path, const std::vector<RuleRecord>& records) {
    const std::string temporary = path + ".tmp";
    const std::string document = rule_records_to_json(records) + "\n";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("rule records: cannot open temporary file");
        }
        out << document;
        out.flush();
        if (!out) {
            out.close();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw std::runtime_error("rule records: write failed");
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw std::runtime_error("rule records: rename failed");
    }
}

/*
{
  "責務": "load_rule_records: 保存された規則記録のファイルを読む",
  "引数": { "path": "ファイルのパス" },
  "戻り値": "規則記録の列",
  "エラー": "読めない時は std::runtime_error。内容が不正な時は rule_records_from_json と同じ std::invalid_argument"
}
*/
std::vector<RuleRecord> load_rule_records(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("rule records: cannot open file");
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return rule_records_from_json(buffer.str());
}

} // namespace kadoka::shogi::kotodama
