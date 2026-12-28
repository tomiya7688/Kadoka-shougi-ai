#include "kadoka/model_registry/model_hub_security_profile.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <set>
#include <string>
#include <system_error>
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
    std::array<ProfileDecision, 6> decisions;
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
     {ProfileDecision::deny, ProfileDecision::deny, ProfileDecision::deny, ProfileDecision::deny, ProfileDecision::deny,
      ProfileDecision::ask}},
    {kStandardSecurityProfileName,
     {ProfileDecision::ask, ProfileDecision::ask, ProfileDecision::deny, ProfileDecision::ask, ProfileDecision::ask,
      ProfileDecision::allow}},
    {kPermissiveSecurityProfileName,
     {ProfileDecision::allow, ProfileDecision::allow, ProfileDecision::ask, ProfileDecision::ask,
      ProfileDecision::allow, ProfileDecision::allow}},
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
    "check_package_id": "パッケージ識別子の長さと文字種を検査する（プロファイル名と同じ規則）"
  },
  "処理": [
    "1: 1文字以上64文字以下であることを確認する",
    "2: 先頭は英数字、以降は英数字・_・.・- だけであることを確認する"
  ],
  "引数": {
    "package_id": "検査するパッケージ識別子",
    "path": "エラーに載せる場所"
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
void check_package_id(const std::string_view package_id, const std::string& path) {
    if (package_id.empty() || package_id.size() > kMaxSecurityProfileNameLength)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_value, path,
                                   "パッケージ識別子は1文字以上64文字以下で指定してください。");
    for (std::size_t index = 0; index < package_id.size(); ++index) {
        const char c = package_id[index];
        const bool alnum = is_ascii_alnum(c);
        if (index == 0 && !alnum)
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_value, path,
                                       "パッケージ識別子は英数字で始めてください。");
        if (!alnum && c != '_' && c != '.' && c != '-')
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_value, path,
                                       "パッケージ識別子に使えるのは英数字と_.-だけです。");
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
bool is_known_decision(const ProfileDecision decision) noexcept {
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
  "責務": "共通JSONコアの解析結果を、このファイルの JsonValue へ変換する。この版が扱わない値は拒否する",
  "引数": {
    "node": "共通コアが返した解析結果"
  },
  "戻り値": {
    "value": "同じ内容の JsonValue"
  },
  "エラー": {
    "invalid_json": "null・真偽値・整数でない数値・uint64 の範囲外を送出する"
  }
}
*/
JsonValue to_json_value(const ::kadoka::shogi::json::Node& node) {
    switch (node.kind) {
    case ::kadoka::shogi::json::Kind::Null:
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_json, "$", "null は使えません");
    case ::kadoka::shogi::json::Kind::Boolean:
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_json, "$", "真偽値は使えません");
    case ::kadoka::shogi::json::Kind::Number: {
        // 非負の整数（数字だけ）に限る。符号・小数・指数表記は拒否する
        if (node.text.empty() || node.text.find_first_not_of("0123456789") != std::string::npos) {
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_json, "$", "数値は非負の整数だけ使えます");
        }
        JsonValue value;
        value.kind = JsonValue::Kind::integer;
        const char* last = node.text.data() + node.text.size();
        const auto result = std::from_chars(node.text.data(), last, value.number);
        if (result.ec != std::errc() || result.ptr != last) {
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_json, "$", "整数が範囲外です");
        }
        return value;
    }
    case ::kadoka::shogi::json::Kind::String: {
        JsonValue value;
        value.kind = JsonValue::Kind::string;
        value.text = node.text;
        return value;
    }
    case ::kadoka::shogi::json::Kind::Array: {
        JsonValue value;
        value.kind = JsonValue::Kind::array;
        for (const auto& child : node.values) {
            value.items.push_back(to_json_value(child));
        }
        return value;
    }
    case ::kadoka::shogi::json::Kind::Object: {
        JsonValue value;
        value.kind = JsonValue::Kind::object;
        value.keys = node.keys;
        for (const auto& child : node.values) {
            value.values.push_back(to_json_value(child));
        }
        return value;
    }
    }
    throw std::logic_error("未知のJSON値の種類です");
}

