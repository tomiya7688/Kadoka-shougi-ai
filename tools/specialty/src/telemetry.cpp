#include "kadoka/specialty/telemetry.hpp"

#include <cstdio>
#include <stdexcept>

namespace kadoka::specialty {
namespace {

// 保存形式のバージョン（スキーマを変えたら上げる）
constexpr int kTelemetrySchemaVersion = 1;

// {
//   責務: [format_double: 有限の倍精度を、JSONの数値として読める表記にする],
//   処理: [1: 有効桁17の %.17g で書式化する],
//   引数: [value: 有限の値],
//   戻り値: [text: 数値の文字列],
//   副作用: [なし],
//   エラー: [なし（呼び出し側が有限性を保証する）]
// }
std::string format_double(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

} // namespace

// {
//   責務: [json_quote: 文字列をJSONの文字列リテラルにエスケープする],
//   処理: [1: 引用符と反斜線を前に反斜線を付ける] [2: 改行などの制御文字を escape する] [3: 他の制御文字は \u00XX にする],
//   引数: [text: エスケープする文字列],
//   戻り値: [literal: 前後に引用符を付けた文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_quote(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text) {
        const auto code = static_cast<unsigned char>(ch);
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
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        default:
            if (code < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(code));
                out += buffer;
            } else {
                out.push_back(ch);
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

// {
//   責務: [telemetry_json_line: 記録を schema_version 1 の1行JSONにする],
//   処理: [1: 評価結果の範囲と項目名の重複を検査する] [2: 必須キーを固定順に並べる] [3: metrics を項目名のオブジェクトにする] [4: 文字列をエスケープする],
//   引数: [record: 保存する記録],
//   戻り値: [line: 1行のJSON文字列（末尾の改行なし）],
//   副作用: [なし],
//   エラー: [範囲外の値・項目名の重複は invalid_argument]
// }
std::string telemetry_json_line(const TelemetryRecord& record) {
    // 保存する値も決定に使った値と同じ検査を通す
    validate_objective_result(ObjectiveResult{record.specialty_score, record.confidence, record.metrics});
    // JSONのオブジェクトはキーの重複を許さないため、重複は保存前に拒否する
    for (std::size_t index = 0; index < record.metrics.size(); ++index)
        for (std::size_t other = index + 1; other < record.metrics.size(); ++other)
            if (record.metrics[index].key == record.metrics[other].key)
                throw std::invalid_argument("telemetry metric keys must be unique");

    std::string line = "{";
    line += "\"schema_version\":" + std::to_string(kTelemetrySchemaVersion);
    line += ",\"game_id\":" + json_quote(record.game_id);
    line += ",\"ply\":" + std::to_string(record.ply);
    line += ",\"participant_id\":" + json_quote(record.participant_id);
    line += ",\"objective_id\":" + json_quote(record.objective_id);
    line += ",\"candidate\":" + json_quote(record.candidate);
    line += ",\"specialty_score\":" + format_double(record.specialty_score);
    line += ",\"confidence\":" + format_double(record.confidence);
    line += ",\"metrics\":{";
    for (std::size_t index = 0; index < record.metrics.size(); ++index) {
        if (index > 0)
            line += ",";
        line += json_quote(record.metrics[index].key) + ":" + format_double(record.metrics[index].value);
    }
    line += "}";
    line += ",\"selected\":";
    line += record.selected ? "true" : "false";
    line += "}";
    return line;
}

} // namespace kadoka::specialty
