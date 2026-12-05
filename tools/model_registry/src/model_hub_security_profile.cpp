#include "kadoka/model_registry/model_hub_security_profile.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <set>
#include <string>
#include <utility>

namespace kadoka::model_registry {
namespace {

/*
{
  "責務": {
    "kMaxJsonDepth": "JSONの入れ子の深さ上限を保持する"
  },
  "補足": [
    "本機能の正しい入力の深さは3であり、余裕を見て6を上限にする"
  ]
}
*/
constexpr std::size_t kMaxJsonDepth = 6;

/*
{
  "責務": {
    "PermissionKeyEntry": "権限種別とJSON上のキー名の対応を1件保持する"
  },
  "フィールド": {
    "kind": "権限種別",
    "key": "JSON上のキー名"
  }
}
*/
struct PermissionKeyEntry {
    PermissionKind kind;
    std::string_view key;
};

/*
{
  "責務": {
    "kPermissionKeys": "6種の権限種別とキー名の対応表を定義順で保持する"
  },
  "補足": [
    "並びは PermissionKind の定義順と一致させ、直列化の順序に使う"
  ]
}
*/
constexpr std::array<PermissionKeyEntry, 6> kPermissionKeys{{
    {PermissionKind::network, "network"},
    {PermissionKind::filesystem, "filesystem"},
    {PermissionKind::child_process, "child_process"},
    {PermissionKind::native_library, "native_library"},
    {PermissionKind::environment, "environment"},
    {PermissionKind::gpu, "gpu"},
}};

/*
{
  "責務": {
    "BuiltinEntry": "組み込みプロファイルの名前と6種の工場出荷時判断を保持する"
  },
  "フィールド": {
    "name": "組み込みのプロファイル名",
    "decisions": "kPermissionKeys と同じ順序の判断"
  }
}
*/
struct BuiltinEntry {
    std::string_view name;
    std::array<SecurityDecision, 6> decisions;
};

/*
{
  "責務": {
    "kBuiltins": "strict / standard / permissive の工場出荷時判断を固定で保持する"
  },
  "処理": [
    "strict は外部資源を原則拒否し、GPUだけを都度確認にする",
    "standard は既定の安全寄りの設定で、子プロセスだけを拒否する",
    "permissive は多くを許可し、子プロセスとネイティブライブラリを都度確認にする"
  ],
  "補足": [
    "判断の並びは network・filesystem・child_process・native_library・environment・gpu"
  ]
}
*/
constexpr std::array<BuiltinEntry, 3> kBuiltins{{
    {kStrictSecurityProfileName,
     {SecurityDecision::deny, SecurityDecision::deny, SecurityDecision::deny, SecurityDecision::deny,
      SecurityDecision::deny, SecurityDecision::ask}},
    {kStandardSecurityProfileName,
     {SecurityDecision::ask, SecurityDecision::ask, SecurityDecision::deny, SecurityDecision::ask,
      SecurityDecision::ask, SecurityDecision::allow}},
    {kPermissiveSecurityProfileName,
     {SecurityDecision::allow, SecurityDecision::allow, SecurityDecision::ask, SecurityDecision::ask,
      SecurityDecision::allow, SecurityDecision::allow}},
}};

/*
{
  "責務": {
    "is_ascii_alnum": "ASCIIの英数字かを判定する"
  },
  "処理": [
    "1: 0-9 a-z A-Z のいずれかならtrueを返す"
  ],
  "引数": {
    "c": "判定する文字"
  },
  "戻り値": {
    "alnum": "英数字ならtrue"
  },
  "副作用": {
    "なし": "判定のみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
bool is_ascii_alnum(const char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/*
{
  "責務": {
    "check_profile_name": "プロファイル名を検査し、違反時は指定された場所を示す"
  },
  "処理": [
    "1: 1〜64文字であることを確認する",
    "2: 先頭が英数字であることを確認する",
    "3: 英数字・_・.・- だけであることを確認する"
  ],
  "引数": {
    "name": "検査するプロファイル名",
    "path": "違反時に示す場所"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検査のみを行う"
  },
  "エラー": {
    "invalid_value": "文字数または文字種が不正な場合に投げる"
  }
}
*/
void check_profile_name(const std::string_view name, const std::string& path) {
    if (name.empty() || name.size() > kMaxSecurityProfileNameLength)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_value, path,
                                   "プロファイル名は1文字以上64文字以下で指定してください。");
    for (std::size_t index = 0; index < name.size(); ++index) {
        const char c = name[index];
        const bool alnum = is_ascii_alnum(c);
        if (index == 0 && !alnum)
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_value, path,
                                       "プロファイル名は英数字で始めてください。");
        if (!alnum && c != '_' && c != '.' && c != '-')
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_value, path,
                                       "プロファイル名に使えるのは英数字と_.-だけです。");
    }
}

/*
{
  "責務": {
    "is_known_kind": "権限種別が定義済みの6種のいずれかかを判定する"
  },
  "処理": [
    "1: all_permission_kinds に含まれるかを確認する"
  ],
  "引数": {
    "kind": "判定する権限種別"
  },
  "戻り値": {
    "known": "定義済みならtrue"
  },
  "副作用": {
    "なし": "判定のみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
bool is_known_kind(const PermissionKind kind) noexcept {
    const auto& kinds = all_permission_kinds();
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

/*
{
  "責務": {
    "is_known_decision": "判断値が allow / deny / ask のいずれかかを判定する"
  },
  "処理": [
    "1: decision_name が空でないかを確認する"
  ],
  "引数": {
    "decision": "判定する判断値"
  },
  "戻り値": {
    "known": "定義済みならtrue"
  },
  "副作用": {
    "なし": "判定のみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
bool is_known_decision(const SecurityDecision decision) noexcept {
    return !decision_name(decision).empty();
}

/*
{
  "責務": {
    "JsonValue": "読み込んだJSONの値を型つきで保持する"
  },
  "フィールド": {
    "kind": "値の種類（string / integer / array / object）",
    "text": "string の場合の文字列",
    "number": "integer の場合の非負整数",
    "items": "array の要素",
    "keys": "object のキー（出現順）",
    "values": "object の値（keys と同じ位置に対応する）"
  },
  "補足": [
    "object の値は keys と values の並びで保持し、出現順と重複検出を両立する"
  ]
}
*/
struct JsonValue {
    enum class Kind {
        string,
        integer,
        array,
        object,
    };

