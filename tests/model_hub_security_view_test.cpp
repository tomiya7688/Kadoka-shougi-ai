#include "kadoka/model_registry/security_view.hpp"

#include <cstdio>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::model_registry;
using namespace kadoka::shogi::ai_package;

namespace {

// 検査した件数と失敗件数を保持する。
int g_checks = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "1件の条件を検査し、失敗を記録する"
  },
  "処理": [
    "1: 条件が偽なら失敗件数を増やし、ラベルを表示する"
  ],
  "引数": {
    "condition": "満たすべき条件",
    "label": "失敗時に表示する検査名"
  },
  "副作用": {
    "標準出力": "失敗した検査名を表示する",
    "内部状態": "検査件数と失敗件数を更新する"
  }
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("FAILED: %s\n", label);
    }
}

/*
{
  "責務": {
    "make_full_profile": "全権限・十分な資源・指定の実行環境を許可する利用者方針を作る"
  },
  "処理": [
    "1: 各権限の種類と対象、上限、実行環境を設定して返す"
  ],
  "戻り値": {
    "profile": "テスト用の許可方針"
  }
}
*/
UserSecurityProfile make_full_profile() {
    UserSecurityProfile profile;
    profile.allowed_kinds = {PermissionKind::network,        PermissionKind::filesystem,  PermissionKind::child_process,
                             PermissionKind::native_library, PermissionKind::environment, PermissionKind::gpu};
    profile.allowed_targets = {
        {PermissionKind::network, "api.example.com"},
        {PermissionKind::gpu, ""},
    };
    profile.limits = ResourceLimits{8, 16384, 8192};
    profile.allowed_runtimes = {"onnxruntime-1.18"};
    return profile;
}

/*
{
  "責務": {
    "make_manifest": "権限と資源を1件ずつ含むmanifestを作る"
  },
  "処理": [
    "1: 有効な権限2件と資源3件を持つmanifestを返す"
  ],
  "戻り値": {
    "manifest": "有効なテスト用manifest"
  }
}
*/
ManifestPermissions make_valid_manifest() {
    ManifestPermissions manifest;
    manifest.permissions = {
        {PermissionKind::network, "api.example.com", "モデル配布元から重みを取得するため"},
        {PermissionKind::gpu, "", "行列演算を高速化するため"},
    };
    manifest.resources = {
        {ResourceKind::cpu_cores, 4, "", "並列探索に使うため"},
        {ResourceKind::vram_mb, 6144, "", "評価ネットワークを載せるため"},
        {ResourceKind::runtime, 0, "onnxruntime-1.18", "推論の実行環境のため"},
    };
    return manifest;
}

/*
{
  "責務": {
    "has_denial": "判定に指定コードの拒否理由が含まれるかを判定する"
  },
  "引数": {
    "decision": "判定結果",
    "code": "探す拒否理由のコード"
  },
  "戻り値": {
    "found": "1件以上あればtrue"
  }
}
*/
bool has_denial(const SecurityDecision& decision, DenialCode code) {
    for (const Denial& denial : decision.denials) {
        if (denial.code == code)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "make_clean_report": "指摘の無い整合性検査の結果を作る"
  },
  "戻り値": {
    "report": "空の指摘一覧を持つ検査結果"
  }
}
*/
IntegrityReport make_clean_report() {
    return IntegrityReport{};
}

} // namespace

