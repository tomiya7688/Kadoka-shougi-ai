#include "kadoka/search_log/search_log_export.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <locale>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::search_log {

namespace {

/*
{
  "責務": "is_known_source: 由来の出所が定められた名前のいずれかか調べる",
  "処理": ["self・league・external・human・imported_model と比べる"],
  "引数": { "source": "調べる出所の名前" },
  "戻り値": { "known": "定められた名前なら真" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_known_source(std::string_view source) {
    return source == "self" || source == "league" || source == "external" || source == "human" ||
           source == "imported_model";
}

/*
{
  "責務": "is_valid_utf8: 文字列が正しい UTF-8 か調べる（過剰な長さ・サロゲート・U+10FFFF超えを拒否する）",
  "処理": ["先頭バイトから続くバイト数を決め、続きのバイトと値の範囲を確かめる"],
  "引数": { "text": "調べる文字列" },
  "戻り値": { "valid": "正しい UTF-8 なら真" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_valid_utf8(std::string_view text) {
    std::size_t index = 0;
    while (index < text.size()) {
        const auto lead = static_cast<unsigned char>(text[index]);
        // 先頭バイトから、続くバイト数・最小値・初期の符号位置を決める
        std::size_t length = 0;
        std::uint32_t code = 0;
        std::uint32_t minimum = 0;
        if (lead < 0x80) {
            index += 1;
            continue;
        } else if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
            code = lead & 0x1F;
            minimum = 0x80;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            code = lead & 0x0F;
            minimum = 0x800;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            code = lead & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (index + length > text.size()) {
            return false;
        }
        // 続きのバイトは 10xxxxxx の形でなければならない
        for (std::size_t offset = 1; offset < length; ++offset) {
            const auto next = static_cast<unsigned char>(text[index + offset]);
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            code = (code << 6) | (next & 0x3F);
        }
        if (code < minimum || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
            return false;
        }
        index += length;
    }
    return true;
}

/*
{
  "責務": "check_text: 必須の文字列が空でなく、正しい UTF-8 で制御文字を含まないことを確認する",
  "処理": ["空でないことを確認する", "UTF-8 として正しいことを確認する", "U+0000〜U+001F の制御文字を含まないことを確認する"],
  "引数": { "field": "項目名（エラー文に入れる）", "text": "確認する文字列" },
  "戻り値": { "なし": "問題が無ければ何も返さない" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "空・不正な UTF-8・制御文字のいずれかの場合" }
}
*/
void check_text(std::string_view field, std::string_view text) {
    if (text.empty()) {
        throw std::invalid_argument(std::string(field) + " は空であってはなりません");
    }
    if (!is_valid_utf8(text)) {
        throw std::invalid_argument(std::string(field) + " は正しい UTF-8 である必要があります");
    }
    for (const char ch : text) {
        if (static_cast<unsigned char>(ch) < 0x20) {
            throw std::invalid_argument(std::string(field) + " に制御文字を含めてはなりません");
        }
    }
}

/*
{
  "責務": "is_in_range: 文字が両端を含む範囲に入るか調べる",
  "処理": ["下限以上・上限以下かを比べる"],
  "引数": { "ch": "調べる文字", "low": "下限", "high": "上限" },
  "戻り値": { "match": "範囲内なら真" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_in_range(char ch, char low, char high) {
    return ch >= low && ch <= high;
}

/*
{
  "責務": "is_usi_move: 着手が USI 形式（通常・成り・駒打ち）か調べる",
  "処理": [
    "駒打ちは 駒種の大文字・'*'・筋1-9・段a-i の4文字とする",
    "通常は 筋1-9・段a-i・筋1-9・段a-i の4文字に、成りを表す '+' を任意で付けた形とする"
  ],
  "引数": { "move": "調べる着手の文字列" },
  "戻り値": { "valid": "USI 形式なら真" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_usi_move(std::string_view move) {
    if (move.size() == 4 && std::string_view("PLNSGBRK").find(move[0]) != std::string_view::npos && move[1] == '*') {
        return is_in_range(move[2], '1', '9') && is_in_range(move[3], 'a', 'i');
    }
    const bool base = move.size() >= 4 && is_in_range(move[0], '1', '9') && is_in_range(move[1], 'a', 'i') &&
                      is_in_range(move[2], '1', '9') && is_in_range(move[3], 'a', 'i');
    if (!base) {
        return false;
    }
    return move.size() == 4 || (move.size() == 5 && move[4] == '+');
}

/*
{
  "責務": "check_unit_value: 値が有限で、指定した範囲内にあることを確認する",
  "処理": ["有限かを確認する", "下限以上・上限以下かを確認する"],
  "引数": { "field": "項目名（エラー文に入れる）", "value": "確認する値", "low": "下限", "high": "上限" },
  "戻り値": { "なし": "問題が無ければ何も返さない" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "有限でない、または範囲外の場合" }
}
*/
void check_unit_value(std::string_view field, double value, double low, double high) {
    if (!std::isfinite(value) || value < low || value > high) {
        throw std::invalid_argument(std::string(field) + " は有限で、" + std::to_string(low) + " 以上 " +
                                    std::to_string(high) + " 以下である必要があります");
    }
}

/*
{
  "責務": "append_json_string: 文字列を JSON の文字列リテラルとして追記する",
  "処理": ["ダブルクォートとバックスラッシュを、制御文字は \\u00XX の形でエスケープする", "他の文字はそのまま書く"],
  "引数": { "out": "追記先", "text": "書く文字列" },
  "戻り値": { "なし": "返り値は無い" },
  "副作用": "out の末尾に文字列を追記する",
  "エラー": "なし"
}
*/
void append_json_string(std::string& out, std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    out += '"';
    for (const char ch : text) {
        const auto code = static_cast<unsigned char>(ch);
        if (ch == '"') {
            out += "\\\"";
        } else if (ch == '\\') {
            out += "\\\\";
        } else if (code < 0x20) {
            out += "\\u00";
            out += kHex[code >> 4];
            out += kHex[code & 0x0F];
        } else {
            out += ch;
        }
    }
    out += '"';
}

/*
{
  "責務": "format_double: 実数を往復できる最短の桁数で、ロケール非依存の文字列にする",
  "処理": ["有効桁数15・16・17の順に試し、読み戻して同じ値になった最初の表記を使う"],
  "引数": { "value": "書式化する有限の実数" },
  "戻り値": { "text": "JSON の数値として使える文字列" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["呼び出し前に有限であることを確認しておく"]
}
*/
std::string format_double(double value) {
    std::string text;
    for (int precision = 15; precision <= 17; ++precision) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out.precision(precision);
        out << value;
        text = out.str();
        std::istringstream back(text);
        back.imbue(std::locale::classic());
        double parsed = 0.0;
        back >> parsed;
        if (parsed == value) {
            break;
        }
    }
    return text;
}

} // namespace