    Kind kind = Kind::object;
    std::string text{};
    std::uint64_t number = 0;
    std::vector<JsonValue> items{};
    std::vector<std::string> keys{};
    std::vector<JsonValue> values{};
};

/*
{
  "責務": {
    "find_member": "JSON objectから指定キーの値を探す"
  },
  "処理": [
    "1: キー名が一致する要素を線形探索する",
    "2: 見つからなければnullptrを返す"
  ],
  "引数": {
    "object": "探索対象のJSON object",
    "key": "探すキー名"
  },
  "戻り値": {
    "value": "見つかった値へのポインタ、無ければnullptr"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
const JsonValue* find_member(const JsonValue& object, const std::string_view key) {
    for (std::size_t index = 0; index < object.keys.size(); ++index) {
        if (object.keys[index] == key)
            return &object.values[index];
    }
    return nullptr;
}

/*
{
  "責務": {
    "check_known_keys": "object の項目が許可リストだけかを確認する"
  },
  "処理": [
    "1: 各キーが許可リストにあるかを確認する",
    "2: 無ければ unknown_field を投げる"
  ],
  "引数": {
    "object": "検査するJSON object",
    "allowed": "許可するキー名のリスト",
    "path": "object の場所"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検査のみを行う"
  },
  "エラー": {
    "unknown_field": "許可されていないキーがある場合に投げる"
  }
}
*/
void check_known_keys(const JsonValue& object, std::initializer_list<std::string_view> allowed,
                      const std::string& path) {
    for (const auto& key : object.keys) {
        if (std::find(allowed.begin(), allowed.end(), std::string_view(key)) == allowed.end())
            throw SecurityProfileError(SecurityProfileErrorCode::unknown_field, path + "." + key,
                                       "未知の項目は受け付けません。");
    }
}

