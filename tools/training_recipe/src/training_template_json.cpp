#include "kadoka/dataset/dataset_recipe_resolver.hpp"
#include "kadoka/training/training_template_registry.hpp"
#include "training_template_internal.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::training {
namespace {
/*
{
  "責務": {
    "JsonValue": "構文解析済みのJSON値を木構造で保持する"
  },
  "フィールド": {
    "kind": "値の種類",
    "boolean": "真偽値",
    "number": "数値",
    "text": "文字列",
    "items": "配列の要素",
    "keys": "オブジェクトのキー",
    "values": "オブジェクトの値。keysと添字が対応する"
  },
  "補足": [
    "重複キーは解析時に拒否する"
  ]
}
*/
struct JsonValue {
    JsonKind kind{JsonKind::Null};
    bool boolean{false};
    double number{0.0};
    std::string text{};
    std::vector<JsonValue> items{};
    std::vector<std::string> keys{};
    std::vector<JsonValue> values{};
};

/*
{
  "責務": {
    "JsonParser": "JSON文字列を再帰下降で解析し、JsonValueの木を作る"
  },
  "フィールド": {
    "text_": "入力全体",
    "pos_": "現在の読み取り位置"
  },
  "補足": [
    "入れ子はkMaxJsonDepthまで受け付ける",
    "ファイルやネットワークには触れない"
  ]
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": {
        "JsonParser": "入力文字列を保持して解析の準備をする"
      },
      "処理": [
        "入力を保存し、読み取り位置を先頭にする"
      ],
      "引数": {
        "text": "解析する文字列（呼び出し中は生存していること）"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    explicit JsonParser(std::string_view text) : text_(text) {}

    /*
    {
      "責務": {
        "parse_document": "入力全体を1つのJSON値として解析する"
      },
      "処理": [
        "空白を読み飛ばして値を解析する",
        "末尾に余分な文字がないことを確認する"
      ],
      "戻り値": {
        "JsonValue": "解析したルート値"
      },
      "副作用": {
        "pos_": "読み取り位置を進める"
      },
      "エラー": {
        "MalformedJson": "構文が不正なとき"
      }
    }
    */
    JsonValue parse_document() {
        skip_whitespace();
        JsonValue root = parse_value(0);
        skip_whitespace();
        if (pos_ != text_.size())
            fail("JSONの末尾に余分な文字があります");
        return root;
    }

  private:
    /*
    {
      "責務": {
        "fail": "構文不正を理由と位置つきでMalformedJsonとして送出する"
      },
      "引数": {
        "reason": "日本語の理由"
      },
      "戻り値": {
        "void": "返らない"
      },
      "エラー": {
        "MalformedJson": "常に送出する"
      }
    }
    */
    [[noreturn]] void fail(const std::string& reason) const {
        throw_registry_error(TemplateRegistryErrorCode::MalformedJson, "",
                             reason + "（位置 " + std::to_string(pos_) + "）");
    }

    /*
    {
      "責務": {
        "peek": "現在位置の文字を読むが進めない"
      },
      "戻り値": {
        "char": "現在の文字。末尾なら終端記号として'\\0'"
      }
    }
    */
    [[nodiscard]] char peek() const {
        return pos_ < text_.size() ? text_[pos_] : '\0';
    }

    /*
    {
      "責務": {
        "next_char": "現在位置の文字を読み、位置を1つ進める"
      },
      "戻り値": {
        "char": "読んだ文字"
      },
      "副作用": {
        "pos_": "1つ進める"
      },
      "エラー": {
        "MalformedJson": "末尾に達しているとき"
      }
    }
    */
    char next_char() {
        if (pos_ >= text_.size())
            fail("入力が途中で終わっています");
        return text_[pos_++];
    }

