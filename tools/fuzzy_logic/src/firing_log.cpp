#include "kadoka/fuzzy/firing_log.hpp"

#include <cstddef>
#include <sstream>
#include <string>
#include <vector>

namespace kadoka::fuzzy {

namespace {

// {
//   責務: [quote: 規則IDなどの文字列をJSONの文字列リテラルとして引用符で囲み、特殊文字をエスケープする],
//   引数: [text: 引用する文字列],
//   戻り値: [エスケープ済みの引用符付き文字列],
//   処理: [1: 引用符と円記号の前に円記号を付ける] [2: 制御文字を \u00XX 形式にする]
// }
std::string quote(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            static const char* hex = "0123456789abcdef";
            const auto code = static_cast<unsigned char>(c);
            out += "\\u00";
            out += hex[code >> 4];
            out += hex[code & 0x0f];
        } else {
            out += c;
        }
    }
    out += '"';
    return out;
}

// {
//   責務: [number: 浮動小数を決定的な表記（有効桁12）の文字列にする],
//   引数: [value: 変換する値],
//   戻り値: [数値の文字列],
//   処理: [1: 有効桁12の ostringstream で書式化する],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string number(double value) {
    std::ostringstream os;
    os.precision(12);
    os << value;
    return os.str();
}

// {
//   責務: [append_id_list: 規則IDの配列を、指定した状態の規則だけ JSON 配列として追記する],
//   引数: [out: 追記先] [trace: 規則trace] [status: 対象の状態],
//   戻り値: [なし],
//   処理: [1: 配列を開く] [2: 対象状態の規則IDを順に書く] [3: 配列を閉じる],
//   副作用: [out を変更する],
//   エラー: [なし]
// }
void append_id_list(std::string& out, const std::vector<RuleTrace>& trace, RuleStatus status) {
    out += '[';
    bool first = true;
    for (const auto& rule : trace) {
        if (rule.status != status) {
            continue;
        }
        if (!first) {
            out += ',';
        }
        out += quote(rule.id);
        first = false;
    }
    out += ']';
}

} // namespace

std::string fallback_name(FallbackReason reason) {
    switch (reason) {
    case FallbackReason::None:
        return "None";
    case FallbackReason::NoRuleFired:
        return "NoRuleFired";
    case FallbackReason::ZeroArea:
        return "ZeroArea";
    case FallbackReason::InvalidRule:
        return "InvalidRule";
    case FallbackReason::InvalidInput:
        return "InvalidInput";
    }
    return "Unknown";
}

std::vector<RuleTrace> fired_rules(const InferenceResult& result) {
    std::vector<RuleTrace> fired;
    for (const auto& rule : result.trace) {
        if (rule.status == RuleStatus::Fired) {
            fired.push_back(rule);
        }
    }
    return fired;
}

std::string format_firing_log(const InferenceResult& result) {
    std::string out = "{\"value\":" + number(result.value);
    out += ",\"fallback\":" + quote(fallback_name(result.reason));

    out += ",\"fired\":[";
    bool first = true;
    for (const auto& rule : fired_rules(result)) {
        if (!first) {
            out += ',';
        }
        out += "{\"id\":" + quote(rule.id) + ",\"degree\":" + number(rule.degree) + "}";
        first = false;
    }
    out += ']';

    out += ",\"missing_input\":";
    append_id_list(out, result.trace, RuleStatus::MissingInput);
    out += ",\"not_fired\":";
    append_id_list(out, result.trace, RuleStatus::NotFired);
    out += '}';
    return out;
}

} // namespace kadoka::fuzzy
