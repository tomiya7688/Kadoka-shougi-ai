#include "kadoka/model_registry/model_hub_trust_store.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::model_registry {
namespace {

// 文字列・識別子の上限。値の意味ではなく、異常な入力を早く拒否するための安全側の上限。
constexpr std::size_t kMaxIdentifierBytes = 128;
constexpr std::size_t kMaxReasonBytes = 512;
constexpr std::size_t kMaxReferenceBytes = 256;
constexpr std::size_t kSha256HexLength = 64;
// 時刻の形（d は数字）。例: 2026-12-05T09:30:00Z
constexpr std::string_view kTimestampPattern = "dddd-dd-ddTdd:dd:ddZ";
constexpr int kMaxJsonDepth = 32;

// JSONの項目名。serialize と deserialize で共有する。
constexpr std::string_view kFieldSchema = "schema";
constexpr std::string_view kFieldVersion = "version";
constexpr std::string_view kFieldRecords = "records";
constexpr std::array<std::string_view, 3> kRootFields{kFieldSchema, kFieldVersion, kFieldRecords};
constexpr std::array<std::string_view, 8> kRecordFields{
    "package_id",    "package_version", "content_sha256", "trust_level",
    "publisher_ref", "signature_ref",   "reason",         "updated_at",
};

/*
{
  "責務": {
    "JsonValue": "解析したJSON値を型つきで保持する"
  },
  "フィールド": {
    "kind": "JSON値の種類",
    "text": "String の内容、または Number の生の字句",
    "keys": "Object のキー。items と同じ添字で対応する",
    "items": "Object の値、または Array の要素"
  }
}
*/
struct JsonValue {
    enum class Kind : std::uint8_t {
        Null,
        Boolean,
        Number,
        String,
        Object,
        Array,
    };