    /*
    {
      "責務": {
        "skip_whitespace": "JSONの空白文字（空白・タブ・改行・復帰）を読み飛ばす"
      },
      "副作用": {
        "pos_": "空白の分だけ進める"
      }
    }
    */
    void skip_whitespace() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r'))
            ++pos_;
    }

    /*
    {
      "責務": {
        "parse_value": "現在位置の値（オブジェクト・配列・文字列・真偽・null・数値）を解析する"
      },
      "処理": [
        "入れ子の深さを確認する",
        "先頭文字で値の種類を決める"
      ],
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "JsonValue": "解析した値"
      },
      "副作用": {
        "pos_": "値の末尾まで進める"
      },
      "エラー": {
        "MalformedJson": "想定しない文字や深すぎる入れ子のとき"
      }
    }
    */
    JsonValue parse_value(std::size_t depth) {
        if (depth > kMaxJsonDepth)
            fail("入れ子が深すぎます");
        skip_whitespace();
        if (pos_ >= text_.size())
            fail("値がありません");
        const char c = text_[pos_];
        if (c == '{')
            return parse_object(depth);
        if (c == '[')
            return parse_array(depth);
        if (c == '"') {
            JsonValue value;
            value.kind = JsonKind::String;
            value.text = parse_string();
            return value;
        }
        if (c == 't' || c == 'f' || c == 'n')
            return parse_keyword();
        if (c == '-' || (c >= '0' && c <= '9'))
            return parse_number();
        fail("想定しない文字です");
    }

    /*
    {
      "責務": {
        "match": "現在位置が指定の語と一致すれば読み進める"
      },
      "引数": {
        "word": "照合する語"
      },
      "戻り値": {
        "bool": "一致して読み進めたらtrue"
      },
      "副作用": {
        "pos_": "一致したとき語の長さだけ進める"
      }
    }
    */
    bool match(std::string_view word) {
        if (text_.substr(pos_, word.size()) != word)
            return false;
        pos_ += word.size();
        return true;
    }

    /*
    {
      "責務": {
        "parse_keyword": "true・false・nullのいずれかを解析する"
      },
      "処理": [
        "3語を順に照合する",
        "一致しなければ構文不正とする"
      ],
      "戻り値": {
        "JsonValue": "真偽値またはnullの値"
      },
      "副作用": {
        "pos_": "語の末尾まで進める"
      },
      "エラー": {
        "MalformedJson": "3語のどれにも一致しないとき"
      }
    }
    */
    JsonValue parse_keyword() {
        JsonValue value;
        if (match("true")) {
            value.kind = JsonKind::Boolean;
            value.boolean = true;
        } else if (match("false")) {
            value.kind = JsonKind::Boolean;
            value.boolean = false;
        } else if (match("null")) {
            value.kind = JsonKind::Null;
        } else {
            fail("不正なリテラルです");
        }
        return value;
    }

    /*
    {
      "責務": {
        "skip_digits": "10進数字が続く限り読み進める"
      },
      "副作用": {
        "pos_": "数字の分だけ進める"
      }
    }
    */
    void skip_digits() {
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
            ++pos_;
    }

    /*
    {
      "責務": {
        "parse_number": "JSONの数値文法に従って数値を解析する"
      },
      "処理": [
        "符号・整数部・小数部・指数部を文法どおりに読む",
        "読んだ範囲をfrom_charsで倍精度へ変換する",
        "有限値でなければ拒否する"
      ],
      "戻り値": {
        "JsonValue": "数値の値"
      },
      "副作用": {
        "pos_": "数値の末尾まで進める"
      },
      "エラー": {
        "MalformedJson": "文法不正・変換不能・無限大になるとき"
      }
    }
    */
    JsonValue parse_number() {
        const std::size_t start = pos_;
        if (peek() == '-')
            ++pos_;
        if (!(peek() >= '0' && peek() <= '9'))
            fail("数値の桁がありません");
        // 先頭の0の後に数字を続けることはJSONで許されない。
        if (peek() == '0')
            ++pos_;
        else
            skip_digits();
        if (peek() == '.') {
            ++pos_;
            if (!(peek() >= '0' && peek() <= '9'))
                fail("小数部の桁がありません");
            skip_digits();
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-')
                ++pos_;
            if (!(peek() >= '0' && peek() <= '9'))
                fail("指数部の桁がありません");
            skip_digits();
        }
        double number = 0.0;
        const char* first = text_.data() + start;
        const char* last = text_.data() + pos_;
        const auto [ptr, ec] = std::from_chars(first, last, number);
        if (ec != std::errc() || ptr != last || !std::isfinite(number))
            fail("数値を読み取れません");
        JsonValue value;
        value.kind = JsonKind::Number;
        value.number = number;
        return value;
    }

    /*
    {
      "責務": {
        "parse_hex4": "\\uに続く4桁の16進数を読む"
      },
      "処理": [
        "4文字を16進として読む",
        "サロゲート範囲は未対応として拒否する"
      ],
      "戻り値": {
        "uint32_t": "コードポイント"
      },
      "副作用": {
        "pos_": "4文字の分だけ進める"
      },
      "エラー": {
        "MalformedJson": "桁不足・16進でない文字・サロゲートのとき"
      }
    }
    */
    std::uint32_t parse_hex4() {
        if (pos_ + 4 > text_.size())
            fail("\\uの桁が不足しています");
        std::uint32_t code = 0;
        for (int i = 0; i < 4; ++i) {
            const char h = text_[pos_++];
            std::uint32_t digit = 0;
            if (h >= '0' && h <= '9')
                digit = static_cast<std::uint32_t>(h - '0');
            else if (h >= 'a' && h <= 'f')
                digit = static_cast<std::uint32_t>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F')
                digit = static_cast<std::uint32_t>(h - 'A' + 10);
            else
                fail("16進数ではありません");
            code = code * 16 + digit;
        }
        if (code >= 0xD800 && code <= 0xDFFF)
            fail("サロゲート文字は未対応です");
        return code;
    }

    /*
    {
      "責務": {
        "append_utf8": "コードポイントをUTF-8バイト列として追記する"
      },
      "引数": {
        "out": "追記先",
        "code": "サロゲートを除くコードポイント"
      },
      "副作用": {
        "out": "1〜3バイト追記する"
      }
    }
    */
    static void append_utf8(std::string& out, std::uint32_t code) {
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }

    /*
    {
      "責務": {
        "parse_string": "開きの引用符から閉じまでのJSON文字列を解析する"
      },
      "処理": [
        "通常文字は追記する",
        "\\で始まる逸脱はエスケープとして変換する",
        "制御文字は拒否する"
      ],
      "戻り値": {
        "string": "解析した文字列"
      },
      "副作用": {
        "pos_": "閉じの引用符まで進める"
      },
      "エラー": {
        "MalformedJson": "閉じていない・不正なエスケープ・制御文字があるとき"
      }
    }
    */
    std::string parse_string() {
        ++pos_;
        std::string out;
        while (true) {
            const char c = next_char();
            if (c == '"')
                return out;
            if (static_cast<unsigned char>(c) < 0x20)
                fail("文字列内の制御文字は使えません");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            const char esc = next_char();
            switch (esc) {
            case '"':
                out.push_back('"');
                break;
            case '\\':
                out.push_back('\\');
                break;
            case '/':
                out.push_back('/');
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
            case 'u':
                append_utf8(out, parse_hex4());
                break;
            default:
                fail("不正なエスケープです");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_array": "角括弧で囲まれた配列を解析する"
      },
      "処理": [
        "要素を順に解析し、区切りのカンマか閉じの角括弧を確認する"
      ],
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "JsonValue": "配列の値"
      },
      "副作用": {
        "pos_": "閉じの角括弧まで進める"
      },
      "エラー": {
        "MalformedJson": "区切りが不正なとき"
      }
    }
    */
    JsonValue parse_array(std::size_t depth) {
        JsonValue value;
        value.kind = JsonKind::Array;
        ++pos_;
        skip_whitespace();
        if (peek() == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            value.items.push_back(parse_value(depth + 1));
            skip_whitespace();
            const char c = next_char();
            if (c == ']')
                return value;
            if (c != ',')
                fail("配列の区切りが不正です");
        }
    }

    /*
    {
      "責務": {
        "parse_object": "波括弧で囲まれたオブジェクトを解析し、重複キーを拒否する"
      },
      "処理": [
        "キーを文字列として読む",
        "既出のキーなら重複として拒否する",
        "コロンと値を読み、区切りを確認する"
      ],
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "JsonValue": "オブジェクトの値"
      },
      "副作用": {
        "pos_": "閉じの波括弧まで進める"
      },
      "エラー": {
        "MalformedJson": "構文が不正なとき",
        "DuplicateEntry": "同じキーが2回現れたとき"
      }
    }
    */
    JsonValue parse_object(std::size_t depth) {
        JsonValue value;
        value.kind = JsonKind::Object;
        ++pos_;
        skip_whitespace();
        if (peek() == '}') {
            ++pos_;
            return value;
        }
        // 重複検査は集合で行い、キー数に対して二乗の時間がかからないようにする
        std::set<std::string> seen_keys;
        while (true) {
            skip_whitespace();
            if (peek() != '"')
                fail("キーは文字列である必要があります");
            std::string key = parse_string();
            if (!seen_keys.insert(key).second)
                throw_registry_error(TemplateRegistryErrorCode::DuplicateEntry, key, "同じキーが重複しています");
            value.keys.push_back(key);
            skip_whitespace();
            if (next_char() != ':')
                fail(":がありません");
            value.values.push_back(parse_value(depth + 1));
            skip_whitespace();
            const char c = next_char();
            if (c == '}')
                return value;
            if (c != ',')
                fail("オブジェクトの区切りが不正です");
        }
    }

    // 解析対象の入力。呼び出し元が寿命を保証する。
    std::string_view text_{};
    // 現在の読み取り位置。
    std::size_t pos_{0};
};

