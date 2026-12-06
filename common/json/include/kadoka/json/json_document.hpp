#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::json {

/*
{
  "責務": {
    "Kind": "JSON値の種類を表す"
  },
  "値": {
    "Null": "null",
    "Boolean": "true または false",
    "Number": "JSONの数値（字句は生の表記のまま保持する）",
    "String": "JSONの文字列（エスケープは復号済み）",
    "Array": "JSON配列",
    "Object": "JSONオブジェクト（キーの出現順に保持し、キーの重複は解析時に拒否する）"
  }
}
*/
enum class Kind : std::uint8_t {
    Null,
    Boolean,
    Number,
    String,
    Array,
    Object,
};

/*
{
  "責務": {
    "Node": "解析したJSON値を種類ごとの欄に保持する木のノード"
  },
  "フィールド": {
    "kind": "値の種類",
    "boolean": "Boolean の値",
    "text": "String の復号済み文字列、または Number の生の字句",
    "keys": "Object のキー（values と同じ位置に対応する）",
    "values": "Object の値、または Array の要素",
    "begin": "値を読み始めた位置（入力上のバイト位置。直前の空白を含む）",
    "end": "値の終了位置（入力上のバイト位置。この位置は含まない）"
  },
  "補足": [
    "Array の要素は values に入り、keys は空のままにする",
    "Object のキーは keys と values の同じ添字で対応し、重複は解析時に拒否される"
  ]
}
*/
struct Node {
    Kind kind{Kind::Null};
    bool boolean{false};
    std::string text{};
    std::vector<std::string> keys{};
    std::vector<Node> values{};
    std::size_t begin{0};
    std::size_t end{0};

    /*
    {
      "責務": {
        "find": "Object から指定したキーの値を探す"
      },
      "引数": {
        "key": "探すキー"
      },
      "戻り値": {
        "node": "見つかった値へのポインタ。無ければ nullptr"
      },
      "副作用": {
        "なし": "外部状態を使わない"
      }
    }
    */
    [[nodiscard]] const Node* find(std::string_view key) const noexcept {
        if (kind != Kind::Object) {
            return nullptr;
        }
        for (std::size_t index = 0; index < keys.size(); ++index) {
            if (keys[index] == key) {
                return &values[index];
            }
        }
        return nullptr;
    }
};

/*
{
  "責務": {
    "ParseOptions": "解析の上限と、版ごとに異なる受理規則を指定する"
  },
  "フィールド": {
    "max_depth": "入れ子のコンテナ（配列・オブジェクト）の上限。トップレベルのコンテナを1とする",
    "max_input_bytes": "解析する入力の上限（バイト）。超える場合は構文を読まずに拒否する",
    "ascii_unicode_escapes_only": "真なら \\uXXXX のうち ASCII（0x00-0x7F）以外を拒否する",
    "require_valid_utf8": "真なら入力全体の不正な UTF-8 を拒否する（既定は真）"
  },
  "補足": [
    "重複キー・制御文字・先頭0の数値・末尾の余分な文字は、どの版でも常に拒否する"
  ]
}
*/
struct ParseOptions {
    std::size_t max_depth{64};
    std::size_t max_input_bytes{std::numeric_limits<std::size_t>::max()};
    bool ascii_unicode_escapes_only{false};
    bool require_valid_utf8{true};
};