/*
{
  "責務": "入力のJSON文字列を共通コアで読み、JsonValue として返す",
  "引数": {
    "input": "解析するJSON文字列"
  },
  "戻り値": {
    "value": "解析したJSON値"
  },
  "エラー": {
    "invalid_json": "構文が不正な場合。メッセージに位置を付ける。入れ子は kMaxJsonDepth 段まで、\\u は ASCII のみ"
  }
}
*/
JsonValue parse_json_document(const std::string_view input) {
    ::kadoka::shogi::json::ParseOptions options;
    options.max_depth = kMaxJsonDepth;
    options.ascii_unicode_escapes_only = true;
    try {
        return to_json_value(::kadoka::shogi::json::parse(input, options));
    } catch (const ::kadoka::shogi::json::ParseError& error) {
        // 同じキーの重複は duplicate_entry に対応づける。それ以外の構文の誤りは invalid_json
        const auto code = error.kind() == ::kadoka::shogi::json::ParseErrorKind::DuplicateKey
                              ? SecurityProfileErrorCode::duplicate_entry
                              : SecurityProfileErrorCode::invalid_json;
        throw SecurityProfileError(code, "$", error.message() + " 位置: " + std::to_string(error.offset()));
    }
}

/*
{
  "責務": {
    "parse_resource_limits": "JSON objectを資源上限へ検査しながら変換する"
  },
  "処理": [
    "1: object であり未知の項目が無いことを確認する",
    "2: cpu_cores・ram_mb・vram_mb がすべて非負整数であることを確認する"
  ],
  "引数": {
    "value": "resource_limits のJSON value",
    "path": "resource_limits のJSONパス"
  },
  "戻り値": {
    "limits": "検査済みの資源上限"
  },
  "副作用": {
    "なし": "変換のみを行う"
  },
  "エラー": {
    "invalid_type": "型が違う場合に投げる",
    "unknown_field": "未知の項目がある場合に投げる",
    "missing_field": "必須項目が欠けている場合に投げる"
  }
}
*/
ResourceLimits parse_resource_limits(const JsonValue& value, const std::string& path) {
    if (value.kind != JsonValue::Kind::object)
        throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, path,
                                   "resource_limitsはobjectで指定してください。");
    check_known_keys(value, {"cpu_cores", "ram_mb", "vram_mb"}, path);
    ResourceLimits limits;
    const std::array<std::pair<const char*, std::uint64_t*>, 3> fields{
        {{"cpu_cores", &limits.cpu_cores}, {"ram_mb", &limits.ram_mb}, {"vram_mb", &limits.vram_mb}}};
    for (const auto& [key, target] : fields) {
        const JsonValue* member = find_member(value, key);
        if (member == nullptr)
            throw SecurityProfileError(SecurityProfileErrorCode::missing_field, path + "." + key,
                                       "資源上限の項目が欠けています。");
        if (member->kind != JsonValue::Kind::integer)
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, path + "." + key,
                                       "資源上限は非負の整数で指定してください。");
        *target = member->number;
    }
    return limits;
}

