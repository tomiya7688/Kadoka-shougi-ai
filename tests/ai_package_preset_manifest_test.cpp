#undef NDEBUG
#include "kadoka/ai_package/preset_manifest.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

// 失敗した検査の件数。CHECK マクロが加算し、main の戻り値に使う。
int g_failures = 0;

/*
{
  "責務": {
    "check": "条件を1件検査し、失敗なら場所と説明を表示する"
  },
  "引数": {
    "ok": "検査する条件の結果",
    "expression": "条件の文字列（表示用）",
    "line": "検査の行番号"
  },
  "副作用": {
    "標準出力": "失敗時に場所を表示する",
    "内部状態": "失敗件数を加算する"
  }
}
*/
void check(bool ok, const char* expression, int line) {
    if (!ok) {
        ++g_failures;
        std::printf("FAILED line %d: %s\n", line, expression);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/*
{
  "責務": {
    "collect_issues": "関数が PresetManifestError を投げたとき、その問題一覧を返す"
  },
  "引数": {
    "function": "検査対象の処理"
  },
  "戻り値": {
    "issues": "投げられた例外の問題一覧。投げられなければ空（テストは失敗扱い）"
  }
}
*/
template <class Function> std::vector<PresetManifestIssue> collect_issues(Function&& function) {
    try {
        function();
    } catch (const PresetManifestError& error) {
        return error.issues();
    }
    assert(false && "PresetManifestError was expected");
    return {};
}

/*
{
  "責務": {
    "has_code": "問題一覧に指定の種類があるかを判定する"
  },
  "引数": {
    "issues": "問題一覧",
    "code": "探す問題の種類"
  },
  "戻り値": {
    "found": "1件以上あればtrue"
  }
}
*/
bool has_code(const std::vector<PresetManifestIssue>& issues, PresetManifestIssueCode code) {
    for (const PresetManifestIssue& issue : issues) {
        if (issue.code == code) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": {
    "has_path": "問題一覧に指定の種類と場所の問題があるかを判定する"
  },
  "引数": {
    "issues": "問題一覧",
    "code": "探す問題の種類",
    "path": "探す場所"
  },
  "戻り値": {
    "found": "一致する問題が1件以上あればtrue"
  }
}
*/
bool has_path(const std::vector<PresetManifestIssue>& issues, PresetManifestIssueCode code, const std::string& path) {
    for (const PresetManifestIssue& issue : issues) {
        if (issue.code == code && issue.path == path) {
            return true;
        }
    }
    return false;
}

// 正常系の technique の manifest。
const char* const kTechniqueJson = R"JSON({
  "schema": "kadoka.preset_manifest",
  "schema_version": 1,
  "id": "alpha-beta_search-1",
  "version": "1.0.0",
  "kind": "technique",
  "compatible_games": ["shogi"],
  "required_capabilities": ["legal_move_listing", "board_encoding"],
  "learning": "trainable",
  "config": {"depth": 3, "use_book": false}
})JSON";

// 正常系の official_reference の manifest。required_capabilities は空でもよい。
const char* const kOfficialReferenceJson = R"JSON({
  "schema": "kadoka.preset_manifest",
  "schema_version": 1,
  "id": "official-ref",
  "version": "2026.12",
  "kind": "official_reference",
  "compatible_games": ["shogi", "shogi-small"],
  "required_capabilities": [],
  "learning": "fixed",
  "config": {}
})JSON";

/*
{
  "責務": {
    "replace_once": "テンプレートJSONの1箇所を置き換えた文字列を作る"
  },
  "引数": {
    "text": "元のJSON文字列",
    "from": "置き換える部分（必ず含まれること）",
    "to": "置き換え後の文字列"
  },
  "戻り値": {
    "replaced": "置き換えた文字列"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::string replace_once(const std::string& text, const std::string& from, const std::string& to) {
    const std::size_t position = text.find(from);
    assert(position != std::string::npos);
    std::string result = text;
    result.replace(position, from.size(), to);
    return result;
}

/*
{
  "責務": {
    "parse_discarding": "manifestを復元するだけで結果を捨てる（例外の検査に使う）"
  },
  "引数": {
    "text": "復元するPreset manifest JSON"
  },
  "副作用": {
    "なし": "例外は呼び出し側へそのまま伝える"
  }
}
*/
void parse_discarding(std::string_view text) {
    const PresetManifest manifest = deserialize_preset_manifest(text);
    static_cast<void>(manifest);
}

} // namespace