    Kind kind{Kind::Null};
    std::string text{};
    std::vector<std::string> keys{};
    std::vector<JsonValue> items{};
};

using JsonKind = JsonValue::Kind;

/*
{
  "責務": {
    "is_digit": "ASCIIの十進数字かを判定する"
  },
  "引数": {
    "c": "判定する文字"
  },
  "戻り値": {
    "digit": "0〜9 なら true"
  }
}
*/
bool is_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

/*
{
  "責務": {
    "valid_utf8": "UTF-8として正しい符号化かを検査する"
  },
  "引数": {
    "value": "検査するbyte列"
  },
  "戻り値": {
    "valid": "正しいUTF-8なら true（サロゲートと過長形式は拒否）"
  },
  "処理": [
    "先頭byteから続き数を決め、続きbyteと第2byteの範囲を確認する"
  ]
}
*/
bool valid_utf8(std::string_view value) {
    for (std::size_t offset = 0; offset < value.size();) {
        const auto lead = static_cast<unsigned char>(value[offset]);
        if (lead < 0x80U) {
            ++offset;
            continue;
        }
        std::size_t length = 0;
        if (lead >= 0xC2U && lead <= 0xDFU) {
            length = 2;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            length = 3;
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            length = 4;
        } else {
            return false;
        }
        if (offset + length > value.size())
            return false;
        for (std::size_t index = 1; index < length; ++index) {
            if ((static_cast<unsigned char>(value[offset + index]) & 0xC0U) != 0x80U)
                return false;
        }
        // 過長形式とサロゲートを第2byteの範囲で拒否する。
        const auto second = static_cast<unsigned char>(value[offset + 1]);
        if ((lead == 0xE0U && second < 0xA0U) || (lead == 0xEDU && second > 0x9FU) ||
            (lead == 0xF0U && second < 0x90U) || (lead == 0xF4U && second > 0x8FU))
            return false;
        offset += length;
    }
    return true;
}

/*
{
  "責務": {
    "is_blank": "空、または空白（半角スペース・タブ・改行）のみかを判定する"
  },
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "blank": "空白以外の文字がなければ true"
  }
}
*/
bool is_blank(std::string_view value) noexcept {
    return value.find_first_not_of(" \t\r\n\f\v") == std::string_view::npos;
}

/*
{
  "責務": {
    "has_invisible_format_char": "画面で見分けにくい双方向制御文字・ゼロ幅文字を含むかを判定する"
  },
  "引数": {
    "value": "正しいUTF-8と確認済みの文字列"
  },
  "戻り値": {
    "found": "U+200B〜U+200F・U+202A〜U+202E・U+2066〜U+2069・U+FEFF のいずれかを含めば true"
  },
  "処理": [
    "3byteの符号化だけを復号し、対象の符号位置の範囲と照合する"
  ]
}
*/
bool has_invisible_format_char(std::string_view value) noexcept {
    for (std::size_t offset = 0; offset + 2 < value.size(); ++offset) {
        const auto lead = static_cast<unsigned char>(value[offset]);
        // 対象の符号位置はすべて3byte（先頭が E2 か EF）で表される。
        if (lead != 0xE2U && lead != 0xEFU)
            continue;
        const auto second = static_cast<unsigned char>(value[offset + 1]);
        const auto third = static_cast<unsigned char>(value[offset + 2]);
        const std::uint32_t codepoint = (static_cast<std::uint32_t>(lead & 0x0FU) << 12U) |
                                        (static_cast<std::uint32_t>(second & 0x3FU) << 6U) |
                                        static_cast<std::uint32_t>(third & 0x3FU);
        // ZWNJ（U+200C）と ZWJ（U+200D）は正当な文字の結合に使われるため対象外にする
        const bool zero_width = codepoint == 0x200BU || (codepoint >= 0x200EU && codepoint <= 0x200FU);
        const bool bidi_embedding = codepoint >= 0x202AU && codepoint <= 0x202EU;
        const bool bidi_isolate = codepoint >= 0x2066U && codepoint <= 0x2069U;
        const bool byte_order_mark = codepoint == 0xFEFFU;
        if (zero_width || bidi_embedding || bidi_isolate || byte_order_mark)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "is_safe_text": "1行の人が読む文字列として安全かを検査する"
  },
  "引数": {
    "value": "検査する文字列",
    "max_bytes": "許すbyte数の上限"
  },
  "戻り値": {
    "safe": "上限以内、正しいUTF-8、制御文字なし、双方向制御・ゼロ幅文字なしなら true"
  },
  "処理": [
    "長さ、UTF-8、制御文字（0x00-0x1F と 0x7F）、不可視の書式文字の順に確認する"
  ]
}
*/
bool is_safe_text(std::string_view value, std::size_t max_bytes) {
    if (value.size() > max_bytes || !valid_utf8(value))
        return false;
    for (const char raw : value) {
        const auto c = static_cast<unsigned char>(raw);
        if (c < 0x20U || c == 0x7FU)
            return false;
    }
    return !has_invisible_format_char(value);
}

/*
{
  "責務": {
    "is_identifier": "パッケージIDと版の文字種・長さ・連続dotを検査する"
  },
  "引数": {
    "value": "検査する識別子"
  },
  "戻り値": {
    "valid": "英数字で始まり、英数字と . _ - のみで、連続dotがなければ true"
  },
  "処理": [
    "長さと連続dotを確認し、各文字を許可された文字種と照合する"
  ]
}
*/
bool is_identifier(std::string_view value) {
    if (value.empty() || value.size() > kMaxIdentifierBytes || value.find("..") != std::string_view::npos)
        return false;
    for (std::size_t index = 0; index < value.size(); ++index) {
        const char c = value[index];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (letter || is_digit(c))
            continue;
        // 先頭には記号を置かない。
        const bool separator = c == '.' || c == '_' || c == '-';
        if (!separator || index == 0)
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "is_sha256_hex": "内容のハッシュが小文字16進64桁かを判定する"
  },
  "引数": {
    "value": "検査する文字列"
  },
  "戻り値": {
    "valid": "長さ64で、0-9 と a-f のみなら true"
  }
}
*/
bool is_sha256_hex(std::string_view value) noexcept {
    if (value.size() != kSha256HexLength)
        return false;
    for (const char c : value) {
        const bool hex = is_digit(c) || (c >= 'a' && c <= 'f');
        if (!hex)
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "is_leap_year": "グレゴリオ暦のうるう年かを判定する"
  },
  "引数": {
    "year": "西暦"
  },
  "戻り値": {
    "leap": "うるう年なら true（4で割れて100で割れない年、または400で割れる年）"
  }
}
*/
bool is_leap_year(int year) noexcept {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

/*
{
  "責務": {
    "days_in_month": "年と月から、その月の日数（うるう年の2月を含む）を返す"
  },
  "引数": {
    "year": "西暦",
    "month": "月（1〜12。範囲外は呼び出し側で除外する）"
  },
  "戻り値": {
    "days": "その月の日数（28〜31）"
  }
}
*/
int days_in_month(int year, int month) noexcept {
    constexpr std::array<int, 12> kDays{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && is_leap_year(year))
        return 29;
    return kDays[static_cast<std::size_t>(month - 1)];
}

/*
{
  "責務": {
    "is_timestamp": "更新時刻がUTCの YYYY-MM-DDTHH:MM:SSZ 形式で、暦上も存在する時刻かを判定する"
  },
  "引数": {
    "value": "検査する時刻文字列"
  },
  "戻り値": {
    "valid": "形式と各項目の範囲が正しければ true"
  },
  "処理": [
    "固定の形と各項目の桁を照合し、月・日・時・分・秒の範囲を確認する"
  ]
}
*/
bool is_timestamp(std::string_view value) {
    if (value.size() != kTimestampPattern.size())
        return false;
    for (std::size_t index = 0; index < value.size(); ++index) {
        const char expected = kTimestampPattern[index];
        if (expected == 'd' ? !is_digit(value[index]) : value[index] != expected)
            return false;
    }
    const auto two = [&value](std::size_t index) { return (value[index] - '0') * 10 + (value[index + 1] - '0'); };
    const int year = two(0) * 100 + two(2);
    const int month = two(5);
    const int day = two(8);
    const int hour = two(11);
    const int minute = two(14);
    const int second = two(17);
    // 月は先に確認し、days_in_month の添字を範囲内に保つ。
    return month >= 1 && month <= 12 && day >= 1 && day <= days_in_month(year, month) && hour <= 23 && minute <= 59 &&
           second <= 59;
}

/*
{
  "責務": {
    "validate_key": "パッケージIDと版の組を検査する"
  },
  "引数": {
    "package_id": "パッケージID",
    "package_version": "パッケージの版",
    "path": "問題が起きた場所の表記"
  },
  "処理": [
    "IDを確認し、次に版を確認する"
  ],
  "エラー": {
    "invalid_package_id": "IDの文字種・長さ・連続dotが不正",
    "invalid_package_version": "版の文字種・長さ・連続dotが不正"
  }
}
*/
void validate_key(std::string_view package_id, std::string_view package_version, const std::string& path) {
    if (!is_identifier(package_id))
        throw TrustStoreError(TrustStoreErrorCode::invalid_package_id, path + ".package_id",
                              "パッケージIDの形式が不正です");
    if (!is_identifier(package_version))
        throw TrustStoreError(TrustStoreErrorCode::invalid_package_version, path + ".package_version",
                              "パッケージの版の形式が不正です");
}

/*
{
  "責務": {
    "validate_reason": "監査用の理由を、必須かつ1行の安全な文字列として検査する"
  },
  "引数": {
    "reason": "検査する理由",
    "path": "問題が起きた場所の表記"
  },
  "処理": [
    "空または空白のみを拒否し、次に文字の安全性を確認する"
  ],
  "エラー": {
    "missing_reason": "理由が空または空白のみ",
    "invalid_text": "長さ超過・制御文字・不正なUTF-8"
  }
}
*/
void validate_reason(std::string_view reason, const std::string& path) {
    if (is_blank(reason))
        throw TrustStoreError(TrustStoreErrorCode::missing_reason, path, "理由（監査用）は必須です");
    if (!is_safe_text(reason, kMaxReasonBytes))
        throw TrustStoreError(TrustStoreErrorCode::invalid_text, path,
                              "理由は1行の正しい文字列で、512バイト以内にしてください");
}

/*
{
  "責務": {
    "validate_timestamp": "更新時刻の形式を検査する"
  },
  "引数": {
    "updated_at": "検査する時刻",
    "path": "問題が起きた場所の表記"
  },
  "エラー": {
    "invalid_timestamp": "UTCの YYYY-MM-DDTHH:MM:SSZ 形式でない"
  }
}
*/
void validate_timestamp(std::string_view updated_at, const std::string& path) {
    if (!is_timestamp(updated_at))
        throw TrustStoreError(TrustStoreErrorCode::invalid_timestamp, path,
                              "更新時刻は UTC の YYYY-MM-DDTHH:MM:SSZ 形式で指定してください");
}

/*
{
  "責務": {
    "validate_reference": "発行元・署名の参照を検査する"
  },
  "引数": {
    "value": "検査する参照文字列（空は未指定）",
    "path": "問題が起きた場所の表記",
    "required": "この信頼状態で必須なら true",
    "missing_code": "必須なのに空だった場合のエラーコード"
  },
  "処理": [
    "空なら必須かどうかを見る",
    "空でなければ空白のみと文字の安全性を確認する"
  ],
  "エラー": {
    "missing_publisher_reference / missing_signature_reference": "必須の参照が空",
    "invalid_text": "空白のみ、長さ超過、制御文字、不正なUTF-8"
  }
}
*/
void validate_reference(std::string_view value, const std::string& path, bool required,
                        TrustStoreErrorCode missing_code) {
    if (value.empty()) {
        if (required)
            throw TrustStoreError(missing_code, path, "この信頼状態では参照が必須です");
        return;
    }
    if (is_blank(value) || !is_safe_text(value, kMaxReferenceBytes))
        throw TrustStoreError(TrustStoreErrorCode::invalid_text, path,
                              "参照は空白のみ・制御文字を含まない1行の文字列で、256バイト以内にしてください");
}

/*
{
  "責務": {
    "validate_record": "信頼状態1件の全項目を検査する（set と deserialize で共有）"
  },
  "引数": {
    "record": "検査する信頼状態",
    "path": "問題が起きた場所の表記（例: $ や $.records[0]）"
  },
  "処理": [
    "1: 識別子と版を検査する",
    "2: 内容のハッシュを検査する",
    "3: 理由と時刻を検査する",
    "4: official は発行元と署名、verified は発行元の参照を必須にする"
  ],
  "エラー": {
    "各検査の TrustStoreError を、該当するコードで投げる": {}
  }
}
*/
void validate_record(const TrustRecord& record, const std::string& path) {
    validate_key(record.package_id, record.package_version, path);
    if (!is_sha256_hex(record.content_sha256))
        throw TrustStoreError(TrustStoreErrorCode::invalid_content_hash, path + ".content_sha256",
                              "内容のSHA-256は小文字の16進64桁で指定してください");
    validate_reason(record.reason, path + ".reason");
    validate_timestamp(record.updated_at, path + ".updated_at");
    const bool needs_publisher = record.level == TrustLevel::official || record.level == TrustLevel::verified;
    validate_reference(record.publisher_ref, path + ".publisher_ref", needs_publisher,
                       TrustStoreErrorCode::missing_publisher_reference);
    validate_reference(record.signature_ref, path + ".signature_ref", record.level == TrustLevel::official,
                       TrustStoreErrorCode::missing_signature_reference);
}

/*
{
  "責務": {
    "append_utf8": "Unicode の符号位置をUTF-8へ書き足す"
  },
  "引数": {
    "out": "書き足す先の文字列",
    "codepoint": "符号位置（\\uXXXX の範囲、0xFFFF以下）"
  },
  "副作用": {
    "out": "UTF-8の1〜3byteを末尾へ追加する"
  }
}
*/
void append_utf8(std::string& out, std::uint32_t codepoint) {
    if (codepoint < 0x80U) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint < 0x800U) {
        out.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else {
        out.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    }
}

/*
{
  "責務": {
    "json_string": "文字列をJSONの文字列リテラルへ変換する"
  },
  "引数": {
    "value": "変換する文字列"
  },
  "戻り値": {
    "literal": "両端の引用符と必要な escape を付けた文字列"
  },
  "処理": [
    "引用符・反斜線・制御文字だけを escape し、他のUTF-8はそのまま書く"
  ]
}
*/
std::string json_string(std::string_view value) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('"');
    for (const char raw : value) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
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
        default:
            if (c < 0x20U) {
                out += "\\u00";
                out.push_back(hex[c >> 4U]);
                out.push_back(hex[c & 0x0FU]);
            } else {
                out.push_back(raw);
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

/*
{
  "責務": {
    "JsonParser": "厳格なJSON構文を読み、JsonValue の木を作る"
  },
  "フィールド": {
    "text_": "読み込む入力",
    "pos_": "現在の読み取り位置（バイト）"
  },
  "補足": [
    "数値は整数の字句だけを受け付ける。小数・指数・負の版は型の検査で拒否する"
  ]
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": {
        "JsonParser": "入力文字列を読む準備をする"
      },
      "引数": {
        "text": "読み込むJSON文字列"
      },
      "副作用": {
        "内部状態": "読み取り位置を先頭にする"
      }
    }
    */
    explicit JsonParser(std::string_view text) : text_(text) {}

    /*
    {
      "責務": {
        "parse_document": "ルート値を読み、末尾に余分な文字がないことを確認する"
      },
      "処理": [
        "入力サイズを確認し、空白を読み飛ばし、値を読み、残りが空白だけかを確認する"
      ],
      "戻り値": {
        "root": "ルートの値"
      },
      "エラー": {
        "too_large": "入力が kMaxModelHubTrustStoreJsonBytes を超える",
        "invalid_json": "構文が不正、または末尾に余分な文字がある"
      }
    }
    */
    JsonValue parse_document() {
        // 解析の前に入力サイズを確認し、大きすぎる入力は読まずに拒否する。
        if (text_.size() > kMaxModelHubTrustStoreJsonBytes)
            throw TrustStoreError(TrustStoreErrorCode::too_large, "$", "入力が大きすぎます。");
        skip_spaces();
        JsonValue root = parse_value(0);
        skip_spaces();
        if (pos_ != text_.size())
            fail("末尾に余分な文字があります");
        return root;
    }

  private:
    /*
    {
      "責務": {
        "fail": "構文エラーを、読み取り位置つきで投げる"
      },
      "引数": {
        "message": "問題の説明"
      },
      "エラー": {
        "invalid_json": "常に投げる"
      }
    }
    */
    [[noreturn]] void fail(const std::string& message) const {
        throw TrustStoreError(TrustStoreErrorCode::invalid_json, "$",
                              message + "（バイト位置 " + std::to_string(pos_) + "）");
    }

    /*
    {
      "責務": {
        "skip_spaces": "JSONの空白（空白・タブ・改行・復帰）を読み飛ばす"
      },
      "副作用": {
        "内部状態": "読み取り位置を進める"
      }
    }
    */
    void skip_spaces() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                break;
            ++pos_;
        }
    }