/*
{
  "責務": {
    "parse_profile": "JSON objectを1件のSecurityProfileへ検査しながら変換する"
  },
  "処理": [
    "1: object であり未知の項目が無いことを確認する",
    "2: name を検査する",
    "3: decisions の各キーを権限種別、各値を判断値として検査する",
    "4: 6種すべてが揃っていることを確認する",
    "5: resource_limits があれば資源上限を検査する"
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
    check_known_keys(value, {"name", "decisions", "resource_limits"}, path);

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
    if (const JsonValue* limits = find_member(value, "resource_limits"))
        profile.limits = parse_resource_limits(*limits, path + ".resource_limits");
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
std::string_view decision_name(const ProfileDecision decision) noexcept {
    switch (decision) {
    case ProfileDecision::allow:
        return "allow";
    case ProfileDecision::deny:
        return "deny";
    case ProfileDecision::ask:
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
std::optional<ProfileDecision> parse_decision(const std::string_view text) noexcept {
    if (text == "allow")
        return ProfileDecision::allow;
    if (text == "deny")
        return ProfileDecision::deny;
    if (text == "ask")
        return ProfileDecision::ask;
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
    case SecurityProfileErrorCode::profile_in_use:
        return "profile_in_use";
    case SecurityProfileErrorCode::too_many_overrides:
        return "too_many_overrides";
    case SecurityProfileErrorCode::io_error:
        return "io_error";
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
    "default_name": "既定プロファイル名（写像に存在すること）",
    "package_overrides": "検査済みのパッケージ上書きの写像（割り当て先が profiles に存在すること）"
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
                                           std::string default_name,
                                           std::map<std::string, std::string, std::less<>> package_overrides)
    : profiles_(std::move(profiles)), default_name_(std::move(default_name)),
      package_overrides_(std::move(package_overrides)) {}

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
    "2: 利用者作成のプロファイルなら、パッケージ上書きに使われていないか確認する",
    "3: 削除する",
    "4: 削除した名前が既定だった場合は既定を standard に戻す"
  ],
  "引数": {
    "name": "対象プロファイル名"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "プロファイル集合と既定を更新する"
  },
  "エラー": {
    "unknown_profile": "登録されていない名前の場合に投げる",
    "profile_in_use": "パッケージ上書きに使われている利用者作成のプロファイルを削除しようとした場合に投げる（上書きを先に外すか付け替える）"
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
    for (const auto& item : package_overrides_) {
        if (std::string_view(item.second) == name)
            throw SecurityProfileError(
                SecurityProfileErrorCode::profile_in_use, "name",
                "パッケージ上書きに使われているため削除できません。先に上書きを外すか付け替えてください。");
    }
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
    "1: 全プロファイルとパッケージ上書きを消す",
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
    package_overrides_.clear();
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
    "set_package_override": "パッケージに既定とは別のプロファイルを割り当てる（同じパッケージは置き換える）"
  },
  "処理": [
    "1: package_id の文字種と長さを検査する（プロファイル名と同じ規則）",
    "2: profile_name が登録済みか確認する",
    "3: 新規のパッケージなら上書きの件数上限を確認する",
    "4: 同じパッケージの割り当てを置き換える"
  ],
  "引数": {
    "package_id": "対象の AI Package の識別子",
    "profile_name": "割り当てるプロファイル名"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "パッケージ上書きの集合を更新する"
  },
  "エラー": {
    "invalid_value": "package_id の文字数または文字種が不正な場合に投げる",
    "unknown_profile": "profile_name が登録されていない場合に投げる",
    "too_many_overrides": "新規の割り当てで件数上限を超える場合に投げる"
  }
}
*/
void SecurityProfileStore::set_package_override(const std::string_view package_id,
                                                const std::string_view profile_name) {
    check_package_id(package_id, "package_id");
    if (profiles_.find(profile_name) == profiles_.end())
        throw SecurityProfileError(SecurityProfileErrorCode::unknown_profile, "profile_name",
                                   "プロファイルが見つかりません。");
    if (package_overrides_.find(package_id) == package_overrides_.end() &&
        package_overrides_.size() >= kMaxPackageOverrides)
        throw SecurityProfileError(SecurityProfileErrorCode::too_many_overrides, "package_id",
                                   "パッケージ上書きの件数が上限に達しています。");
    package_overrides_[std::string(package_id)] = std::string(profile_name);
}

/*
{
  "責務": {
    "clear_package_override": "パッケージの上書きを外し、既定のプロファイルに従わせる"
  },
  "処理": [
    "1: 上書きがあれば削除する",
    "2: 上書きが無ければ何もしない"
  ],
  "引数": {
    "package_id": "対象の AI Package の識別子"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "パッケージ上書きの集合から1件を削除する（無ければ変化なし）"
  },
  "エラー": {
    "なし": "未登録のパッケージでも例外を投げない（冪等）"
  }
}
*/
void SecurityProfileStore::clear_package_override(const std::string_view package_id) {
    const auto found = package_overrides_.find(package_id);
    if (found != package_overrides_.end())
        package_overrides_.erase(found);
}