int main() {
    // 正常系: technique の manifest を復元し、各項目を確認する。
    {
        const PresetManifest manifest = deserialize_preset_manifest(kTechniqueJson);
        CHECK(manifest.id == "alpha-beta_search-1");
        CHECK(manifest.version == "1.0.0");
        CHECK(manifest.kind == PresetKind::technique);
        CHECK(manifest.compatible_games == std::vector<std::string>{"shogi"});
        CHECK((manifest.required_capabilities == std::vector<std::string>{"legal_move_listing", "board_encoding"}));
        CHECK(manifest.learning == LearningMode::trainable);
        // config は解析せず、JSONオブジェクトの元の文字列を保持する。
        CHECK(manifest.config == R"({"depth": 3, "use_book": false})");
        CHECK(validate_preset_manifest(manifest).empty());
    }

    // 正常系: official_reference の manifest を復元し、空の配列と空のオブジェクトを確認する。
    {
        const PresetManifest manifest = deserialize_preset_manifest(kOfficialReferenceJson);
        CHECK(manifest.id == "official-ref");
        CHECK(manifest.kind == PresetKind::official_reference);
        CHECK(manifest.compatible_games.size() == 2);
        CHECK(manifest.required_capabilities.empty());
        CHECK(manifest.learning == LearningMode::fixed);
        CHECK(manifest.config == "{}");
    }

    // 正常系: learning の none を受け付ける。
    {
        const PresetManifest manifest =
            deserialize_preset_manifest(replace_once(kTechniqueJson, R"("trainable")", R"("none")"));
        CHECK(manifest.learning == LearningMode::none);
    }

    // 異常系: 未対応の schema_version は unsupported_version で拒否する。
    {
        const auto issues = collect_issues(
            [] { parse_discarding(replace_once(kTechniqueJson, "\"schema_version\": 1", "\"schema_version\": 2")); });
        CHECK(has_path(issues, PresetManifestIssueCode::unsupported_version, "$.schema_version"));
    }

    // 異常系: 未対応の schema 名は unsupported_schema で拒否する。
    {
        const auto issues = collect_issues(
            [] { parse_discarding(replace_once(kTechniqueJson, "kadoka.preset_manifest", "kadoka.other_manifest")); });
        CHECK(has_path(issues, PresetManifestIssueCode::unsupported_schema, "$.schema"));
    }

    // 異常系: 不正な kind は invalid_value で拒否する。
    {
        const auto issues =
            collect_issues([] { parse_discarding(replace_once(kTechniqueJson, "\"technique\"", "\"generic\"")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.kind"));
    }

    // 異常系: 不正な learning は invalid_value で拒否する。
    {
        const auto issues =
            collect_issues([] { parse_discarding(replace_once(kTechniqueJson, "\"trainable\"", "\"auto\"")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.learning"));
    }

    // 異常系: 空文字列の kind は既定値にせず invalid_value で拒否する。
    {
        const auto issues =
            collect_issues([] { parse_discarding(replace_once(kTechniqueJson, "\"technique\"", "\"\"")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.kind"));
    }

    // 異常系: 空文字列の learning は既定値にせず invalid_value で拒否する。
    {
        const auto issues =
            collect_issues([] { parse_discarding(replace_once(kTechniqueJson, "\"trainable\"", "\"\"")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.learning"));
    }

    // 異常系: uint64 の範囲を超える schema_version は unsupported_version で拒否する。
    {
        const auto issues = collect_issues([] {
            parse_discarding(
                replace_once(kTechniqueJson, "\"schema_version\": 1", "\"schema_version\": 99999999999999999999"));
        });
        CHECK(has_path(issues, PresetManifestIssueCode::unsupported_version, "$.schema_version"));
    }

    // 異常系: 空の id は invalid_value で拒否する。
    {
        const auto issues =
            collect_issues([] { parse_discarding(replace_once(kTechniqueJson, "\"alpha-beta_search-1\"", "\"\"")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.id"));
    }

    // 異常系: 英小文字・数字・ハイフン・アンダースコア以外を含む id は拒否する。
    {
        const auto issues = collect_issues(
            [] { parse_discarding(replace_once(kTechniqueJson, "\"alpha-beta_search-1\"", "\"Alpha Beta\"")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.id"));
    }

    // 異常系: compatible_games が空の配列なら invalid_value で拒否する。
    {
        const auto issues = collect_issues([] { parse_discarding(replace_once(kTechniqueJson, "[\"shogi\"]", "[]")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.compatible_games"));
    }

    // 異常系: 空の version は invalid_value で拒否する。
    {
        const auto issues = collect_issues([] { parse_discarding(replace_once(kTechniqueJson, "\"1.0.0\"", "\"\"")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.version"));
    }

    // 異常系: config が欠けている場合は missing_field で拒否する。
    {
        const auto issues = collect_issues([] {
            parse_discarding(replace_once(kTechniqueJson, ",\n  \"config\": {\"depth\": 3, \"use_book\": false}", ""));
        });
        CHECK(has_path(issues, PresetManifestIssueCode::missing_field, "$.config"));
    }

    // 異常系: 未知の項目は unknown_field で拒否する。
    {
        const auto issues = collect_issues(
            [] { parse_discarding(replace_once(kTechniqueJson, "\"learning\"", "\"extra\": 1, \"learning\"")); });
        CHECK(has_code(issues, PresetManifestIssueCode::unknown_field));
    }

    // 異常系: JSONとして不正な文字列は invalid_json で拒否する。
    {
        const auto issues = collect_issues([] { parse_discarding("{"); });
        CHECK(has_code(issues, PresetManifestIssueCode::invalid_json));
    }

    // 異常系: schema_version が整数でない場合は invalid_type で拒否する。
    {
        const auto issues = collect_issues([] {
            parse_discarding(replace_once(kTechniqueJson, "\"schema_version\": 1", "\"schema_version\": \"1\""));
        });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_type, "$.schema_version"));
    }

    // 異常系: config がオブジェクトでない場合は invalid_type で拒否する。
    {
        const auto issues = collect_issues(
            [] { parse_discarding(replace_once(kTechniqueJson, "{\"depth\": 3, \"use_book\": false}", "[1, 2]")); });
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_type, "$.config"));
    }

    // 構造体の直接検証: 規則に違反する値を全件返す。
    {
        PresetManifest manifest;
        manifest.id = "";
        manifest.version = "";
        manifest.kind = static_cast<PresetKind>(99);
        manifest.learning = static_cast<LearningMode>(99);
        const auto issues = validate_preset_manifest(manifest);
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.id"));
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.version"));
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.kind"));
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.learning"));
        CHECK(has_path(issues, PresetManifestIssueCode::invalid_value, "$.compatible_games"));
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    return 0;
}
