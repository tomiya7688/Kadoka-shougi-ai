#pragma once

#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/model_registry/model_hub_security_profile.hpp"
#include "kadoka/model_registry/model_hub_trust_store.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::model_registry {

/*
{
  "責務": {
    "ResourceKind": "AI Packageの計算資源の種類を再利用し、本機能でも同じ種類を扱う"
  },
  "補足": [
    "定義は ai_package の manifest_permissions.hpp にあり、本ヘッダではエイリアスとして使う"
  ]
}
*/
using ResourceKind = kadoka::shogi::ai_package::ResourceKind;

/*
{
  "責務": {
    "kSecurityCheckSchema": "Security Checkerの結果JSONのschema名を保持する"
  },
  "補足": [
    "結果は機械可読なJSONとして直列化し、schema名と版で読み手が形式を判別する"
  ]
}
*/
inline constexpr std::string_view kSecurityCheckSchema = "kadoka.model_hub_security_check";

/*
{
  "責務": {
    "kSecurityCheckVersion": "Security Checkerの結果JSONの版番号を保持する"
  },
  "補足": [
    "版1だけを出力する。形式を変える時は版を上げる"
  ]
}
*/
inline constexpr int kSecurityCheckVersion = 1;

/*
{
  "責務": {
    "CheckVerdict": "1件の要求、または全体に対する判定（許可・制限付き許可・拒否）を表す"
  },
  "処理": [
    "allow は要求をそのまま許可する",
    "restricted は利用者の確認を経てのみ許可する（都度確認、または未検証パッケージ）",
    "deny は要求を拒否する"
  ],
  "補足": [
    "全体の判定は、個別判定のうち最も厳しいものとする（deny > restricted > allow）"
  ]
}
*/
enum class CheckVerdict {
    allow,
    restricted,
    deny,
};

/*
{
  "責務": {
    "SecurityReasonCode": "個別判定の理由を機械可読な種類として表す"
  },
  "処理": [
    "granted は方針が許可し、追加の制限がないことを表す",
    "profile_requires_confirmation は方針が都度確認（ask）としたことを表す",
    "profile_denied は方針が拒否（deny）としたことを表す",
    "unverified_downgraded は未検証パッケージのため、許可を制限付きへ格下げしたことを表す",
    "blocked_package は信頼状態が blocked のため、全要求を拒否したことを表す",
    "resource_exceeds_limit は要求量が利用可能量を超えたことを表す",
    "runtime_unavailable は要求した実行環境が利用できないことを表す"
  ]
}
*/
enum class SecurityReasonCode {
    granted,
    profile_requires_confirmation,
    profile_denied,
    unverified_downgraded,
    blocked_package,
    resource_exceeds_limit,
    runtime_unavailable,
};

/*
{
  "責務": {
    "ResourceCapacity": "実行環境で利用できる計算資源の量と実行環境名の一覧を保持する"
  },
  "フィールド": {
    "cpu_cores": "利用できるCPUコア数",
    "ram_mb": "利用できるメモリ量（MB）",
    "vram_mb": "利用できるGPUメモリ量（MB）。GPUがなければ0",
    "runtimes": "利用できる実行環境名の一覧"
  },
  "補足": [
    "利用可能量の検出は呼び出し側の責務で、本機能は渡された値だけで判定する"
  ]
}
*/
struct ResourceCapacity {
    std::uint64_t cpu_cores{0};
    std::uint64_t ram_mb{0};
    std::uint64_t vram_mb{0};
    std::vector<std::string> runtimes{};
};

/*
{
  "責務": {
    "SecurityCheckRequest": "Security Checkerへの入力（要求・信頼状態・方針・利用可能資源）を保持する"
  },
  "フィールド": {
    "requested": "AI Packageが manifest で宣言した権限と資源の要求",
    "trust": "パッケージの信頼状態（official / verified / unverified / blocked）",
    "profile_name": "照合に使う方針の名前（strict / standard / permissive、または利用者が作った名前）",
    "overrides": "方針の判断を個別に上書きする値（custom override）。空なら方針の値をそのまま使う",
    "capacity": "実行環境の利用可能資源"
  },
  "補足": [
    "既定の方針は standard とする"
  ]
}
*/
struct SecurityCheckRequest {
    kadoka::shogi::ai_package::ManifestPermissions requested{};
    TrustLevel trust{TrustLevel::unverified};
    std::string profile_name{std::string(kDefaultSecurityProfileName)};
    std::map<PermissionKind, ProfileDecision> overrides{};
    ResourceCapacity capacity{};
};

/*
{
  "責務": {
    "PermissionVerdict": "権限要求1件に対する判定結果を保持する"
  },
  "フィールド": {
    "kind": "要求された権限の種類",
    "target": "要求の対象（ホスト名、パスなど。空は既定を指す）",
    "decision": "上書きを含めて適用された方針の判断",
    "verdict": "この要求の判定",
    "reason": "判定の理由の種類"
  }
}
*/
struct PermissionVerdict {
    PermissionKind kind{PermissionKind::network};
    std::string target{};
    ProfileDecision decision{ProfileDecision::deny};
    CheckVerdict verdict{CheckVerdict::deny};
    SecurityReasonCode reason{SecurityReasonCode::profile_denied};
};

