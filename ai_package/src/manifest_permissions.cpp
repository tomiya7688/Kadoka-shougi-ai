#include "kadoka/ai_package/manifest_permissions.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": {
    "remap_index": "詰めた配列の添字で書かれた項目の経路を、元のJSONの添字へ戻す"
  },
  "引数": {
    "path": "直す項目の経路（変更される）",
    "prefix": "対象の配列の先頭（例: $.permissions[）",
    "origin": "詰めた添字から元の添字への対応表"
  },
  "副作用": {
    "path": "経路を書き換える"
  }
}
*/
void remap_index(std::string& path, const std::string& prefix, const std::vector<std::size_t>& origin) {
    if (path.rfind(prefix, 0) != 0) {
        return;
    }
    const std::size_t digits_begin = prefix.size();
    const std::size_t close = path.find(']', digits_begin);
    if (close == std::string::npos) {
        return;
    }
    const std::size_t compact = std::stoul(path.substr(digits_begin, close - digits_begin));
    if (compact >= origin.size()) {
        return;
    }
    path = prefix + std::to_string(origin[compact]) + path.substr(close);
}

// 文字列・名前・数量の上限。値の意味ではなく、異常な入力を早く拒否するための安全側の上限。
constexpr std::size_t kMaxTextBytes = 512;
constexpr std::size_t kMaxRuntimeNameBytes = 64;
constexpr std::uint64_t kMaxCpuCores = 4096;
constexpr std::uint64_t kMaxMemoryMb = 16777216; // 16 TiB を MB で表した値
constexpr int kMaxNestingDepth = 32;

/*
{
  "責務": {
    "JsonValue": "解析したJSON値を型つきで保持する"
  },
  "フィールド": {
    "kind": "JSON値の種類",
    "boolean": "Boolean の値",
    "text": "String の内容、または Number の生の字句",
    "object": "Object のメンバー（キー順に並ぶ）",
    "array": "Array の要素"
  }
}
*/
struct JsonValue {
    enum class Kind {
        Null,
        Boolean,
        Number,
        String,
        Object,
        Array,
    };

    Kind kind{Kind::Null};
    bool boolean{false};
    std::string text{};
    std::map<std::string, JsonValue> object{};
    std::vector<JsonValue> array{};
};

/*
{
  "責務": {
    "invalid_json_error": "JSON構文の誤りを構造化された例外として作る"
  },
  "引数": {
    "offset": "誤りを見つけたバイト位置",
    "message": "誤りの説明"
  },
  "戻り値": {
    "error": "invalid_json の問題1件を含む例外"
  }
}
*/
ManifestPermissionsError invalid_json_error(std::size_t offset, const std::string& message) {
    std::string text = "invalid JSON at byte " + std::to_string(offset) + ": " + message;
    ManifestIssue issue{ManifestIssueCode::invalid_json, "$", message};
    return ManifestPermissionsError(std::move(text), {std::move(issue)});
}