/*
{
  "責務": {
    "JsonParser": "プロファイルJSONを厳格に読み、構文エラーには位置と場所を付ける"
  },
  "フィールド": {
    "input_": "読み込む文字列",
    "position_": "次に読む位置"
  },
  "補足": [
    "真偽値・null・負数・小数は型として未対応のため invalid_type にする",
    "同じキーが2回現れたら duplicate_entry にする"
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
      "処理": [
        "1: 入力を保持する",
        "2: 読取位置を先頭にする"
      ],
      "引数": {
        "input": "読み込むJSON文字列"
      },
      "戻り値": {
        "parser": "読取器"
      },
      "副作用": {
        "なし": "内部状態を作るのみ"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    explicit JsonParser(const std::string_view input) : input_(input) {}

    /*
    {
      "責務": {
        "parse_document": "1個のJSON値を読み、末尾に余分な文字が無いことを確認する"
      },
      "処理": [
        "1: 空白を読み飛ばす",
        "2: 値を読む",
        "3: 末尾を確認する"
      ],
      "引数": {},
      "戻り値": {
        "root": "読み込んだ値"
      },
      "副作用": {
        "なし": "内部の読取位置を進めるのみ"
      },
      "エラー": {
        "invalid_json": "構文が不正、または末尾に余分な文字がある場合に投げる",
        "invalid_type": "未対応の型が現れた場合に投げる",
        "duplicate_entry": "同じキーが重複した場合に投げる",
        "invalid_value": "整数が大きすぎる場合に投げる"
      }
    }
    */
    [[nodiscard]] JsonValue parse_document() {
        skip_space();
        JsonValue root = parse_value("$", 0);
        skip_space();
        if (position_ != input_.size())
            fail_syntax("JSONの末尾に余分な文字があります。");
        return root;
    }

  private:
    /*
    {
      "責務": {
        "parse_value": "位置に応じて文字列・整数・配列・objectのいずれかを読む"
      },
      "処理": [
        "1: 入れ子の深さを確認する",
        "2: 先頭文字で型を判定する",
        "3: 型ごとの読取り関数へ渡す"
      ],
      "引数": {
        "path": "この値のJSONパス",
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "読み込んだ値"
      },
      "副作用": {
        "なし": "読取位置を進めるのみ"
      },
      "エラー": {
        "invalid_json": "深すぎる入れ子や未知の先頭文字の場合に投げる",
        "invalid_type": "真偽値・null・負数など未対応の型の場合に投げる"
      }
    }
    */
    JsonValue parse_value(const std::string& path, const std::size_t depth) {
        if (depth > kMaxJsonDepth)
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_json, path, "JSONの入れ子が深すぎます。");
        skip_space();
        if (at_end())
            fail_syntax("値がありません。");
        const char c = input_[position_];
        if (c == '{')
            return parse_object(path, depth);
        if (c == '[')
            return parse_array(path, depth);
        if (c == '"') {
            JsonValue value;
            value.kind = JsonValue::Kind::string;
            value.text = parse_string();
            return value;
        }
        if (c >= '0' && c <= '9')
            return parse_integer(path);
        if (c == 't' || c == 'f' || c == 'n' || c == '-')
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, path,
                                       "真偽値・null・負数・小数は使えません。");
        fail_syntax("値の始まりが不正です。");
    }

    /*
    {
      "責務": {
        "parse_object": "{ から } までのobjectを読み、キーの重複を拒否する"
      },
      "処理": [
        "1: 空objectを判定する",
        "2: キーと値を交互に読む",
        "3: 既出のキーなら duplicate_entry にする"
      ],
      "引数": {
        "path": "objectのJSONパス",
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "object": "読み込んだobject"
      },
      "副作用": {
        "なし": "読取位置を進めるのみ"
      },
      "エラー": {
        "invalid_json": "構文が不正な場合に投げる",
        "duplicate_entry": "同じキーが重複した場合に投げる"
      }
    }
    */
    JsonValue parse_object(const std::string& path, const std::size_t depth) {
        JsonValue object;
        object.kind = JsonValue::Kind::object;
        expect('{');
        skip_space();
        if (consume('}'))
            return object;
        while (true) {
            skip_space();
            if (at_end() || input_[position_] != '"')
                fail_syntax("キーは文字列で指定してください。");
            std::string key = parse_string();
            const std::string child_path = path + "." + key;
            if (std::find(object.keys.begin(), object.keys.end(), key) != object.keys.end())
                throw SecurityProfileError(SecurityProfileErrorCode::duplicate_entry, child_path,
                                           "同じキーが重複しています。");
            skip_space();
            expect(':');
            JsonValue value = parse_value(child_path, depth + 1);
            object.keys.push_back(std::move(key));
            object.values.push_back(std::move(value));
            skip_space();
            if (consume('}'))
                return object;
            expect(',');
        }
    }

    /*
    {
      "責務": {
        "parse_array": "[ から ] までの配列を読む"
      },
      "処理": [
        "1: 空配列を判定する",
        "2: 要素を読み、区切りの , または終端 ] を確認する"
      ],
      "引数": {
        "path": "配列のJSONパス",
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "array": "読み込んだ配列"
      },
      "副作用": {
        "なし": "読取位置を進めるのみ"
      },
      "エラー": {
        "invalid_json": "構文が不正な場合に投げる"
      }
    }
    */
    JsonValue parse_array(const std::string& path, const std::size_t depth) {
        JsonValue array;
        array.kind = JsonValue::Kind::array;
        expect('[');
        skip_space();
        if (consume(']'))
            return array;
        while (true) {
            const std::string child_path = path + "[" + std::to_string(array.items.size()) + "]";
            array.items.push_back(parse_value(child_path, depth + 1));
            skip_space();
            if (consume(']'))
                return array;
            expect(',');
        }
    }

    /*
    {
      "責務": {
        "parse_string": "引用符つきの文字列を読み、エスケープを解く"
      },
      "処理": [
        "1: 開始の引用符を確認する",
        "2: 制御文字を拒否する",
        "3: \\ 系の標準エスケープを解く（\\u はASCIIの範囲だけ受け付ける）"
      ],
      "引数": {},
      "戻り値": {
        "text": "解いた文字列"
      },
      "副作用": {
        "なし": "読取位置を進めるのみ"
      },
      "エラー": {
        "invalid_json": "閉じ忘れ・制御文字・不正なエスケープの場合に投げる"
      }
    }
    */
    std::string parse_string() {
        expect('"');
        std::string text;
        while (true) {
            if (at_end())
                fail_syntax("文字列が閉じられていません。");
            const char c = input_[position_++];
            if (c == '"')
                return text;
            if (static_cast<unsigned char>(c) < 0x20U)
                fail_syntax("文字列に制御文字は使えません。");
            if (c != '\\') {
                text.push_back(c);
                continue;
            }
            if (at_end())
                fail_syntax("エスケープが途中で終わっています。");
            const char escaped = input_[position_++];
            switch (escaped) {
            case '"':
                text.push_back('"');
                break;
            case '\\':
                text.push_back('\\');
                break;
            case '/':
                text.push_back('/');
                break;
            case 'b':
                text.push_back('\b');
                break;
            case 'f':
                text.push_back('\f');
                break;
            case 'n':
                text.push_back('\n');
                break;
            case 'r':
                text.push_back('\r');
                break;
            case 't':
                text.push_back('\t');
                break;
            case 'u':
                text.push_back(read_ascii_unicode_escape());
                break;
            default:
                fail_syntax("未対応のエスケープです。");
            }
        }
    }

    /*
    {
      "責務": {
        "read_ascii_unicode_escape": "\\uXXXX のうちASCII範囲の1文字を読む"
      },
      "処理": [
        "1: 16進4桁を読む",
        "2: 0x7F以下でなければ拒否する"
      ],
      "引数": {},
      "戻り値": {
        "c": "ASCIIの1文字"
      },
      "副作用": {
        "なし": "読取位置を進めるのみ"
      },
      "エラー": {
        "invalid_json": "桁数不足・非16進・ASCII範囲外の場合に投げる"
      }
    }
    */
    char read_ascii_unicode_escape() {
        std::uint32_t codepoint = 0;
        for (int index = 0; index < 4; ++index) {
            if (at_end())
                fail_syntax("\\u の桁数が足りません。");
            const char digit = input_[position_++];
            std::uint32_t value = 0;
            if (digit >= '0' && digit <= '9')
                value = static_cast<std::uint32_t>(digit - '0');
            else if (digit >= 'a' && digit <= 'f')
                value = static_cast<std::uint32_t>(digit - 'a' + 10);
            else if (digit >= 'A' && digit <= 'F')
                value = static_cast<std::uint32_t>(digit - 'A' + 10);
            else
                fail_syntax("\\u の後は16進数で指定してください。");
            codepoint = codepoint * 16U + value;
        }
        if (codepoint > 0x7FU)
            fail_syntax("\\u はASCII範囲のみ受け付けます。");
        return static_cast<char>(codepoint);
    }

    /*
    {
      "責務": {
        "parse_integer": "非負の10進整数を読み、大きすぎる値を拒否する"
      },
      "処理": [
        "1: 数字を続けて読む",
        "2: 9桁を超える場合は invalid_value にする"
      ],
      "引数": {
        "path": "値のJSONパス"
      },
      "戻り値": {
        "value": "integer型のJsonValue"
      },
      "副作用": {
        "なし": "読取位置を進めるのみ"
      },
      "エラー": {
        "invalid_value": "9桁を超える場合に投げる"
      }
    }
    */
    JsonValue parse_integer(const std::string& path) {
        JsonValue value;
        value.kind = JsonValue::Kind::integer;
        std::size_t digits = 0;
        while (!at_end() && input_[position_] >= '0' && input_[position_] <= '9') {
            if (++digits > 9)
                throw SecurityProfileError(SecurityProfileErrorCode::invalid_value, path, "整数の桁数が大きすぎます。");
            value.number = value.number * 10U + static_cast<std::uint64_t>(input_[position_] - '0');
            ++position_;
        }
        return value;
    }

    /*
    {
      "責務": {
        "skip_space": "JSONの空白文字を読み飛ばす"
      },
      "処理": [
        "1: 空白・タブ・改行・復帰を末尾まで進める"
      ],
      "引数": {},
      "戻り値": {},
      "副作用": {
        "なし": "読取位置を進めるのみ"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    void skip_space() noexcept {
        while (!at_end() && (input_[position_] == ' ' || input_[position_] == '\t' || input_[position_] == '\n' ||
                             input_[position_] == '\r'))
            ++position_;
    }

    /*
    {
      "責務": {
        "at_end": "入力の終端に達したかを返す"
      },
      "処理": [
        "1: 読取位置と入力長を比べる"
      ],
      "引数": {},
      "戻り値": {
        "end": "終端ならtrue"
      },
      "副作用": {
        "なし": "判定のみを行う"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] bool at_end() const noexcept {
        return position_ >= input_.size();
    }

    /*
    {
      "責務": {
        "consume": "指定文字が次にあれば読み進める"
      },
      "処理": [
        "1: 次の文字を比べる",
        "2: 一致すれば読取位置を進める"
      ],
      "引数": {
        "c": "期待する文字"
      },
      "戻り値": {
        "matched": "一致して読み進めたならtrue"
      },
      "副作用": {
        "読取位置": "一致時のみ1進める"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    bool consume(const char c) noexcept {
        if (at_end() || input_[position_] != c)
            return false;
        ++position_;
        return true;
    }

    /*
    {
      "責務": {
        "expect": "指定文字が次に必ず来ることを確認する"
      },
      "処理": [
        "1: consume で確認する",
        "2: 来なければ構文エラーにする"
      ],
      "引数": {
        "c": "期待する文字"
      },
      "戻り値": {},
      "副作用": {
        "読取位置": "一致時のみ1進める"
      },
      "エラー": {
        "invalid_json": "一致しない場合に投げる"
      }
    }
    */
    void expect(const char c) {
        if (!consume(c))
            fail_syntax("JSONの構文が不正です。");
    }

    /*
    {
      "責務": {
        "fail_syntax": "構文エラーを位置つきで投げる"
      },
      "処理": [
        "1: 読取位置を付けた理由文を作る",
        "2: invalid_json を投げる"
      ],
      "引数": {
        "message": "理由文"
      },
      "戻り値": {},
      "副作用": {
        "なし": "例外を投げるのみ"
      },
      "エラー": {
        "invalid_json": "常に投げる"
      }
    }
    */
    [[noreturn]] void fail_syntax(const std::string& message) const {
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_json, "$",
                                   message + " 位置: " + std::to_string(position_));
    }

    std::string_view input_{};
    std::size_t position_ = 0;
};