/*
{
  "責務": {
    "main": "セキュリティ表示APIの判定・表示・資源要求の回帰検証を実行する"
  },
  "処理": [
    "1: 許可・拒否理由・表示順・空入力・整合性由来の拒否を検査する",
    "2: 実際の整合性検査器の結果を入力にして、拒否までの流れを検査する",
    "3: 失敗件数に応じて終了コードを返す"
  ],
  "戻り値": {
    "exit_code": "全検査が成功すれば0、失敗があれば1"
  }
}
*/
int main() {
    // 1. 許可されるケース
    {
        const SecurityView view = build_security_view(make_valid_manifest(), make_clean_report(), make_full_profile());
        check(view.decision.allowed, "allowed case is allowed");
        check(view.decision.denials.empty(), "allowed case has no denial");
        check(view.requirements.cpu_cores == 4 && view.requirements.vram_mb == 6144 &&
                  view.requirements.runtime == "onnxruntime-1.18",
              "allowed case sums requirements");
    }

    // 2. 空の権限・資源は、何も要求しないので許可される
    {
        const SecurityView view =
            build_security_view(ManifestPermissions{}, make_clean_report(), UserSecurityProfile{});
        check(view.decision.allowed, "empty manifest is allowed under default profile");
        check(view.permissions.empty() && view.resources.empty(), "empty manifest yields empty display lists");
    }

    // 3. 整合性検査のErrorは拒否理由になる
    {
        IntegrityReport report;
        report.findings.push_back(
            {IntegrityFindingCode::HashMismatch, IntegritySeverity::Error, "model.bin", "ハッシュが一致しません"});
        const SecurityView view = build_security_view(make_valid_manifest(), report, make_full_profile());
        check(!view.decision.allowed, "integrity error denies");
        check(has_denial(view.decision, DenialCode::integrity_error), "integrity error yields integrity_error");
        check(view.decision.denials.size() == 1 && view.decision.denials[0].subject == "model.bin",
              "integrity denial keeps finding path as subject");
    }

    // 4. 整合性検査のWarningは拒否せず、警告として返す
    {
        IntegrityReport report;
        report.findings.push_back({IntegrityFindingCode::UndeclaredFile, IntegritySeverity::Warning, "readme.txt",
                                   "宣言されていないファイルです"});
        const SecurityView view = build_security_view(ManifestPermissions{}, report, UserSecurityProfile{});
        check(view.decision.allowed, "integrity warning does not deny");
        check(view.warnings.size() == 1, "integrity warning is returned as warning");
    }

    // 5. manifestの不備は manifest_invalid になる
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::gpu, "", "   "}};
        const SecurityView view = build_security_view(manifest, make_clean_report(), make_full_profile());
        check(has_denial(view.decision, DenialCode::manifest_invalid), "blank reason yields manifest_invalid");
        check(!view.decision.allowed, "invalid manifest is denied");
    }

    // 6. 権限の種類が許可されていなければ permission_kind_not_allowed
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::filesystem, "/data/models", "学習済みモデルを読むため"}};
        UserSecurityProfile profile = make_full_profile();
        profile.allowed_kinds.clear();
        const SecurityView view = build_security_view(manifest, make_clean_report(), profile);
        check(has_denial(view.decision, DenialCode::permission_kind_not_allowed), "kind not allowed yields denial");
        check(!has_denial(view.decision, DenialCode::permission_target_not_allowed),
              "kind denial does not add target denial");
    }

    // 7. 種類は許可されていても対象が一覧に無ければ permission_target_not_allowed
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::network, "evil.example.net", "外部へ送信するため"}};
        const SecurityView view = build_security_view(manifest, make_clean_report(), make_full_profile());
        check(has_denial(view.decision, DenialCode::permission_target_not_allowed),
              "target not granted yields target denial");
        check(!view.decision.allowed, "target denial denies");
    }

    // 8. 数量の資源が上限を超えたら resource_over_limit
    {
        ManifestPermissions manifest;
        manifest.resources = {{ResourceKind::cpu_cores, 16, "", "全コアを使うため"}};
        const SecurityView view = build_security_view(manifest, make_clean_report(), make_full_profile());
        check(has_denial(view.decision, DenialCode::resource_over_limit), "cpu over limit yields denial");
    }

    // 8-b. 資源の合計が桁あふれする要求は拒否し、合計へは加えない
    {
        ManifestPermissions manifest;
        const std::uint64_t huge = std::numeric_limits<std::uint64_t>::max() - 1;
        manifest.resources = {{ResourceKind::cpu_cores, huge, "", "大量の計算のため"},
                              {ResourceKind::cpu_cores, 2, "", "追加の計算のため"}};
        UserSecurityProfile profile = make_full_profile();
        profile.limits = ResourceLimits{std::numeric_limits<std::uint64_t>::max(), 16384, 8192};
        const SecurityView view = build_security_view(manifest, make_clean_report(), profile);
        check(has_denial(view.decision, DenialCode::resource_over_limit), "total overflow yields denial");
        check(!view.decision.allowed, "total overflow denies");
        check(view.requirements.cpu_cores == huge, "overflowing request is not added to the total");
    }

    // 9. 実行環境が許可一覧に無ければ runtime_not_allowed
    {
        ManifestPermissions manifest;
        manifest.resources = {{ResourceKind::runtime, 0, "unknown-runtime", "別の推論環境のため"}};
        const SecurityView view = build_security_view(manifest, make_clean_report(), make_full_profile());
        check(has_denial(view.decision, DenialCode::runtime_not_allowed), "runtime not allowed yields denial");
    }

    // 10. 既定の方針では資源を要求するパッケージが拒否される
    {
        ManifestPermissions manifest;
        manifest.resources = {{ResourceKind::ram_mb, 512, "", "重みを読むため"}};
        const SecurityView view = build_security_view(manifest, make_clean_report(), UserSecurityProfile{});
        check(has_denial(view.decision, DenialCode::resource_over_limit), "default profile denies resource request");
    }

    // 11. 権限の表示順は種類の順、同じ種類では対象の昇順
    {
        ManifestPermissions manifest;
        manifest.permissions = {
            {PermissionKind::gpu, "", "GPUを使うため"},
            {PermissionKind::network, "b.example", "理由B"},
            {PermissionKind::filesystem, "/x", "理由X"},
            {PermissionKind::network, "a.example", "理由A"},
        };
        const SecurityView view = build_security_view(manifest, make_clean_report(), make_full_profile());
        // 種類の列挙順は network, filesystem, ..., gpu。同じ network 内は対象の昇順。
        check(view.permissions.size() == 4 && view.permissions[0].kind == PermissionKind::network &&
                  view.permissions[0].target == "a.example" && view.permissions[1].target == "b.example" &&
                  view.permissions[2].kind == PermissionKind::filesystem &&
                  view.permissions[3].kind == PermissionKind::gpu,
              "permissions are sorted by kind then target");
        check(view.permissions[0].reason == "理由A", "display keeps reason with its target");
    }

    // 12. 資源の表示順は種類の順
    {
        ManifestPermissions manifest;
        manifest.resources = {
            {ResourceKind::runtime, 0, "onnxruntime-1.18", "推論のため"},
            {ResourceKind::vram_mb, 1024, "", "VRAMのため"},
            {ResourceKind::cpu_cores, 2, "", "CPUのため"},
        };
        const SecurityView view = build_security_view(manifest, make_clean_report(), make_full_profile());
        check(view.resources.size() == 3 && view.resources[0].kind == ResourceKind::cpu_cores &&
                  view.resources[1].kind == ResourceKind::vram_mb && view.resources[2].kind == ResourceKind::runtime,
              "resources are sorted by kind");
    }

    // 13. 拒否理由の機械可読コードは互いに異なる固定名
    {
        const std::set<std::string_view> names = {
            denial_code_name(DenialCode::integrity_error),
            denial_code_name(DenialCode::manifest_invalid),
            denial_code_name(DenialCode::permission_kind_not_allowed),
            denial_code_name(DenialCode::permission_target_not_allowed),
            denial_code_name(DenialCode::resource_over_limit),
            denial_code_name(DenialCode::runtime_not_allowed),
        };
        check(names.size() == 6 && names.count("resource_over_limit") == 1, "denial code names are distinct");
    }

    // 14. 整形テキストは判定と拒否コードを含む
    {
        ManifestPermissions manifest;
        manifest.resources = {{ResourceKind::cpu_cores, 16, "", "全コアを使うため"}};
        const std::string text =
            format_security_view(build_security_view(manifest, make_clean_report(), make_full_profile()));
        check(text.find("判定: 拒否") != std::string::npos, "format shows denied decision");
        check(text.find("[resource_over_limit]") != std::string::npos, "format shows denial code");
    }

    // 15. 同じ入力は同じ結果を返す（決定性）
    {
        const ManifestPermissions manifest = make_valid_manifest();
        const UserSecurityProfile profile = make_full_profile();
        const SecurityView first = build_security_view(manifest, make_clean_report(), profile);
        const SecurityView second = build_security_view(manifest, make_clean_report(), profile);
        check(first.decision == second.decision && first.permissions == second.permissions &&
                  first.resources == second.resources && first.requirements == second.requirements &&
                  format_security_view(first) == format_security_view(second),
              "same input gives same view");
    }

    // 16. 実際の整合性検査器の結果を入力にした拒否（ハッシュ不一致）
    {
        IntegrityPackageInput input;
        input.api_version = "1";
        input.supported_api_version = "1";
        input.entries = {{"model.bin", IntegrityEntryKind::Regular, "", 10, std::string(64, 'a')}};
        input.manifest = {{"model.bin", std::string(64, 'b'), 10}};
        const IntegrityReport report = check_package_integrity(input);
        const SecurityView view = build_security_view(make_valid_manifest(), report, make_full_profile());
        check(!report.passed() && !view.decision.allowed, "real hash mismatch denies the package");
        check(has_denial(view.decision, DenialCode::integrity_error), "real hash mismatch yields integrity_error");
    }

    /* 17. 表示結果は現在の許可方針を保持し、整形テキストに載せる */
    {
        const UserSecurityProfile profile = make_full_profile();
        const SecurityView view = build_security_view(make_valid_manifest(), make_clean_report(), profile);
        check(view.profile == profile, "view keeps the current profile");
        const std::string text = format_security_view(view);
        check(text.find("現在の許可方針:") != std::string::npos, "format shows current profile section");
        check(text.find("ネットワーク接続 対象: api.example.com") != std::string::npos,
              "format shows allowed target with label");
        check(text.find("- 許可する実行環境: onnxruntime-1.18") != std::string::npos, "format shows allowed runtime");
        const SecurityView empty_view =
            build_security_view(ManifestPermissions{}, make_clean_report(), UserSecurityProfile{});
        check(format_security_view(empty_view).find("- 許可する権限: なし") != std::string::npos,
              "format shows none for an empty profile");
    }

    /* 18. 方針の緩和は、変更前に無かった許可・上限引き上げ・実行環境だけを返す */
    {
        UserSecurityProfile before = make_full_profile();
        before.allowed_kinds = {PermissionKind::network};
        UserSecurityProfile after = make_full_profile();
        after.allowed_targets.push_back({PermissionKind::network, "cdn.example.com"});
        after.allowed_targets.push_back({PermissionKind::network, "cdn.example.com"});
        after.allowed_targets.push_back({PermissionKind::network, "api.example.com"});
        after.limits.ram_mb = before.limits.ram_mb + 1024;
        after.limits.cpu_cores = before.limits.cpu_cores - 1;
        after.allowed_runtimes.push_back("cuda-12");
        after.allowed_runtimes.push_back("cuda-12");

        const ProfileRelaxation relaxation = build_profile_relaxation(before, after);
        check(relaxation.added_kinds == std::vector<PermissionKind>{PermissionKind::filesystem,
                                                                    PermissionKind::child_process,
                                                                    PermissionKind::native_library,
                                                                    PermissionKind::environment, PermissionKind::gpu},
              "relaxation lists only newly allowed kinds in enum order");
        check(relaxation.added_targets == std::vector<PermissionGrant>{{PermissionKind::network, "cdn.example.com"}},
              "relaxation lists only newly allowed targets");
        check(relaxation.raised_limits == std::vector<ResourceLimitChange>{{ResourceKind::ram_mb, 16384, 17408}},
              "relaxation lists only raised limits");
        check(relaxation.added_runtimes == std::vector<std::string>{"cuda-12"},
              "relaxation dedupes and lists new runtimes");

        const ProfileRelaxation none = build_profile_relaxation(before, before);
        check(none == ProfileRelaxation{}, "identical profiles give no relaxation");
        check(format_profile_relaxation(none) == "方針の緩和はありません。\n",
              "empty relaxation is formatted as a single line");
        const std::string text = format_profile_relaxation(relaxation);
        check(text.find("- 上限: メモリ（RAM） 16384 → 17408 MiB") != std::string::npos,
              "relaxation format shows limit change");
        check(text.find("- 対象: ネットワーク接続 対象: cdn.example.com") != std::string::npos,
              "relaxation format shows new target");
    }

    std::printf("checks: %d, failures: %d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