std::string_view search_result_name(SearchResult result) {
    switch (result) {
    case SearchResult::win:
        return "win";
    case SearchResult::loss:
        return "loss";
    case SearchResult::draw:
        return "draw";
    case SearchResult::unknown:
        return "unknown";
    }
    throw std::invalid_argument("未定義の探索結果です");
}

void validate_search_log_record(const SearchLogRecord& record) {
    // 定義外の結果は名前に変換できないため、ここで拒否する
    static_cast<void>(search_result_name(record.result));
    check_text("position.position_identity", record.position.position_identity);
    check_text("position.sfen", record.position.sfen);
    check_text("algorithm.name", record.algorithm.name);
    check_text("algorithm.version", record.algorithm.version);
    check_text("provenance.run_id", record.provenance.run_id);
    if (!is_known_source(record.provenance.source)) {
        throw std::invalid_argument(
            "provenance.source は self・league・external・human・imported_model のいずれかです");
    }
    check_unit_value("post_search_value", record.post_search_value, -1.0, 1.0);
    if (record.candidates.empty()) {
        throw std::invalid_argument("candidates は1件以上必要です");
    }
    std::vector<std::string_view> moves;
    moves.reserve(record.candidates.size());
    for (const auto& candidate : record.candidates) {
        if (!is_usi_move(candidate.move_usi)) {
            throw std::invalid_argument("candidates.move_usi は USI 形式である必要があります");
        }
        if (std::find(moves.begin(), moves.end(), candidate.move_usi) != moves.end()) {
            throw std::invalid_argument("candidates に同じ着手が重複しています");
        }
        moves.push_back(candidate.move_usi);
        if (candidate.prior) {
            check_unit_value("candidates.prior", *candidate.prior, 0.0, 1.0);
        }
        check_unit_value("candidates.post_search_value", candidate.post_search_value, -1.0, 1.0);
    }
}

std::string to_teacher_json_line(const SearchLogRecord& record) {
    validate_search_log_record(record);

    // 訪問回数の多い順、同数なら着手の文字列順に並べる（入力順に依存しない出力のため）
    std::vector<const SearchLogCandidate*> ordered;
    ordered.reserve(record.candidates.size());
    for (const auto& candidate : record.candidates) {
        ordered.push_back(&candidate);
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const SearchLogCandidate* left, const SearchLogCandidate* right) {
                         if (left->visits != right->visits) {
                             return left->visits > right->visits;
                         }
                         return left->move_usi < right->move_usi;
                     });

    std::string line;
    line += "{\"schema\":";
    append_json_string(line, kSearchLogTeacherSchema);
    line += ",\"position\":{\"position_identity\":";
    append_json_string(line, record.position.position_identity);
    line += ",\"sfen\":";
    append_json_string(line, record.position.sfen);
    line += "},\"depth\":" + std::to_string(record.depth);
    line += ",\"result\":";
    append_json_string(line, search_result_name(record.result));
    line += ",\"post_search_value\":" + format_double(record.post_search_value);
    line += ",\"candidates\":[";
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        const SearchLogCandidate& candidate = *ordered[index];
        if (index > 0) {
            line += ',';
        }
        line += "{\"move_usi\":";
        append_json_string(line, candidate.move_usi);
        line += ",\"visits\":" + std::to_string(candidate.visits);
        // 事前確率が無い場合は 0 と区別できるように null と書く
        line += ",\"prior\":";
        line += candidate.prior ? format_double(*candidate.prior) : std::string("null");
        line += ",\"post_search_value\":" + format_double(candidate.post_search_value);
        line += '}';
    }
    line += "],\"algorithm\":{\"name\":";
    append_json_string(line, record.algorithm.name);
    line += ",\"version\":";
    append_json_string(line, record.algorithm.version);
    line += "},\"provenance\":{\"source\":";
    append_json_string(line, record.provenance.source);
    line += ",\"run_id\":";
    append_json_string(line, record.provenance.run_id);
    line += "}}";
    return line;
}

void write_teacher_jsonl(std::ostream& output, const std::vector<SearchLogRecord>& records) {
    // 先に全件を変換し、途中で失敗して不完全な出力を残さないようにする
    std::vector<std::string> lines;
    lines.reserve(records.size());
    for (const auto& record : records) {
        lines.push_back(to_teacher_json_line(record));
    }
    for (const auto& line : lines) {
        output << line << '\n';
    }
    // 保存の失敗を黙って見逃さないように、フラッシュしてから状態を確かめる
    output.flush();
    if (!output) {
        throw std::runtime_error("教師候補の書き込みに失敗しました");
    }
}

} // namespace kadoka::shogi::search_log
