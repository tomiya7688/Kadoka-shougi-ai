#include "kadoka/model_registry/package_security_checker.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::model_registry;
using namespace kadoka::shogi::ai_package;

namespace {

/*
{
  "責務": {
    "g_checks": "検査した件数を保持する"
  }
}
*/
int g_checks = 0;

/*
{
  "責務": {
    "g_failures": "失敗した検査の件数を保持する"
  }
}
*/
int g_failures = 0;

/*
{
  "責務": {
    "check": "1件の条件を検査し、失敗を記録する"
  },
  "処理": [
    "1: 条件が偽なら失敗件数を増やし、検査名を標準出力に表示する"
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
void check(bool condition, std::string_view label) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("FAILED: %.*s\n", static_cast<int>(label.size()), label.data());
    }
}

/*
{
  "責務": {
    "make_manifest": "検査に使う、権限4件と資源3件を含む manifest を作る"
  },
  "処理": [
    "1: network・filesystem・child_process・gpu の権限を、理由つきで入れる",
    "2: cpu_cores 4、vram_mb 2048、runtime onnxruntime-1.18 の資源を入れる"
  ],
  "戻り値": {
    "manifest": "検査用の権限・資源の宣言"
  },
  "副作用": {
    "なし": "外部状態を読み書きしない"
  }
}
*/
ManifestPermissions make_manifest() {
    ManifestPermissions manifest{};
    manifest.permissions = {
        {PermissionKind::network, "api.example.com", "モデルを取得するため"},
        {PermissionKind::filesystem, "/data/models", "重みを読むため"},
        {PermissionKind::child_process, "onnx-runner", "推論を別プロセスで行うため"},
        {PermissionKind::gpu, "", "行列演算を高速化するため"},
    };
    manifest.resources = {
        {ResourceKind::cpu_cores, 4, "", "並列探索のため"},
        {ResourceKind::vram_mb, 2048, "", "評価ネットワークを載せるため"},
        {ResourceKind::runtime, 0, "onnxruntime-1.18", "推論の実行環境のため"},
    };
    return manifest;
}

/*
{
  "責務": {
    "make_policy": "組み込みまたは登録済みのプロファイルと、十分な上限をもつ方針を作る"
  },
  "処理": [
    "1: 組み込みのプロファイルを名前で取得する",
    "2: 上限は cpu 8、ram 16384、vram 8192、実行環境 onnxruntime-1.18 を許可する"
  ],
  "引数": {
    "store": "プロファイルを登録している保存先",
    "name": "プロファイル名"
  },
  "戻り値": {
    "policy": "判定に使う方針"
  },
  "副作用": {
    "なし": "保存先を変更しない"
  }
}
*/
CheckPolicy make_policy(const SecurityProfileStore& store, std::string_view name) {
    CheckPolicy policy{};
    policy.profile = store.get_profile(name);
    policy.limits = ResourceLimits{8, 16384, 8192};
    policy.allowed_runtimes = {"onnxruntime-1.18"};
    return policy;
}

/*
{
  "責務": {
    "find_permission": "判定一覧から、種類と対象が一致する権限の判定を探す"
  },
  "引数": {
    "result": "探す判定結果",
    "kind": "権限の種類",
    "target": "対象"
  },
  "戻り値": {
    "check": "見つかった判定。無ければ null"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
const PermissionCheck* find_permission(const PackageSecurityCheck& result, PermissionKind kind,
                                       std::string_view target) {
    for (const auto& check : result.permissions) {
        if (check.kind == kind && check.target == target) {
            return &check;
        }
    }
    return nullptr;
}

/*
{
  "責務": {
    "has_reason": "理由の一覧に指定の理由が含まれるかを調べる"
  },
  "引数": {
    "reasons": "調べる理由の一覧",
    "code": "探す理由"
  },
  "戻り値": {
    "found": "含まれればtrue"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
bool has_reason(const std::vector<CheckReasonCode>& reasons, CheckReasonCode code) {
    return std::find(reasons.begin(), reasons.end(), code) != reasons.end();
}

/*
{
  "責務": {
    "contains": "文字列が部分文字列を含むかを調べる"
  },
  "引数": {
    "text": "調べる文字列",
    "part": "探す部分文字列"
  },
  "戻り値": {
    "found": "含まれればtrue"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

/*
{
  "責務": {
    "test_profiles": "組み込みプロファイルの判定と、利用者の上書きを検査する"
  },
  "処理": [
    "1: strict では全権限が拒否され、不足の一覧に4件が並ぶ",
    "2: standard では ask が制限付き、子プロセスが拒否になる",
    "3: permissive で子プロセスを除けば許可、子プロセスを含めば制限付き",
    "4: 利用者作成のプロファイルで gpu だけを拒否すると、gpu のみ拒否になる"
  ],
  "副作用": {
    "内部状態": "検査件数と失敗件数を更新する"
  }
}
*/
void test_profiles() {
    SecurityProfileStore store{};
    const CheckPolicy strict = make_policy(store, "strict");
    const CheckPolicy standard = make_policy(store, "standard");
    const CheckPolicy permissive = make_policy(store, "permissive");

    const PackageSecurityCheck strict_result = check_package_security(make_manifest(), TrustLevel::verified, strict);
    check(strict_result.verdict == CheckDecision::deny, "strict denies the package");
    check(strict_result.policy == "strict", "policy name is kept");
    check(strict_result.permissions.size() == 4, "strict lists all permissions");
    for (const auto& permission : strict_result.permissions) {
        /* strict の gpu は ask なので制限付き、他の5種は拒否 */
        if (permission.kind == PermissionKind::gpu) {
            check(permission.decision == CheckDecision::restricted, "strict restricts gpu (ask)");
            check(has_reason(permission.reasons, CheckReasonCode::permission_kind_restricted),
                  "strict gpu has permission_kind_restricted");
        } else {
            check(permission.decision == CheckDecision::deny, "strict denies every other permission");
            check(has_reason(permission.reasons, CheckReasonCode::permission_kind_denied),
                  "strict permission has permission_kind_denied");
        }
    }
    check(strict_result.missing.size() == 4 && strict_result.missing[0] == "network:api.example.com" &&
              strict_result.missing[3] == "gpu",
          "strict lists the missing permissions");
    check(find_permission(strict_result, PermissionKind::gpu, "") != nullptr, "gpu entry with empty target exists");

    const PackageSecurityCheck standard_result =
        check_package_security(make_manifest(), TrustLevel::verified, standard);
    const PermissionCheck* network = find_permission(standard_result, PermissionKind::network, "api.example.com");
    check(network != nullptr && network->decision == CheckDecision::restricted,
          "standard ask becomes restricted for network");
    check(network != nullptr && has_reason(network->reasons, CheckReasonCode::permission_kind_restricted),
          "standard restricted network has permission_kind_restricted");
    const PermissionCheck* child = find_permission(standard_result, PermissionKind::child_process, "onnx-runner");
    check(child != nullptr && child->decision == CheckDecision::deny, "standard denies child_process");
    const PermissionCheck* gpu = find_permission(standard_result, PermissionKind::gpu, "");
    check(gpu != nullptr && gpu->decision == CheckDecision::allow && gpu->reasons.empty(),
          "standard allows gpu without reasons");
    check(standard_result.verdict == CheckDecision::deny, "standard verdict is deny because child_process is denied");

    ManifestPermissions without_child = make_manifest();
    without_child.permissions.erase(without_child.permissions.begin() + 2);
    const PackageSecurityCheck permissive_allow =
        check_package_security(without_child, TrustLevel::verified, permissive);
    check(permissive_allow.verdict == CheckDecision::allow, "permissive allows without child_process");
    check(permissive_allow.missing.empty(), "permissive allow has no missing entries");

    const PackageSecurityCheck permissive_child =
        check_package_security(make_manifest(), TrustLevel::verified, permissive);
    check(permissive_child.verdict == CheckDecision::restricted,
          "permissive child_process ask makes the verdict restricted");
    check(permissive_child.missing.size() == 1 && permissive_child.missing[0] == "child_process:onnx-runner",
          "permissive lists child_process as missing");

    /* 利用者作成のプロファイルは、gpu だけを拒否する */
    SecurityProfile custom{};
    custom.name = "lab";
    for (const PermissionKind kind : all_permission_kinds()) {
        custom.decisions[kind] = ProfileDecision::allow;
    }
    custom.decisions[PermissionKind::gpu] = ProfileDecision::deny;
    store.set_profile(custom);
    const CheckPolicy lab = make_policy(store, "lab");
    ManifestPermissions gpu_only{};
    gpu_only.permissions = {{PermissionKind::gpu, "", "行列演算のため"}};
    const PackageSecurityCheck custom_result = check_package_security(gpu_only, TrustLevel::official, lab);
    check(custom_result.verdict == CheckDecision::deny, "custom profile denies gpu");
    check(custom_result.permissions.size() == 1 &&
              has_reason(custom_result.permissions[0].reasons, CheckReasonCode::permission_kind_denied),
          "custom profile reports permission_kind_denied for gpu");
}

/*
{
  "責務": {
    "test_trust": "信頼状態による判定の変化を検査する"
  },
  "処理": [
    "1: blocked は全権限と全資源を拒否し、パッケージ全体を trust_blocked で拒否する",
    "2: 要求が無くても blocked は拒否する",
    "3: unverified は allow を restricted に下げ、trust_unverified を付ける",
    "4: unverified でも strict の拒否は変わらず、trust_unverified は付かない",
    "5: verified の allow は変わらない"
  ],
  "副作用": {
    "内部状態": "検査件数と失敗件数を更新する"
  }
}
*/
void test_trust() {
    SecurityProfileStore store{};
    const CheckPolicy permissive = make_policy(store, "permissive");
    const CheckPolicy strict = make_policy(store, "strict");

    ManifestPermissions allowed_only = make_manifest();
    allowed_only.permissions.erase(allowed_only.permissions.begin() + 2);

    const PackageSecurityCheck blocked = check_package_security(allowed_only, TrustLevel::blocked, permissive);
    check(blocked.verdict == CheckDecision::deny, "blocked package is denied");
    check(blocked.package_reasons.size() == 1 && blocked.package_reasons[0] == CheckReasonCode::trust_blocked,
          "blocked package has trust_blocked");
    bool all_blocked_permissions = true;
    for (const auto& permission : blocked.permissions) {
        all_blocked_permissions = all_blocked_permissions && permission.decision == CheckDecision::deny &&
                                  has_reason(permission.reasons, CheckReasonCode::trust_blocked);
    }
    check(all_blocked_permissions, "blocked denies every permission with trust_blocked");
    bool all_blocked_resources = true;
    for (const auto& resource : blocked.resources) {
        all_blocked_resources = all_blocked_resources && resource.decision == CheckDecision::deny;
    }
    check(all_blocked_resources && blocked.resources.size() == 3, "blocked denies every resource");
    check(blocked.missing.size() == blocked.permissions.size() + blocked.resources.size(),
          "blocked lists every requested item as missing");

    const PackageSecurityCheck blocked_empty =
        check_package_security(ManifestPermissions{}, TrustLevel::blocked, permissive);
    check(blocked_empty.verdict == CheckDecision::deny, "blocked package with no requests is denied");

    const PackageSecurityCheck unverified = check_package_security(allowed_only, TrustLevel::unverified, permissive);
    check(unverified.verdict == CheckDecision::restricted, "unverified allow is restricted");
    const PermissionCheck* network = find_permission(unverified, PermissionKind::network, "api.example.com");
    check(network != nullptr && network->decision == CheckDecision::restricted &&
              has_reason(network->reasons, CheckReasonCode::trust_unverified),
          "unverified network has trust_unverified");

    const PackageSecurityCheck unverified_strict = check_package_security(allowed_only, TrustLevel::unverified, strict);
    check(unverified_strict.verdict == CheckDecision::deny, "unverified strict stays denied");
    const PermissionCheck* strict_network =
        find_permission(unverified_strict, PermissionKind::network, "api.example.com");
    check(strict_network != nullptr && !has_reason(strict_network->reasons, CheckReasonCode::trust_unverified),
          "unverified strict does not add trust_unverified");

    const PackageSecurityCheck verified = check_package_security(allowed_only, TrustLevel::verified, permissive);
    check(verified.verdict == CheckDecision::allow, "verified permissive is allowed");
    check(verified.missing.empty(), "verified permissive has no missing entries");
}

/*
{
  "責務": {
    "test_resources": "資源の上限と実行環境の照合を検査する"
  },
  "処理": [
    "1: 要求が上限を超えると resource_over_limit で拒否し、不足に名前を入れる",
    "2: 要求が上限と等しい場合は許可する",
    "3: 実行環境が許可一覧に無いと runtime_not_allowed で拒否する"
  ],
  "副作用": {
    "内部状態": "検査件数と失敗件数を更新する"
  }
}
*/
void test_resources() {
    SecurityProfileStore store{};
    CheckPolicy policy = make_policy(store, "permissive");
    policy.limits.cpu_cores = 3;

    ManifestPermissions over{};
    over.resources = {{ResourceKind::cpu_cores, 4, "", "並列探索のため"}};
    const PackageSecurityCheck over_result = check_package_security(over, TrustLevel::verified, policy);
    check(over_result.verdict == CheckDecision::deny, "cpu over limit is denied");
    check(over_result.resources.size() == 1 && over_result.resources[0].requested == 4 &&
              over_result.resources[0].limit == 3 &&
              has_reason(over_result.resources[0].reasons, CheckReasonCode::resource_over_limit),
          "cpu over limit reports requested and limit");
    check(over_result.missing.size() == 1 && over_result.missing[0] == "cpu_cores", "cpu over limit is missing");

    ManifestPermissions equal{};
    equal.resources = {{ResourceKind::cpu_cores, 3, "", "並列探索のため"}};
    const PackageSecurityCheck equal_result = check_package_security(equal, TrustLevel::verified, policy);
    check(equal_result.verdict == CheckDecision::allow, "cpu equal to limit is allowed");

    ManifestPermissions runtime{};
    runtime.resources = {{ResourceKind::runtime, 0, "unknown-runtime", "推論のため"}};
    const PackageSecurityCheck runtime_result = check_package_security(runtime, TrustLevel::verified, policy);
    check(runtime_result.verdict == CheckDecision::deny, "runtime outside the allow list is denied");
    check(runtime_result.resources.size() == 1 &&
              has_reason(runtime_result.resources[0].reasons, CheckReasonCode::runtime_not_allowed),
          "runtime outside the allow list reports runtime_not_allowed");
    check(runtime_result.missing.size() == 1 && runtime_result.missing[0] == "runtime:unknown-runtime",
          "runtime outside the allow list is missing");
}

/*
{
  "責務": {
    "test_order_and_json": "判定の決定性、表示順、JSON の形式を検査する"
  },
  "処理": [
    "1: 入力の並びを逆にしても、結果は同じになる",
    "2: 同じ入力は同じ JSON になる",
    "3: 小さな例の JSON が固定の文字列と一致する",
    "4: 引用符を含む対象は escape される",
    "5: 固定名の関数が期待する語を返す"
  ],
  "副作用": {
    "内部状態": "検査件数と失敗件数を更新する"
  }
}
*/
void test_order_and_json() {
    SecurityProfileStore store{};
    const CheckPolicy permissive = make_policy(store, "permissive");
    const ManifestPermissions manifest = make_manifest();
    const PackageSecurityCheck first = check_package_security(manifest, TrustLevel::verified, permissive);

    ManifestPermissions reversed = manifest;
    std::reverse(reversed.permissions.begin(), reversed.permissions.end());
    std::reverse(reversed.resources.begin(), reversed.resources.end());
    const PackageSecurityCheck second = check_package_security(reversed, TrustLevel::verified, permissive);
    check(first == second, "reversed input gives the same result");
    check(serialize_package_security_check(first) == serialize_package_security_check(second),
          "same result gives the same JSON");

    ManifestPermissions small{};
    small.permissions = {{PermissionKind::gpu, "", "行列演算のため"}};
    const std::string expected = "{\n"
                                 "  \"schema\": \"kadoka.model_hub_package_security_check\",\n"
                                 "  \"version\": 1,\n"
                                 "  \"policy\": \"permissive\",\n"
                                 "  \"trust_level\": \"verified\",\n"
                                 "  \"verdict\": \"allow\",\n"
                                 "  \"package_reasons\": [],\n"
                                 "  \"permissions\": [\n"
                                 "    {\"kind\": \"gpu\", \"target\": \"\", \"decision\": \"allow\", \"reasons\": []}\n"
                                 "  ],\n"
                                 "  \"resources\": [],\n"
                                 "  \"missing\": []\n"
                                 "}";
    const PackageSecurityCheck small_result = check_package_security(small, TrustLevel::verified, permissive);
    check(serialize_package_security_check(small_result) == expected, "small example JSON matches the fixed text");

    ManifestPermissions quoted{};
    quoted.permissions = {{PermissionKind::child_process, "a\"b\\c", "特殊文字の確認のため"}};
    const PackageSecurityCheck quoted_result = check_package_security(quoted, TrustLevel::verified, permissive);
    const std::string quoted_json = serialize_package_security_check(quoted_result);
    check(contains(quoted_json, "\"target\": \"a\\\"b\\\\c\""), "quote and backslash are escaped");
    check(contains(quoted_json, "\"verdict\": \"restricted\""), "child_process ask gives restricted verdict");
    check(contains(quoted_json, "\"reasons\": [\"permission_kind_restricted\"]"),
          "restricted permission lists its reason code");

    const PackageSecurityCheck full = check_package_security(make_manifest(), TrustLevel::unverified, permissive);
    const std::string full_json = serialize_package_security_check(full);
    check(contains(
              full_json,
              "{\"kind\": \"runtime\", \"runtime\": \"onnxruntime-1.18\", \"decision\": \"allow\", \"reasons\": []}"),
          "runtime resource is serialized with its name");
    check(contains(full_json, "\"trust_level\": \"unverified\""), "trust level name is serialized");

    check(check_decision_name(CheckDecision::allow) == "allow", "allow name");
    check(check_decision_name(CheckDecision::restricted) == "restricted", "restricted name");
    check(check_decision_name(CheckDecision::deny) == "deny", "deny name");
    check(check_reason_code_name(CheckReasonCode::trust_blocked) == "trust_blocked", "trust_blocked name");
    check(check_reason_code_name(CheckReasonCode::resource_over_limit) == "resource_over_limit",
          "resource_over_limit name");
}

} /* namespace */

int main() {
    test_profiles();
    test_trust();
    test_resources();
    test_order_and_json();

    std::printf("model_hub_package_security_checker_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
