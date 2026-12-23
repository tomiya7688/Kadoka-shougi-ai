#include "kadoka/model_registry/model_hub_security_checker.hpp"

#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::model_registry::CheckVerdict;
using kadoka::model_registry::PermissionKind;
using kadoka::model_registry::ProfileDecision;
using kadoka::model_registry::ResourceCapacity;
using kadoka::model_registry::ResourceKind;
using kadoka::model_registry::SecurityCheckRequest;
using kadoka::model_registry::SecurityCheckResult;
using kadoka::model_registry::SecurityProfile;
using kadoka::model_registry::SecurityProfileError;
using kadoka::model_registry::SecurityProfileErrorCode;
using kadoka::model_registry::SecurityProfileStore;
using kadoka::model_registry::SecurityReasonCode;
using kadoka::model_registry::TrustLevel;
using kadoka::shogi::ai_package::ManifestPermissions;
using kadoka::shogi::ai_package::PermissionRequest;
using kadoka::shogi::ai_package::ResourceRequest;

/*
{
  "責務": {
    "g_assertions": "実行した検査の総数を数える"
  },
  "補足": [
    "テストの件数報告に使う"
  ]
}
*/
int g_assertions = 0;

/*
{
  "責務": {
    "check": "条件が偽ならテスト失敗として例外を投げ、成立したら件数を数える"
  },
  "引数": {
    "condition": "検査結果",
    "message": "失敗時の理由"
  },
  "副作用": {
    "状態変更": "検査件数を増やす"
  },
  "エラー": {
    "runtime_error": "条件が偽の場合に投げる"
  }
}
*/
void check(const bool condition, const char* message) {
    ++g_assertions;
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "all_permissions": "6種の権限を1件ずつ含む要求を作る"
  },
  "戻り値": {
    "manifest": "各権限を1件ずつ持つ要求。対象は種類名、理由は固定文"
  }
}
*/
ManifestPermissions all_permissions() {
    ManifestPermissions manifest;
    for (const auto kind : {PermissionKind::network, PermissionKind::filesystem, PermissionKind::child_process,
                            PermissionKind::native_library, PermissionKind::environment, PermissionKind::gpu}) {
        manifest.permissions.push_back(PermissionRequest{kind, "", "検査用の理由"});
    }
    return manifest;
}

/*
{
  "責務": {
    "capacity_small": "資源が少ない実行環境の値を作る"
  },
  "戻り値": {
    "capacity": "CPU 4 コア、RAM 2048MB、VRAM 0、runtime は cpu のみ"
  }
}
*/
ResourceCapacity capacity_small() {
    ResourceCapacity capacity;
    capacity.cpu_cores = 4;
    capacity.ram_mb = 2048;
    capacity.vram_mb = 0;
    capacity.runtimes = {"cpu"};
    return capacity;
}

/*
{
  "責務": {
    "request_for": "信頼状態と方針名を指定した入力を作る"
  },
  "引数": {
    "trust": "信頼状態",
    "profile": "方針の名前"
  },
  "戻り値": {
    "request": "全権限を含み、資源は少ない環境で判定する入力"
  }
}
*/
SecurityCheckRequest request_for(const TrustLevel trust, const std::string& profile) {
    SecurityCheckRequest request;
    request.requested = all_permissions();
    request.trust = trust;
    request.profile_name = profile;
    request.capacity = capacity_small();
    return request;
}

/*
{
  "責務": {
    "verdict_of": "判定結果から、指定した権限の判定を取り出す"
  },
  "引数": {
    "result": "判定結果",
    "kind": "取り出す権限"
  },
  "戻り値": {
    "verdict": "その権限の判定。見つからなければ検査失敗"
  }
}
*/
CheckVerdict verdict_of(const SecurityCheckResult& result, const PermissionKind kind) {
    for (const auto& item : result.permissions) {
        if (item.kind == kind)
            return item.verdict;
    }
    throw std::runtime_error("権限の判定が見つからない");
}