/*
{
  "責務": {
    "JsonParser": "UTF-8のJSON文字列を再帰下降で解析する"
  },
  "フィールド": {
    "input_": "解析対象の文字列",
    "pos_": "現在の読み取り位置（バイト）"
  },
  "処理": [
    "空白を読み飛ばす",
    "値を型ごとに解析する",
    "末尾に余分な文字がないことを確認する"
  ]
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": "JSON 文字列の読み取り器を作る",
      "処理": "入力を保持し、読み取り位置を先頭にする",
      "引数": {"input": "読み取る JSON 文字列（所有しない）"},
      "副作用": "なし"
    }
    */
    explicit JsonParser(std::string_view input) : input_(input) {}

    /*
    {
      "責務": {
        "parse": "入力全体を1つのJSON値として解析する"
      },
      "処理": [
        "前後の空白を読み飛ばす",
        "値を解析する",
        "残りが無いことを確認する"
      ],
      "戻り値": {
        "value": "解析したJSON値"
      },
      "エラー": {
        "invalid_json": "構文が不正、または末尾に余分な文字がある"
      }
    }
    */
    JsonValue parse() {
        skip_ws();
        JsonValue value = parse_value(0);
        skip_ws();
        if (pos_ != input_.size()) {
            throw invalid_json_error(pos_, "trailing JSON data");
        }
        return value;
    }

  private:
    /*
    {
      "責務": {
        "fail": "現在位置で構文エラーを投げる"
      },
      "引数": {
        "message": "誤りの説明"
      },
      "エラー": {
        "invalid_json": "常に投げる"
      }
    }
    */
    [[noreturn]] void fail(const std::string& message) const {
        throw invalid_json_error(pos_, message);
    }

    /*
    {
      "責務": {
        "skip_ws": "JSONの空白文字（空白・タブ・改行・復帰）を読み飛ばす"
      },
      "副作用": {
        "pos_": "空白の後ろまで進める"
      }
    }
    */
    void skip_ws() {
        while (pos_ < input_.size()) {
            const char ch = input_[pos_];
            if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r')
                break;
            ++pos_;
        }
    }

    /*
    {
      "責務": {
        "consume": "期待する1文字があれば読み進める"
      },
      "引数": {
        "expected": "期待する文字"
      },
      "戻り値": {
        "matched": "一致して読み進めた場合 true"
      },
      "副作用": {
        "pos_": "一致した場合のみ1つ進める"
      }
    }
    */
    bool consume(char expected) {
        if (pos_ < input_.size() && input_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    /*
    {
      "責務": {
        "expect": "期待する1文字を必ず読む"
      },
      "引数": {
        "expected": "期待する文字"
      },
      "副作用": {
        "pos_": "一致すれば1つ進める"
      },
      "エラー": {
        "invalid_json": "一致しない"
      }
    }
    */
    void expect(char expected) {
        if (!consume(expected))
            fail("unexpected token");
    }

    /*
    {
      "責務": {
        "parse_value": "次のJSON値を種類ごとに解析する"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "解析したJSON値"
      },
      "処理": [
        "入れ子の深さを確認する",
        "先頭の文字で種類を決める",
        "種類ごとの解析へ委ねる"
      ],
      "エラー": {
        "invalid_json": "値として不正、または入れ子が深すぎる"
      }
    }
    */
    JsonValue parse_value(int depth) {
        if (depth > kMaxNestingDepth)
            fail("nesting is too deep");
        skip_ws();
        if (pos_ >= input_.size())
            fail("missing value");

        const char ch = input_[pos_];
        switch (ch) {
        case 'n':
            return parse_literal("null", JsonValue::Kind::Null, false);
        case 't':
            return parse_literal("true", JsonValue::Kind::Boolean, true);
        case 'f':
            return parse_literal("false", JsonValue::Kind::Boolean, false);
        case '"': {
            JsonValue value;
            value.kind = JsonValue::Kind::String;
            value.text = parse_string();
            return value;
        }
        case '{':
            return parse_object(depth);
        case '[':
            return parse_array(depth);
        default:
            if (ch == '-' || is_digit(ch))
                return parse_number();
            fail("unknown value");
        }
    }

    /*
    {
      "責務": {
        "parse_literal": "null・true・false の固定の字句を読む"
      },
      "引数": {
        "literal": "期待する字句",
        "kind": "作る値の種類",
        "boolean": "Boolean の場合の値"
      },
      "戻り値": {
        "value": "読んだ字句に対応するJSON値"
      },
      "エラー": {
        "invalid_json": "字句が一致しない"
      }
    }
    */
    JsonValue parse_literal(std::string_view literal, JsonValue::Kind kind, bool boolean) {
        if (input_.substr(pos_, literal.size()) != literal)
            fail("invalid literal");
        pos_ += literal.size();
        JsonValue value;
        value.kind = kind;
        value.boolean = boolean;
        return value;
    }

    /*
    {
      "責務": {
        "is_digit": "ASCIIの10進数字かを判定する"
      },
      "引数": {
        "ch": "判定する文字"
      },
      "戻り値": {
        "is_digit": "0から9ならtrue"
      }
    }
    */
    static bool is_digit(char ch) noexcept {
        return ch >= '0' && ch <= '9';
    }

    /*
    {
      "責務": {
        "parse_number": "JSONの数値の字句を文法どおりに読み、生の字句を保持する"
      },
      "戻り値": {
        "value": "Number型で、textに生の字句を入れたJSON値"
      },
      "処理": [
        "符号・整数部を読む",
        "小数部と指数部があれば読む",
        "生の字句をそのまま保持する"
      ],
      "エラー": {
        "invalid_json": "数値の文法に合わない"
      }
    }
    */
    JsonValue parse_number() {
        const std::size_t start = pos_;
        consume('-');
        if (pos_ >= input_.size())
            fail("invalid number");
        if (input_[pos_] == '0') {
            ++pos_;
        } else if (input_[pos_] >= '1' && input_[pos_] <= '9') {
            while (pos_ < input_.size() && is_digit(input_[pos_]))
                ++pos_;
        } else {
            fail("invalid number");
        }
        // 小数部：ドットの後には必ず数字が必要。
        if (consume('.')) {
            if (pos_ >= input_.size() || !is_digit(input_[pos_]))
                fail("invalid fraction");
            while (pos_ < input_.size() && is_digit(input_[pos_]))
                ++pos_;
        }
        // 指数部：e/E の後に任意の符号と数字が必要。
        if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-'))
                ++pos_;
            if (pos_ >= input_.size() || !is_digit(input_[pos_]))
                fail("invalid exponent");
            while (pos_ < input_.size() && is_digit(input_[pos_]))
                ++pos_;
        }
        JsonValue value;
        value.kind = JsonValue::Kind::Number;
        value.text = std::string(input_.substr(start, pos_ - start));
        return value;
    }

    /*
    {
      "責務": {
        "parse_hex4": "\\uの後の4桁の16進数を読む"
      },
      "戻り値": {
        "code_unit": "読んだ16進数の値"
      },
      "副作用": {
        "pos_": "4文字進める"
      },
      "エラー": {
        "invalid_json": "4桁の16進数でない"
      }
    }
    */
    std::uint32_t parse_hex4() {
        if (input_.size() - pos_ < 4)
            fail("short unicode escape");
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index) {
            const char ch = input_[pos_++];
            std::uint32_t digit = 0;
            if (ch >= '0' && ch <= '9') {
                digit = static_cast<std::uint32_t>(ch - '0');
            } else if (ch >= 'a' && ch <= 'f') {
                digit = static_cast<std::uint32_t>(ch - 'a' + 10);
            } else if (ch >= 'A' && ch <= 'F') {
                digit = static_cast<std::uint32_t>(ch - 'A' + 10);
            } else {
                fail("invalid unicode escape");
            }
            value = (value << 4U) | digit;
        }
        return value;
    }

    /*
    {
      "責務": {
        "append_utf8": "Unicodeのコードポイントを UTF-8 の byte 列として追加する"
      },
      "引数": {
        "out": "追加先の文字列",
        "cp": "追加するコードポイント"
      },
      "副作用": {
        "out": "UTF-8のbyteを末尾に追加する"
      }
    }
    */
    static void append_utf8(std::string& out, std::uint32_t cp) {
        if (cp <= 0x7FU) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFU) {
            out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
            out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
        } else if (cp <= 0xFFFFU) {
            out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
            out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
        } else {
            out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
            out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
        }
    }

    /*
    {
      "責務": {
        "parse_string": "JSON文字列を読み、エスケープを復元して返す"
      },
      "戻り値": {
        "text": "復元したUTF-8文字列"
      },
      "処理": [
        "通常の文字を追加する",
        "エスケープを対応する文字に置き換える",
        "サロゲートペアを1つのコードポイントにする"
      ],
      "エラー": {
        "invalid_json": "閉じていない、制御文字がある、エスケープが不正、サロゲートが不正"
      }
    }
    */
    std::string parse_string() {
        expect('"');
        std::string result;
        while (true) {
            if (pos_ >= input_.size())
                fail("unterminated string");
            const auto ch = static_cast<unsigned char>(input_[pos_++]);
            if (ch == '"')
                break;
            if (ch < 0x20U)
                fail("control character in string");
            if (ch != '\\') {
                result.push_back(static_cast<char>(ch));
                continue;
            }

            if (pos_ >= input_.size())
                fail("unterminated escape");
            const char escaped = input_[pos_++];
            switch (escaped) {
            case '"':
                result.push_back('"');
                break;
            case '\\':
                result.push_back('\\');
                break;
            case '/':
                result.push_back('/');
                break;
            case 'b':
                result.push_back('\b');
                break;
            case 'f':
                result.push_back('\f');
                break;
            case 'n':
                result.push_back('\n');
                break;
            case 'r':
                result.push_back('\r');
                break;
            case 't':
                result.push_back('\t');
                break;
            case 'u': {
                std::uint32_t cp = parse_hex4();
                // 上位サロゲートは直後に下位サロゲートが必要。単独のサロゲートは不正。
                if (cp >= 0xD800U && cp <= 0xDBFFU) {
                    if (input_.size() - pos_ < 2 || input_[pos_] != '\\' || input_[pos_ + 1] != 'u') {
                        fail("lone surrogate");
                    }
                    pos_ += 2;
                    const std::uint32_t low = parse_hex4();
                    if (low < 0xDC00U || low > 0xDFFFU)
                        fail("invalid surrogate pair");
                    cp = 0x10000U + ((cp - 0xD800U) << 10U) + (low - 0xDC00U);
                } else if (cp >= 0xDC00U && cp <= 0xDFFFU) {
                    fail("lone surrogate");
                }
                append_utf8(result, cp);
                break;
            }
            default:
                fail("invalid escape");
            }
        }
        return result;
    }

    /*
    {
      "責務": {
        "parse_object": "JSONオブジェクトを読み、キーの重複を拒否する"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "Object型のJSON値"
      },
      "エラー": {
        "invalid_json": "構文が不正、またはキーが重複する"
      }
    }
    */
    JsonValue parse_object(int depth) {
        expect('{');
        JsonValue value;
        value.kind = JsonValue::Kind::Object;
        skip_ws();
        if (consume('}'))
            return value;
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            expect(':');
            JsonValue member = parse_value(depth + 1);
            // 同じキーが2回あると、どちらが有効か曖昧になるので拒否する。
            if (!value.object.emplace(std::move(key), std::move(member)).second) {
                fail("duplicate key");
            }
            skip_ws();
            if (consume(','))
                continue;
            expect('}');
            break;
        }
        return value;
    }

    /*
    {
      "責務": {
        "parse_array": "JSON配列を読む"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "Array型のJSON値"
      },
      "エラー": {
        "invalid_json": "構文が不正"
      }
    }
    */
    JsonValue parse_array(int depth) {
        expect('[');
        JsonValue value;
        value.kind = JsonValue::Kind::Array;
        skip_ws();
        if (consume(']'))
            return value;
        while (true) {
            value.array.push_back(parse_value(depth + 1));
            skip_ws();
            if (consume(','))
                continue;
            expect(']');
            break;
        }
        return value;
    }

    std::string_view input_;
    std::size_t pos_{0};
};