/*
{
  "責務": {
    "find_member": "オブジェクトから指定キーの値を探す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー"
  },
  "戻り値": {
    "JsonValue*": "見つかれば値への参照。なければnullptr"
  }
}
*/
const JsonValue* find_member(const JsonValue& object, std::string_view name) {
    for (std::size_t i = 0; i < object.keys.size(); ++i) {
        if (object.keys[i] == name)
            return &object.values[i];
    }
    return nullptr;
}

/*
{
  "責務": {
    "require_kind": "値の種類が期待どおりか確認する"
  },
  "引数": {
    "value": "確認する値",
    "kind": "期待する種類",
    "path": "項目パス",
    "expected": "日本語の種類名"
  },
  "エラー": {
    "TypeMismatch": "種類が一致しないとき"
  }
}
*/
void require_kind(const JsonValue& value, JsonKind kind, const std::string& path, const char* expected) {
    if (value.kind != kind)
        throw_registry_error(TemplateRegistryErrorCode::TypeMismatch, path, std::string(expected) + "が必要です");
}

/*
{
  "責務": {
    "reject_unknown_members": "許可されていないキーを拒否する"
  },
  "引数": {
    "object": "確認するオブジェクト",
    "allowed": "許可するキー",
    "path": "項目パス"
  },
  "エラー": {
    "UnknownField": "未知のキーがあるとき"
  }
}
*/
void reject_unknown_members(const JsonValue& object, std::initializer_list<std::string_view> allowed,
                            const std::string& path) {
    for (const std::string& key : object.keys) {
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw_registry_error(TemplateRegistryErrorCode::UnknownField, child(path, key), "未知の項目です");
    }
}

