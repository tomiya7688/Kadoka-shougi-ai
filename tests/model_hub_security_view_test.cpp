#include "kadoka/model_registry/security_view.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <map>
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

    /* 17. 信頼状態 blocked は trust_blocked で拒否し、最初の拒否理由になる */
    {
        const SecurityView view =
            build_security_view(make_valid_manifest(), make_clean_report(), TrustLevel::blocked, make_full_profile());
        check(!view.decision.allowed && view.verdict == CheckVerdict::deny, "blocked trust denies");
        check(!view.decision.denials.empty() && view.decision.denials[0].code == DenialCode::trust_blocked,
              "blocked trust is the first denial");
    }

    /* 17-b. official / verified は方針どおり、unverified は拒否せず確認つきにする */
    {
        const TrustLevel levels[] = {TrustLevel::official, TrustLevel::verified, TrustLevel::unverified};
        bool all_allowed = true;
        for (const TrustLevel level : levels) {
            const SecurityView view =
                build_security_view(make_valid_manifest(), make_clean_report(), level, make_full_profile());
            all_allowed = all_allowed && view.decision.allowed && !has_denial(view.decision, DenialCode::trust_blocked);
        }
        check(all_allowed, "non-blocked trust levels do not deny");

        const SecurityView verified =
            build_security_view(make_valid_manifest(), make_clean_report(), TrustLevel::verified, make_full_profile());
        check(verified.verdict == CheckVerdict::allow, "verified keeps allow verdict");
        const SecurityView unverified = build_security_view(make_valid_manifest(), make_clean_report(),
                                                            TrustLevel::unverified, make_full_profile());
        check(unverified.verdict == CheckVerdict::restricted, "unverified needs confirmation");
        check(!unverified.permissions.empty() &&
                  std::all_of(unverified.permissions.begin(), unverified.permissions.end(),
                              [](const auto& row) { return row.verdict == CheckVerdict::restricted; }),
              "unverified restricts every allowed permission");
        check(serialize_security_view(unverified).find("\"trust_level\":\"unverified\"") != std::string::npos,
              "json has trust level");
        const SecurityView empty = build_security_view(ManifestPermissions{}, make_clean_report(),
                                                       TrustLevel::unverified, make_full_profile());
        check(empty.verdict == CheckVerdict::restricted, "unverified without requests needs confirmation");
        const SecurityView denied = build_security_view(make_valid_manifest(), make_clean_report(),
                                                        TrustLevel::unverified, UserSecurityProfile{});
        check(denied.verdict == CheckVerdict::deny, "unverified does not relax deny");
        check(serialize_security_view(
                  build_security_view(ManifestPermissions{}, make_clean_report(), UserSecurityProfile{}))
                      .find("\"trust_level\":null") != std::string::npos,
              "json has null trust level without trust input");
    }

    /* 18. 確認つきの権限は restricted になり、許可扱いのまま総合判定に現れる */
    {
        UserSecurityProfile profile = make_full_profile();
        profile.allowed_kinds = {PermissionKind::network};
        profile.confirm_kinds = {PermissionKind::gpu};
        const SecurityView view = build_security_view(make_valid_manifest(), make_clean_report(), profile);
        check(view.decision.allowed, "confirm kind with a granted target is allowed");
        check(view.verdict == CheckVerdict::restricted, "confirm kind makes the total verdict restricted");
        check(has_denial(view.decision, DenialCode::permission_kind_not_allowed) == false,
              "confirm kind is not treated as not allowed");
        check(format_security_view(view).find("利用のたびに確認") != std::string::npos,
              "restricted permission is shown as confirm");
    }

    /* 18-b. 確認つきの種類でも対象が一覧に無ければ拒否する */
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::network, "evil.example.net", "外部へ送信するため"}};
        UserSecurityProfile profile = make_full_profile();
        profile.allowed_kinds.clear();
        profile.confirm_kinds = {PermissionKind::network};
        const SecurityView view = build_security_view(manifest, make_clean_report(), profile);
        check(has_denial(view.decision, DenialCode::permission_target_not_allowed),
              "confirm kind still checks the target");
        check(view.verdict == CheckVerdict::deny, "target denial gives deny verdict");
    }

    /* 19. 組み込みの方針（strict / standard / permissive）を利用者の許可一覧へ写す */
    {
        const UserSecurityProfile grants = make_full_profile();
        const UserSecurityProfile standard = apply_security_policy(make_builtin_security_profile("standard"), grants);
        check(std::find(standard.confirm_kinds.begin(), standard.confirm_kinds.end(), PermissionKind::network) !=
                  standard.confirm_kinds.end(),
              "standard asks for network");
        check(std::find(standard.allowed_kinds.begin(), standard.allowed_kinds.end(), PermissionKind::gpu) !=
                  standard.allowed_kinds.end(),
              "standard allows gpu");
        check(std::find(standard.allowed_kinds.begin(), standard.allowed_kinds.end(), PermissionKind::child_process) ==
                      standard.allowed_kinds.end() &&
                  std::find(standard.confirm_kinds.begin(), standard.confirm_kinds.end(),
                            PermissionKind::child_process) == standard.confirm_kinds.end(),
              "standard denies child_process");
        check(standard.allowed_targets == grants.allowed_targets && standard.limits == grants.limits,
              "policy keeps grants for targets and limits");

        const UserSecurityProfile strict = apply_security_policy(make_builtin_security_profile("strict"), grants);
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::network, "api.example.com", "重みを取得するため"}};
        const SecurityView strict_view = build_security_view(manifest, make_clean_report(), strict);
        check(has_denial(strict_view.decision, DenialCode::permission_kind_not_allowed), "strict denies network kind");

        const UserSecurityProfile permissive =
            apply_security_policy(make_builtin_security_profile("permissive"), grants);
        const SecurityView permissive_view = build_security_view(manifest, make_clean_report(), permissive);
        check(permissive_view.verdict == CheckVerdict::allow && permissive_view.decision.allowed,
              "permissive allows granted network without confirmation");
    }

    /* 19-b. 利用者作成のプロファイル（custom）も同じ写し方で判定に使える */
    {
        SecurityProfile custom;
        custom.name = "lab-custom";
        custom.decisions = {
            {PermissionKind::network, ProfileDecision::deny},
            {PermissionKind::filesystem, ProfileDecision::deny},
            {PermissionKind::child_process, ProfileDecision::deny},
            {PermissionKind::native_library, ProfileDecision::deny},
            {PermissionKind::environment, ProfileDecision::deny},
            {PermissionKind::gpu, ProfileDecision::allow},
        };
        const UserSecurityProfile profile = apply_security_policy(custom, make_full_profile());
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::gpu, "", "行列演算を高速化するため"}};
        const SecurityView view = build_security_view(manifest, make_clean_report(), profile);
        check(view.verdict == CheckVerdict::allow, "custom profile allows gpu");
        check(apply_security_policy(custom, make_full_profile()).confirm_kinds.empty(),
              "custom profile without ask has no confirm kinds");
    }

    /* 19-c. 不足している権限は、1件ずつすべて列挙する */
    {
        ManifestPermissions manifest;
        manifest.permissions = {
            {PermissionKind::network, "api.example.com", "重みを取得するため"},
            {PermissionKind::network, "other.example.com", "予備の配布元を使うため"},
            {PermissionKind::child_process, "converter", "形式を変換するため"},
        };
        UserSecurityProfile profile = make_full_profile();
        profile.allowed_kinds = {PermissionKind::network};
        const SecurityView view = build_security_view(manifest, make_clean_report(), profile);
        check(view.decision.denials.size() == 2, "every missing permission is listed");
        check(view.decision.denials.size() == 2 &&
                  view.decision.denials[0].code == DenialCode::permission_target_not_allowed &&
                  view.decision.denials[0].subject == "network:other.example.com" &&
                  view.decision.denials[1].code == DenialCode::permission_kind_not_allowed &&
                  view.decision.denials[1].subject == "child_process",
              "missing permissions keep code and subject in display order");
    }

    /* 19-d. 組み込みプロファイルを利用者が上書きした内容が判定に使われる */
    {
        SecurityProfileStore store;
        SecurityProfile overridden = store.get_profile("strict");
        overridden.decisions[PermissionKind::gpu] = ProfileDecision::allow;
        store.set_profile(overridden);
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::gpu, "", "行列演算を高速化するため"}};
        const SecurityView view = build_security_view(
            manifest, make_clean_report(), apply_security_policy(store.get_profile("strict"), make_full_profile()));
        check(view.verdict == CheckVerdict::allow, "overridden builtin profile is used");
        store.reset_profile("strict");
        const SecurityView reset = build_security_view(
            manifest, make_clean_report(), apply_security_policy(store.get_profile("strict"), make_full_profile()));
        check(reset.verdict == CheckVerdict::restricted, "reset restores the builtin decision");
    }

    /* 20. 機械可読の結果は判定・拒否理由・権限の値を含み、文字列を escape する */
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::network, "api.example.com", "理由 \"A\" \\ B"}};
        UserSecurityProfile profile = make_full_profile();
        profile.confirm_kinds = {PermissionKind::network};
        profile.allowed_kinds.clear();
        const std::string json = serialize_security_view(
            build_security_view(manifest, make_clean_report(), TrustLevel::unverified, profile));
        check(json.find("\"verdict\":\"restricted\"") != std::string::npos, "json has restricted verdict");
        check(json.find("\"allowed\":true") != std::string::npos, "json has allowed flag");
        check(json.find("理由 \\\"A\\\" \\\\ B") != std::string::npos, "json escapes quotes and backslashes");

        const std::string blocked_json =
            serialize_security_view(build_security_view(manifest, make_clean_report(), TrustLevel::blocked, profile));
        check(blocked_json.find("\"code\":\"trust_blocked\"") != std::string::npos, "json has trust_blocked code");
        check(blocked_json.find("\"verdict\":\"deny\"") != std::string::npos, "json has deny verdict when blocked");
    }

    /* 21. 判定名は固定の英字名になる */
    {
        check(check_verdict_name(CheckVerdict::allow) == "allow", "allow name");
        check(check_verdict_name(CheckVerdict::restricted) == "restricted", "restricted name");
        check(check_verdict_name(CheckVerdict::deny) == "deny", "deny name");
        check(denial_code_name(DenialCode::trust_blocked) == "trust_blocked", "trust_blocked name");
    }

    std::printf("checks: %d, failures: %d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