/*
{
  "責務": {
    "ResourceVerdict": "計算資源の要求1件に対する判定結果を保持する"
  },
  "フィールド": {
    "kind": "要求された資源の種類",
    "requested_amount": "要求された数量（runtime では 0）",
    "available_amount": "利用可能な数量（runtime では 0）",
    "runtime": "要求された実行環境名（runtime 以外では空）",
    "verdict": "この要求の判定",
    "reason": "判定の理由の種類"
  }
}
*/
struct ResourceVerdict {
    ResourceKind kind{ResourceKind::cpu_cores};
    std::uint64_t requested_amount{0};
    std::uint64_t available_amount{0};
    std::string runtime{};
    CheckVerdict verdict{CheckVerdict::allow};
    SecurityReasonCode reason{SecurityReasonCode::granted};
};

/*
{
  "責務": {
    "SecurityCheckResult": "Security Checkerの全体判定と個別判定を保持する"
  },
  "フィールド": {
    "profile_name": "照合に使った方針の名前",
    "trust": "照合時の信頼状態",
    "overall": "全体の判定（個別判定の最も厳しいもの）",
    "permissions": "権限要求ごとの判定（入力と同じ順）",
    "resources": "資源要求ごとの判定（入力と同じ順）",
    "not_granted_permissions": "許可されなかった権限の種類の一覧（不足権限の列挙。重複なし、定義順）"
  }
}
*/
struct SecurityCheckResult {
    std::string profile_name{};
    TrustLevel trust{TrustLevel::unverified};
    CheckVerdict overall{CheckVerdict::allow};
    std::vector<PermissionVerdict> permissions{};
    std::vector<ResourceVerdict> resources{};
    std::vector<PermissionKind> not_granted_permissions{};
};

/*
{
  "責務": {
    "check_verdict_name": "判定をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "verdict": "変換する判定"
  },
  "戻り値": {
    "name": "allow / restricted / deny のいずれか"
  },
  "補足": [
    "未知の値は呼び出し側の誤りとして空文字列を返す"
  ]
}
*/
[[nodiscard]] std::string_view check_verdict_name(CheckVerdict verdict) noexcept;

/*
{
  "責務": {
    "security_reason_code_name": "理由の種類をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "reason": "変換する理由の種類"
  },
  "戻り値": {
    "name": "granted などの固定名。未知の値では空文字列"
  }
}
*/
[[nodiscard]] std::string_view security_reason_code_name(SecurityReasonCode reason) noexcept;

/*
{
  "責務": {
    "check_security": "AI Packageの要求権限と資源を、信頼状態・方針・利用可能資源に照らして判定する"
  },
  "処理": [
    "1: 方針名で SecurityProfileStore から方針を取り出す（未登録なら SecurityProfileError）",
    "2: 権限要求ごとに、上書きを優先して方針の判断を決める",
    "3: 判断が allow なら許可、ask なら restricted、deny なら拒否とする",
    "4: 信頼状態が unverified なら allow を restricted へ格下げする",
    "5: 信頼状態が blocked なら全要求を拒否する",
    "6: 資源要求を利用可能量と実行環境名に照らし、超過や未提供を拒否する",
    "7: 個別判定の最も厳しいものを全体判定とし、許可されなかった権限を列挙する"
  ],
  "引数": {
    "request": "判定の入力",
    "store": "方針を保持する SecurityProfileStore"
  },
  "戻り値": {
    "result": "全体判定、個別判定、不足権限の一覧"
  },
  "副作用": {
    "内部状態": "なし。request と store を読むだけで、どちらも変更しない"
  },
  "エラー": {
    "SecurityProfileError": "方針名が未登録の場合（code は unknown_profile）"
  },
  "補足": [
    "学習は行わない。同じ入力には常に同じ結果を返す"
  ]
}
*/
[[nodiscard]] SecurityCheckResult check_security(const SecurityCheckRequest& request,
                                                 const SecurityProfileStore& store);

/*
{
  "責務": {
    "serialize_security_check_result": "判定結果を機械可読な決定的JSON文字列へ直列化する"
  },
  "処理": [
    "1: schema と version を先頭に書く",
    "2: 全体判定、方針名、信頼状態、権限の判定、資源の判定、不足権限の順に書く",
    "3: 文字列は JSON の規則に従って escape する"
  ],
  "引数": {
    "result": "直列化する判定結果"
  },
  "戻り値": {
    "json": "2 個の空白で字下げした JSON 文字列"
  },
  "補足": [
    "同じ結果からは常に同じ文字列を作る"
  ]
}
*/
[[nodiscard]] std::string serialize_security_check_result(const SecurityCheckResult& result);

} // namespace kadoka::model_registry
