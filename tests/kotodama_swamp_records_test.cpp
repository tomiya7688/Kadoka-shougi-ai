#undef NDEBUG
#include "kadoka/kotodama_swamp/rule_records.hpp"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::kotodama;

namespace {

/*
{ "責務": "expect_throws_invalid: 処理が std::invalid_argument を投げることを確かめる", "引数": { "action": "試す処理" } }
*/
template <typename Action> void expect_throws_invalid(Action&& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{
  "責務": "make_record: 試験用の規則記録を作る(特殊な文字を含む説明文を持つ)",
  "引数": { "id": "規則ID" },
  "戻り値": "規則記録"
}
*/
RuleRecord make_record(const std::string& id) {
    const RuleBundle bundle =
        parse_rules("rule " + id + " prio=7 truth=exact : supports(M) :- a(M), not b(M) unless c(M), d(M).", "v");
    RuleRecord record;
    record.rule = bundle.rules.front();
    record.meaning = rule_to_text(record.rule);
    record.scope = "合法手M1つ\t\"引用\"\n改行を含む";
    record.origin = "ilp";
    record.parents = {"P1", "P2"};
    record.support_examples = {"ex-1"};
    record.counterexamples = {};
    record.empirical_precision_percent = 83;
    record.logical_status = "unproven";
    record.adopted = true;
    record.decision_reason = "採用: 支持例が十分\\バックスラッシュ";
    record.version = 3;
    return record;
}

/*
{ "責務": "test_round_trip: 規則記録の JSON 往復で、規則と全フィールドが保たれることを確かめる" }
*/
void test_round_trip() {
    const std::vector<RuleRecord> records = {make_record("R1"), make_record("R2")};
    const std::string text = rule_records_to_json(records);
    const std::vector<RuleRecord> again = rule_records_from_json(text);
    assert(again.size() == 2);
    for (std::size_t i = 0; i < records.size(); ++i) {
        assert(rule_to_text(again[i].rule) == rule_to_text(records[i].rule));
        assert(again[i].rule.id == records[i].rule.id);
        assert(again[i].rule.priority == 7);
        assert(again[i].meaning == records[i].meaning);
        assert(again[i].scope == records[i].scope);
        assert(again[i].origin == "ilp");
        assert(again[i].parents == records[i].parents);
        assert(again[i].support_examples == records[i].support_examples);
        assert(again[i].counterexamples.empty());
        assert(again[i].empirical_precision_percent == 83);
        assert(again[i].logical_status == "unproven");
        assert(again[i].adopted);
        assert(again[i].decision_reason == records[i].decision_reason);
        assert(again[i].version == 3);
    }
    assert(rule_records_to_json(again) == text);
    assert(rule_records_from_json(rule_records_to_json({})).empty());
}

/*
{ "責務": "test_save_and_load: 保存したファイルを読み戻し、一時ファイルが残らないことを確かめる" }
*/
void test_save_and_load() {
    const std::filesystem::path path = std::filesystem::current_path() / "kotodama_rule_records_test.json";
    const std::vector<RuleRecord> records = {make_record("S1")};
    save_rule_records(path.string(), records);
    save_rule_records(path.string(), records);
    const std::vector<RuleRecord> loaded = load_rule_records(path.string());
    assert(loaded.size() == 1);
    assert(rule_to_text(loaded.front().rule) == rule_to_text(records.front().rule));
    assert(!std::filesystem::exists(path.string() + ".tmp"));
    std::filesystem::remove(path);
}

/*
{ "責務": "test_invalid_input: 不正な文書と読めないファイルを拒否することを確かめる" }
*/
void test_invalid_input() {
    expect_throws_invalid([] { (void)rule_records_from_json("{\"format\":\"other\",\"records\":[]}"); });
    expect_throws_invalid([] { (void)rule_records_from_json("{\"format\":\"kotodama-rule-records-v1\"}"); });
    expect_throws_invalid([] { (void)rule_records_from_json("not json"); });
    expect_throws_invalid([] {
        std::string text = rule_records_to_json({make_record("T1")});
        const std::string key = "\"rule\":\"";
        text.insert(text.find(key) + key.size(), "rule T9 prio=1 truth=exact : supports(M) :- a(M). ");
        (void)rule_records_from_json(text);
    });
    bool thrown = false;
    try {
        (void)load_rule_records((std::filesystem::current_path() / "no_such_rule_records.json").string());
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    assert(thrown);
}

} // namespace

/*
{ "責務": "main: 規則記録の永続化（JSON 往復・atomic 保存・不正入力の拒否）を検証する（Issue #445）" }
*/
int main() {
    test_round_trip();
    test_save_and_load();
    test_invalid_input();
    std::cout << "kotodama_swamp_records_test ok\n";
    return 0;
}