/*
{
  "責務": {
    "require_member": "必須のキーを取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "JsonValue": "キーに対応する値への参照"
  },
  "エラー": {
    "InvalidField": "キーがないとき"
  }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue* value = find_member(object, name);
    if (value == nullptr)
        throw_registry_error(TemplateRegistryErrorCode::InvalidField, child(path, name), "必須項目がありません");
    return *value;
}

/*
{
  "責務": {
    "as_uint32": "数値の値を0以上uint32以下の整数として取り出す"
  },
  "処理": [
    "数値であることを確認する",
    "整数であることを確認する",
    "範囲を確認して変換する"
  ],
  "引数": {
    "value": "変換する値",
    "path": "項目パス"
  },
  "戻り値": {
    "uint32_t": "変換した値"
  },
  "エラー": {
    "TypeMismatch": "数値でないとき",
    "InvalidField": "整数でないとき",
    "OutOfRange": "範囲外のとき"
  }
}
*/
std::uint32_t as_uint32(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Number, path, "数値");
    if (!is_whole(value.number))
        throw_registry_error(TemplateRegistryErrorCode::InvalidField, path, "整数が必要です");
    if (value.number < 0.0 || value.number > static_cast<double>(std::numeric_limits<std::uint32_t>::max()))
        throw_registry_error(TemplateRegistryErrorCode::OutOfRange, path, "32ビット符号なし整数の範囲外です");
    return static_cast<std::uint32_t>(value.number);
}