/*
{
  "責務": "入力のバイト列が UTF-8 として正しいかを検査し、最初の不正な位置を返す",
  "引数": {
    "bytes": "検査するバイト列"
  },
  "戻り値": {
    "offset": "最初に不正なバイトの位置。正しければ std::string_view::npos"
  },
  "補足": "過長形式・サロゲート（U+D800-U+DFFF）・U+10FFFF を超える形式を拒否する"
}
*/
inline std::size_t first_invalid_utf8_offset(std::string_view bytes) noexcept {
    std::size_t index = 0;
    while (index < bytes.size()) {
        const auto lead = static_cast<unsigned char>(bytes[index]);
        if (lead <= 0x7FU) {
            ++index;
            continue;
        }
        std::size_t length = 0;
        // 2バイト目の許容範囲。E0・ED・F0・F4 だけは範囲を狭める
        unsigned char second_low = 0x80U;
        unsigned char second_high = 0xBFU;
        if (lead >= 0xC2U && lead <= 0xDFU) {
            length = 2;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            length = 3;
            if (lead == 0xE0U)
                second_low = 0xA0U;
            if (lead == 0xEDU)
                second_high = 0x9FU;
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            length = 4;
            if (lead == 0xF0U)
                second_low = 0x90U;
            if (lead == 0xF4U)
                second_high = 0x8FU;
        } else {
            return index;
        }
        if (index + length > bytes.size()) {
            return index;
        }
        for (std::size_t k = 1; k < length; ++k) {
            const auto byte = static_cast<unsigned char>(bytes[index + k]);
            const unsigned char low = (k == 1) ? second_low : 0x80U;
            const unsigned char high = (k == 1) ? second_high : 0xBFU;
            if (byte < low || byte > high) {
                return index;
            }
        }
        index += length;
    }
    return std::string_view::npos;
}

/*
{
  "責務": "構文エラーの種類。呼び出し側が自分の版のエラーコードへ対応づけるために使う",
  "値": {
    "Syntax": "構文の誤り（既定）",
    "DuplicateKey": "オブジェクト内のキーの重複",
    "InputTooLarge": "入力が max_input_bytes を超えた",
    "NestingTooDeep": "入れ子が max_depth を超えた",
    "InvalidUtf8": "入力に不正な UTF-8 のバイト列がある"
  }
}
*/
enum class ParseErrorKind : std::uint8_t {
    Syntax,
    DuplicateKey,
    InputTooLarge,
    NestingTooDeep,
    InvalidUtf8,
};

/*
{
  "責務": {
    "ParseError": "JSON構文の誤りを、位置と説明つきで報告する例外"
  },
  "フィールド": {
    "offset_": "誤りを見つけたバイト位置",
    "message_": "誤りの説明（英語の短い語句）"
  },
  "補足": [
    "呼び出し側は、この例外を自分の版のエラー型へ変換して投げ直す"
  ]
}
*/
class ParseError : public std::runtime_error {
  public:
    /*
    {
      "責務": "構文エラーの例外を作る",
      "引数": {
        "offset": "誤りの位置（バイト）",
        "message": "誤りの説明"
      },
      "副作用": "なし"
    }
    */
    ParseError(std::size_t offset, const std::string& message, ParseErrorKind kind = ParseErrorKind::Syntax)
        : std::runtime_error("invalid JSON at byte " + std::to_string(offset) + ": " + message), offset_(offset),
          message_(message), kind_(kind) {}

    /*
    {
      "責務": "構文エラーの種類を返す",
      "戻り値": {
        "kind": "誤りの種類"
      },
      "副作用": "なし"
    }
    */
    [[nodiscard]] ParseErrorKind kind() const noexcept {
        return kind_;
    }

    /*
    {
      "責務": "誤りの位置（バイト）を返す",
      "戻り値": {
        "offset": "誤りの位置"
      },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::size_t offset() const noexcept {
        return offset_;
    }

    /*
    {
      "責務": "誤りの説明を返す",
      "戻り値": {
        "message": "誤りの説明"
      },
      "副作用": "なし"
    }
    */
    [[nodiscard]] const std::string& message() const noexcept {
        return message_;
    }

  private:
    std::size_t offset_;
    std::string message_;
    ParseErrorKind kind_{ParseErrorKind::Syntax};
};