    /*
    {
      "責務": {
        "consume": "指定の1文字があれば読み進める"
      },
      "引数": {
        "expected": "期待する文字"
      },
      "戻り値": {
        "consumed": "読み進めたら true"
      },
      "副作用": {
        "内部状態": "一致した場合だけ読み取り位置を進める"
      }
    }
    */
    bool consume(char expected) {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    /*
    {
      "責務": {
        "match_literal": "true・false・null の綴りを読む"
      },
      "引数": {
        "word": "期待する綴り"
      },
      "戻り値": {
        "matched": "一致して読み進めたら true"
      },
      "副作用": {
        "内部状態": "一致した場合だけ読み取り位置を進める"
      }
    }
    */
    bool match_literal(std::string_view word) {
        if (text_.substr(pos_, word.size()) != word)
            return false;
        pos_ += word.size();
        return true;
    }

    /*
    {
      "責務": {
        "parse_value": "次の1つの値を、種類に応じて読む"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "読んだ値"
      },
      "エラー": {
        "invalid_json": "値が無い、深すぎる、または想定外の文字"
      }
    }
    */
    JsonValue parse_value(int depth) {
        if (depth > kMaxJsonDepth)
            fail("入れ子が深すぎます");
        if (pos_ >= text_.size())
            fail("値がありません");
        JsonValue value;
        const char c = text_[pos_];
        if (c == '{')
            return parse_object(depth);
        if (c == '[')
            return parse_array(depth);
        if (c == '"') {
            value.kind = JsonKind::String;
            value.text = parse_string();
            return value;
        }
        if (c == '-' || is_digit(c))
            return parse_number();
        if (match_literal("true") || match_literal("false")) {
            value.kind = JsonKind::Boolean;
            return value;
        }
        if (match_literal("null"))
            return value;
        fail("想定外の文字です");
    }

    /*
    {
      "責務": {
        "parse_number": "整数の字句（任意の - と数字）を読む"
      },
      "戻り値": {
        "value": "Number 種類で、text に生の字句を持つ値"
      },
      "エラー": {
        "invalid_json": "数字がない"
      }
    }
    */
    JsonValue parse_number() {
        const std::size_t start = pos_;
        consume('-');
        if (pos_ >= text_.size() || !is_digit(text_[pos_]))
            fail("数字が必要です");
        if (text_[pos_] == '0') {
            // 0 は単独でだけ書ける。01 のような先頭ゼロは JSON の整数ではないため拒否する。
            ++pos_;
            if (pos_ < text_.size() && is_digit(text_[pos_]))
                fail("先頭に0を付けた数は書けません");
        } else {
            while (pos_ < text_.size() && is_digit(text_[pos_]))
                ++pos_;
        }
        JsonValue value;
        value.kind = JsonKind::Number;
        value.text = std::string(text_.substr(start, pos_ - start));
        return value;
    }

    /*
    {
      "責務": {
        "parse_hex4": "\\u の後の4桁の16進数を読む"
      },
      "戻り値": {
        "codepoint": "読んだ値（0〜0xFFFF）"
      },
      "エラー": {
        "invalid_json": "4桁の16進数でない"
      }
    }
    */
    std::uint32_t parse_hex4() {
        if (pos_ + 4 > text_.size())
            fail("\\u の後に4桁の16進数が必要です");
        std::uint32_t codepoint = 0;
        const char* first = text_.data() + pos_;
        const char* last = first + 4;
        const auto result = std::from_chars(first, last, codepoint, 16);
        if (result.ec != std::errc{} || result.ptr != last)
            fail("\\u の後に4桁の16進数が必要です");
        pos_ += 4;
        return codepoint;
    }

    /*
    {
      "責務": {
        "parse_string": "引用符で囲まれた文字列を、escape を解いて読む"
      },
      "戻り値": {
        "text": "解いた文字列（UTF-8）"
      },
      "エラー": {
        "invalid_json": "閉じ引用符がない、制御文字がある、不正な escape、サロゲート"
      }
    }
    */
    std::string parse_string() {
        consume('"');
        std::string out;
        while (true) {
            if (pos_ >= text_.size())
                fail("文字列が閉じていません");
            const char c = text_[pos_++];
            if (c == '"')
                return out;
            if (static_cast<unsigned char>(c) < 0x20U)
                fail("文字列に制御文字は書けません");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size())
                fail("escape の途中で終わっています");
            const char escaped = text_[pos_++];
            switch (escaped) {
            case '"':
            case '\\':
            case '/':
                out.push_back(escaped);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                const std::uint32_t codepoint = parse_hex4();
                // サロゲートは単独では正しいUTF-8にならないため拒否する。
                if (codepoint >= 0xD800U && codepoint <= 0xDFFFU)
                    fail("サロゲート文字の escape は使えません");
                append_utf8(out, codepoint);
                break;
            }
            default:
                fail("不正な escape です");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_object": "オブジェクトを読み、キーの重複を拒否する"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "Object 種類の値。keys と items は同じ順"
      },
      "エラー": {
        "duplicate_field": "同じキーが2回ある",
        "invalid_json": "構文が不正"
      }
    }
    */
    JsonValue parse_object(int depth) {
        consume('{');
        JsonValue value;
        value.kind = JsonKind::Object;
        skip_spaces();
        if (consume('}'))
            return value;
        // 読んだキーの集合。重複の確認を対数時間で行うために使う。
        std::set<std::string> seen_keys;
        while (true) {
            skip_spaces();
            if (pos_ >= text_.size() || text_[pos_] != '"')
                fail("キーは文字列である必要があります");
            std::string key = parse_string();
            if (!seen_keys.insert(key).second)
                throw TrustStoreError(TrustStoreErrorCode::duplicate_field, "$", "同じ項目が2回書かれています: " + key);
            skip_spaces();
            if (!consume(':'))
                fail("':' がありません");
            skip_spaces();
            value.keys.push_back(std::move(key));
            value.items.push_back(parse_value(depth + 1));
            skip_spaces();
            if (consume(','))
                continue;
            if (consume('}'))
                return value;
            fail("',' または '}' がありません");
        }
    }