/*
{
  "責務": {
    "parse_profile": "JSON objectを1件のSecurityProfileへ検査しながら変換する"
  },
  "処理": [
    "1: object であり未知の項目が無いことを確認する",
    "2: name を検査する",
    "3: decisions の各キーを権限種別、各値を判断値として検査する",
    "4: 6種すべてが揃っていることを確認する"
  ],
  "引数": {
    "value": "プロファイルのJSON value",
    "path": "プロファイルのJSONパス"
  },
  "戻り値": {
    "profile": "検査済みのプロファイル"
  },
  "副作用": {
    "なし": "変換のみを行う"
  },
  "エラー": {
    "invalid_type": "型が違う場合に投げる",
    "unknown_field": "未知の項目がある場合に投げる",
    "invalid_value": "名前が不正な場合に投げる",
    "unknown_permission": "未知の権限種別がある場合に投げる",
    "invalid_decision": "判断値が不正な場合に投げる",
    "missing_field": "必須の項目または権限種別が欠けている場合に投げる"
  }
}
*/
SecurityProfile parse_profile(const JsonValue& value, const std::string& path) {
    if (value.kind != JsonValue::Kind::object)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, path,
                                   "プロファイルはobjectで指定してください。");
    check_known_keys(value, {"name", "decisions"}, path);

    const JsonValue* name = find_member(value, "name");
    if (name == nullptr)
        throw SecurityProfileError(SecurityProfileErrorCode::missing_field, path + ".name", "nameは必須です。");
    if (name->kind != JsonValue::Kind::string)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, path + ".name",
                                   "nameは文字列で指定してください。");
    check_profile_name(name->text, path + ".name");

    const JsonValue* decisions = find_member(value, "decisions");
    if (decisions == nullptr)
        throw SecurityProfileError(SecurityProfileErrorCode::missing_field, path + ".decisions",
                                   "decisionsは必須です。");
    if (decisions->kind != JsonValue::Kind::object)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, path + ".decisions",
                                   "decisionsはobjectで指定してください。");

    SecurityProfile profile;
    profile.name = name->text;
    for (std::size_t index = 0; index < decisions->keys.size(); ++index) {
        const std::string& key = decisions->keys[index];
        const std::string key_path = path + ".decisions." + key;
        const auto kind = parse_permission_kind(key);
        if (!kind)
            throw SecurityProfileError(SecurityProfileErrorCode::unknown_permission, key_path,
                                       "未知の権限種別は受け付けません。");
        const JsonValue& raw = decisions->values[index];
        if (raw.kind != JsonValue::Kind::string)
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, key_path,
                                       "判断は文字列で指定してください。");
        const auto decision = parse_decision(raw.text);
        if (!decision)
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_decision, key_path,
                                       "判断は allow / deny / ask のいずれかで指定してください。");
        profile.decisions.emplace(*kind, *decision);
    }
    for (const auto& entry : kPermissionKeys) {
        if (profile.decisions.find(entry.kind) == profile.decisions.end())
            throw SecurityProfileError(SecurityProfileErrorCode::missing_field,
                                       path + ".decisions." + std::string(entry.key), "権限種別の判断が欠けています。");
    }
    return profile;
}

} // namespace

/*
{
  "責務": {
    "SecurityProfileError": "問題の種類・場所・理由を保持して例外を作る"
  },
  "処理": [
    "1: 理由文を std::runtime_error に渡す",
    "2: 種類と場所を保持する"
  ],
  "引数": {
    "code": "問題の種類",
    "path": "問題の場所",
    "message": "理由文"
  },
  "戻り値": {
    "error": "構造化された例外"
  },
  "副作用": {
    "なし": "内部状態の保持のみを行う"
  },
  "エラー": {
    "なし": "この関数自身は例外を投げない"
  }
}
*/
SecurityProfileError::SecurityProfileError(const SecurityProfileErrorCode code, std::string path,
                                           const std::string& message)
    : std::runtime_error(message), code_(code), path_(std::move(path)) {}