/*
{
  "責務": {
    "test_builtin_profiles": "strict / standard / permissive の各方針で、判定が方針どおりになることを検査する"
  },
  "処理": [
    "1: strict では全権限が拒否または確認になることを検査する",
    "2: standard では network が確認、child_process が拒否、gpu が許可になることを検査する",
    "3: permissive では child_process が確認、network が許可になることを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {
    "runtime_error": "検査に失敗した場合に投げる"
  }
}
*/
void test_builtin_profiles() {
    SecurityProfileStore store;

    const auto strict = kadoka::model_registry::check_security(request_for(TrustLevel::official, "strict"), store);
    check(strict.overall == CheckVerdict::deny, "strict は全体で拒否になる");
    check(verdict_of(strict, PermissionKind::network) == CheckVerdict::deny, "strict の network は拒否");
    check(verdict_of(strict, PermissionKind::gpu) == CheckVerdict::restricted, "strict の gpu は確認");
    check(strict.not_granted_permissions.size() == 6, "strict は6種すべてが不足権限になる");

    const auto standard = kadoka::model_registry::check_security(request_for(TrustLevel::official, "standard"), store);
    check(verdict_of(standard, PermissionKind::network) == CheckVerdict::restricted, "standard の network は確認");
    check(verdict_of(standard, PermissionKind::child_process) == CheckVerdict::deny,
          "standard の child_process は拒否");
    check(verdict_of(standard, PermissionKind::gpu) == CheckVerdict::allow, "standard の gpu は許可");
    check(standard.overall == CheckVerdict::deny, "standard は子プロセス拒否のため全体も拒否");

    const auto permissive =
        kadoka::model_registry::check_security(request_for(TrustLevel::official, "permissive"), store);
    check(verdict_of(permissive, PermissionKind::network) == CheckVerdict::allow, "permissive の network は許可");
    check(verdict_of(permissive, PermissionKind::child_process) == CheckVerdict::restricted,
          "permissive の child_process は確認");
    check(permissive.not_granted_permissions.size() == 2, "permissive の不足は child_process と native_library");
}

/*
{
  "責務": {
    "test_custom_profile_and_override": "利用者が作った方針と、個別の上書きが優先されることを検査する"
  },
  "処理": [
    "1: 全権限を allow にした custom 方針を登録し、全体が許可になることを検査する",
    "2: 上書きで network だけ deny にし、その権限だけ拒否になり、他は方針どおりになることを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {
    "runtime_error": "検査に失敗した場合に投げる"
  }
}
*/
void test_custom_profile_and_override() {
    SecurityProfileStore store;
    SecurityProfile custom;
    custom.name = "custom";
    for (const auto kind : {PermissionKind::network, PermissionKind::filesystem, PermissionKind::child_process,
                            PermissionKind::native_library, PermissionKind::environment, PermissionKind::gpu}) {
        custom.decisions[kind] = ProfileDecision::allow;
    }
    store.set_profile(custom);

    auto request = request_for(TrustLevel::official, "custom");
    request.capacity.cpu_cores = 8;
    const auto allowed = kadoka::model_registry::check_security(request, store);
    check(allowed.overall == CheckVerdict::allow, "全権限 allow の custom は全体が許可");
    check(allowed.not_granted_permissions.empty(), "全権限 allow の custom は不足権限が無い");

    request.overrides[PermissionKind::network] = ProfileDecision::deny;
    const auto overridden = kadoka::model_registry::check_security(request, store);
    check(verdict_of(overridden, PermissionKind::network) == CheckVerdict::deny, "上書きの deny が優先される");
    check(verdict_of(overridden, PermissionKind::gpu) == CheckVerdict::allow, "上書きしない権限は方針どおり");
    check(overridden.overall == CheckVerdict::deny, "上書きで拒否された権限があれば全体も拒否");
}