    /*
    {
      "責務": {
        "parse_array": "配列を読む"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "Array 種類の値"
      },
      "エラー": {
        "invalid_json": "構文が不正"
      }
    }
    */
    JsonValue parse_array(int depth) {
        consume('[');
        JsonValue value;
        value.kind = JsonKind::Array;
        skip_spaces();
        if (consume(']'))
            return value;
        while (true) {
            skip_spaces();
            value.items.push_back(parse_value(depth + 1));
            skip_spaces();
            if (consume(','))
                continue;
            if (consume(']'))
                return value;
            fail("',' または ']' がありません");
        }
    }

    std::string_view text_;
    std::size_t pos_{0};
};

/*
{
  "責務": {
    "find_member": "Objectから指定キーの値を探す"
  },
  "引数": {
    "object": "探す対象のObject",
    "name": "キー名"
  },
  "戻り値": {
    "value": "見つかった値へのポインタ。無ければ nullptr"
  }
}
*/
const JsonValue* find_member(const JsonValue& object, std::string_view name) {
    for (std::size_t index = 0; index < object.keys.size(); ++index) {
        if (object.keys[index] == name)
            return &object.items[index];
    }
    return nullptr;
}

/*
{
  "責務": {
    "require_member": "必須項目の値を取り出す"
  },
  "引数": {
    "object": "探す対象のObject",
    "name": "必須のキー名",
    "path": "Objectの場所"
  },
  "戻り値": {
    "value": "見つかった値への参照"
  },
  "エラー": {
    "missing_field": "キーが無い"
  }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue* value = find_member(object, name);
    if (value == nullptr)
        throw TrustStoreError(TrustStoreErrorCode::missing_field, path, "必須項目がありません: " + std::string(name));
    return *value;
}

/*
{
  "責務": {
    "require_string": "必須の文字列項目を取り出す"
  },
  "引数": {
    "object": "探す対象のObject",
    "name": "必須のキー名",
    "path": "Objectの場所"
  },
  "戻り値": {
    "text": "文字列の内容への参照"
  },
  "エラー": {
    "missing_field": "キーが無い",
    "invalid_type": "値が文字列でない"
  }
}
*/
const std::string& require_string(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    if (value.kind != JsonKind::String)
        throw TrustStoreError(TrustStoreErrorCode::invalid_type, path + "." + std::string(name),
                              "文字列である必要があります: " + std::string(name));
    return value.text;
}