/*
{
  "責務": {
    "string_member": "必須の文字列項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "string": "文字列の値"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "文字列でない"
  }
}
*/
std::string string_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::String, child(path, name), "文字列");
    return value.text;
}

/*
{
  "責務": {
    "number_member": "必須の数値項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "double": "数値の値"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "数値でない"
  }
}
*/
double number_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::Number, child(path, name), "数値");
    return value.number;
}

/*
{
  "責務": {
    "bool_member": "必須の真偽値項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "bool": "真偽値"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "真偽値でない"
  }
}
*/
bool bool_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::Boolean, child(path, name), "真偽値");
    return value.boolean;
}

/*
{
  "責務": {
    "array_member": "必須の配列項目への参照を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "JsonValue": "配列の値への参照"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "配列でない"
  }
}
*/
const JsonValue& array_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::Array, child(path, name), "配列");
    return value;
}

/*
{
  "責務": {
    "string_array_member": "必須の文字列配列項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "vector<string>": "文字列の一覧"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "配列でない、または要素が文字列でない"
  }
}
*/
std::vector<std::string> string_array_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& array = array_member(object, name, path);
    std::vector<std::string> result;
    for (std::size_t i = 0; i < array.items.size(); ++i) {
        require_kind(array.items[i], JsonKind::String, indexed(child(path, name), i), "文字列");
        result.push_back(array.items[i].text);
    }
    return result;
}

/*
{
  "責務": {
    "parse_hyperparameter": "ハイパーパラメータ1件のJSONを復元する"
  },
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "HyperparameterRange": "復元した範囲"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし",
    "TypeMismatch": "型が違う"
  }
}
*/
HyperparameterRange parse_hyperparameter(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(value, {"name", "minimum", "maximum", "default_value", "integer"}, path);
    HyperparameterRange range;
    range.name = string_member(value, "name", path);
    range.minimum = number_member(value, "minimum", path);
    range.maximum = number_member(value, "maximum", path);
    range.default_value = number_member(value, "default_value", path);
    range.integer = bool_member(value, "integer", path);
    return range;
}

/*
{
  "責務": {
    "parse_hardware": "ハードウェア要件のJSONを復元する"
  },
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "HardwareHints": "復元したハードウェア要件"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし",
    "TypeMismatch": "型が違う"
  }
}
*/
HardwareHints parse_hardware(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(value, {"gpu_required", "gpu_preferred", "min_memory_mb", "preferred_precision"}, path);
    HardwareHints hw;
    hw.gpu_required = bool_member(value, "gpu_required", path);
    hw.gpu_preferred = bool_member(value, "gpu_preferred", path);
    hw.min_memory_mb = as_uint32(require_member(value, "min_memory_mb", path), child(path, "min_memory_mb"));
    hw.preferred_precision = string_member(value, "preferred_precision", path);
    return hw;
}

