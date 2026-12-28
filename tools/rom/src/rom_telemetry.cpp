#include "kadoka/rom/rom_telemetry.hpp"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace kadoka::rom {
namespace {

/*
{
  "責務": { "json_string": "文字列を JSON の文字列リテラル（ダブルクォートで囲んだもの）にする" },
  "処理": [
    "ダブルクォートと円記号を前に \\ を付けて escape する",
    "制御文字は \\u00XX の形にする",
    "囲みの引用符を付けて返す"
  ],
  "引数": { "text": "escape する文字列" },
  "戻り値": { "literal": "JSON の文字列リテラル" },
  "副作用": {},
  "エラー": {}
}
*/
std::string json_string(const std::string& text) {
    std::string literal = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            literal += "\\\"";
            break;
        case '\\':
            literal += "\\\\";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                std::ostringstream escaped;
                escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                literal += escaped.str();
            } else {
                literal += c;
            }
            break;
        }
    }
    literal += '"';
    return literal;
}

/*
{
  "責務": { "json_number": "有限の数値を JSON の数値の文字列にする" },
  "処理": ["有限であることを確かめ、十分な桁数で文字列にする"],
  "引数": { "value": "文字列にする数値" },
  "戻り値": { "text": "JSON の数値の文字列" },
  "副作用": {},
  "エラー": { "invalid_argument": "値が有限でない" }
}
*/
std::string json_number(const double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("rom telemetry: numbers must be finite");
    std::ostringstream text;
    text << std::setprecision(10) << value;
    return text.str();
}

} // namespace

/*
{
  "責務": { "telemetry_to_json_line": "判断記録を1行の JSON 文字列（改行なし）にする" },
  "処理": [
    "schema・局面・指し手・基準評価・ROM スコアを並べる",
    "特徴量を名前付きの JSON オブジェクトにする",
    "文字列を JSON の規則どおりに escape する"
  ],
  "引数": { "record": "保存する判断記録" },
  "戻り値": { "line": "1行の JSON 文字列" },
  "副作用": {},
  "エラー": { "invalid_argument": "ROM スコアまたは特徴量の数値が有限でない" }
}
*/
std::string telemetry_to_json_line(const RomTelemetryRecord& record) {
    const RomFeatures& f = record.features;
    std::ostringstream line;
    line << "{\"schema\":" << json_string(kRomTelemetrySchema) << ",\"sfen\":" << json_string(record.sfen)
         << ",\"move\":" << json_string(record.move_usi) << ",\"base_cp\":" << record.base_cp
         << ",\"rom_score\":" << json_number(record.rom_score) << ",\"mode\":" << json_string(threat_mode_name(f.mode))
         << ",\"features\":{"
         << "\"contact_before\":" << f.contact_before << ",\"contact_after\":" << f.contact_after
         << ",\"disengagement\":" << f.disengagement << ",\"mutual_after\":" << f.mutual_after
         << ",\"retaliation_count\":" << f.retaliation_count << ",\"exposed_value\":" << f.exposed_value
         << ",\"safe_escape_count\":" << f.safe_escape_count << ",\"escape_depth\":" << f.escape_depth
         << ",\"escape_branching\":" << f.escape_branching << ",\"enemy_reply_count\":" << f.enemy_reply_count
         << ",\"pressure_replies\":" << f.pressure_replies << ",\"cornering_replies\":" << f.cornering_replies
         << ",\"captured_value\":" << f.captured_value << ",\"safe_hit\":" << (f.safe_hit ? "true" : "false")
         << ",\"counter_threat_value\":" << f.counter_threat_value
         << ",\"mate_threat\":" << (f.mate_threat ? "true" : "false")
         << ",\"one_sided_gain\":" << json_number(f.one_sided_gain)
         << ",\"slugfest_risk\":" << json_number(f.slugfest_risk)
         << ",\"escape_quality\":" << json_number(f.escape_quality)
         << ",\"pursuit_cost\":" << json_number(f.pursuit_cost) << ",\"dead_end_risk\":" << json_number(f.dead_end_risk)
         << "}}";
    return line.str();
}

/*
{
  "責務": { "append_telemetry_line": "判断記録を1行としてファイルの末尾に追記する" },
  "処理": [
    "判断記録を1行の JSON にする",
    "追記モードでファイルを開き、行と改行を書く"
  ],
  "引数": {
    "path": "追記先のファイルのパス",
    "record": "保存する判断記録"
  },
  "戻り値": {},
  "副作用": { "path": "ファイルの末尾に1行追記する（無ければ作る）" },
  "エラー": {
    "invalid_argument": "ROM スコアまたは特徴量の数値が有限でない",
    "runtime_error": "ファイルを開けない、または書けない"
  }
}
*/
void append_telemetry_line(const std::string& path, const RomTelemetryRecord& record) {
    // 先に1行を作り、書き込みに失敗しても不完全な行を残さないようにする
    const std::string line = telemetry_to_json_line(record);
    std::ofstream out(path, std::ios::app);
    if (!out)
        throw std::runtime_error("rom telemetry: cannot open " + path);
    out << line << '\n';
    out.flush();
    if (!out)
        throw std::runtime_error("rom telemetry: cannot write " + path);
}

} // namespace kadoka::rom
