#include "kadoka/ai_package/preset_manifest.hpp"

#include "json_text_util.hpp"
#include "kadoka/json/json_document.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": {
    "make_issue": "検査の問題1件を作る"
  },
  "引数": {
    "code": "問題の種類",
    "path": "問題の場所",
    "message": "人が読むための説明"
  },
  "戻り値": {
    "issue": "作った問題"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
PresetManifestIssue make_issue(PresetManifestIssueCode code, std::string path, std::string message) {
    PresetManifestIssue issue;
    issue.code = code;
    issue.path = std::move(path);
    issue.message = std::move(message);
    return issue;
}

/*
{
  "責務": {
    "is_id_char": "Technique IDに使える1文字かを判定する"
  },
  "引数": {
    "c": "判定する文字"
  },
  "戻り値": {
    "allowed": "英小文字・数字・ハイフン・アンダースコアなら真"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool is_id_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

/*
{
  "責務": {
    "is_json_whitespace": "JSONの空白文字かを判定する"
  },
  "引数": {
    "c": "判定する文字"
  },
  "戻り値": {
    "is_whitespace": "空白・タブ・改行・復帰なら真"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool is_json_whitespace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/*
{
  "責務": {
    "trim_json_whitespace": "値の前後にあるJSONの空白を取り除く"
  },
  "引数": {
    "text": "取り除く対象の文字列"
  },
  "戻り値": {
    "trimmed": "前後の空白を除いた部分"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::string_view trim_json_whitespace(std::string_view text) noexcept {
    std::size_t first = 0;
    std::size_t last = text.size();
    while (first < last && is_json_whitespace(text[first])) {
        ++first;
    }
    while (last > first && is_json_whitespace(text[last - 1])) {
        --last;
    }
    return text.substr(first, last - first);
}

/*
{
  "責務": {
    "parse_kind": "kindの文字列を種類へ変換する"
  },
  "引数": {
    "text": "JSONのkindの値"
  },
  "戻り値": {
    "kind": "対応する種類。許可されない文字列では空"
  },
  "処理": [
    "technique と official_reference のみを受け付ける"
  ]
}
*/
std::optional<PresetKind> parse_kind(std::string_view text) {
    if (text == "technique") {
        return PresetKind::technique;
    }
    if (text == "official_reference") {
        return PresetKind::official_reference;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "parse_learning": "learningの文字列を学習の扱いへ変換する"
  },
  "引数": {
    "text": "JSONのlearningの値"
  },
  "戻り値": {
    "learning": "対応する学習の扱い。許可されない文字列では空"
  },
  "処理": [
    "none・trainable・fixed のみを受け付ける"
  ]
}
*/
std::optional<LearningMode> parse_learning(std::string_view text) {
    if (text == "none") {
        return LearningMode::none;
    }
    if (text == "trainable") {
        return LearningMode::trainable;
    }
    if (text == "fixed") {
        return LearningMode::fixed;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "find_member": "JSONオブジェクトから指定キーの値を探す"
  },
  "引数": {
    "object": "探す対象のJSONオブジェクト",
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
const json::Node* find_member(const json::Node& object, std::string_view key) noexcept {
    return object.find(key);
}

/*
{
  "責務": {
    "read_text": "JSONの文字列の値を読み、型と制御文字を検査する"
  },
  "引数": {
    "node": "読むJSONの値（欠落時は nullptr）",
    "path": "問題を記録するJSONの場所",
    "out": "読んだ文字列の格納先",
    "issues": "見つかった問題の追加先"
  },
  "副作用": {
    "out への代入": "文字列なら値を格納する",
    "issues への追加": "欠落・型の不一致・制御文字を記録する"
  }
}
*/
void read_text(const json::Node* node, const std::string& path, std::string& out,
               std::vector<PresetManifestIssue>& issues) {
    if (node == nullptr) {
        issues.push_back(make_issue(PresetManifestIssueCode::missing_field, path, "項目は必須です"));
        return;
    }
    if (node->kind != json::Kind::String) {
        issues.push_back(make_issue(PresetManifestIssueCode::invalid_type, path, "文字列である必要があります"));
        return;
    }
    out = node->text;
}

/*
{
  "責務": {
    "read_text_array": "JSONの文字列配列を読み、型を検査する"
  },
  "引数": {
    "node": "読むJSONの値（欠落時は nullptr）",
    "path": "問題を記録するJSONの場所",
    "out": "読んだ文字列の格納先",
    "issues": "見つかった問題の追加先"
  },
  "副作用": {
    "out への代入": "配列なら要素を格納する",
    "issues への追加": "欠落・配列でない・要素が文字列でないことを記録する"
  }
}
*/
void read_text_array(const json::Node* node, const std::string& path, std::vector<std::string>& out,
                     std::vector<PresetManifestIssue>& issues) {
    if (node == nullptr) {
        issues.push_back(make_issue(PresetManifestIssueCode::missing_field, path, "項目は必須です"));
        return;
    }
    if (node->kind != json::Kind::Array) {
        issues.push_back(make_issue(PresetManifestIssueCode::invalid_type, path, "配列である必要があります"));
        return;
    }
    for (std::size_t index = 0; index < node->values.size(); ++index) {
        const json::Node& element = node->values[index];
        const std::string element_path = path + "[" + std::to_string(index) + "]";
        if (element.kind != json::Kind::String) {
            issues.push_back(
                make_issue(PresetManifestIssueCode::invalid_type, element_path, "文字列である必要があります"));
            continue;
        }
        out.push_back(element.text);
    }
}

/*
{
  "責務": {
    "is_valid_text_element": "配列の要素の文字列が空でなく制御文字を含まないかを判定する"
  },
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "valid": "空でなく制御文字を含まなければ真"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool is_valid_text_element(std::string_view value) noexcept {
    return !value.empty() && !contains_control_byte(value);
}

} // namespace

/*
{
  "責務": {
    "validate_preset_manifest": "構造体のPreset manifestを検証規則に照らし、見つかった問題を全て返す"
  },
  "引数": {
    "manifest": "検証するPreset manifest"
  },
  "戻り値": {
    "issues": "問題一覧。問題がなければ空"
  },
  "処理": [
    "id が空でなく、英小文字・数字・ハイフン・アンダースコアのみかを検査する",
    "version が空でないかを検査する",
    "kind と learning が許可された値かを検査する",
    "compatible_games が1件以上あり、各要素が空でなく制御文字を含まないかを検査する",
    "required_capabilities の各要素が空でなく制御文字を含まないかを検査する"
  ]
}
*/
std::vector<PresetManifestIssue> validate_preset_manifest(const PresetManifest& manifest) {
    std::vector<PresetManifestIssue> issues;

    if (manifest.id.empty()) {
        issues.push_back(make_issue(PresetManifestIssueCode::invalid_value, "$.id", "idは空にできません"));
    } else {
        for (const char c : manifest.id) {
            if (!is_id_char(c)) {
                issues.push_back(make_issue(PresetManifestIssueCode::invalid_value, "$.id",
                                            "idは英小文字・数字・ハイフン・アンダースコアのみ使えます"));
                break;
            }
        }
    }

    if (!is_valid_text_element(manifest.version)) {
        issues.push_back(make_issue(PresetManifestIssueCode::invalid_value, "$.version",
                                    "versionは空にできず、制御文字を含めません"));
    }

    switch (manifest.kind) {
    case PresetKind::technique:
    case PresetKind::official_reference:
        break;
    default:
        issues.push_back(make_issue(PresetManifestIssueCode::invalid_value, "$.kind", "未知のkindです"));
    }

    switch (manifest.learning) {
    case LearningMode::none:
    case LearningMode::trainable:
    case LearningMode::fixed:
        break;
    default:
        issues.push_back(make_issue(PresetManifestIssueCode::invalid_value, "$.learning", "未知のlearningです"));
    }

    if (manifest.compatible_games.empty()) {
        issues.push_back(make_issue(PresetManifestIssueCode::invalid_value, "$.compatible_games",
                                    "compatible_gamesは1件以上必要です"));
    }
    for (std::size_t index = 0; index < manifest.compatible_games.size(); ++index) {
        if (!is_valid_text_element(manifest.compatible_games[index])) {
            issues.push_back(make_issue(PresetManifestIssueCode::invalid_value,
                                        "$.compatible_games[" + std::to_string(index) + "]",
                                        "対応ゲームは空にできず、制御文字を含めません"));
        }
    }

    for (std::size_t index = 0; index < manifest.required_capabilities.size(); ++index) {
        if (!is_valid_text_element(manifest.required_capabilities[index])) {
            issues.push_back(make_issue(PresetManifestIssueCode::invalid_value,
                                        "$.required_capabilities[" + std::to_string(index) + "]",
                                        "必要な機能は空にできず、制御文字を含めません"));
        }
    }

    return issues;
}

/*
{
  "責務": {
    "deserialize_preset_manifest": "JSONからPreset manifestを復元し、構造と値を検査する"
  },
  "引数": {
    "json": "読み込むPreset manifest JSON"
  },
  "戻り値": {
    "manifest": "復元して検査済みのPreset manifest"
  },
  "処理": [
    "JSON構文を解析し、ルートがobjectであることを確認する",
    "schema名と schema_version を確認し、未対応ならすぐに拒否する",
    "未知の項目、必須項目、型、kind と learning の値を検査しながら復元する",
    "config はJSONオブジェクトであることを確認し、元の文字列のまま保持する",
    "復元した内容を validate_preset_manifest で検査する"
  ],
  "エラー": {
    "PresetManifestError": "構文、schema、版、型、値などの問題が1件でもある場合（issuesに全件を入れる）"
  }
}
*/
PresetManifest deserialize_preset_manifest(std::string_view input) {
    json::Node root;
    try {
        root = json::parse(input);
    } catch (const json::ParseError& error) {
        throw PresetManifestError("invalid JSON", {make_issue(PresetManifestIssueCode::invalid_json, "$",
                                                              "JSON構文が不正です: " + error.message())});
    }
    if (root.kind != json::Kind::Object) {
        throw PresetManifestError(
            "manifest must be a JSON object",
            {make_issue(PresetManifestIssueCode::invalid_type, "$", "manifestはobjectである必要があります")});
    }

    // schema名と版は、中身を解釈する前に確認する。未対応の形式を部分的に読まないため。
    const json::Node* schema = find_member(root, "schema");
    if (schema == nullptr || schema->kind != json::Kind::String) {
        throw PresetManifestError("schema must be a string", {make_issue(PresetManifestIssueCode::missing_field,
                                                                         "$.schema", "schemaは文字列で必須です")});
    }
    if (schema->text != kPresetManifestSchema) {
        throw PresetManifestError("unsupported schema",
                                  {make_issue(PresetManifestIssueCode::unsupported_schema, "$.schema",
                                              "未対応のschemaです: " + schema->text)});
    }

    const json::Node* schema_version = find_member(root, "schema_version");
    if (schema_version == nullptr) {
        throw PresetManifestError(
            "schema_version is required",
            {make_issue(PresetManifestIssueCode::missing_field, "$.schema_version", "schema_versionは整数で必須です")});
    }
    if (schema_version->kind != json::Kind::Number) {
        throw PresetManifestError("schema_version must be an integer",
                                  {make_issue(PresetManifestIssueCode::invalid_type, "$.schema_version",
                                              "schema_versionは整数である必要があります")});
    }
    std::uint64_t parsed_version = 0;
    const std::string& version_text = schema_version->text;
    const auto [end, ec] =
        std::from_chars(version_text.data(), version_text.data() + version_text.size(), parsed_version);
    // 整数として読めたが uint64 の範囲を超える場合は、版の不一致として unsupported_version にする。
    if (ec == std::errc::result_out_of_range && end == version_text.data() + version_text.size()) {
        throw PresetManifestError("unsupported schema_version",
                                  {make_issue(PresetManifestIssueCode::unsupported_version, "$.schema_version",
                                              "未対応のschema_versionです: " + version_text)});
    }
    if (ec != std::errc{} || end != version_text.data() + version_text.size()) {
        throw PresetManifestError("schema_version must be an integer",
                                  {make_issue(PresetManifestIssueCode::invalid_type, "$.schema_version",
                                              "schema_versionは整数である必要があります")});
    }
    if (parsed_version != static_cast<std::uint64_t>(kPresetManifestSchemaVersion)) {
        throw PresetManifestError("unsupported schema_version",
                                  {make_issue(PresetManifestIssueCode::unsupported_version, "$.schema_version",
                                              "未対応のschema_versionです: " + version_text)});
    }

    std::vector<PresetManifestIssue> issues;
    static constexpr std::string_view known_keys[] = {
        "schema",           "schema_version",        "id",       "version", "kind",
        "compatible_games", "required_capabilities", "learning", "config"};
    for (const std::string& key : root.keys) {
        bool known = false;
        for (const std::string_view candidate : known_keys) {
            if (key == candidate) {
                known = true;
                break;
            }
        }
        if (!known) {
            issues.push_back(
                make_issue(PresetManifestIssueCode::unknown_field, "$." + key, "manifestに未知の項目があります"));
        }
    }

    PresetManifest manifest;
    read_text(find_member(root, "id"), "$.id", manifest.id, issues);
    read_text(find_member(root, "version"), "$.version", manifest.version, issues);
    read_text_array(find_member(root, "compatible_games"), "$.compatible_games", manifest.compatible_games, issues);
    read_text_array(find_member(root, "required_capabilities"), "$.required_capabilities",
                    manifest.required_capabilities, issues);

    // kind と learning は許可された値の一覧で読む。範囲外の文字列は invalid_value として拒否する。
    // キーが存在し文字列の場合は、空文字列を含めて必ず parse_kind で検査する。
    const json::Node* kind_node = find_member(root, "kind");
    std::string kind_text;
    read_text(kind_node, "$.kind", kind_text, issues);
    if (kind_node != nullptr && kind_node->kind == json::Kind::String) {
        if (const auto kind = parse_kind(kind_text)) {
            manifest.kind = *kind;
        } else {
            issues.push_back(
                make_issue(PresetManifestIssueCode::invalid_value, "$.kind", "未知のkindです: " + kind_text));
        }
    }

    // キーが存在し文字列の場合は、空文字列を含めて必ず parse_learning で検査する。
    const json::Node* learning_node = find_member(root, "learning");
    std::string learning_text;
    read_text(learning_node, "$.learning", learning_text, issues);
    if (learning_node != nullptr && learning_node->kind == json::Kind::String) {
        if (const auto learning = parse_learning(learning_text)) {
            manifest.learning = *learning;
        } else {
            issues.push_back(make_issue(PresetManifestIssueCode::invalid_value, "$.learning",
                                        "未知のlearningです: " + learning_text));
        }
    }

    // config は解析せず、元の入力の該当範囲をそのまま保持する。オブジェクト以外は拒否する。
    const json::Node* config = find_member(root, "config");
    if (config == nullptr) {
        issues.push_back(make_issue(PresetManifestIssueCode::missing_field, "$.config", "configは必須です"));
    } else if (config->kind != json::Kind::Object) {
        issues.push_back(
            make_issue(PresetManifestIssueCode::invalid_type, "$.config", "configはobjectである必要があります"));
    } else {
        manifest.config = std::string(trim_json_whitespace(input.substr(config->begin, config->end - config->begin)));
    }

    if (!issues.empty()) {
        throw PresetManifestError("invalid preset manifest", std::move(issues));
    }

    issues = validate_preset_manifest(manifest);
    if (!issues.empty()) {
        throw PresetManifestError("invalid preset manifest", std::move(issues));
    }
    return manifest;
}

} // namespace kadoka::shogi::ai_package