/*
{
  "責務": {
    "test_trust_levels": "未検証の格下げと、blocked の全拒否を検査する"
  },
  "処理": [
    "1: unverified では allow が restricted に格下げされ、理由が unverified_downgraded になることを検査する",
    "2: blocked では方針が permissive でも全要求が拒否され、理由が blocked_package になることを検査する",
    "3: official と verified では格下げされないことを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {
    "runtime_error": "検査に失敗した場合に投げる"
  }
}
*/
void test_trust_levels() {
    SecurityProfileStore store;

    const auto unverified =
        kadoka::model_registry::check_security(request_for(TrustLevel::unverified, "permissive"), store);
    check(verdict_of(unverified, PermissionKind::network) == CheckVerdict::restricted,
          "unverified の allow は確認へ格下げ");
    check(unverified.permissions.front().reason == SecurityReasonCode::unverified_downgraded,
          "格下げの理由は unverified_downgraded");
    check(verdict_of(unverified, PermissionKind::child_process) == CheckVerdict::restricted,
          "unverified でも ask は確認のまま");

    const auto verified =
        kadoka::model_registry::check_security(request_for(TrustLevel::verified, "permissive"), store);
    check(verdict_of(verified, PermissionKind::network) == CheckVerdict::allow, "verified は格下げしない");

    const auto blocked = kadoka::model_registry::check_security(request_for(TrustLevel::blocked, "permissive"), store);
    check(blocked.overall == CheckVerdict::deny, "blocked は全体拒否");
    check(verdict_of(blocked, PermissionKind::network) == CheckVerdict::deny, "blocked は allow でも拒否");
    for (const auto& item : blocked.permissions) {
        check(item.reason == SecurityReasonCode::blocked_package, "blocked の理由は blocked_package");
    }
    for (const auto& item : blocked.resources) {
        check(item.verdict == CheckVerdict::deny, "blocked は資源要求も拒否");
    }
}

/*
{
  "責務": {
    "test_resources": "資源の超過と実行環境名の不一致が拒否になることを検査する"
  },
  "処理": [
    "1: CPU の要求が利用可能量以下なら許可になることを検査する",
    "2: RAM の要求が利用可能量を超えたら resource_exceeds_limit で拒否になることを検査する",
    "3: 利用できない実行環境名は runtime_unavailable で拒否になることを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {
    "runtime_error": "検査に失敗した場合に投げる"
  }
}
*/
void test_resources() {
    SecurityProfileStore store;
    SecurityCheckRequest request = request_for(TrustLevel::official, "standard");
    request.requested.permissions.clear();
    request.requested.resources = {
        ResourceRequest{ResourceKind::cpu_cores, 4, "", "理由"},
        ResourceRequest{ResourceKind::ram_mb, 4096, "", "理由"},
        ResourceRequest{ResourceKind::runtime, 0, "gpu-cuda", "理由"},
    };

    const auto result = kadoka::model_registry::check_security(request, store);
    check(result.resources.size() == 3, "資源の判定は入力と同じ数になる");
    check(result.resources[0].verdict == CheckVerdict::allow, "CPU の上限ちょうどは許可");
    check(result.resources[1].verdict == CheckVerdict::deny, "RAM の超過は拒否");
    check(result.resources[1].reason == SecurityReasonCode::resource_exceeds_limit, "RAM の理由は超過");
    check(result.resources[1].requested_amount == 4096 && result.resources[1].available_amount == 2048,
          "超過の数量を判定結果に残す");
    check(result.resources[2].reason == SecurityReasonCode::runtime_unavailable, "実行環境の不一致は拒否");
    check(result.overall == CheckVerdict::deny, "資源の拒否は全体も拒否");
}