/*
{
  "責務": {
    "package_override": "パッケージに割り当てられたプロファイル名を返す"
  },
  "処理": [
    "1: パッケージ識別子で検索する",
    "2: 見つかればプロファイル名を返し、無ければ std::nullopt を返す"
  ],
  "引数": {
    "package_id": "対象の AI Package の識別子"
  },
  "戻り値": {
    "profile_name": "割り当てられたプロファイル名。上書きが無ければ std::nullopt"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::optional<std::string> SecurityProfileStore::package_override(const std::string_view package_id) const {
    const auto found = package_overrides_.find(package_id);
    if (found == package_overrides_.end())
        return std::nullopt;
    return found->second;
}

/*
{
  "責務": {
    "list_package_overrides": "パッケージ上書きを、パッケージ識別子の順に列挙する"
  },
  "処理": [
    "1: パッケージ識別子の順に並べた組を複製して返す"
  ],
  "引数": {},
  "戻り値": {
    "overrides": "（パッケージ識別子, プロファイル名）の一覧"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::vector<std::pair<std::string, std::string>> SecurityProfileStore::list_package_overrides() const {
    std::vector<std::pair<std::string, std::string>> overrides;
    overrides.reserve(package_overrides_.size());
    for (const auto& item : package_overrides_)
        overrides.emplace_back(item.first, item.second);
    return overrides;
}

/*
{
  "責務": {
    "effective_profile_name": "パッケージに実際に適用されるプロファイル名を返す（上書きが既定より優先）"
  },
  "処理": [
    "1: パッケージの上書きがあればそのプロファイル名を返す",
    "2: 上書きが無ければ既定のプロファイル名を返す"
  ],
  "引数": {
    "package_id": "対象の AI Package の識別子"
  },
  "戻り値": {
    "profile_name": "適用されるプロファイル名"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "既定が必ず存在する不変条件に従い、例外を投げない"
  }
}
*/
std::string SecurityProfileStore::effective_profile_name(const std::string_view package_id) const {
    const auto found = package_overrides_.find(package_id);
    if (found != package_overrides_.end())
        return found->second;
    return default_name_;
}

/*
{
  "責務": {
    "effective_profile": "パッケージに実際に適用されるプロファイルの内容を複製して返す"
  },
  "処理": [
    "1: effective_profile_name で適用されるプロファイル名を求める",
    "2: その名前の内容を複製して返す"
  ],
  "引数": {
    "package_id": "対象の AI Package の識別子"
  },
  "戻り値": {
    "profile": "適用されるプロファイルの複製"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "不変条件（上書き先と既定が必ず登録済み）に従い、通常は例外を投げない"
  }
}
*/
SecurityProfile SecurityProfileStore::effective_profile(const std::string_view package_id) const {
    return get_profile(effective_profile_name(package_id));
}

/*
{
  "責務": {
    "serialize": "ストア全体を決定的なJSON文字列へ変換する"
  },
  "処理": [
    "1: schema・version・既定・プロファイルを固定の順序で出力する",
    "2: プロファイルは名前順、権限種別は定義順に並べる",
    "3: 2個の空白による固定の字下げを用いる",
    "補足: 資源上限は設定したプロファイルだけ resource_limits として出力する",
    "4: パッケージ上書きは空でなければ package_overrides として出力し、空なら省略する（旧版と同じバイト列）"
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
        out += "  \"profiles\": []";
    } else {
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
            out += "      }";
            if (profile.limits) {
                out += ",\n      \"resource_limits\": {\n";
                out += "        \"cpu_cores\": " + std::to_string(profile.limits->cpu_cores) + ",\n";
                out += "        \"ram_mb\": " + std::to_string(profile.limits->ram_mb) + ",\n";
                out += "        \"vram_mb\": " + std::to_string(profile.limits->vram_mb) + "\n";
                out += "      }";
            }
            out += "\n    }";
            out += ++profile_index < profiles_.size() ? ",\n" : "\n";
        }
        out += "  ]";
    }
    if (!package_overrides_.empty()) {
        out += ",\n  \"package_overrides\": {\n";
        std::size_t override_index = 0;
        for (const auto& item : package_overrides_) {
            out += "    \"" + item.first + "\": \"" + item.second + "\"";
            out += ++override_index < package_overrides_.size() ? ",\n" : "\n";
        }
        out += "  }";
    }
    out += "\n}";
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
    "6: package_overrides があれば、パッケージ識別子・割り当て先のプロファイル・件数上限（256件）を確認する",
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
    "too_large": "入力が上限を超える場合に投げる",
    "too_many_overrides": "パッケージ上書きの件数が上限を超える場合に投げる"
  }
}
*/
SecurityProfileStore SecurityProfileStore::deserialize(const std::string_view json) {
    if (json.size() > kMaxSecurityProfileJsonBytes)
        throw SecurityProfileError(SecurityProfileErrorCode::too_large, "$", "入力が大きすぎます。");

    const JsonValue root = parse_json_document(json);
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

    check_known_keys(root, {"schema", "version", "default_profile", "profiles", "package_overrides"}, "$");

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

    std::map<std::string, std::string, std::less<>> overrides;
    const JsonValue* package_overrides = find_member(root, "package_overrides");
    if (package_overrides != nullptr) {
        if (package_overrides->kind != JsonValue::Kind::object)
            throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, "$.package_overrides",
                                       "package_overridesはobjectで指定してください。");
        for (std::size_t index = 0; index < package_overrides->keys.size(); ++index) {
            const std::string& package_id = package_overrides->keys[index];
            const std::string path = "$.package_overrides." + package_id;
            check_package_id(package_id, path);
            const JsonValue& raw = package_overrides->values[index];
            if (raw.kind != JsonValue::Kind::string)
                throw SecurityProfileError(SecurityProfileErrorCode::invalid_type, path,
                                           "割り当て先のプロファイル名は文字列で指定してください。");
            if (loaded.find(raw.text) == loaded.end())
                throw SecurityProfileError(SecurityProfileErrorCode::unknown_profile, path,
                                           "上書き先のプロファイルが一覧にありません。");
            if (overrides.size() >= kMaxPackageOverrides)
                throw SecurityProfileError(SecurityProfileErrorCode::too_many_overrides, "$.package_overrides",
                                           "パッケージ上書きの件数が上限を超えています。");
            overrides.emplace(package_id, raw.text);
        }
    }
    return SecurityProfileStore(std::move(loaded), default_profile->text, std::move(overrides));
}

