#include "kadoka/fuzzy/firing_log.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace fz = kadoka::fuzzy;

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [test_fallback_names: fallback理由の固定名が列挙値ごとに一致することを検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 全列挙値の名前を比べる]
// }
void test_fallback_names() {
    expect(fz::fallback_name(fz::FallbackReason::None) == "None", "None name");
    expect(fz::fallback_name(fz::FallbackReason::NoRuleFired) == "NoRuleFired", "NoRuleFired name");
    expect(fz::fallback_name(fz::FallbackReason::ZeroArea) == "ZeroArea", "ZeroArea name");
    expect(fz::fallback_name(fz::FallbackReason::InvalidRule) == "InvalidRule", "InvalidRule name");
    expect(fz::fallback_name(fz::FallbackReason::InvalidInput) == "InvalidInput", "InvalidInput name");
}

// {
//   責務: [test_fired_rules_keep_order: 発火した規則だけを trace の順序どおりに取り出すことを検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: Fired, NotFired, MissingInput, Fired を含む trace を作る] [2: Fired の2件が順序どおりか調べる]
// }
void test_fired_rules_keep_order() {
    fz::InferenceResult result;
    result.trace = {
        fz::RuleTrace{"a", fz::RuleStatus::Fired, 0.25},
        fz::RuleTrace{"b", fz::RuleStatus::NotFired, 0.0},
        fz::RuleTrace{"c", fz::RuleStatus::MissingInput, 0.0},
        fz::RuleTrace{"d", fz::RuleStatus::Fired, 0.5},
    };
    const auto fired = fz::fired_rules(result);
    expect(fired.size() == 2, "exactly two rules must be fired");
    expect(fired[0].id == "a" && fired[1].id == "d", "fired rules must keep trace order");
}

// {
//   責務: [test_firing_log_format: 発火ログの1行整形が決定的で、欠損と非発火を区別して書くことを検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 発火1件・欠損1件・非発火1件の結果を作る] [2: 期待する1行と完全一致させる]
// }
void test_firing_log_format() {
    fz::InferenceResult result;
    result.value = 5.0;
    result.reason = fz::FallbackReason::None;
    result.trace = {
        fz::RuleTrace{"r1", fz::RuleStatus::Fired, 0.5},
        fz::RuleTrace{"r2", fz::RuleStatus::MissingInput, 0.0},
        fz::RuleTrace{"r3", fz::RuleStatus::NotFired, 0.0},
    };
    const std::string expected = "{\"value\":5,\"fallback\":\"None\",\"fired\":[{\"id\":\"r1\",\"degree\":0.5}],"
                                 "\"missing_input\":[\"r2\"],\"not_fired\":[\"r3\"]}";
    expect(fz::format_firing_log(result) == expected, "firing log must match the fixed format");
}

// {
//   責務: [test_firing_log_fallback_and_empty: fallback理由の記録と、空traceでも有効なログになることを検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 空traceで NoRuleFired を整形する] [2: fallback名と空配列を確認する] [3: IDの特殊文字がエスケープされることを確認する]
// }
void test_firing_log_fallback_and_empty() {
    fz::InferenceResult empty;
    empty.value = -7.0;
    empty.reason = fz::FallbackReason::NoRuleFired;
    const std::string expected =
        "{\"value\":-7,\"fallback\":\"NoRuleFired\",\"fired\":[],\"missing_input\":[],\"not_fired\":[]}";
    expect(fz::format_firing_log(empty) == expected, "empty trace must give a valid log with fallback");

    fz::InferenceResult escaped;
    escaped.trace = {fz::RuleTrace{"q\"\\\n", fz::RuleStatus::NotFired, 0.0}};
    expect(fz::format_firing_log(escaped).find("\"q\\\"\\\\\\u000a\"") != std::string::npos,
           "rule id must be escaped as a JSON string");
}

} // namespace

int main() {
    try {
        test_fallback_names();
        test_fired_rules_keep_order();
        test_firing_log_format();
        test_firing_log_fallback_and_empty();
    } catch (const std::exception& error) {
        std::cerr << "fuzzy_firing_log_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fuzzy_firing_log_test passed\n";
    return 0;
}