namespace detail {

/*
{
  "責務": {
    "Parser": "UTF-8のJSON文字列を再帰下降で解析する（すべての解析器で共通の字句規則）"
  },
  "フィールド": {
    "input_": "解析対象の文字列（所有しない）",
    "pos_": "現在の読み取り位置（バイト）",
    "options_": "解析の上限と受理規則"
  },
  "処理": [
    "空白を読み飛ばす",
    "値を種類ごとに解析する",
    "コンテナの入れ子の深さを上限と照合する",
    "末尾に余分な文字がないことを確認する"
  ]
}
*/
class Parser {
  public:
    /*
    {
      "責務": "読み取り器を作る",
      "引数": {
        "input": "解析する文字列",
        "options": "解析の上限と受理規則"
      },
      "副作用": "なし"
    }
    */
    Parser(std::string_view input, const ParseOptions& options) : input_(input), options_(options) {}

    /*
    {
      "責務": "入力全体を1つのJSON値として解析する",
      "処理": [
        "入力サイズの上限を確かめる",
        "前後の空白を読み飛ばして値を解析する",
        "残りが無いことを確認する"
      ],
      "戻り値": {
        "node": "解析したJSON値"
      },
      "エラー": {
        "ParseError": "構文が不正、上限超過、または末尾に余分な文字がある"
      }
    }
    */
    Node parse() {
        if (input_.size() > options_.max_input_bytes) {
            throw ParseError(0, "input exceeds the size limit", ParseErrorKind::InputTooLarge);
        }
        // 文字列の中だけでなく、入力全体の不正なバイト列を先に拒否する
        if (options_.require_valid_utf8) {
            const std::size_t bad = first_invalid_utf8_offset(input_);
            if (bad != std::string_view::npos) {
                throw ParseError(bad, "invalid UTF-8 byte sequence", ParseErrorKind::InvalidUtf8);
            }
        }
        skip_ws();
        Node value = parse_value(0);
        skip_ws();
        if (pos_ != input_.size()) {
            fail("trailing JSON data");
        }
        return value;
    }

  private:
    /*
    {
      "責務": "現在位置で構文エラーを投げる",
      "引数": {
        "message": "誤りの説明"
      },
      "エラー": {
        "ParseError": "常に投げる"
      }
    }
    */
    [[noreturn]] void fail(const std::string& message, ParseErrorKind kind = ParseErrorKind::Syntax) const {
        throw ParseError(pos_, message, kind);
    }

    /*
    {
      "責務": "JSONの空白（空白・タブ・改行・復帰）を読み飛ばす",
      "副作用": {
        "pos_": "空白の後ろまで進める"
      }
    }
    */
    void skip_ws() {
        while (pos_ < input_.size()) {
            const char ch = input_[pos_];
            if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
                break;
            }
            ++pos_;
        }
    }

    /*
    {
      "責務": "期待する1文字があれば読み進める",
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
      "責務": "期待する1文字を必ず読む",
      "引数": {
        "expected": "期待する文字"
      },
      "副作用": {
        "pos_": "一致すれば1つ進める"
      },
      "エラー": {
        "ParseError": "一致しない場合"
      }
    }
    */
    void expect(char expected) {
        if (!consume(expected)) {
            fail("unexpected token");
        }
    }

    /*
    {
      "責務": "次のJSON値を種類ごとに解析する",
      "引数": {
        "depth": "この値を囲むコンテナの数"
      },
      "戻り値": {
        "node": "解析したJSON値"
      },
      "エラー": {
        "ParseError": "値として不正"
      }
    }
    */
    /*
    {
      "責務": "次の位置の値を読み、入力上の開始と終了の位置を記録する",
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "読んだ値（begin と end に入力上の範囲を持つ）"
      },
      "エラー": {
        "ParseError": "構文が不正、または上限を超える"
      }
    }
    */
    Node parse_value(std::size_t depth) {
        const std::size_t start = pos_;
        skip_ws();
        Node value = parse_value_body(depth);
        value.begin = start;
        value.end = pos_;
        return value;
    }