/*
{
  "責務": {
    "require_exact_fields": "Objectの項目が許された名前だけで、必ず揃っているかを確認する"
  },
  "引数": {
    "object": "確認するObject",
    "allowed": "許された項目名の一覧",
    "path": "Objectの場所"
  },
  "エラー": {
    "unknown_field": "許されていない項目がある",
    "missing_field": "必須の項目がない"
  }
}
*/
template <std::size_t N>
void require_exact_fields(const JsonValue& object, const std::array<std::string_view, N>& allowed,
                          const std::string& path) {
    for (const std::string& key : object.keys) {
        if (std::find(allowed.begin(), allowed.end(), std::string_view(key)) == allowed.end())
            throw TrustStoreError(TrustStoreErrorCode::unknown_field, path + "." + key, "未知の項目です: " + key);
    }
    for (const std::string_view name : allowed) {
        if (find_member(object, name) == nullptr)
            throw TrustStoreError(TrustStoreErrorCode::missing_field, path,
                                  "必須項目がありません: " + std::string(name));
    }
}

/*
{
  "責務": {
    "parse_record": "records の1要素を TrustRecord へ変換する（検査は呼び出し側）"
  },
  "引数": {
    "item": "1件分のJSON値",
    "path": "その要素の場所（例: $.records[0]）"
  },
  "戻り値": {
    "record": "読み取った信頼状態"
  },
  "エラー": {
    "invalid_type": "要素がObjectでない、または項目が文字列でない",
    "unknown_field / missing_field": "項目の名前が合わない",
    "unknown_trust_level": "trust_level が official / verified / unverified / blocked 以外"
  }
}
*/
TrustRecord parse_record(const JsonValue& item, const std::string& path) {
    if (item.kind != JsonKind::Object)
        throw TrustStoreError(TrustStoreErrorCode::invalid_type, path, "レコードはオブジェクトである必要があります");
    require_exact_fields(item, kRecordFields, path);
    TrustRecord record;
    record.package_id = require_string(item, "package_id", path);
    record.package_version = require_string(item, "package_version", path);
    record.content_sha256 = require_string(item, "content_sha256", path);
    const std::string& level_name = require_string(item, "trust_level", path);
    const std::optional<TrustLevel> level = parse_trust_level(level_name);
    if (!level)
        throw TrustStoreError(TrustStoreErrorCode::unknown_trust_level, path + ".trust_level",
                              "未知の信頼状態です: " + level_name);
    record.level = *level;
    record.publisher_ref = require_string(item, "publisher_ref", path);
    record.signature_ref = require_string(item, "signature_ref", path);
    record.reason = require_string(item, "reason", path);
    record.updated_at = require_string(item, "updated_at", path);
    return record;
}