/*
{
  "責務": {
    "is_valid_utf8": "バイト列が妥当なUTF-8かを判定する"
  },
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "valid": "妥当なUTF-8ならtrue（サロゲートや範囲外の符号化は不正）"
  },
  "処理": [
    "先頭byteから続き byte の数を決める",
    "続き byte の範囲を確認する"
  ]
}
*/
bool is_valid_utf8(std::string_view value) {
    for (std::size_t offset = 0; offset < value.size();) {
        const auto lead = static_cast<unsigned char>(value[offset]);
        if (lead < 0x80U) {
            ++offset;
            continue;
        }
        std::size_t followers = 0;
        if (lead >= 0xC2U && lead <= 0xDFU) {
            followers = 1;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            followers = 2;
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            followers = 3;
        } else {
            return false;
        }
        if (value.size() - offset <= followers)
            return false;

        // 2byte目だけは、過剰な符号化・サロゲート・範囲外を避けるため個別に範囲を決める。
        const auto second = static_cast<unsigned char>(value[offset + 1]);
        if (second < 0x80U || second > 0xBFU)
            return false;
        if (lead == 0xE0U && second < 0xA0U)
            return false;
        if (lead == 0xEDU && second > 0x9FU)
            return false;
        if (lead == 0xF0U && second < 0x90U)
            return false;
        if (lead == 0xF4U && second > 0x8FU)
            return false;

        for (std::size_t index = 2; index <= followers; ++index) {
            const auto continuation = static_cast<unsigned char>(value[offset + index]);
            if (continuation < 0x80U || continuation > 0xBFU)
                return false;
        }
        offset += followers + 1;
    }
    return true;
}

/*
{
  "責務": {
    "has_control_character": "文字列に制御文字（0x00-0x1F, 0x7F）が含まれるかを判定する"
  },
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "found": "制御文字があればtrue"
  }
}
*/
/*
{
  "責務": "ASCII の大文字を小文字へ変換したコピーを返す",
  "処理": "英大文字のみを小文字へ変換し、他の文字はそのまま残す",
  "引数": {"value": "変換する文字列"},
  "戻り値": "変換した文字列",
  "副作用": "なし"
}
*/
std::string to_lower_ascii_copy(std::string_view value) {
    std::string out(value);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool has_control_character(std::string_view value) {
    for (const char ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20U || byte == 0x7FU)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "is_blank": "文字列が空、または ASCII の空白だけかを判定する"
  },
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "blank": "空白だけならtrue"
  }
}
*/
bool is_blank(std::string_view value) {
    for (const char ch : value) {
        if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r')
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "is_valid_text": "対象・理由の文字列が保存可能な形かを判定する"
  },
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "valid": "UTF-8で、制御文字がなく、上限長以内ならtrue"
  }
}
*/
bool is_valid_text(std::string_view value) {
    return value.size() <= kMaxTextBytes && is_valid_utf8(value) && !has_control_character(value);
}