/*
{
  "責務": {
    "parse_compatibility": "互換メタデータのJSONを復元する"
  },
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "CompatibilityMetadata": "復元した互換情報"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし",
    "TypeMismatch": "型が違う"
  }
}
*/
CompatibilityMetadata parse_compatibility(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(
        value, {"architecture_id", "min_checkpoint_schema", "max_checkpoint_schema", "input_feature_sets"}, path);
    CompatibilityMetadata compat;
    compat.architecture_id = string_member(value, "architecture_id", path);
    compat.min_checkpoint_schema =
        as_uint32(require_member(value, "min_checkpoint_schema", path), child(path, "min_checkpoint_schema"));
    compat.max_checkpoint_schema =
        as_uint32(require_member(value, "max_checkpoint_schema", path), child(path, "max_checkpoint_schema"));
    compat.input_feature_sets = string_array_member(value, "input_feature_sets", path);
    return compat;
}

/*
{
  "責務": {
    "parse_template": "テンプレート1件のJSONを復元する（値の検証は登録時に行う）"
  },
  "処理": [
    "未知項目を拒否する",
    "各項目を型に従って取り出す",
    "学習方式名を列挙値へ変換する"
  ],
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "TrainingTemplate": "復元したテンプレート"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし・未知の学習方式",
    "TypeMismatch": "型が違う"
  }
}
*/
TrainingTemplate parse_template(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(value,
                           {"template_id", "version", "display_name", "trainer_type", "hyperparameters",
                            "required_dataset_roles", "required_checkpoint_fields", "hardware", "compatibility"},
                           path);
    TrainingTemplate tmpl;
    tmpl.template_id = string_member(value, "template_id", path);
    tmpl.version = as_uint32(require_member(value, "version", path), child(path, "version"));
    tmpl.display_name = string_member(value, "display_name", path);
    const std::string type_name = string_member(value, "trainer_type", path);
    const std::optional<TrainerType> type = parse_trainer_type(type_name);
    if (!type)
        throw_registry_error(TemplateRegistryErrorCode::InvalidField, child(path, "trainer_type"),
                             "未知の学習方式です");
    tmpl.trainer_type = *type;

    const JsonValue& ranges = array_member(value, "hyperparameters", path);
    for (std::size_t i = 0; i < ranges.items.size(); ++i)
        tmpl.hyperparameters.push_back(
            parse_hyperparameter(ranges.items[i], indexed(child(path, "hyperparameters"), i)));
    tmpl.required_dataset_roles = string_array_member(value, "required_dataset_roles", path);
    tmpl.required_checkpoint_fields = string_array_member(value, "required_checkpoint_fields", path);
    tmpl.hardware = parse_hardware(require_member(value, "hardware", path), child(path, "hardware"));
    tmpl.compatibility =
        parse_compatibility(require_member(value, "compatibility", path), child(path, "compatibility"));
    return tmpl;
}

/*
{
  "責務": {
    "append_json_string": "文字列をJSONの文字列リテラルとして追記する"
  },
  "処理": [
    "引用符と逆スラッシュをエスケープする",
    "制御文字は\\u00XX形式にする",
    "それ以外のUTF-8はそのまま書く"
  ],
  "引数": {
    "out": "追記先",
    "value": "書く文字列"
  },
  "副作用": {
    "out": "文字列リテラルを追記する"
  }
}
*/
void append_json_string(std::string& out, std::string_view value) {
    out.push_back('"');
    for (const char raw : value) {
        const auto c = static_cast<unsigned char>(raw);
        if (raw == '"') {
            out += "\\\"";
        } else if (raw == '\\') {
            out += "\\\\";
        } else if (c < 0x20) {
            out += "\\u00";
            out.push_back(kHexDigits[c >> 4]);
            out.push_back(kHexDigits[c & 0x0F]);
        } else {
            out.push_back(raw);
        }
    }
    out.push_back('"');
}

