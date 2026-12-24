#include "kadoka/prince_check_avoidance/prince_telemetry.hpp"

#include <cstddef>
#include <iomanip>
#include <sstream>

namespace kadoka::prince_check {

namespace {

/* { "責務": { "json_escape": "JSON 文字列の中に入れられるように引用符・円記号・制御文字をエスケープする" }, "処理": [ "引用符と円記号の前に円記号を付ける", "改行・タブ・その他の制御文字は \\uXXXX 形式にする" ], "引数": { "text": "エスケープする文字列" }, "戻り値": { "escaped": "エスケープ後の文字列（両端の引用符は含まない）" }, "副作用": {}, "エラー": {} } */
std::string json_escape(const std::string& text) {
    std::string escaped;
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            escaped += '\\';
            escaped += ch;
        } else if (byte < 0x20) {
            std::ostringstream hex;
            hex << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(byte);
            escaped += hex.str();
        } else {
            escaped += ch;
        }
    }
    return escaped;
}

/* { "責務": { "kind_name": "王手イベントの分類を JSON の名前にする" }, "処理": [ "Direct・Drop・Promotion を direct・drop・promotion にする" ], "引数": { "kind": "分類" }, "戻り値": { "name": "分類の名前" }, "副作用": {}, "エラー": {} } */
std::string kind_name(const CheckKind kind) {
    switch (kind) {
    case CheckKind::Direct:
        return "direct";
    case CheckKind::Drop:
        return "drop";
    case CheckKind::Promotion:
        return "promotion";
    }
    return "direct";
}

/* { "責務": { "format_double": "確率や値を固定の小数桁で文字列にする（出力を決定的にする）" }, "処理": [ "小数点以下6桁の固定表記にする" ], "引数": { "value": "変換する値" }, "戻り値": { "text": "固定表記の文字列" }, "副作用": {}, "エラー": {} } */
std::string format_double(const double value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(6) << value;
    return out.str();
}

} // namespace

/* { "責務": { "telemetry_to_json_line": "診断記録を1行の JSON 文字列（改行なし）にする" }, "処理": [ "schema・局面・手・基準評価・CheckAversion を書く", "王手経路の分類ごとの数と、着地点ごとの非零の数を書く", "P(Check≤1)・P(Check≤3)・経路数・抑止数を書く" ], "引数": { "record": "診断記録" }, "戻り値": { "line": "1行の JSON 文字列" }, "副作用": {}, "エラー": {} } */
std::string telemetry_to_json_line(const PrinceTelemetryRecord& record) {
    std::size_t direct = 0;
    std::size_t drop = 0;
    std::size_t promotion = 0;
    std::ostringstream routes;
    bool first_route = true;
    for (const CheckRoute& route : record.routes_after) {
        switch (route.kind) {
        case CheckKind::Direct:
            ++direct;
            break;
        case CheckKind::Drop:
            ++drop;
            break;
        case CheckKind::Promotion:
            ++promotion;
            break;
        }
        if (!first_route)
            routes << ',';
        first_route = false;
        routes << "{\"usi\":\"" << json_escape(route.usi) << "\",\"kind\":\"" << kind_name(route.kind) << "\"}";
    }

    std::ostringstream map;
    bool first_square = true;
    for (std::size_t index = 0; index < record.profile.map.counts.size(); ++index) {
        const std::uint16_t count = record.profile.map.counts[index];
        if (count == 0)
            continue;
        const shogi::Square square{static_cast<std::uint8_t>(index % 9 + 1), static_cast<std::uint8_t>(index / 9 + 1)};
        if (!first_square)
            map << ',';
        first_square = false;
        map << "{\"square\":\"" << square_to_usi(square) << "\",\"count\":" << count << '}';
    }

    std::ostringstream line;
    line << "{\"schema\":\"" << kPrinceTelemetrySchema << "\""
         << ",\"sfen\":\"" << json_escape(record.sfen) << "\""
         << ",\"move_usi\":\"" << json_escape(record.move_usi) << "\""
         << ",\"base_cp\":" << record.base_cp << ",\"check_aversion\":" << format_double(record.check_aversion)
         << ",\"route_count_after\":" << record.profile.route_count_after
         << ",\"route_count_before\":" << record.profile.route_count_before
         << ",\"route_suppression\":" << record.profile.route_suppression
         << ",\"legal_replies_after\":" << record.profile.legal_replies_after
         << ",\"p_check_within1\":" << format_double(record.profile.within1)
         << ",\"p_check_within3\":" << format_double(record.profile.within3) << ",\"kinds\":{\"direct\":" << direct
         << ",\"drop\":" << drop << ",\"promotion\":" << promotion << '}' << ",\"routes\":[" << routes.str() << ']'
         << ",\"checkability\":[" << map.str() << "]}";
    return line.str();
}

} // namespace kadoka::prince_check