    /*
    {
      "責務": "値の本体を、先頭文字で振り分けて読む（範囲の記録は parse_value が行う）",
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "読んだ値"
      }
    }
    */
    Node parse_value_body(std::size_t depth) {
        skip_ws();
        if (pos_ >= input_.size()) {
            fail("missing value");
        }
        const char ch = input_[pos_];
        switch (ch) {
        case 'n':
            return parse_literal("null", Kind::Null, false);
        case 't':
            return parse_literal("true", Kind::Boolean, true);
        case 'f':
            return parse_literal("false", Kind::Boolean, false);
        case '"': {
            Node value;
            value.kind = Kind::String;
            value.text = parse_string();
            return value;
        }
        case '{':
            return parse_object(depth + 1);
        case '[':
            return parse_array(depth + 1);
        default:
            if (ch == '-' || is_digit(ch)) {
                return parse_number();
            }
            fail("unknown value");
        }
    }

    /*
    {
      "責務": "null・true・false の固定の字句を読む",
      "引数": {
        "literal": "期待する字句",
        "kind": "作る値の種類",
        "boolean": "Boolean の場合の値"
      },
      "戻り値": {
        "node": "読んだ字句に対応する値"
      },
      "エラー": {
        "ParseError": "字句が一致しない"
      }
    }
    */
    Node parse_literal(std::string_view literal, Kind kind, bool boolean) {
        if (input_.substr(pos_, literal.size()) != literal) {
            fail("invalid literal");
        }
        pos_ += literal.size();
        Node value;
        value.kind = kind;
        value.boolean = boolean;
        return value;
    }

    /*
    {
      "責務": "ASCIIの10進数字かを判定する",
      "引数": {
        "ch": "判定する文字"
      },
      "戻り値": {
        "digit": "0から9ならtrue"
      }
    }
    */
    static bool is_digit(char ch) noexcept {
        return ch >= '0' && ch <= '9';
    }