/*
{
  "責務": {
    "code": "問題の種類を返す"
  },
  "処理": [
    "1: 保持している問題の種類を返す"
  ],
  "引数": {},
  "戻り値": {
    "code": "SecurityProfileErrorCode"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
SecurityProfileErrorCode SecurityProfileError::code() const noexcept {
    return code_;
}

/*
{
  "責務": {
    "path": "問題の場所を返す"
  },
  "処理": [
    "1: 保持している場所を返す"
  ],
  "引数": {},
  "戻り値": {
    "path": "JSONパスまたは引数名"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
const std::string& SecurityProfileError::path() const noexcept {
    return path_;
}

/*
{
  "責務": {
    "decision_name": "判断値をJSON上の語へ変換する"
  },
  "処理": [
    "1: allow / deny / ask のいずれかを返す",
    "2: 未知の値は空文字を返す"
  ],
  "引数": {
    "decision": "判断値"
  },
  "戻り値": {
    "name": "allow / deny / ask、未知の値は空文字"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string_view decision_name(const SecurityDecision decision) noexcept {
    switch (decision) {
    case SecurityDecision::allow:
        return "allow";
    case SecurityDecision::deny:
        return "deny";
    case SecurityDecision::ask:
        return "ask";
    }
    return "";
}

/*
{
  "責務": {
    "parse_decision": "JSON上の語を判断値へ変換する"
  },
  "処理": [
    "1: allow / deny / ask を判断値へ対応させる",
    "2: それ以外は無効として空を返す"
  ],
  "引数": {
    "text": "JSON上の判断語"
  },
  "戻り値": {
    "decision": "対応する判断値、無効なら nullopt"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::optional<SecurityDecision> parse_decision(const std::string_view text) noexcept {
    if (text == "allow")
        return SecurityDecision::allow;
    if (text == "deny")
        return SecurityDecision::deny;
    if (text == "ask")
        return SecurityDecision::ask;
    return std::nullopt;
}

/*
{
  "責務": {
    "permission_kind_key": "権限種別をJSON上のキー名へ変換する"
  },
  "処理": [
    "1: 対応表から6種のキー名を返す",
    "2: 未知の値は空文字を返す"
  ],
  "引数": {
    "kind": "権限種別"
  },
  "戻り値": {
    "key": "JSON上のキー名、未知の値は空文字"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string_view permission_kind_key(const PermissionKind kind) noexcept {
    for (const auto& entry : kPermissionKeys) {
        if (entry.kind == kind)
            return entry.key;
    }
    return "";
}

/*
{
  "責務": {
    "parse_permission_kind": "JSON上のキー名を権限種別へ変換する"
  },
  "処理": [
    "1: 6種のキー名と完全一致するものだけを対応させる",
    "2: それ以外は無効として空を返す"
  ],
  "引数": {
    "text": "JSON上のキー名"
  },
  "戻り値": {
    "kind": "対応する権限種別、無効なら nullopt"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::optional<PermissionKind> parse_permission_kind(const std::string_view text) noexcept {
    for (const auto& entry : kPermissionKeys) {
        if (entry.key == text)
            return entry.kind;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "all_permission_kinds": "6種の権限種別を、定義順の固定順序で返す"
  },
  "処理": [
    "1: network・filesystem・child_process・native_library・environment・gpu の順に返す"
  ],
  "引数": {},
  "戻り値": {
    "kinds": "権限種別の固定順リスト"
  },
  "副作用": {
    "なし": "静的な一覧を返す"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
const std::vector<PermissionKind>& all_permission_kinds() noexcept {
    static const std::vector<PermissionKind> kinds{
        PermissionKind::network,        PermissionKind::filesystem,  PermissionKind::child_process,
        PermissionKind::native_library, PermissionKind::environment, PermissionKind::gpu,
    };
    return kinds;
}

/*
{
  "責務": {
    "is_builtin_security_profile": "名前が組み込みプロファイル（strict / standard / permissive）かを判定する"
  },
  "処理": [
    "1: 3つの組み込み名と完全一致するかを返す"
  ],
  "引数": {
    "name": "プロファイル名"
  },
  "戻り値": {
    "builtin": "組み込みならtrue"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
bool is_builtin_security_profile(const std::string_view name) noexcept {
    return std::any_of(kBuiltins.begin(), kBuiltins.end(),
                       [name](const BuiltinEntry& entry) { return entry.name == name; });
}

/*
{
  "責務": {
    "make_builtin_security_profile": "組み込みプロファイルの工場出荷時の内容を返す"
  },
  "処理": [
    "1: 名前が組み込みか確認する",
    "2: strict / standard / permissive の固定判断表から内容を作る"
  ],
  "引数": {
    "name": "strict / standard / permissive のいずれか"
  },
  "戻り値": {
    "profile": "工場出荷時の内容"
  },
  "副作用": {
    "なし": "固定値から新しいオブジェクトを作る"
  },
  "エラー": {
    "unknown_profile": "組み込み名以外の場合に投げる"
  }
}
*/
SecurityProfile make_builtin_security_profile(const std::string_view name) {
    for (const auto& entry : kBuiltins) {
        if (entry.name != name)
            continue;
        SecurityProfile profile;
        profile.name = std::string(entry.name);
        for (std::size_t index = 0; index < kPermissionKeys.size(); ++index)
            profile.decisions.emplace(kPermissionKeys[index].kind, entry.decisions[index]);
        return profile;
    }
    throw SecurityProfileError(SecurityProfileErrorCode::unknown_profile, "name",
                               "組み込みプロファイルではありません。");
}