/*
{
  "責務": {
    "check_version": "読み込んだ version が対応版かを確認する"
  },
  "引数": {
    "version": "version 項目のJSON値"
  },
  "エラー": {
    "invalid_type": "数値の字句ではない",
    "unsupported_version": "対応していない版番号"
  }
}
*/
void check_version(const JsonValue& version) {
    if (version.kind != JsonKind::Number)
        throw TrustStoreError(TrustStoreErrorCode::invalid_type, "$.version", "version は整数である必要があります");
    int parsed = 0;
    const char* first = version.text.data();
    const char* last = first + version.text.size();
    const auto result = std::from_chars(first, last, parsed);
    if (result.ec != std::errc{} || result.ptr != last)
        throw TrustStoreError(TrustStoreErrorCode::invalid_type, "$.version", "version は整数である必要があります");
    if (parsed != kModelHubTrustStoreVersion)
        throw TrustStoreError(TrustStoreErrorCode::unsupported_version, "$.version",
                              "未対応の version です: " + version.text);
}

/*
{
  "責務": {
    "append_field": "レコードの1項目を、固定の書式で出力へ書き足す"
  },
  "引数": {
    "out": "書き足す先",
    "name": "項目名",
    "value": "項目の値（文字列）",
    "last": "レコード内の最後の項目なら true（カンマを付けない）"
  },
  "副作用": {
    "out": "インデント・項目・改行を末尾へ追加する"
  }
}
*/
void append_field(std::string& out, std::string_view name, std::string_view value, bool last) {
    out += "      ";
    out += json_string(name);
    out += ": ";
    out += json_string(value);
    if (!last)
        out += ',';
    out += '\n';
}

} // namespace

/*
{
  "責務": {
    "trust_level_name": "信頼状態をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "level": "変換する信頼状態"
  },
  "戻り値": {
    "name": "official 等の固定名"
  }
}
*/
std::string_view trust_level_name(TrustLevel level) noexcept {
    switch (level) {
    case TrustLevel::official:
        return "official";
    case TrustLevel::verified:
        return "verified";
    case TrustLevel::unverified:
        return "unverified";
    case TrustLevel::blocked:
        return "blocked";
    }
    return "";
}

/*
{
  "責務": {
    "parse_trust_level": "JSONの文字列を信頼状態へ変換する"
  },
  "引数": {
    "name": "読み取った文字列"
  },
  "戻り値": {
    "level": "対応する信頼状態。未知の文字列では std::nullopt"
  }
}
*/
std::optional<TrustLevel> parse_trust_level(std::string_view name) noexcept {
    if (name == "official")
        return TrustLevel::official;
    if (name == "verified")
        return TrustLevel::verified;
    if (name == "unverified")
        return TrustLevel::unverified;
    if (name == "blocked")
        return TrustLevel::blocked;
    return std::nullopt;
}