/*
{
  "責務": {
    "append_unsigned": "符号なし整数を10進数で追記する"
  },
  "引数": {
    "out": "追記先",
    "value": "書く整数"
  },
  "副作用": {
    "out": "数字を追記する"
  }
}
*/
void append_unsigned(std::string& out, std::uint64_t value) {
    char buffer[24];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    (void)ec;
    out.append(buffer, ptr);
}

/*
{
  "責務": {
    "append_double": "有限の倍精度数値を最短の往復可能な表記で追記する"
  },
  "処理": [
    "shortest形式で文字列化する",
    "値を復元すると元と同じになる表記を使う"
  ],
  "引数": {
    "out": "追記先",
    "value": "書く数値（有限値を前提とする）"
  },
  "副作用": {
    "out": "数値表記を追記する"
  }
}
*/
void append_double(std::string& out, double value) {
    char buffer[64];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    (void)ec;
    out.append(buffer, ptr);
}

/*
{
  "責務": {
    "append_string_array": "文字列の配列をJSON配列として追記する"
  },
  "引数": {
    "out": "追記先",
    "values": "書く文字列の一覧"
  },
  "副作用": {
    "out": "配列表記を追記する"
  }
}
*/
void append_string_array(std::string& out, const std::vector<std::string>& values) {
    out.push_back('[');
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0)
            out.push_back(',');
        append_json_string(out, values[i]);
    }
    out.push_back(']');
}

/*
{
  "責務": {
    "append_template": "テンプレート1件を固定の項目順でJSONオブジェクトとして追記する"
  },
  "引数": {
    "out": "追記先",
    "tmpl": "書くテンプレート"
  },
  "副作用": {
    "out": "オブジェクト表記を追記する"
  }
}
*/
void append_template(std::string& out, const TrainingTemplate& tmpl) {
    out += "{\"template_id\":";
    append_json_string(out, tmpl.template_id);
    out += ",\"version\":";
    append_unsigned(out, tmpl.version);
    out += ",\"display_name\":";
    append_json_string(out, tmpl.display_name);
    out += ",\"trainer_type\":";
    append_json_string(out, trainer_type_name(tmpl.trainer_type));
    out += ",\"hyperparameters\":[";
    for (std::size_t i = 0; i < tmpl.hyperparameters.size(); ++i) {
        const HyperparameterRange& range = tmpl.hyperparameters[i];
        if (i > 0)
            out.push_back(',');
        out += "{\"name\":";
        append_json_string(out, range.name);
        out += ",\"minimum\":";
        append_double(out, range.minimum);
        out += ",\"maximum\":";
        append_double(out, range.maximum);
        out += ",\"default_value\":";
        append_double(out, range.default_value);
        out += ",\"integer\":";
        out += range.integer ? "true" : "false";
        out.push_back('}');
    }
    out += "],\"required_dataset_roles\":";
    append_string_array(out, tmpl.required_dataset_roles);
    out += ",\"required_checkpoint_fields\":";
    append_string_array(out, tmpl.required_checkpoint_fields);
    out += ",\"hardware\":{\"gpu_required\":";
    out += tmpl.hardware.gpu_required ? "true" : "false";
    out += ",\"gpu_preferred\":";
    out += tmpl.hardware.gpu_preferred ? "true" : "false";
    out += ",\"min_memory_mb\":";
    append_unsigned(out, tmpl.hardware.min_memory_mb);
    out += ",\"preferred_precision\":";
    append_json_string(out, tmpl.hardware.preferred_precision);
    out += "},\"compatibility\":{\"architecture_id\":";
    append_json_string(out, tmpl.compatibility.architecture_id);
    out += ",\"min_checkpoint_schema\":";
    append_unsigned(out, tmpl.compatibility.min_checkpoint_schema);
    out += ",\"max_checkpoint_schema\":";
    append_unsigned(out, tmpl.compatibility.max_checkpoint_schema);
    out += ",\"input_feature_sets\":";
    append_string_array(out, tmpl.compatibility.input_feature_sets);
    out += "}}";
}

} // namespace