    /*
    {
      "責務": "JSONの数値の字句を文法どおりに読み、生の字句を保持する",
      "処理": [
        "符号を読む",
        "整数部は0だけ、または1から9で始まる数字列にする（先頭0は拒否する）",
        "小数部と指数部があれば、それぞれ数字を必須として読む"
      ],
      "戻り値": {
        "node": "Number 型で、text に生の字句を入れた値"
      },
      "エラー": {
        "ParseError": "数値の文法に合わない、または先頭に0を付けた整数"
      }
    }
    */
    Node parse_number() {
        const std::size_t start = pos_;
        consume('-');
        if (pos_ >= input_.size()) {
            fail("invalid number");
        }
        if (input_[pos_] == '0') {
            ++pos_;
            if (pos_ < input_.size() && is_digit(input_[pos_])) {
                fail("leading zero in number");
            }
        } else if (input_[pos_] >= '1' && input_[pos_] <= '9') {
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        } else {
            fail("invalid number");
        }
        if (consume('.')) {
            if (pos_ >= input_.size() || !is_digit(input_[pos_])) {
                fail("invalid fraction");
            }
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        }
        if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= input_.size() || !is_digit(input_[pos_])) {
                fail("invalid exponent");
            }
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        }
        Node value;
        value.kind = Kind::Number;
        value.text = std::string(input_.substr(start, pos_ - start));
        return value;
    }

    /*
    {
      "責務": "\\u の後の4桁の16進数を読む",
      "戻り値": {
        "code_unit": "読んだ16進数の値"
      },
      "副作用": {
        "pos_": "4文字進める"
      },
      "エラー": {
        "ParseError": "4桁の16進数でない"
      }
    }
    */
    std::uint32_t parse_hex4() {
        if (input_.size() - pos_ < 4) {
            fail("short unicode escape");
        }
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
      "責務": "Unicodeのコードポイントを UTF-8 の byte 列として追加する",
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
      "責務": "JSON文字列を読み、エスケープを復元して返す",
      "処理": [
        "通常の文字を追加する（0x20未満の制御文字は拒否する）",
        "エスケープを対応する文字に置き換える",
        "\\u は上位と下位のサロゲートを1つのコードポイントにする",
        "ascii_unicode_escapes_only が真なら ASCII 以外の \\u を拒否する"
      ],
      "戻り値": {
        "text": "復元したUTF-8文字列"
      },
      "エラー": {
        "ParseError": "閉じていない、制御文字がある、エスケープが不正、サロゲートが不正"
      }
    }
    */
    std::string parse_string() {
        expect('"');
        std::string result;
        while (true) {
            if (pos_ >= input_.size()) {
                fail("unterminated string");
            }
            const auto ch = static_cast<unsigned char>(input_[pos_++]);
            if (ch == '"') {
                break;
            }
            if (ch < 0x20U) {
                fail("control character in string");
            }
            if (ch != '\\') {
                result.push_back(static_cast<char>(ch));
                continue;
            }
            if (pos_ >= input_.size()) {
                fail("unterminated escape");
            }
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
                if (options_.ascii_unicode_escapes_only && cp >= 0x80U) {
                    fail("non-ASCII unicode escape is not supported");
                }
                // 上位サロゲートは直後に下位サロゲートが必要。単独のサロゲートは不正。
                if (cp >= 0xD800U && cp <= 0xDBFFU) {
                    if (input_.size() - pos_ < 2 || input_[pos_] != '\\' || input_[pos_ + 1] != 'u') {
                        fail("lone surrogate");
                    }
                    pos_ += 2;
                    const std::uint32_t low = parse_hex4();
                    if (low < 0xDC00U || low > 0xDFFFU) {
                        fail("invalid surrogate pair");
                    }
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
      "責務": "JSONオブジェクトを読み、キーの重複を拒否する",
      "引数": {
        "depth": "このオブジェクトを含めた入れ子の数"
      },
      "戻り値": {
        "node": "Object 型の値"
      },
      "エラー": {
        "ParseError": "構文が不正、入れ子が上限を超える、またはキーが重複する"
      }
    }
    */
    Node parse_object(std::size_t depth) {
        if (depth > options_.max_depth) {
            fail("nesting is too deep", ParseErrorKind::NestingTooDeep);
        }
        expect('{');
        Node value;
        value.kind = Kind::Object;
        skip_ws();
        if (consume('}')) {
            return value;
        }
        // キーの重複検査は集合で行い、キー数に対して二乗の計算量にしない
        std::set<std::string> seen_keys;
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            expect(':');
            Node member = parse_value(depth);
            if (!seen_keys.insert(key).second) {
                fail("duplicate key", ParseErrorKind::DuplicateKey);
            }
            value.keys.push_back(std::move(key));
            value.values.push_back(std::move(member));
            skip_ws();
            if (consume(',')) {
                continue;
            }
            expect('}');
            break;
        }
        return value;
    }

    /*
    {
      "責務": "JSON配列を読む",
      "引数": {
        "depth": "この配列を含めた入れ子の数"
      },
      "戻り値": {
        "node": "Array 型の値"
      },
      "エラー": {
        "ParseError": "構文が不正、または入れ子が上限を超える"
      }
    }
    */
    Node parse_array(std::size_t depth) {
        if (depth > options_.max_depth) {
            fail("nesting is too deep", ParseErrorKind::NestingTooDeep);
        }
        expect('[');
        Node value;
        value.kind = Kind::Array;
        skip_ws();
        if (consume(']')) {
            return value;
        }
        while (true) {
            value.values.push_back(parse_value(depth));
            skip_ws();
            if (consume(',')) {
                continue;
            }
            expect(']');
            break;
        }
        return value;
    }

    std::string_view input_;
    ParseOptions options_;
    std::size_t pos_{0};
};

} // namespace detail

/*
{
  "責務": {
    "parse": "UTF-8のJSON文字列を1つの値として解析する"
  },
  "引数": {
    "input": "解析する文字列",
    "options": "解析の上限と受理規則"
  },
  "処理": [
    "入力サイズの上限を確かめ、構文を読む",
    "重複キー・制御文字・先頭0の数値・末尾の余分な文字を拒否する"
  ],
  "戻り値": {
    "node": "解析したJSON値"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "ParseError": "構文・上限・受理規則のいずれかに違反する"
  }
}
*/
inline Node parse(std::string_view input, const ParseOptions& options = {}) {
    detail::Parser parser(input, options);
    return parser.parse();
}

} // namespace kadoka::shogi::json