/*
{
  "責務": {
    "trust_store_error_code_name": "失敗の種類を安定したコード文字列へ変換する"
  },
  "引数": {
    "code": "変換する失敗の種類"
  },
  "戻り値": {
    "name": "invalid_json 等の固定名"
  }
}
*/
std::string_view trust_store_error_code_name(TrustStoreErrorCode code) noexcept {
    switch (code) {
    case TrustStoreErrorCode::invalid_package_id:
        return "invalid_package_id";
    case TrustStoreErrorCode::invalid_package_version:
        return "invalid_package_version";
    case TrustStoreErrorCode::invalid_content_hash:
        return "invalid_content_hash";
    case TrustStoreErrorCode::invalid_timestamp:
        return "invalid_timestamp";
    case TrustStoreErrorCode::invalid_text:
        return "invalid_text";
    case TrustStoreErrorCode::missing_reason:
        return "missing_reason";
    case TrustStoreErrorCode::missing_publisher_reference:
        return "missing_publisher_reference";
    case TrustStoreErrorCode::missing_signature_reference:
        return "missing_signature_reference";
    case TrustStoreErrorCode::content_hash_mismatch:
        return "content_hash_mismatch";
    case TrustStoreErrorCode::revoked_locked:
        return "revoked_locked";
    case TrustStoreErrorCode::not_found:
        return "not_found";
    case TrustStoreErrorCode::invalid_json:
        return "invalid_json";
    case TrustStoreErrorCode::unsupported_schema:
        return "unsupported_schema";
    case TrustStoreErrorCode::unsupported_version:
        return "unsupported_version";
    case TrustStoreErrorCode::unknown_trust_level:
        return "unknown_trust_level";
    case TrustStoreErrorCode::unknown_field:
        return "unknown_field";
    case TrustStoreErrorCode::duplicate_field:
        return "duplicate_field";
    case TrustStoreErrorCode::missing_field:
        return "missing_field";
    case TrustStoreErrorCode::invalid_type:
        return "invalid_type";
    case TrustStoreErrorCode::duplicate_record:
        return "duplicate_record";
    case TrustStoreErrorCode::too_large:
        return "too_large";
    }
    return "unknown";
}

/*
{
  "責務": {
    "set": "版の信頼状態を登録または更新する"
  },
  "処理": [
    "1: 識別子・内容のハッシュ・理由・時刻・参照を検査する",
    "2: 同じ版が既にあれば内容のハッシュが一致することを確認する",
    "3: blocked の版は blocked のままにしか更新しない",
    "4: 表へ登録する"
  ],
  "引数": {
    "record": "登録する信頼状態（理由は必須）"
  },
  "副作用": {
    "内部状態": "表の該当キーを置き換える"
  },
  "エラー": {
    "各検査のコード、content_hash_mismatch、revoked_locked": {}
  }
}
*/
void ModelHubTrustStore::set(const TrustRecord& record) {
    validate_record(record, "$");
    const Key key{record.package_id, record.package_version};
    const auto found = records_.find(key);
    if (found != records_.end()) {
        // 同じ版の内容が変わっていれば、版を上げるまで登録させない。
        if (found->second.content_sha256 != record.content_sha256)
            throw TrustStoreError(TrustStoreErrorCode::content_hash_mismatch, "$.content_sha256",
                                  "同じ版に別の内容のハッシュは登録できません。新しい版を使ってください");
        // 遮断済みの版は、同じ版では信頼状態を戻せない。
        if (found->second.level == TrustLevel::blocked && record.level != TrustLevel::blocked)
            throw TrustStoreError(TrustStoreErrorCode::revoked_locked, "$.trust_level",
                                  "遮断済みの版は再信頼できません。新しい版を登録してください");
    }
    // 登録の前の状態を控え、直列化した結果が読み込み上限を超えるなら取り消す（serialize と deserialize の往復を保つ）。
    const auto before = records_;
    try {
        // 遮断済みの版への遮断の再登録は、理由と更新時刻を新しい値にし、内容のハッシュと参照を残す。
        if (found != records_.end() && found->second.level == TrustLevel::blocked) {
            TrustRecord kept = found->second;
            kept.reason = record.reason;
            kept.updated_at = record.updated_at;
            records_.insert_or_assign(key, kept);
        } else {
            records_.insert_or_assign(key, record);
        }
        if (serialize().size() > kMaxModelHubTrustStoreJsonBytes)
            throw TrustStoreError(TrustStoreErrorCode::too_large, "$",
                                  "信頼状態ストアがJSON上限（64KiB）を超えるため登録できません");
    } catch (...) {
        // 例外（上限超過や bad_alloc など）の時は、登録の前の状態へ戻す
        records_ = before;
        throw;
    }
}

/*
{
  "責務": {
    "get": "版の信頼状態を探す"
  },
  "引数": {
    "package_id": "パッケージID",
    "package_version": "パッケージの版"
  },
  "戻り値": {
    "record": "見つかった信頼状態。無ければ std::nullopt"
  }
}
*/
std::optional<TrustRecord> ModelHubTrustStore::get(std::string_view package_id,
                                                   std::string_view package_version) const {
    const auto found = records_.find(Key{std::string(package_id), std::string(package_version)});
    if (found == records_.end())
        return std::nullopt;
    return found->second;
}

/*
{
  "責務": {
    "list": "信頼状態の一覧を、キー順で返す"
  },
  "引数": {
    "level": "指定があればその信頼状態だけを返す"
  },
  "戻り値": {
    "records": "条件に合う信頼状態の一覧"
  }
}
*/
std::vector<TrustRecord> ModelHubTrustStore::list(std::optional<TrustLevel> level) const {
    std::vector<TrustRecord> out;
    for (const auto& entry : records_) {
        if (!level || entry.second.level == *level)
            out.push_back(entry.second);
    }
    return out;
}

