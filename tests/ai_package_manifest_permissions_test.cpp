#undef NDEBUG
#include "kadoka/ai_package/manifest_permissions.hpp"

#include <cassert>
#include <string>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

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

    return 0;
}
