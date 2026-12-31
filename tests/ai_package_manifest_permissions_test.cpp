#undef NDEBUG
#include "kadoka/ai_package/manifest_permissions.hpp"

#include <cassert>
#include <cstdio>
#include <string>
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
    "collect_issues": "関数が ManifestPermissionsError を投げたとき、その問題一覧を返す"
  },
  "引数": {
    "function": "検査対象の処理"
  },
  "戻り値": {
    "issues": "投げられた例外の問題一覧。投げられなければ空（テストは失敗扱い）"
  }
}
*/
template <class Function> std::vector<ManifestIssue> collect_issues(Function&& function) {
    try {
        function();
    } catch (const ManifestPermissionsError& error) {
        return error.issues();
    }
    assert(false && "ManifestPermissionsError was expected");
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
bool has_code(const std::vector<ManifestIssue>& issues, ManifestIssueCode code) {
    for (const ManifestIssue& issue : issues) {
        if (issue.code == code)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "target_is_accepted": "権限1件の対象を検査し、問題がなければtrueを返す"
  },
  "引数": {
    "kind": "権限の種類",
    "target": "検査する対象"
  },
  "戻り値": {
    "accepted": "対象に関する問題が1件も出なければtrue"
  }
}
*/
bool target_is_accepted(PermissionKind kind, const std::string& target) {
    ManifestPermissions manifest;
    manifest.permissions = {{kind, target, "検査のため"}};
    return validate_manifest_permissions(manifest).empty();
}

/*
{
  "責務": {
    "sample_manifest": "全種類の権限と資源を含む有効なmanifestを作る"
  },
  "戻り値": {
    "manifest": "検査を通る見本のmanifest"
  }
}
*/
ManifestPermissions sample_manifest() {
    ManifestPermissions manifest;
    manifest.permissions = {
        {PermissionKind::network, "api.example.com", "モデル配布元から重みを取得するため"},
        {PermissionKind::filesystem, "/models/shogi", "学習済みの重みを読み込むため"},
        {PermissionKind::child_process, "python3", "評価用のヘルパーを起動するため"},
        {PermissionKind::native_library, "libonnxruntime.so", "推論ランタイムを読み込むため"},
        {PermissionKind::environment, "CUDA_VISIBLE_DEVICES", "利用するGPUを選ぶため"},
        {PermissionKind::gpu, "", "探索の行列演算を高速化するため"},
    };
    manifest.resources = {
        {ResourceKind::cpu_cores, 4, "", "並列探索に使うため"},
        {ResourceKind::ram_mb, 8192, "", "置換表と局面キャッシュのため"},
        {ResourceKind::vram_mb, 6144, "", "評価ネットワークを載せるため"},
        {ResourceKind::runtime, 0, "onnxruntime-1.18", "推論の実行環境のため"},
    };
    return manifest;
}

} // namespace