/*
{
  "責務": {
    "security_profile_error_name": "問題の種類を固定のJSON語で返す"
  },
  "処理": [
    "1: 各 SecurityProfileErrorCode に対応する snake_case の名前を返す"
  ],
  "引数": {
    "code": "問題の種類"
  },
  "戻り値": {
    "name": "固定の名前"
  },
  "副作用": {
    "なし": "静的な文字列を返す"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string_view security_profile_error_name(const SecurityProfileErrorCode code) noexcept {
    switch (code) {
    case SecurityProfileErrorCode::invalid_json:
        return "invalid_json";
    case SecurityProfileErrorCode::unsupported_schema:
        return "unsupported_schema";
    case SecurityProfileErrorCode::unsupported_version:
        return "unsupported_version";
    case SecurityProfileErrorCode::unknown_field:
        return "unknown_field";
    case SecurityProfileErrorCode::unknown_permission:
        return "unknown_permission";
    case SecurityProfileErrorCode::invalid_decision:
        return "invalid_decision";
    case SecurityProfileErrorCode::invalid_value:
        return "invalid_value";
    case SecurityProfileErrorCode::invalid_type:
        return "invalid_type";
    case SecurityProfileErrorCode::missing_field:
        return "missing_field";
    case SecurityProfileErrorCode::incomplete_profile:
        return "incomplete_profile";
    case SecurityProfileErrorCode::duplicate_entry:
        return "duplicate_entry";
    case SecurityProfileErrorCode::unknown_profile:
        return "unknown_profile";
    case SecurityProfileErrorCode::too_many_profiles:
        return "too_many_profiles";
    case SecurityProfileErrorCode::too_large:
        return "too_large";
    }
    return "unknown";
}

/*
{
  "責務": {
    "validate_security_profile_name": "プロファイル名が安全な文字種・長さかを検査する"
  },
  "処理": [
    "1: 1〜64文字であることを確認する",
    "2: 先頭が英数字であることを確認する",
    "3: 英数字・_・.・- だけであることを確認する"
  ],
  "引数": {
    "name": "検査するプロファイル名"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検査のみを行う"
  },
  "エラー": {
    "invalid_value": "文字数または文字種が不正な場合に投げる"
  }
}
*/
void validate_security_profile_name(const std::string_view name) {
    check_profile_name(name, "name");
}

/*
{
  "責務": {
    "validate_security_profile": "プロファイルの名前と判断が完全かつ有効かを検査する"
  },
  "処理": [
    "1: 名前を検査する",
    "2: 権限種別が6種のいずれかであることを確認する",
    "3: 判断値が allow / deny / ask のいずれかであることを確認する",
    "4: 6種すべての判断が揃っていることを確認する"
  ],
  "引数": {
    "profile": "検査するプロファイル"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検査のみを行う"
  },
  "エラー": {
    "invalid_value": "名前が不正な場合に投げる",
    "unknown_permission": "未知の権限種別が含まれる場合に投げる",
    "invalid_decision": "無効な判断値が含まれる場合に投げる",
    "incomplete_profile": "権限種別が欠けている場合に投げる"
  }
}
*/
void validate_security_profile(const SecurityProfile& profile) {
    validate_security_profile_name(profile.name);
    for (const auto& [kind, decision] : profile.decisions) {
        if (!is_known_kind(kind))
            throw SecurityProfileError(SecurityProfileErrorCode::unknown_permission, "decisions",
                                       "未知の権限種別が含まれています。");
        if (!is_known_decision(decision))
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_decision,
                                       "decisions." + std::string(permission_kind_key(kind)), "判断値が不正です。");
    }
    for (const auto kind : all_permission_kinds()) {
        if (profile.decisions.find(kind) == profile.decisions.end())
            throw SecurityProfileError(SecurityProfileErrorCode::incomplete_profile,
                                       "decisions." + std::string(permission_kind_key(kind)),
                                       "権限種別の判断が欠けています。");
    }
}

/*
{
  "責務": {
    "SecurityProfileStore": "工場出荷時の状態（組み込み3種・既定 standard）で作成する"
  },
  "処理": [
    "1: 組み込み3種を登録する",
    "2: 既定を standard にする"
  ],
  "引数": {},
  "戻り値": {
    "store": "初期化済みのストア"
  },
  "副作用": {
    "なし": "メモリ上の状態のみを作る"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
SecurityProfileStore::SecurityProfileStore() {
    reset_all();
}

/*
{
  "責務": {
    "SecurityProfileStore": "既に検査済みの内容から、ストアを直接組み立てる"
  },
  "処理": [
    "1: 渡された写像と既定名を保持する"
  ],
  "引数": {
    "profiles": "検査済みのプロファイル写像",
    "default_name": "既定プロファイル名（写像に存在すること）"
  },
  "戻り値": {
    "store": "組み立てたストア"
  },
  "副作用": {
    "なし": "メモリ上の状態のみを作る"
  },
  "エラー": {
    "なし": "呼び出し側が検査済みであることを前提とする"
  }
}
*/
SecurityProfileStore::SecurityProfileStore(std::map<std::string, SecurityProfile, std::less<>> profiles,
                                           std::string default_name)
    : profiles_(std::move(profiles)), default_name_(std::move(default_name)) {}

/*
{
  "責務": {
    "set_profile": "プロファイルを検査したうえで追加または置き換える"
  },
  "処理": [
    "1: validate_security_profile で検査する",
    "2: 同名が無ければ件数上限を確認する",
    "3: 同名のプロファイルを置き換える"
  ],
  "引数": {
    "profile": "登録する内容（名前で識別する）"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "プロファイル集合を更新する"
  },
  "エラー": {
    "invalid_value": "名前が不正な場合に投げる",
    "unknown_permission": "未知の権限種別が含まれる場合に投げる",
    "invalid_decision": "無効な判断値が含まれる場合に投げる",
    "incomplete_profile": "権限種別が欠けている場合に投げる",
    "too_many_profiles": "件数上限を超える場合に投げる"
  }
}
*/
void SecurityProfileStore::set_profile(const SecurityProfile& profile) {
    validate_security_profile(profile);
    if (profiles_.find(profile.name) == profiles_.end() && profiles_.size() >= kMaxSecurityProfiles)
        throw SecurityProfileError(SecurityProfileErrorCode::too_many_profiles, "name",
                                   "プロファイルの件数が上限に達しています。");
    profiles_[profile.name] = profile;
}