/*
{
  "責務": {
    "serialize_training_template_registry": "registry全体を決定的なJSON文字列へ変換する"
  },
  "処理": [
    "schema名・schema版・テンプレート配列を固定の順序で書き出す",
    "テンプレートは識別子と版の順に並べる（list_templatesの順序）"
  ],
  "引数": {
    "registry": "変換対象のregistry"
  },
  "戻り値": {
    "string": "1行のJSON文字列"
  }
}
*/
std::string serialize_training_template_registry(const TrainingTemplateRegistry& registry) {
    std::string out = "{\"schema\":";
    append_json_string(out, kTrainingTemplateRegistrySchemaName);
    out += ",\"schema_version\":";
    append_unsigned(out, kTrainingTemplateRegistrySchemaVersion);
    out += ",\"templates\":[";
    bool first = true;
    for (const TemplateSummary& summary : registry.list_templates()) {
        const auto tmpl = registry.find(summary.template_id, summary.version);
        // 一覧から取った識別子と版は必ず存在するが、念のため欠落は飛ばさず例外にする。
        if (!tmpl)
            throw_registry_error(TemplateRegistryErrorCode::NotFound, summary.template_id,
                                 "一覧にある版が見つかりません");
        if (!first)
            out.push_back(',');
        first = false;
        append_template(out, *tmpl);
    }
    out += "]}";
    return out;
}

/*
{
  "責務": {
    "deserialize_training_template_registry": "JSON文字列からregistryを復元し、すべての項目を検証する"
  },
  "処理": [
    "JSONを構文解析し、ルートがオブジェクトであることを確認する",
    "未知の最上位項目を拒否し、schema名とschema版を確認する",
    "テンプレートを1件ずつ復元し、登録時の検証と重複拒否を通す"
  ],
  "引数": {
    "json": "読み込むJSON文字列"
  },
  "戻り値": {
    "TrainingTemplateRegistry": "復元したregistry"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "構文不正（MalformedJson）、未知のschema名（UnsupportedSchemaName）、未知のschema版（UnsupportedSchemaVersion）、未知項目、型違い、値域外、重複など。項目パスはtemplates[i]から始まる"
  }
}
*/
TrainingTemplateRegistry deserialize_training_template_registry(std::string_view json) {
    JsonParser parser(json);
    const JsonValue root = parser.parse_document();
    require_kind(root, JsonKind::Object, "", "オブジェクト");
    reject_unknown_members(root, {"schema", "schema_version", "templates"}, "");

    // ルートの項目パスは空文字。参照を返す関数に一時オブジェクトを渡さないよう名前付きで保持する。
    const std::string root_path{};
    const JsonValue& schema = require_member(root, "schema", root_path);
    if (schema.kind != JsonKind::String)
        throw_registry_error(TemplateRegistryErrorCode::TypeMismatch, "schema", "文字列が必要です");
    if (schema.text != kTrainingTemplateRegistrySchemaName)
        throw_registry_error(TemplateRegistryErrorCode::UnsupportedSchemaName, "schema", "未対応のschema名です");

    const std::uint32_t version = as_uint32(require_member(root, "schema_version", root_path), "schema_version");
    if (version != kTrainingTemplateRegistrySchemaVersion)
        throw_registry_error(TemplateRegistryErrorCode::UnsupportedSchemaVersion, "schema_version",
                             "未対応のschema版です: " + std::to_string(version));

    const JsonValue& templates = array_member(root, "templates", root_path);
    TrainingTemplateRegistry registry;
    for (std::size_t i = 0; i < templates.items.size(); ++i) {
        const std::string path = indexed("templates", i);
        TrainingTemplate tmpl = parse_template(templates.items[i], path);
        try {
            registry.register_template(std::move(tmpl));
        } catch (const TrainingTemplateRegistryError& error) {
            // 登録時の項目パスに配列の位置を付けて、どのテンプレートの問題かを分かるようにする。
            throw_registry_error(error.code(), error.field().empty() ? path : path + "." + error.field(), error.what());
        }
    }
    return registry;
}

} // namespace kadoka::shogi::training