int main() {
    // 1. 全種類を含むmanifestは、直列化→復元で同じ値に戻る。
    {
        const ManifestPermissions original = sample_manifest();
        assert(validate_manifest_permissions(original).empty());

        const std::string json = serialize_manifest_permissions(original);
        const ManifestPermissions restored = deserialize_manifest_permissions(json);
        assert(restored == original);

        // 2. 復元後に再度直列化しても、同じ文字列になる（安定した出力）。
        assert(serialize_manifest_permissions(restored) == json);
    }

    // 3. 出力にはschema名と版番号が固定の形で含まれる。
    {
        const std::string json = serialize_manifest_permissions(ManifestPermissions{});
        assert(json.find("\"schema\":\"kadoka.ai_package_manifest_permissions\"") != std::string::npos);
        assert(json.find("\"version\":1") != std::string::npos);
    }

    // 4. 空の一覧は有効で、往復しても空のまま。
    {
        const ManifestPermissions empty{};
        const ManifestPermissions restored = deserialize_manifest_permissions(serialize_manifest_permissions(empty));
        assert(restored.permissions.empty());
        assert(restored.resources.empty());
    }

    // 5. 未知の権限の種類は unknown_permission として拒否する。
    {
        const std::string json =
            "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":1,"
            "\"permissions\":[{\"kind\":\"camera\",\"target\":\"/dev/video0\",\"reason\":\"試験のため\"}],"
            "\"resources\":[]}";
        const auto issues = collect_issues([&] { return deserialize_manifest_permissions(json); });
        assert(has_code(issues, ManifestIssueCode::unknown_permission));
        assert(issues.front().path == "$.permissions[0].kind");
    }

    // 不正な要素を除いた後も、値の問題は元のJSONの添字で報告する
    {
        const std::string json =
            "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":1,"
            "\"permissions\":[{\"kind\":\"bogus\"},{\"kind\":\"network\",\"target\":\"\",\"reason\":\"x\"}],"
            "\"resources\":[]}";
        const auto issues = collect_issues([&] { return deserialize_manifest_permissions(json); });
        bool found_second = false;
        for (const auto& issue : issues) {
            if (issue.path.rfind("$.permissions[1]", 0) == 0) {
                found_second = true;
            }
            assert(issue.path.rfind("$.permissions[0].target", 0) != 0);
        }
        assert(found_second);
    }

    // 6. 理由が無い、または空白だけの権限は missing_reason として拒否する。
    {
        const std::string missing =
            "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":1,"
            "\"permissions\":[{\"kind\":\"network\",\"target\":\"example.com\"}],\"resources\":[]}";
        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions(missing); }),
                        ManifestIssueCode::missing_reason));

        ManifestPermissions blank_reason;
        blank_reason.permissions = {{PermissionKind::network, "example.com", "   "}};
        assert(has_code(validate_manifest_permissions(blank_reason), ManifestIssueCode::missing_reason));
    }

    // 7. 資源の値が範囲外・不正な場合は invalid_resource_value として拒否する。
    {
        ManifestPermissions zero_cpu;
        zero_cpu.resources = {{ResourceKind::cpu_cores, 0, "", "並列探索のため"}};
        assert(has_code(validate_manifest_permissions(zero_cpu), ManifestIssueCode::invalid_resource_value));

        const std::string negative =
            "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":1,"
            "\"permissions\":[],\"resources\":[{\"kind\":\"ram_mb\",\"amount\":-1,\"reason\":\"キャッシュのため\"}]}";
        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions(negative); }),
                        ManifestIssueCode::invalid_resource_value));

        const std::string bad_runtime = "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":1,"
                                        "\"permissions\":[],\"resources\":[{\"kind\":\"runtime\",\"runtime\":\"Bad "
                                        "Name!\",\"reason\":\"推論のため\"}]}";
        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions(bad_runtime); }),
                        ManifestIssueCode::invalid_resource_value));

        /*
        {
          "検査": {
            "上限ちょうど": "有効で、直列化と復元で同じ値に戻る",
            "上限超え": "invalid_resource_value で拒否する"
          }
        }
        */
        ManifestPermissions at_limits;
        at_limits.resources = {
            {ResourceKind::cpu_cores, 4096, "", "並列探索のため"},
            {ResourceKind::ram_mb, 16777216, "", "置換表のため"},
            {ResourceKind::vram_mb, 16777216, "", "評価ネットワークのため"},
        };
        assert(validate_manifest_permissions(at_limits).empty());
        assert(deserialize_manifest_permissions(serialize_manifest_permissions(at_limits)) == at_limits);

        ManifestPermissions over_cpu;
        over_cpu.resources = {{ResourceKind::cpu_cores, 4097, "", "並列探索のため"}};
        assert(has_code(validate_manifest_permissions(over_cpu), ManifestIssueCode::invalid_resource_value));

        ManifestPermissions over_ram;
        over_ram.resources = {{ResourceKind::ram_mb, 16777217, "", "置換表のため"}};
        assert(has_code(validate_manifest_permissions(over_ram), ManifestIssueCode::invalid_resource_value));

        ManifestPermissions over_vram;
        over_vram.resources = {{ResourceKind::vram_mb, 16777217, "", "評価ネットワークのため"}};
        assert(has_code(validate_manifest_permissions(over_vram), ManifestIssueCode::invalid_resource_value));
    }

    // 8. 未対応の版は unsupported_version、schema違いは unsupported_schema として拒否する。
    {
        const std::string version2 = "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":2,"
                                     "\"permissions\":[],\"resources\":[]}";
        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions(version2); }),
                        ManifestIssueCode::unsupported_version));

        const std::string other_schema =
            "{\"schema\":\"kadoka.other\",\"version\":1,\"permissions\":[],\"resources\":[]}";
        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions(other_schema); }),
                        ManifestIssueCode::unsupported_schema));
    }

    // 9. 同じ種類と対象の権限、同じ種類の資源の重複は duplicate_entry として拒否する。
    {
        ManifestPermissions duplicated;
        duplicated.permissions = {
            {PermissionKind::network, "example.com", "取得のため"},
            {PermissionKind::network, "example.com", "再取得のため"},
        };
        duplicated.resources = {
            {ResourceKind::cpu_cores, 1, "", "探索のため"},
            {ResourceKind::cpu_cores, 2, "", "別の用途のため"},
        };
        const auto issues = validate_manifest_permissions(duplicated);
        assert(issues.size() == 2);
        assert(has_code(issues, ManifestIssueCode::duplicate_entry));

        // gpu は対象が違っても2件目を拒否する（既定デバイスを黙って上書きしない）
        ManifestPermissions two_gpus;
        two_gpus.permissions = {
            {PermissionKind::gpu, "cuda:0", "推論のため"},
            {PermissionKind::gpu, "cuda:1", "学習のため"},
        };
        assert(has_code(validate_manifest_permissions(two_gpus), ManifestIssueCode::duplicate_entry));
        assert(validate_manifest_permissions(two_gpus).size() == 1);
        // ネットワークのホスト名は大文字小文字だけが違えば重複とみなす
        ManifestPermissions case_hosts;
        case_hosts.permissions = {
            {PermissionKind::network, "API.example.com", "問い合わせのため"},
            {PermissionKind::network, "api.example.com", "再送のため"},
        };
        assert(has_code(validate_manifest_permissions(case_hosts), ManifestIssueCode::duplicate_entry));
        // 同じ対象の2件は、重複として1件だけ報告する（二重報告しない）
        ManifestPermissions same_gpu;
        same_gpu.permissions = {
            {PermissionKind::gpu, "cuda:0", "推論のため"},
            {PermissionKind::gpu, "cuda:0", "再推論のため"},
        };
        assert(validate_manifest_permissions(same_gpu).size() == 1);
    }

    // 10. 未知の項目、不正なJSON、型の誤りは構造化された問題として返す。
    {
        const std::string unknown_field = "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":1,"
                                          "\"permissions\":[],\"resources\":[],\"hidden\":true}";
        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions(unknown_field); }),
                        ManifestIssueCode::unknown_field));

        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions("{\"schema\":"); }),
                        ManifestIssueCode::invalid_json));

        const std::string wrong_type = "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":\"1\","
                                       "\"permissions\":[],\"resources\":[]}";
        assert(has_code(collect_issues([&] { return deserialize_manifest_permissions(wrong_type); }),
                        ManifestIssueCode::invalid_type));
    }

    // 11. 不正なmanifestは直列化できず、問題一覧つきの例外になる。
    {
        ManifestPermissions invalid;
        invalid.permissions = {{PermissionKind::filesystem, "", "読み込みのため"}};
        const auto issues = collect_issues([&] { return serialize_manifest_permissions(invalid); });
        assert(has_code(issues, ManifestIssueCode::invalid_target));
    }

    // 12. 理由の特殊文字・日本語・\u エスケープは、直列化と復元で失われない。
    {
        ManifestPermissions special;
        special.permissions = {
            {PermissionKind::environment, "MODEL_DIR", "\"引用\"と\\バックスラッシュを含む理由"},
        };
        const std::string json = serialize_manifest_permissions(special);
        assert(deserialize_manifest_permissions(json) == special);

        // 生の改行は制御文字として invalid_text で拒否する（\n のエスケープ表記は許可）。
        ManifestPermissions with_newline = special;
        with_newline.permissions[0].reason = "改行\nを含む理由";
        assert(has_code(collect_issues([&] { return serialize_manifest_permissions(with_newline); }),
                        ManifestIssueCode::invalid_text));

        const std::string escaped =
            "{\"schema\":\"kadoka.ai_package_manifest_permissions\",\"version\":1,"
            "\"permissions\":[{\"kind\":\"gpu\",\"target\":\"\",\"reason\":\"\\u6642\\u9593\\u77ed\\u7e2e\"}],"
            "\"resources\":[]}";
        const ManifestPermissions restored = deserialize_manifest_permissions(escaped);
        assert(restored.permissions.size() == 1);
        assert(restored.permissions[0].reason == "時間短縮");
    }

    // 13. 種類ごとの対象の形式に合わない対象は、invalid_target として拒否する。
    {
        // filesystem: 絶対パスのみ。..の要素と / そのものは拒否する。
        CHECK(target_is_accepted(PermissionKind::filesystem, "/models/shogi"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "/"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "../../etc"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "/models/../../etc"));
        // 退化した形式（「.」の要素、空の要素、末尾の「/」）は拒否する
        CHECK(!target_is_accepted(PermissionKind::filesystem, "/."));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "/./"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "//"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "/models//shogi"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "/models/shogi/"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "/models/./shogi"));
        CHECK(!target_is_accepted(PermissionKind::filesystem, "models/shogi"));
        CHECK(target_is_accepted(PermissionKind::filesystem, "/data/..backup"));

        // network: ホスト名の文法のみ。ワイルドカード・CIDR・空ラベル・長すぎるラベルは拒否する。
        CHECK(target_is_accepted(PermissionKind::network, "api.example.com"));
        CHECK(target_is_accepted(PermissionKind::network, "Host-1.example"));
        CHECK(!target_is_accepted(PermissionKind::network, "*"));
        CHECK(!target_is_accepted(PermissionKind::network, "*.example.com"));
        CHECK(!target_is_accepted(PermissionKind::network, "10.0.0.0/8"));
        CHECK(!target_is_accepted(PermissionKind::network, "example.com:443"));
        CHECK(!target_is_accepted(PermissionKind::network, "a..b"));
        CHECK(!target_is_accepted(PermissionKind::network, "example.com."));
        CHECK(!target_is_accepted(PermissionKind::network, "-bad.example"));
        CHECK(!target_is_accepted(PermissionKind::network, "bad-.example"));
        CHECK(!target_is_accepted(PermissionKind::network, "under_score.example"));
        CHECK(target_is_accepted(PermissionKind::network, std::string(63, 'a') + ".example"));
        CHECK(!target_is_accepted(PermissionKind::network, std::string(64, 'a') + ".example"));
        CHECK(!target_is_accepted(PermissionKind::network, std::string(254, 'a')));

        // child_process / native_library: パス区切りと = を含まない名前のみ。
        CHECK(target_is_accepted(PermissionKind::child_process, "python3"));
        CHECK(!target_is_accepted(PermissionKind::child_process, "../bin/sh"));
        CHECK(!target_is_accepted(PermissionKind::child_process, "bin/python3"));
        CHECK(!target_is_accepted(PermissionKind::child_process, "C:\\tools\\py"));
        CHECK(!target_is_accepted(PermissionKind::child_process, "--flag=value"));
        CHECK(!target_is_accepted(PermissionKind::child_process, ".."));
        CHECK(target_is_accepted(PermissionKind::native_library, "libonnxruntime.so"));
        CHECK(!target_is_accepted(PermissionKind::native_library, "lib/../evil.so"));

        // environment: 英字かアンダースコアで始まり、英数字とアンダースコアのみ。
        CHECK(target_is_accepted(PermissionKind::environment, "CUDA_VISIBLE_DEVICES"));
        CHECK(target_is_accepted(PermissionKind::environment, "_PRIVATE1"));
        CHECK(!target_is_accepted(PermissionKind::environment, "1ST"));
        CHECK(!target_is_accepted(PermissionKind::environment, "A=B"));
        CHECK(!target_is_accepted(PermissionKind::environment, "PATH VALUE"));
        CHECK(!target_is_accepted(PermissionKind::environment, "MODEL-DIR"));

        // gpu: 空は既定デバイスとして許可し、空以外は識別子の形式に従う。
        CHECK(target_is_accepted(PermissionKind::gpu, ""));
        CHECK(target_is_accepted(PermissionKind::gpu, "cuda:0"));
        CHECK(!target_is_accepted(PermissionKind::gpu, "all devices/*"));

        // 拒否した場合は、問題の code が invalid_target で、場所が対象のJSONを指す。
        ManifestPermissions wildcard;
        wildcard.permissions = {{PermissionKind::network, "*", "取得のため"}};
        const auto issues = validate_manifest_permissions(wildcard);
        CHECK(has_code(issues, ManifestIssueCode::invalid_target));
        CHECK(!issues.empty() && issues.front().path == "$.permissions[0].target");
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    return 0;
}