/*
{
  "責務": {
    "get_profile": "名前を指定してプロファイルの内容を返す"
  },
  "処理": [
    "1: 名前で検索する",
    "2: 見つかった内容を複製して返す"
  ],
  "引数": {
    "name": "プロファイル名"
  },
  "戻り値": {
    "profile": "プロファイルの複製"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "unknown_profile": "登録されていない名前の場合に投げる"
  }
}
*/
SecurityProfile SecurityProfileStore::get_profile(const std::string_view name) const {
    const auto found = profiles_.find(name);
    if (found == profiles_.end())
        throw SecurityProfileError(SecurityProfileErrorCode::unknown_profile, "name", "プロファイルが見つかりません。");
    return found->second;
}

/*
{
  "責務": {
    "list_profiles": "登録済みプロファイルを名前順に列挙する"
  },
  "処理": [
    "1: 名前順に並んだ内容を複製して返す"
  ],
  "引数": {},
  "戻り値": {
    "profiles": "全プロファイルの一覧"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::vector<SecurityProfile> SecurityProfileStore::list_profiles() const {
    std::vector<SecurityProfile> result;
    result.reserve(profiles_.size());
    for (const auto& item : profiles_)
        result.push_back(item.second);
    return result;
}

/*
{
  "責務": {
    "reset_profile": "組み込みは工場出荷時の内容に戻し、利用者作成のプロファイルは削除する"
  },
  "処理": [
    "1: 組み込み名なら工場出荷時の内容で置き換える",
    "2: 利用者作成のプロファイルなら削除する",
    "3: 削除した名前が既定だった場合は既定を standard に戻す"
  ],
  "引数": {
    "name": "対象プロファイル名"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "プロファイル集合と既定を更新する"
  },
  "エラー": {
    "unknown_profile": "登録されていない名前の場合に投げる"
  }
}
*/
void SecurityProfileStore::reset_profile(const std::string_view name) {
    if (is_builtin_security_profile(name)) {
        profiles_[std::string(name)] = make_builtin_security_profile(name);
        return;
    }
    const auto found = profiles_.find(name);
    if (found == profiles_.end())
        throw SecurityProfileError(SecurityProfileErrorCode::unknown_profile, "name", "プロファイルが見つかりません。");
    profiles_.erase(found);
    if (std::string_view(default_name_) == name)
        default_name_ = std::string(kDefaultSecurityProfileName);
}

/*
{
  "責務": {
    "reset_all": "全体を工場出荷時の状態（組み込み3種・既定 standard）に戻す"
  },
  "処理": [
    "1: 全プロファイルを消す",
    "2: 組み込み3種を工場出荷時の内容で登録する",
    "3: 既定を standard にする"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {
    "状態変更": "ストア全体を初期化する"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
void SecurityProfileStore::reset_all() {
    profiles_.clear();
    for (const auto& entry : kBuiltins)
        profiles_[std::string(entry.name)] = make_builtin_security_profile(entry.name);
    default_name_ = std::string(kDefaultSecurityProfileName);
}

/*
{
  "責務": {
    "set_default_profile": "既定プロファイルを選び直す"
  },
  "処理": [
    "1: 名前が登録済みか確認する",
    "2: 既定の名前を更新する"
  ],
  "引数": {
    "name": "新しい既定のプロファイル名"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "既定の名前を更新する"
  },
  "エラー": {
    "unknown_profile": "登録されていない名前の場合に投げる"
  }
}
*/
void SecurityProfileStore::set_default_profile(const std::string_view name) {
    if (profiles_.find(name) == profiles_.end())
        throw SecurityProfileError(SecurityProfileErrorCode::unknown_profile, "name",
                                   "既定にするプロファイルが見つかりません。");
    default_name_ = std::string(name);
}

/*
{
  "責務": {
    "default_profile_name": "既定プロファイルの名前を返す"
  },
  "処理": [
    "1: 保持している既定名を返す"
  ],
  "引数": {},
  "戻り値": {
    "name": "既定プロファイル名"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
const std::string& SecurityProfileStore::default_profile_name() const noexcept {
    return default_name_;
}

/*
{
  "責務": {
    "default_profile": "既定プロファイルの内容を複製して返す"
  },
  "処理": [
    "1: 既定名で検索する",
    "2: 内容を複製して返す"
  ],
  "引数": {},
  "戻り値": {
    "profile": "既定プロファイルの複製"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "unknown_profile": "既定が登録されていない場合に投げる（通常は起きない不変条件違反）"
  }
}
*/
SecurityProfile SecurityProfileStore::default_profile() const {
    return get_profile(default_name_);
}

/*
{
  "責務": {
    "serialize": "ストア全体を決定的なJSON文字列へ変換する"
  },
  "処理": [
    "1: schema・version・既定・プロファイルを固定の順序で出力する",
    "2: プロファイルは名前順、権限種別は定義順に並べる",
    "3: 2個の空白による固定の字下げを用いる"
  ],
  "引数": {},
  "戻り値": {
    "json": "UTF-8のJSON文字列"
  },
  "副作用": {
    "なし": "文字列を作るのみで、ファイルには触れない"
  },
  "エラー": {
    "なし": "保持している内容は検査済みのため、通常は例外を投げない"
  }
}
*/
std::string SecurityProfileStore::serialize() const {
    std::string out;
    out += "{\n";
    out += "  \"schema\": \"" + std::string(kSecurityProfileSchema) + "\",\n";
    out += "  \"version\": " + std::to_string(kSecurityProfileVersion) + ",\n";
    out += "  \"default_profile\": \"" + default_name_ + "\",\n";
    if (profiles_.empty()) {
        out += "  \"profiles\": []\n}";
        return out;
    }
    out += "  \"profiles\": [\n";
    std::size_t profile_index = 0;
    for (const auto& item : profiles_) {
        const SecurityProfile& profile = item.second;
        out += "    {\n";
        out += "      \"name\": \"" + profile.name + "\",\n";
        out += "      \"decisions\": {\n";
        for (std::size_t index = 0; index < kPermissionKeys.size(); ++index) {
            const auto& entry = kPermissionKeys[index];
            out += "        \"" + std::string(entry.key) + "\": \"" +
                   std::string(decision_name(profile.decisions.at(entry.kind))) + "\"";
            out += index + 1 < kPermissionKeys.size() ? ",\n" : "\n";
        }
        out += "      }\n";
        out += "    }";
        out += ++profile_index < profiles_.size() ? ",\n" : "\n";
    }
    out += "  ]\n}";
    return out;
}