/*
{
  "責務": {
    "save": "ストア全体を一時ファイル経由で設定ファイルへ保存する"
  },
  "処理": [
    "1: 親ディレクトリを作る",
    "2: 前回の異常終了で残った一時ファイル（リンクならリンク自体）を消す",
    "3: 一時ファイルへ書いて閉じる",
    "4: path へ rename する。失敗時は一時ファイルを消す"
  ],
  "引数": {
    "path": "保存先の設定ファイル"
  },
  "戻り値": {},
  "副作用": {
    "ファイル書き込み": "path を置き換える"
  },
  "エラー": {
    "io_error": "ディレクトリ作成・書き込み・置き換えに失敗した場合に投げる"
  }
}
*/
void SecurityProfileStore::save(const std::filesystem::path& path) const {
    const std::string json = serialize();
    auto temporary = path;
    temporary += ".tmp";
    std::error_code error;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), error);
    if (!error)
        std::filesystem::remove(temporary, error);
    if (error)
        throw SecurityProfileError(SecurityProfileErrorCode::io_error, path.string(), "保存先を準備できません。");

    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output.write(json.data(), static_cast<std::streamsize>(json.size()));
    output.close();
    if (output)
        std::filesystem::rename(temporary, path, error);
    if (!output || error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw SecurityProfileError(SecurityProfileErrorCode::io_error, path.string(), "設定を保存できません。");
    }
}

/*
{
  "責務": {
    "load": "設定ファイルからストアを再読込する"
  },
  "処理": [
    "1: 存在しなければ工場出荷時の状態を返す",
    "2: 通常ファイルであることを確認する",
    "3: 上限+1バイトまで読み、deserialize で大きさと内容を検査する"
  ],
  "引数": {
    "path": "読み込む設定ファイル"
  },
  "戻り値": {
    "store": "復元したストア"
  },
  "副作用": {
    "なし": "ファイルを読むのみ"
  },
  "エラー": {
    "io_error": "確認・読み取りに失敗した場合や通常ファイルでない場合に投げる",
    "too_large": "ファイルが上限を超える場合に投げる",
    "その他": "内容の不正は deserialize のエラーをそのまま投げる"
  }
}
*/
SecurityProfileStore SecurityProfileStore::load(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (status.type() == std::filesystem::file_type::not_found)
        return SecurityProfileStore();
    if (error || !std::filesystem::is_regular_file(status))
        throw SecurityProfileError(SecurityProfileErrorCode::io_error, path.string(), "設定ファイルを開けません。");

    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw SecurityProfileError(SecurityProfileErrorCode::io_error, path.string(), "設定ファイルを開けません。");
    std::string json(kMaxSecurityProfileJsonBytes + 1, '\0');
    input.read(json.data(), static_cast<std::streamsize>(json.size()));
    if (input.bad())
        throw SecurityProfileError(SecurityProfileErrorCode::io_error, path.string(), "設定ファイルを読めません。");
    json.resize(static_cast<std::size_t>(input.gcount()));
    return deserialize(json);
}

} // namespace kadoka::model_registry