/*
{
  "責務": {
    "is_runtime_name": "runtime名が安全な識別子の形式かを判定する"
  },
  "引数": {
    "value": "判定する実行環境名"
  },
  "戻り値": {
    "valid": "1文字以上64文字以下で、英小文字・数字・._- のみならtrue"
  }
}
*/
bool is_runtime_name(std::string_view value) {
    if (value.empty() || value.size() > kMaxRuntimeNameBytes)
        return false;
    for (const char ch : value) {
        const bool allowed =
            (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
        if (!allowed)
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "is_valid_host_name": "network の対象がホスト名の文法に合うかを判定する"
  },
  "引数": {
    "value": "判定するホスト名"
  },
  "戻り値": {
    "valid": "全体253バイト以下、ラベルは1から63バイトの英数字とハイフンのみで、先頭末尾がハイフンでなければtrue"
  },
  "補足": [
    "ワイルドカード（*）、CIDR（/）、IPv6（:）、末尾のドットは拒否する",
    "IPアドレスの形をした数字だけのラベルは、ホスト名の文法として許可する"
  ]
}
*/
bool is_valid_host_name(std::string_view value) {
    constexpr std::size_t kMaxHostNameBytes = 253;
    constexpr std::size_t kMaxLabelBytes = 63;
    if (value.empty() || value.size() > kMaxHostNameBytes)
        return false;
    // ラベルごとに文字種と長さを確かめる。区切りのドットで始まる・終わる・連続する場合は空ラベルになり拒否される。
    std::size_t label_start = 0;
    while (label_start <= value.size()) {
        std::size_t label_end = value.find('.', label_start);
        if (label_end == std::string_view::npos)
            label_end = value.size();
        const std::string_view label = value.substr(label_start, label_end - label_start);
        if (label.empty() || label.size() > kMaxLabelBytes)
            return false;
        if (label.front() == '-' || label.back() == '-')
            return false;
        for (const char ch : label) {
            const bool allowed =
                (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-';
            if (!allowed)
                return false;
        }
        label_start = label_end + 1;
    }
    return true;
}

/*
{
  "責務": {
    "is_valid_absolute_path": "filesystem の対象が、読み取り範囲として安全な絶対パスかを判定する"
  },
  "引数": {
    "value": "判定するパス"
  },
  "戻り値": {
    "valid": "先頭が/で、..の要素を含まず、/そのものでもなければtrue"
  },
  "補足": [
    "/ そのものは全ファイルシステムを指すため拒否する",
    "制御文字は呼び出し側の is_valid_text で検査する"
  ]
}
*/
bool is_valid_absolute_path(std::string_view value) {
    if (value.size() < 2 || value.front() != '/')
        return false;
    std::size_t element_start = 1;
    while (element_start <= value.size()) {
        std::size_t element_end = value.find('/', element_start);
        if (element_end == std::string_view::npos)
            element_end = value.size();
        const std::string_view element = value.substr(element_start, element_end - element_start);
        // 空の要素（「//」や末尾の「/」）と「.」は退化した形式のため拒否する。
        if (element.empty() || element == ".")
            return false;
        // 親ディレクトリへの移動は、許可した範囲の外を指すおそれがあるため拒否する。
        if (element == "..")
            return false;
        element_start = element_end + 1;
    }
    return true;
}

/*
{
  "責務": {
    "is_valid_program_name": "child_process・native_library の対象が、パスを含まない名前かを判定する"
  },
  "引数": {
    "value": "判定する名前"
  },
  "戻り値": {
    "valid": "空でなく、/ \\ = を含まず、. や .. でなければtrue"
  },
  "補足": [
    "名前の解決は実行環境に任せ、ここではパス指定と引数の区切りを拒否する"
  ]
}
*/
bool is_valid_program_name(std::string_view value) {
    if (value.empty() || value == "." || value == "..")
        return false;
    for (const char ch : value) {
        if (ch == '/' || ch == '\\' || ch == '=')
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "is_valid_environment_name": "environment の対象が、環境変数名の形式かを判定する"
  },
  "引数": {
    "value": "判定する変数名"
  },
  "戻り値": {
    "valid": "先頭が英字かアンダースコアで、以降が英数字とアンダースコアのみならtrue"
  }
}
*/
bool is_valid_environment_name(std::string_view value) {
    if (value.empty())
        return false;
    const char first = value.front();
    const bool first_allowed = (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') || first == '_';
    if (!first_allowed)
        return false;
    for (const char ch : value) {
        const bool allowed =
            (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
        if (!allowed)
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "is_valid_gpu_device": "gpu の対象が、デバイス識別子の形式かを判定する（空は既定デバイス）"
  },
  "引数": {
    "value": "判定するデバイス識別子"
  },
  "戻り値": {
    "valid": "英数字と._:-のみならtrue"
  },
  "補足": [
    "空の場合は呼び出し側で既定デバイスとして扱うため、この関数では判定しない"
  ]
}
*/
bool is_valid_gpu_device(std::string_view value) {
    for (const char ch : value) {
        const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                             ch == '.' || ch == '_' || ch == ':' || ch == '-';
        if (!allowed)
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "parse_unsigned_integer": "10進数の非負整数の字句を、数値に変換する"
  },
  "引数": {
    "text": "変換する字句",
    "value": "変換結果の格納先"
  },
  "戻り値": {
    "ok": "数字だけで、64bitに収まる場合はtrue"
  },
  "副作用": {
    "value": "成功した場合のみ変換結果を書き込む"
  }
}
*/
bool parse_unsigned_integer(std::string_view text, std::uint64_t& value) {
    if (text.empty())
        return false;
    for (const char ch : text) {
        if (ch < '0' || ch > '9')
            return false;
    }
    std::uint64_t parsed = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(first, last, parsed);
    if (result.ec != std::errc{} || result.ptr != last)
        return false;
    value = parsed;
    return true;
}

/*
{
  "責務": {
    "find_member": "JSONオブジェクトから指定キーのメンバーを探す"
  },
  "引数": {
    "object": "探す対象のObject型のJSON値",
    "key": "探すキー"
  },
  "戻り値": {
    "member": "見つかったメンバーへのポインタ。無ければnullptr"
  }
}
*/
const JsonValue* find_member(const JsonValue& object, std::string_view key) {
    const auto found = object.object.find(std::string(key));
    if (found == object.object.end())
        return nullptr;
    return &found->second;
}

/*
{
  "責務": {
    "permission_kind_from_name": "JSONの権限名を権限の種類へ変換する"
  },
  "引数": {
    "name": "JSON上の権限名"
  },
  "戻り値": {
    "kind": "対応する権限の種類。未知の名前ならnullopt"
  }
}
*/
std::optional<PermissionKind> permission_kind_from_name(std::string_view name) {
    constexpr PermissionKind kinds[] = {
        PermissionKind::network,        PermissionKind::filesystem,  PermissionKind::child_process,
        PermissionKind::native_library, PermissionKind::environment, PermissionKind::gpu,
    };
    for (const PermissionKind kind : kinds) {
        if (permission_kind_name(kind) == name)
            return kind;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "resource_kind_from_name": "JSONの資源名を資源の種類へ変換する"
  },
  "引数": {
    "name": "JSON上の資源名"
  },
  "戻り値": {
    "kind": "対応する資源の種類。未知の名前ならnullopt"
  }
}
*/
std::optional<ResourceKind> resource_kind_from_name(std::string_view name) {
    constexpr ResourceKind kinds[] = {
        ResourceKind::cpu_cores,
        ResourceKind::ram_mb,
        ResourceKind::vram_mb,
        ResourceKind::runtime,
    };
    for (const ResourceKind kind : kinds) {
        if (resource_kind_name(kind) == name)
            return kind;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "append_json_string": "文字列をJSONの文字列リテラルとして追加する"
  },
  "引数": {
    "out": "追加先",
    "value": "書き出す文字列（UTF-8）"
  },
  "副作用": {
    "out": "ダブルクォートで囲んだエスケープ済みの文字列を末尾に追加する"
  }
}
*/
void append_json_string(std::string& out, std::string_view value) {
    static constexpr char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (const char ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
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
            if (byte < 0x20U) {
                out += "\\u00";
                out.push_back(hex[(byte >> 4U) & 0xFU]);
                out.push_back(hex[byte & 0xFU]);
            } else {
                out.push_back(ch);
            }
        }
    }
    out.push_back('"');
}

/*
{
  "責務": {
    "issue": "検査の問題1件を作る"
  },
  "引数": {
    "code": "問題の種類",
    "path": "JSONの場所",
    "message": "説明"
  },
  "戻り値": {
    "issue": "作成した問題"
  }
}
*/
ManifestIssue make_issue(ManifestIssueCode code, std::string path, std::string message) {
    return ManifestIssue{code, std::move(path), std::move(message)};
}

/*
{
  "責務": {
    "validate_reason": "理由の文字列を検査し、空・不正な場合に問題を追加する"
  },
  "引数": {
    "value": "検査する文字列",
    "path": "JSONの場所",
    "field_name": "説明に使うフィールド名",
    "issues": "問題の追加先"
  },
  "副作用": {
    "issues": "問題があれば1件追加する"
  }
}
*/
void validate_reason(const std::string& reason, const std::string& path, std::vector<ManifestIssue>& issues) {
    if (is_blank(reason)) {
        issues.push_back(make_issue(ManifestIssueCode::missing_reason, path + ".reason", "権限・資源の理由は必須です"));
    } else if (!is_valid_text(reason)) {
        issues.push_back(make_issue(ManifestIssueCode::invalid_text, path + ".reason",
                                    "理由はUTF-8かつ制御文字なしで、上限長以内にしてください"));
    }
}

/*
{
  "責務": {
    "validate_permission": "権限要求1件の対象と理由を検査する"
  },
  "引数": {
    "request": "検査する権限要求",
    "path": "JSONの場所",
    "issues": "問題の追加先"
  },
  "処理": [
    "対象が空なら、gpu以外は必須として拒否する",
    "対象の文字列としての形（UTF-8・制御文字なし・上限長）を検査する",
    "種類ごとの形式（パス・ホスト名・名前・デバイス識別子）を検査する",
    "理由を検査する"
  ],
  "副作用": {
    "issues": "問題があれば追加する"
  },
  "補足": [
    "gpuの対象は空でもよい（既定デバイスを指す）",
    "形式の規則は doc/specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md の権限の表に従う"
  ]
}
*/
void validate_permission(const PermissionRequest& request, const std::string& path,
                         std::vector<ManifestIssue>& issues) {
    if (request.target.empty()) {
        if (request.kind != PermissionKind::gpu) {
            issues.push_back(
                make_issue(ManifestIssueCode::invalid_target, path + ".target", "この権限の対象は必須です"));
        }
    } else if (!is_valid_text(request.target)) {
        issues.push_back(make_issue(ManifestIssueCode::invalid_text, path + ".target",
                                    "対象はUTF-8かつ制御文字なしで、上限長以内にしてください"));
    } else {
        // 種類ごとの形式に合わない対象は、実行時に広い範囲へ解釈されないよう拒否する。
        bool format_ok = true;
        std::string message;
        switch (request.kind) {
        case PermissionKind::network:
            format_ok = is_valid_host_name(request.target);
            message =
                "接続先はホスト名（英数字・ハイフン・ドット）で指定してください。ワイルドカードやCIDRは使えません";
            break;
        case PermissionKind::filesystem:
            format_ok = is_valid_absolute_path(request.target);
            message = "対象は絶対パスで指定し、..の要素を含めず、/そのものは指定できません";
            break;
        case PermissionKind::child_process:
        case PermissionKind::native_library:
            format_ok = is_valid_program_name(request.target);
            message = "名前はパス区切り（/ \\）と = を含まない名前で指定してください";
            break;
        case PermissionKind::environment:
            format_ok = is_valid_environment_name(request.target);
            message = "環境変数名は英字かアンダースコアで始まり、英数字とアンダースコアのみで指定してください";
            break;
        case PermissionKind::gpu:
            // 空は既定デバイスを指すため、ここでは空以外の値だけを検査する。
            format_ok = is_valid_gpu_device(request.target);
            message = "デバイス識別子は英数字と . _ : - のみで指定してください";
            break;
        }
        if (!format_ok) {
            issues.push_back(make_issue(ManifestIssueCode::invalid_target, path + ".target", message));
        }
    }
    validate_reason(request.reason, path, issues);
}

/*
{
  "責務": {
    "validate_resource": "資源要求1件の数量・実行環境名・理由を検査する"
  },
  "引数": {
    "request": "検査する資源要求",
    "path": "JSONの場所",
    "issues": "問題の追加先"
  },
  "副作用": {
    "issues": "問題があれば追加する"
  }
}
*/
void validate_resource(const ResourceRequest& request, const std::string& path, std::vector<ManifestIssue>& issues) {
    switch (request.kind) {
    case ResourceKind::cpu_cores:
        if (request.amount < 1 || request.amount > kMaxCpuCores) {
            issues.push_back(make_issue(ManifestIssueCode::invalid_resource_value, path + ".amount",
                                        "CPUコア数は1以上4096以下にしてください"));
        }
        break;
    case ResourceKind::ram_mb:
    case ResourceKind::vram_mb:
        if (request.amount < 1 || request.amount > kMaxMemoryMb) {
            issues.push_back(make_issue(ManifestIssueCode::invalid_resource_value, path + ".amount",
                                        "メモリ量はMB単位で1以上の値にしてください"));
        }
        break;
    case ResourceKind::runtime:
        if (!is_runtime_name(request.runtime)) {
            issues.push_back(make_issue(ManifestIssueCode::invalid_resource_value, path + ".runtime",
                                        "実行環境名は英小文字・数字・._- の1文字以上64文字以下にしてください"));
        }
        if (request.amount != 0) {
            issues.push_back(make_issue(ManifestIssueCode::invalid_resource_value, path + ".amount",
                                        "runtime の資源では数量を指定できません"));
        }
        break;
    }

    // runtime名は runtime 以外では使えない。数量は runtime では使えない。
    if (request.kind != ResourceKind::runtime && !request.runtime.empty()) {
        issues.push_back(make_issue(ManifestIssueCode::invalid_resource_value, path + ".runtime",
                                    "runtime名は runtime 以外の資源には指定できません"));
    }
    validate_reason(request.reason, path, issues);
}

/*
{
  "責務": {
    "parse_permission": "JSONの権限要求1件を読み、未知の項目と型を問題として集める"
  },
  "引数": {
    "node": "権限要求のObject型のJSON値",
    "path": "JSONの場所",
    "issues": "問題の追加先"
  },
  "戻り値": {
    "request": "復元した権限要求。未知の種類ならnullopt"
  },
  "副作用": {
    "issues": "問題があれば追加する"
  }
}
*/
std::optional<PermissionRequest> parse_permission(const JsonValue& node, const std::string& path,
                                                  std::vector<ManifestIssue>& issues) {
    if (node.kind != JsonValue::Kind::Object) {
        issues.push_back(make_issue(ManifestIssueCode::invalid_type, path, "権限要求はobjectである必要があります"));
        return std::nullopt;
    }
    for (const auto& member : node.object) {
        if (member.first != "kind" && member.first != "target" && member.first != "reason") {
            issues.push_back(make_issue(ManifestIssueCode::unknown_field, path + "." + member.first,
                                        "権限要求に未知の項目があります"));
        }
    }

    const JsonValue* kind_node = find_member(node, "kind");
    if (kind_node == nullptr) {
        issues.push_back(make_issue(ManifestIssueCode::missing_field, path + ".kind", "権限の種類は必須です"));
        return std::nullopt;
    }
    if (kind_node->kind != JsonValue::Kind::String) {
        issues.push_back(
            make_issue(ManifestIssueCode::invalid_type, path + ".kind", "権限の種類は文字列である必要があります"));
        return std::nullopt;
    }
    const std::optional<PermissionKind> kind = permission_kind_from_name(kind_node->text);
    if (!kind) {
        issues.push_back(make_issue(ManifestIssueCode::unknown_permission, path + ".kind",
                                    "未知の権限の種類は拒否します: " + kind_node->text));
        return std::nullopt;
    }

    PermissionRequest request;
    request.kind = *kind;
    if (const JsonValue* target = find_member(node, "target")) {
        if (target->kind != JsonValue::Kind::String) {
            issues.push_back(
                make_issue(ManifestIssueCode::invalid_type, path + ".target", "対象は文字列である必要があります"));
        } else {
            request.target = target->text;
        }
    }
    if (const JsonValue* reason = find_member(node, "reason")) {
        if (reason->kind != JsonValue::Kind::String) {
            issues.push_back(
                make_issue(ManifestIssueCode::invalid_type, path + ".reason", "理由は文字列である必要があります"));
        } else {
            request.reason = reason->text;
        }
    }
    return request;
}

/*
{
  "責務": {
    "parse_resource": "JSONの資源要求1件を読み、種類ごとの項目と型を問題として集める"
  },
  "引数": {
    "node": "資源要求のObject型のJSON値",
    "path": "JSONの場所",
    "issues": "問題の追加先"
  },
  "戻り値": {
    "request": "復元した資源要求。解析できない場合はnullopt"
  },
  "副作用": {
    "issues": "問題があれば追加する"
  },
  "補足": [
    "runtime では amount を、それ以外では runtime を未知の項目として扱う"
  ]
}
*/
std::optional<ResourceRequest> parse_resource(const JsonValue& node, const std::string& path,
                                              std::vector<ManifestIssue>& issues) {
    if (node.kind != JsonValue::Kind::Object) {
        issues.push_back(make_issue(ManifestIssueCode::invalid_type, path, "資源要求はobjectである必要があります"));
        return std::nullopt;
    }

    const JsonValue* kind_node = find_member(node, "kind");
    if (kind_node == nullptr) {
        issues.push_back(make_issue(ManifestIssueCode::missing_field, path + ".kind", "資源の種類は必須です"));
        return std::nullopt;
    }
    if (kind_node->kind != JsonValue::Kind::String) {
        issues.push_back(
            make_issue(ManifestIssueCode::invalid_type, path + ".kind", "資源の種類は文字列である必要があります"));
        return std::nullopt;
    }
    const std::optional<ResourceKind> kind = resource_kind_from_name(kind_node->text);
    if (!kind) {
        issues.push_back(make_issue(ManifestIssueCode::unknown_resource, path + ".kind",
                                    "未知の資源の種類は拒否します: " + kind_node->text));
        return std::nullopt;
    }

    // 種類ごとに使える項目が違うため、許可されない項目は未知として扱う。
    const bool is_runtime = *kind == ResourceKind::runtime;
    for (const auto& member : node.object) {
        const std::string& key = member.first;
        const bool allowed = key == "kind" || key == "reason" || (is_runtime ? key == "runtime" : key == "amount");
        if (!allowed) {
            issues.push_back(
                make_issue(ManifestIssueCode::unknown_field, path + "." + key, "この資源の種類では使えない項目です"));
        }
    }

    ResourceRequest request;
    request.kind = *kind;
    if (is_runtime) {
        const JsonValue* runtime = find_member(node, "runtime");
        if (runtime == nullptr) {
            issues.push_back(
                make_issue(ManifestIssueCode::missing_field, path + ".runtime", "runtime の実行環境名は必須です"));
        } else if (runtime->kind != JsonValue::Kind::String) {
            issues.push_back(make_issue(ManifestIssueCode::invalid_type, path + ".runtime",
                                        "実行環境名は文字列である必要があります"));
        } else {
            request.runtime = runtime->text;
        }
    } else {
        const JsonValue* amount = find_member(node, "amount");
        if (amount == nullptr) {
            issues.push_back(make_issue(ManifestIssueCode::missing_field, path + ".amount", "数量は必須です"));
        } else if (amount->kind != JsonValue::Kind::Number) {
            issues.push_back(
                make_issue(ManifestIssueCode::invalid_type, path + ".amount", "数量は数値である必要があります"));
        } else if (!parse_unsigned_integer(amount->text, request.amount)) {
            // 小数・負数・64bit超えは、数量としての意味を持たないため値の不正として扱う。
            issues.push_back(make_issue(ManifestIssueCode::invalid_resource_value, path + ".amount",
                                        "数量は0以上の整数である必要があります"));
        }
    }

    if (const JsonValue* reason = find_member(node, "reason")) {
        if (reason->kind != JsonValue::Kind::String) {
            issues.push_back(
                make_issue(ManifestIssueCode::invalid_type, path + ".reason", "理由は文字列である必要があります"));
        } else {
            request.reason = reason->text;
        }
    }
    return request;
}

/*
{
  "責務": {
    "write_permission": "権限要求1件をJSONオブジェクトとして追加する"
  },
  "引数": {
    "out": "追加先",
    "request": "書き出す権限要求"
  },
  "副作用": {
    "out": "固定の順序（kind, target, reason）でJSONを末尾に追加する"
  }
}
*/
void write_permission(std::string& out, const PermissionRequest& request) {
    out += "{\"kind\":";
    append_json_string(out, permission_kind_name(request.kind));
    out += ",\"target\":";
    append_json_string(out, request.target);
    out += ",\"reason\":";
    append_json_string(out, request.reason);
    out += "}";
}

/*
{
  "責務": {
    "write_resource": "資源要求1件をJSONオブジェクトとして追加する"
  },
  "引数": {
    "out": "追加先",
    "request": "書き出す資源要求"
  },
  "副作用": {
    "out": "種類に応じた項目（amount または runtime）と reason をJSONとして末尾に追加する"
  }
}
*/
void write_resource(std::string& out, const ResourceRequest& request) {
    out += "{\"kind\":";
    append_json_string(out, resource_kind_name(request.kind));
    if (request.kind == ResourceKind::runtime) {
        out += ",\"runtime\":";
        append_json_string(out, request.runtime);
    } else {
        out += ",\"amount\":";
        out += std::to_string(request.amount);
    }
    out += ",\"reason\":";
    append_json_string(out, request.reason);
    out += "}";
}

} // namespace

/*
{
  "責務": {
    "permission_kind_name": "権限の種類をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "kind": "変換する権限の種類"
  },
  "戻り値": {
    "name": "network 等の固定名。未知の値では空文字列"
  },
  "処理": [
    "各enum値を固定の名前に対応付ける"
  ]
}
*/
std::string_view permission_kind_name(PermissionKind kind) noexcept {
    switch (kind) {
    case PermissionKind::network:
        return "network";
    case PermissionKind::filesystem:
        return "filesystem";
    case PermissionKind::child_process:
        return "child_process";
    case PermissionKind::native_library:
        return "native_library";
    case PermissionKind::environment:
        return "environment";
    case PermissionKind::gpu:
        return "gpu";
    }
    return "";
}

/*
{
  "責務": {
    "resource_kind_name": "資源の種類をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "kind": "変換する資源の種類"
  },
  "戻り値": {
    "name": "cpu_cores 等の固定名。未知の値では空文字列"
  },
  "処理": [
    "各enum値を固定の名前に対応付ける"
  ]
}
*/
std::string_view resource_kind_name(ResourceKind kind) noexcept {
    switch (kind) {
    case ResourceKind::cpu_cores:
        return "cpu_cores";
    case ResourceKind::ram_mb:
        return "ram_mb";
    case ResourceKind::vram_mb:
        return "vram_mb";
    case ResourceKind::runtime:
        return "runtime";
    }
    return "";
}

/*
{
  "責務": {
    "manifest_issue_code_name": "問題の種類を安定したcode文字列へ変換する"
  },
  "引数": {
    "code": "変換する問題の種類"
  },
  "戻り値": {
    "name": "invalid_json 等の固定名"
  }
}
*/
std::string_view manifest_issue_code_name(ManifestIssueCode code) noexcept {
    switch (code) {
    case ManifestIssueCode::invalid_json:
        return "invalid_json";
    case ManifestIssueCode::unsupported_schema:
        return "unsupported_schema";
    case ManifestIssueCode::unsupported_version:
        return "unsupported_version";
    case ManifestIssueCode::unknown_field:
        return "unknown_field";
    case ManifestIssueCode::unknown_permission:
        return "unknown_permission";
    case ManifestIssueCode::unknown_resource:
        return "unknown_resource";
    case ManifestIssueCode::missing_field:
        return "missing_field";
    case ManifestIssueCode::invalid_type:
        return "invalid_type";
    case ManifestIssueCode::missing_reason:
        return "missing_reason";
    case ManifestIssueCode::invalid_target:
        return "invalid_target";
    case ManifestIssueCode::invalid_text:
        return "invalid_text";
    case ManifestIssueCode::invalid_resource_value:
        return "invalid_resource_value";
    case ManifestIssueCode::duplicate_entry:
        return "duplicate_entry";
    }
    return "";
}

/*
{
  "責務": {
    "validate_manifest_permissions": "権限・資源の宣言を検査し、見つかった問題を全て返す"
  },
  "引数": {
    "manifest": "検査するmanifest"
  },
  "戻り値": {
    "issues": "問題一覧。問題がなければ空"
  },
  "処理": [
    "権限の対象と理由、重複、UTF-8と制御文字を検査する",
    "資源の数量の範囲、runtime名、理由、重複を検査する"
  ]
}
*/
std::vector<ManifestIssue> validate_manifest_permissions(const ManifestPermissions& manifest) {
    std::vector<ManifestIssue> issues;

    // 同じ種類・対象の権限が2回あると、どの理由を採用するか決められないので拒否する。
    std::set<std::pair<PermissionKind, std::string>> seen_permissions;
    bool gpu_seen = false;
    for (std::size_t index = 0; index < manifest.permissions.size(); ++index) {
        const PermissionRequest& request = manifest.permissions[index];
        const std::string path = "$.permissions[" + std::to_string(index) + "]";
        // 同じ種類と対象の重複は1件だけ報告する。ネットワークのホスト名は大文字小文字を区別しない
        const std::string target_key =
            request.kind == PermissionKind::network ? to_lower_ascii_copy(request.target) : request.target;
        if (!seen_permissions.insert({request.kind, target_key}).second) {
            issues.push_back(
                make_issue(ManifestIssueCode::duplicate_entry, path, "同じ種類と対象の権限が重複しています"));
        } else if (request.kind == PermissionKind::gpu && gpu_seen) {
            // gpu の対象は1つの既定デバイスしか表せないため、対象が違う2件目も拒否する（黙って上書きしない）
            issues.push_back(make_issue(ManifestIssueCode::duplicate_entry, path, "gpu の権限は1件だけ指定できます"));
        }
        if (request.kind == PermissionKind::gpu) {
            gpu_seen = true;
        }
        validate_permission(request, path, issues);
    }

    // 同じ種類の資源が2回あると、数量の合計か上書きかが曖昧になるので拒否する。
    std::set<ResourceKind> seen_resources;
    for (std::size_t index = 0; index < manifest.resources.size(); ++index) {
        const ResourceRequest& request = manifest.resources[index];
        const std::string path = "$.resources[" + std::to_string(index) + "]";
        if (!seen_resources.insert(request.kind).second) {
            issues.push_back(make_issue(ManifestIssueCode::duplicate_entry, path, "同じ種類の資源が重複しています"));
        }
        validate_resource(request, path, issues);
    }
    return issues;
}

/*
{
  "責務": {
    "serialize_manifest_permissions": "検証済みのmanifestを固定の順序のJSONへ変換する"
  },
  "引数": {
    "manifest": "JSON化するmanifest"
  },
  "戻り値": {
    "json": "schema・version・permissions・resources を持つJSON文字列"
  },
  "処理": [
    "validate_manifest_permissions で検査する",
    "固定の順序でJSONを組み立てる"
  ],
  "エラー": {
    "ManifestPermissionsError": "検査で問題が見つかった場合"
  }
}
*/
std::string serialize_manifest_permissions(const ManifestPermissions& manifest) {
    std::vector<ManifestIssue> issues = validate_manifest_permissions(manifest);
    if (!issues.empty()) {
        throw ManifestPermissionsError("manifest permissions are invalid", std::move(issues));
    }

    std::string out = "{\"schema\":";
    append_json_string(out, kManifestPermissionsSchema);
    out += ",\"version\":";
    out += std::to_string(kManifestPermissionsVersion);

    out += ",\"permissions\":[";
    for (std::size_t index = 0; index < manifest.permissions.size(); ++index) {
        if (index > 0)
            out.push_back(',');
        write_permission(out, manifest.permissions[index]);
    }

    out += "],\"resources\":[";
    for (std::size_t index = 0; index < manifest.resources.size(); ++index) {
        if (index > 0)
            out.push_back(',');
        write_resource(out, manifest.resources[index]);
    }
    out += "]}";
    return out;
}

/*
{
  "責務": {
    "deserialize_manifest_permissions": "JSONからmanifestを復元し、構造と値を検査する"
  },
  "引数": {
    "json": "読み込むmanifest JSON"
  },
  "戻り値": {
    "manifest": "復元して検査済みのmanifest"
  },
  "処理": [
    "JSON構文を解析し、ルートがobjectであることを確認する",
    "schema名と版番号を確認し、未対応ならすぐに拒否する",
    "未知の項目、型、権限・資源の種類を検査しながら復元する",
    "復元したmanifestをvalidate_manifest_permissionsで検査する"
  ],
  "エラー": {
    "ManifestPermissionsError": "構文、schema、版、型、値、重複などの問題が1件でもある場合（issuesに全件を入れる）"
  }
}
*/
ManifestPermissions deserialize_manifest_permissions(std::string_view json) {
    const JsonValue root = JsonParser(json).parse();
    if (root.kind != JsonValue::Kind::Object) {
        throw ManifestPermissionsError(
            "manifest must be a JSON object",
            {make_issue(ManifestIssueCode::invalid_type, "$", "manifestはobjectである必要があります")});
    }

    // schema名と版は、中身を解釈する前に確認する。未対応の形式を部分的に読まないため。
    const JsonValue* schema = find_member(root, "schema");
    if (schema == nullptr || schema->kind != JsonValue::Kind::String) {
        throw ManifestPermissionsError("schema must be a string", {make_issue(ManifestIssueCode::missing_field,
                                                                              "$.schema", "schemaは文字列で必須です")});
    }
    if (schema->text != kManifestPermissionsSchema) {
        throw ManifestPermissionsError(
            "unsupported schema",
            {make_issue(ManifestIssueCode::unsupported_schema, "$.schema", "未対応のschemaです: " + schema->text)});
    }

    const JsonValue* version = find_member(root, "version");
    if (version == nullptr) {
        throw ManifestPermissionsError("version is required", {make_issue(ManifestIssueCode::missing_field, "$.version",
                                                                          "versionは整数で必須です")});
    }
    if (version->kind != JsonValue::Kind::Number) {
        throw ManifestPermissionsError(
            "version must be an integer",
            {make_issue(ManifestIssueCode::invalid_type, "$.version", "versionは整数である必要があります")});
    }
    std::uint64_t parsed_version = 0;
    if (!parse_unsigned_integer(version->text, parsed_version)) {
        throw ManifestPermissionsError(
            "version must be an integer",
            {make_issue(ManifestIssueCode::invalid_type, "$.version", "versionは整数である必要があります")});
    }
    if (parsed_version != static_cast<std::uint64_t>(kManifestPermissionsVersion)) {
        throw ManifestPermissionsError(
            "unsupported version",
            {make_issue(ManifestIssueCode::unsupported_version, "$.version", "未対応のversionです: " + version->text)});
    }

    std::vector<ManifestIssue> issues;
    for (const auto& member : root.object) {
        const std::string& key = member.first;
        if (key != "schema" && key != "version" && key != "permissions" && key != "resources") {
            issues.push_back(
                make_issue(ManifestIssueCode::unknown_field, "$." + key, "manifestに未知の項目があります"));
        }
    }

    ManifestPermissions manifest;
    // 詰めた配列の添字から元のJSONの添字へ戻すための対応表
    std::vector<std::size_t> permission_origin;
    std::vector<std::size_t> resource_origin;

    // 配列は必須。型が違う場合は要素を読まずに問題として記録する。
    const JsonValue* permissions = find_member(root, "permissions");
    if (permissions == nullptr) {
        issues.push_back(make_issue(ManifestIssueCode::missing_field, "$.permissions", "permissionsは必須です"));
    } else if (permissions->kind != JsonValue::Kind::Array) {
        issues.push_back(
            make_issue(ManifestIssueCode::invalid_type, "$.permissions", "permissionsは配列である必要があります"));
    } else {
        for (std::size_t index = 0; index < permissions->array.size(); ++index) {
            const std::string path = "$.permissions[" + std::to_string(index) + "]";
            if (auto request = parse_permission(permissions->array[index], path, issues)) {
                manifest.permissions.push_back(std::move(*request));
                permission_origin.push_back(index);
            }
        }
    }

    const JsonValue* resources = find_member(root, "resources");
    if (resources == nullptr) {
        issues.push_back(make_issue(ManifestIssueCode::missing_field, "$.resources", "resourcesは必須です"));
    } else if (resources->kind != JsonValue::Kind::Array) {
        issues.push_back(
            make_issue(ManifestIssueCode::invalid_type, "$.resources", "resourcesは配列である必要があります"));
    } else {
        for (std::size_t index = 0; index < resources->array.size(); ++index) {
            const std::string path = "$.resources[" + std::to_string(index) + "]";
            if (auto request = parse_resource(resources->array[index], path, issues)) {
                manifest.resources.push_back(std::move(*request));
                resource_origin.push_back(index);
            }
        }
    }

    // 構造の問題と値の問題を一緒に返し、利用者が1回で直せるようにする。
    std::vector<ManifestIssue> value_issues = validate_manifest_permissions(manifest);
    for (ManifestIssue& issue : value_issues) {
        remap_index(issue.path, "$.permissions[", permission_origin);
        remap_index(issue.path, "$.resources[", resource_origin);
    }
    issues.insert(issues.end(), value_issues.begin(), value_issues.end());
    if (!issues.empty()) {
        throw ManifestPermissionsError("manifest permissions are invalid", std::move(issues));
    }
    return manifest;
}

} // namespace kadoka::shogi::ai_package