/*
{
  "責務": {
    "deserialize": "JSON文字列からストアを厳格に復元する"
  },
  "処理": [
    "1: 入力の大きさを確認する",
    "2: JSON構文を読み、重複キーを拒否する",
    "3: schema と version を確認する",
    "4: 未知の項目・未知の権限種別・判断値・型・必須項目を検査する",
    "5: 名前の重複・件数上限（組み込み3種を含む総数で64件まで）・既定の存在を確認する",
    "補足: 組み込み名（strict / standard / permissive）のエントリがあれば、その内容で組み込みを置き換える。reset_profile で工場出荷時に戻せる"
  ],
  "引数": {
    "json": "serialize で作られたJSON文字列"
  },
  "戻り値": {
    "store": "復元したストア"
  },
  "副作用": {
    "なし": "文字列を読むのみで、ファイルには触れない"
  },
  "エラー": {
    "invalid_json": "JSON構文が不正な場合に投げる",
    "unsupported_schema": "schema名が違う場合に投げる",
    "unsupported_version": "versionが1以外の場合に投げる",
    "unknown_field": "未知の項目がある場合に投げる",
    "unknown_permission": "未知の権限種別がある場合に投げる",
    "invalid_decision": "判断値が allow / deny / ask 以外の場合に投げる",
    "invalid_value": "名前や大きさなどの値が不正な場合に投げる",
    "invalid_type": "値の型が違う場合に投げる",
    "missing_field": "必須項目が無い場合に投げる",
    "incomplete_profile": "権限種別が欠けている場合に投げる",
    "duplicate_entry": "キーやプロファイル名が重複する場合に投げる",
    "unknown_profile": "既定が一覧に無い場合に投げる",
    "too_many_profiles": "件数上限を超える場合に投げる",
    "too_large": "入力が上限を超える場合に投げる"
  }
}
*/
SecurityProfileStore SecurityProfileStore::deserialize(const std::string_view json) {
    if (json.size() > kMaxSecurityProfileJsonBytes)
        throw SecurityProfileError(SecurityProfileErrorCode::too_large, "$", "入力が大きすぎます。");

    const JsonValue root = JsonParser(json).parse_document();
    if (root.kind != JsonValue::Kind::object)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, "$", "ルートはobjectで指定してください。");

    const JsonValue* schema = find_member(root, "schema");
    if (schema == nullptr)
        throw SecurityProfileError(SecurityProfileErrorCode::missing_field, "$.schema", "schemaは必須です。");
    if (schema->kind != JsonValue::Kind::string)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, "$.schema",
                                   "schemaは文字列で指定してください。");
    if (schema->text != kSecurityProfileSchema)
        throw SecurityProfileError(SecurityProfileErrorCode::unsupported_schema, "$.schema",
                                   "対応していないschemaです。");

    const JsonValue* version = find_member(root, "version");
    if (version == nullptr)
        throw SecurityProfileError(SecurityProfileErrorCode::missing_field, "$.version", "versionは必須です。");
    if (version->kind != JsonValue::Kind::integer)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, "$.version",
                                   "versionは整数で指定してください。");
    if (version->number != static_cast<std::uint64_t>(kSecurityProfileVersion))
        throw SecurityProfileError(SecurityProfileErrorCode::unsupported_version, "$.version",
                                   "対応していないversionです。");

    check_known_keys(root, {"schema", "version", "default_profile", "profiles"}, "$");

    const JsonValue* default_profile = find_member(root, "default_profile");
    if (default_profile == nullptr)
        throw SecurityProfileError(SecurityProfileErrorCode::missing_field, "$.default_profile",
                                   "default_profileは必須です。");
    if (default_profile->kind != JsonValue::Kind::string)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, "$.default_profile",
                                   "default_profileは文字列で指定してください。");

    const JsonValue* profiles = find_member(root, "profiles");
    if (profiles == nullptr)
        throw SecurityProfileError(SecurityProfileErrorCode::missing_field, "$.profiles", "profilesは必須です。");
    if (profiles->kind != JsonValue::Kind::array)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, "$.profiles",
                                   "profilesは配列で指定してください。");
    if (profiles->items.size() > kMaxSecurityProfiles)
        throw SecurityProfileError(SecurityProfileErrorCode::too_many_profiles, "$.profiles",
                                   "プロファイルの件数が上限を超えています。");

    // 組み込み3種は常に存在させ、保存内容があればそれで上書きする。
    std::map<std::string, SecurityProfile, std::less<>> loaded;
    for (const char* builtin : {"strict", "standard", "permissive"})
        loaded.emplace(builtin, make_builtin_security_profile(builtin));
    std::set<std::string, std::less<>> seen;
    for (std::size_t index = 0; index < profiles->items.size(); ++index) {
        const std::string path = "$.profiles[" + std::to_string(index) + "]";
        SecurityProfile profile = parse_profile(profiles->items[index], path);
        if (!seen.insert(profile.name).second)
            throw SecurityProfileError(SecurityProfileErrorCode::duplicate_entry, path + ".name",
                                       "プロファイル名が重複しています。");
        loaded[profile.name] = std::move(profile);
    }
    // 件数は組み込みを含む全体で数える。set_profile と同じ基準で、上限 kMaxSecurityProfiles を超えたら拒否する。
    if (loaded.size() > kMaxSecurityProfiles)
        throw SecurityProfileError(SecurityProfileErrorCode::too_many_profiles, "$.profiles",
                                   "プロファイルの件数が上限を超えています。");

    if (loaded.find(default_profile->text) == loaded.end())
        throw SecurityProfileError(SecurityProfileErrorCode::unknown_profile, "$.default_profile",
                                   "既定のプロファイルが一覧にありません。");
    return SecurityProfileStore(std::move(loaded), default_profile->text);
}

} // namespace kadoka::model_registry