/*
{
  "責務": {
    "revoke": "版を blocked にし、理由と時刻を監査用に上書きする"
  },
  "処理": [
    "1: 識別子・理由・時刻を検査する",
    "2: 版を探し、無ければ not_found で拒否する",
    "3: level を blocked にし、理由と時刻を置き換える。内容のハッシュと参照は残す"
  ],
  "引数": {
    "package_id": "パッケージID",
    "package_version": "パッケージの版",
    "reason": "失効させる理由（必須）",
    "updated_at": "更新時刻"
  },
  "副作用": {
    "内部状態": "該当する版の level・reason・updated_at を変える"
  },
  "エラー": {
    "not_found / missing_reason / invalid_timestamp など": {}
  }
}
*/
void ModelHubTrustStore::revoke(std::string_view package_id, std::string_view package_version, std::string_view reason,
                                std::string_view updated_at) {
    validate_key(package_id, package_version, "$");
    validate_reason(reason, "$.reason");
    validate_timestamp(updated_at, "$.updated_at");
    const auto found = records_.find(Key{std::string(package_id), std::string(package_version)});
    if (found == records_.end())
        throw TrustStoreError(TrustStoreErrorCode::not_found, "$", "指定の版は登録されていません");
    // 変更の前の状態を控え、直列化した結果が読み込み上限を超えるなら取り消す（set と同じ往復の契約）
    const auto before = records_;
    try {
        found->second.level = TrustLevel::blocked;
        found->second.reason = std::string(reason);
        found->second.updated_at = std::string(updated_at);
        if (serialize().size() > kMaxModelHubTrustStoreJsonBytes)
            throw TrustStoreError(TrustStoreErrorCode::too_large, "$",
                                  "信頼状態ストアがJSON上限（64KiB）を超えるため遮断できません");
    } catch (...) {
        // 例外（上限超過や bad_alloc など）の時は、変更の前の状態へ戻す
        records_ = before;
        throw;
    }
}

/*
{
  "責務": {
    "serialize": "信頼状態ストアを決定的なJSON文字列へ変換する"
  },
  "戻り値": {
    "json": "UTF-8のJSON文字列。末尾は改行1つ"
  },
  "補足": [
    "同じ内容なら常に同じバイト列になる"
  ]
}
*/
std::string ModelHubTrustStore::serialize() const {
    std::string out;
    out += "{\n";
    out += "  \"schema\": " + json_string(kModelHubTrustStoreSchema) + ",\n";
    out += "  \"version\": " + std::to_string(kModelHubTrustStoreVersion) + ",\n";
    if (records_.empty()) {
        out += "  \"records\": []\n";
    } else {
        out += "  \"records\": [\n";
        std::size_t remaining = records_.size();
        for (const auto& entry : records_) {
            const TrustRecord& record = entry.second;
            --remaining;
            out += "    {\n";
            append_field(out, "package_id", record.package_id, false);
            append_field(out, "package_version", record.package_version, false);
            append_field(out, "content_sha256", record.content_sha256, false);
            append_field(out, "trust_level", trust_level_name(record.level), false);
            append_field(out, "publisher_ref", record.publisher_ref, false);
            append_field(out, "signature_ref", record.signature_ref, false);
            append_field(out, "reason", record.reason, false);
            append_field(out, "updated_at", record.updated_at, true);
            out += remaining == 0 ? "    }\n" : "    },\n";
        }
        out += "  ]\n";
    }
    out += "}\n";
    return out;
}

/*
{
  "責務": {
    "deserialize": "serialize が出力したJSONから信頼状態ストアを復元する"
  },
  "処理": [
    "1: JSON構文を厳格に読む（重複キー・末尾の余分な文字は拒否）",
    "2: 未知の項目・必須項目の欠落を確認する",
    "3: schema と version を確認する（version は 1 のみ受け付ける）",
    "4: 各 records を読み、set と同じ規則で検査する",
    "5: 同じキーが2回あれば duplicate_record で拒否する"
  ],
  "引数": {
    "json": "読み込むJSON文字列"
  },
  "戻り値": {
    "store": "復元した信頼状態ストア"
  },
  "エラー": {
    "invalid_json / unsupported_schema / unsupported_version / unknown_trust_level": {},
    "unknown_field / missing_field / duplicate_field / invalid_type / duplicate_record": {},
    "too_large": "入力が kMaxModelHubTrustStoreJsonBytes（64KiB）を超える"
  }
}
*/
ModelHubTrustStore ModelHubTrustStore::deserialize(std::string_view json) {
    const JsonValue root = JsonParser(json).parse_document();
    if (root.kind != JsonKind::Object)
        throw TrustStoreError(TrustStoreErrorCode::invalid_type, "$", "ルートはオブジェクトである必要があります");
    require_exact_fields(root, kRootFields, "$");

    const std::string root_path{"$"};
    const std::string& schema = require_string(root, kFieldSchema, root_path);
    if (schema != kModelHubTrustStoreSchema)
        throw TrustStoreError(TrustStoreErrorCode::unsupported_schema, "$.schema", "未対応の schema です: " + schema);
    check_version(require_member(root, kFieldVersion, root_path));

    const JsonValue& records = require_member(root, kFieldRecords, root_path);
    if (records.kind != JsonKind::Array)
        throw TrustStoreError(TrustStoreErrorCode::invalid_type, "$.records", "records は配列である必要があります");

    ModelHubTrustStore store;
    for (std::size_t index = 0; index < records.items.size(); ++index) {
        const std::string path = "$.records[" + std::to_string(index) + "]";
        const TrustRecord record = parse_record(records.items[index], path);
        validate_record(record, path);
        const Key key{record.package_id, record.package_version};
        if (!store.records_.emplace(key, record).second)
            throw TrustStoreError(TrustStoreErrorCode::duplicate_record, path, "同じ版のレコードが2回書かれています");
    }
    return store;
}

} // namespace kadoka::model_registry