/*
{
  "責務": {
    "test_errors_and_empty": "未登録の方針の拒否と、要求が無い場合の許可を検査する"
  },
  "処理": [
    "1: 未登録の方針名は SecurityProfileError の unknown_profile になることを検査する",
    "2: 要求が空なら全体が許可になることを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {
    "runtime_error": "検査に失敗した場合に投げる"
  }
}
*/
void test_errors_and_empty() {
    SecurityProfileStore store;
    bool thrown = false;
    try {
        (void)kadoka::model_registry::check_security(request_for(TrustLevel::official, "missing"), store);
    } catch (const SecurityProfileError& error) {
        thrown = error.code() == SecurityProfileErrorCode::unknown_profile;
    }
    check(thrown, "未登録の方針は unknown_profile で拒否");

    SecurityCheckRequest empty;
    empty.trust = TrustLevel::official;
    const auto result = kadoka::model_registry::check_security(empty, store);
    check(result.overall == CheckVerdict::allow, "要求が空なら許可");
}

/*
{
  "責務": {
    "test_serialization": "判定結果のJSONが schema・版・判定・不足権限を含み、同じ入力から同じ文字列になることを検査する"
  },
  "処理": [
    "1: schema と version と全体判定を含むことを検査する",
    "2: 不足権限の列挙が JSON に含まれることを検査する",
    "3: 同じ結果から同じ文字列になることを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {
    "runtime_error": "検査に失敗した場合に投げる"
  }
}
*/
void test_serialization() {
    SecurityProfileStore store;
    SecurityCheckRequest request = request_for(TrustLevel::unverified, "permissive");
    request.requested.permissions = {PermissionRequest{PermissionKind::network, "example.\"test\"", "理由"}};
    const auto result = kadoka::model_registry::check_security(request, store);

    const std::string json = kadoka::model_registry::serialize_security_check_result(result);
    check(json.find("\"schema\": \"kadoka.model_hub_security_check\"") != std::string::npos, "schema を含む");
    check(json.find("\"version\": 1") != std::string::npos, "version を含む");
    check(json.find("\"overall\": \"restricted\"") != std::string::npos, "全体判定を含む");
    check(json.find("\"reason\": \"unverified_downgraded\"") != std::string::npos, "理由を含む");
    check(json.find("example.\\\"test\\\"") != std::string::npos, "対象の引用符は escape する");
    check(json.find("\"not_granted_permissions\": [\"network\"]") != std::string::npos, "不足権限を列挙する");
    check(json == kadoka::model_registry::serialize_security_check_result(result), "同じ結果は同じ文字列");
}

} // namespace

/*
{
  "責務": {
    "run_all_tests": "モデルHub Security Checkerの全検査を順に実行する"
  },
  "処理": [
    "1: 組み込み方針、上書き、信頼状態、資源、エラー、直列化の検査を順に行う"
  ],
  "引数": {},
  "戻り値": {
    "assertions": "実行した検査の総数"
  },
  "エラー": {
    "runtime_error": "いずれかの検査が失敗した場合に投げる"
  }
}
*/
int run_all_tests() {
    test_builtin_profiles();
    test_custom_profile_and_override();
    test_trust_levels();
    test_resources();
    test_errors_and_empty();
    test_serialization();
    return g_assertions;
}

/*
{
  "責務": {
    "main": "モデルHub Security Checkerの検査を実行し、結果の終了コードを返す"
  },
  "処理": [
    "1: 全検査を実行する",
    "2: 失敗時は理由を表示して1を返す",
    "3: 成功時は件数を表示して0を返す"
  ],
  "引数": {},
  "戻り値": {
    "exit_code": "成功なら0、失敗なら1"
  },
  "副作用": {
    "出力": "標準出力と標準エラーへ結果を書く"
  },
  "エラー": {
    "runtime_error": "検査失敗は捕捉して終了コード1にする"
  }
}
*/
int main() {
    try {
        const int assertions = run_all_tests();
        std::cout << "PASS model_hub_security_checker_test assertions=" << assertions << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL model_hub_security_checker_test: " << error.what() << '\n';
        return 1;
    }
}
