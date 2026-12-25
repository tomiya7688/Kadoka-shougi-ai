#pragma once

#include "kadoka/model_registry/model_hub_security_profile.hpp"
#include "kadoka/model_registry/model_hub_trust_store.hpp"
#include "kadoka/model_registry/security_view.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::model_registry {

/*
{
  "責務": {
    "kPackageSecurityCheckSchema": "判定結果のJSONの schema 名を保持する"
  },
  "補足": [
    "schema 名は固定で、version 1 のみを受け付ける"
  ]
}
*/
inline constexpr std::string_view kPackageSecurityCheckSchema = "kadoka.model_hub_package_security_check";

/*
{
  "責務": {
    "kPackageSecurityCheckVersion": "判定結果のJSONの版番号を保持する"
  }
}
*/
inline constexpr int kPackageSecurityCheckVersion = 1;

/*
{
  "責務": {
    "CheckDecision": "1件の要求に対する判定（許可・制限付き・拒否）を表す"
  },
  "処理": [
    "allow は確認なしで許可する",
    "restricted は利用者の確認や制限を付けて許可する（Security Profile の ask に対応）",
    "deny は拒否する"
  ],
  "補足": [
    "値の名前は check_decision_name で allow / restricted / deny の固定名にする",
    "判定の強さは deny > restricted > allow の順とする"
  ]
}
*/
enum class CheckDecision : std::uint8_t {
    allow,
    restricted,
    deny,
};

/*
{
  "責務": {
    "CheckReasonCode": "判定の理由の種類を、安定した機械可読のコードで表す"
  },
  "処理": [
    "permission_kind_denied は Security Profile が種類を deny にしている",
    "permission_kind_restricted は Security Profile が種類を ask にしている",
    "trust_blocked は信頼状態が blocked で、パッケージ全体を拒否する",
    "trust_unverified は信頼状態が unverified のため、allow を restricted に下げた",
    "resource_over_limit は計算資源の要求が利用者の上限を超える",
    "runtime_not_allowed は実行環境名が許可一覧に無い"
  ],
  "補足": [
    "コードの名前は check_reason_code_name で固定の英字名にする",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class CheckReasonCode : std::uint8_t {
    permission_kind_denied,
    permission_kind_restricted,
    trust_blocked,
    trust_unverified,
    resource_over_limit,
    runtime_not_allowed,
};

/*
{
  "責務": {
    "CheckPolicy": "判定に使う利用者の方針（Security Profile・資源上限・実行環境の許可一覧）を保持する"
  },
  "フィールド": {
    "profile": "権限の種類ごとの判断。strict・standard・permissive、または利用者作成の名前つきプロファイル",
    "limits": "CPUコア数・メモリ・GPUメモリの上限（MiB）。0 は利用を許さないことを表す",
    "allowed_runtimes": "許可する実行環境名の一覧。一覧に無い実行環境は拒否する"
  },
  "補足": [
    "既定値は何も許可しない安全側の方針である",
    "profile の名前がそのまま判定結果の policy に入る"
  ]
}
*/
struct CheckPolicy {
    SecurityProfile profile{};
    ResourceLimits limits{};
    std::vector<std::string> allowed_runtimes{};
};

/*
{
  "責務": {
    "PermissionCheck": "権限要求1件の判定結果を保持する"
  },
  "フィールド": {
    "kind": "権限の種類",
    "target": "対象（manifest の target と同じ値）",
    "decision": "判定（allow / restricted / deny）",
    "reasons": "判定の理由の一覧。allow のときは空"
  }
}
*/
struct PermissionCheck {
    ai_pkg::PermissionKind kind{ai_pkg::PermissionKind::network};
    std::string target{};
    CheckDecision decision{CheckDecision::deny};
    std::vector<CheckReasonCode> reasons{};

    friend bool operator==(const PermissionCheck&, const PermissionCheck&) = default;
};

/*
{
  "責務": {
    "ResourceCheck": "計算資源要求1件の判定結果を保持する"
  },
  "フィールド": {
    "kind": "資源の種類",
    "requested": "要求量（cpu_cores・ram_mb・vram_mb の場合のみ意味を持つ）",
    "limit": "利用者の上限（cpu_cores・ram_mb・vram_mb の場合のみ意味を持つ）",
    "runtime": "実行環境名（runtime の場合のみ意味を持つ）",
    "decision": "判定（allow / restricted / deny）",
    "reasons": "判定の理由の一覧。allow のときは空"
  }
}
*/
struct ResourceCheck {
    ai_pkg::ResourceKind kind{ai_pkg::ResourceKind::cpu_cores};
    std::uint64_t requested{0};
    std::uint64_t limit{0};
    std::string runtime{};
    CheckDecision decision{CheckDecision::deny};
    std::vector<CheckReasonCode> reasons{};

    friend bool operator==(const ResourceCheck&, const ResourceCheck&) = default;
};

/*
{
  "責務": {
    "PackageSecurityCheck": "AI Packageの要求権限・資源と方針・信頼状態の照合結果を保持する"
  },
  "フィールド": {
    "verdict": "パッケージ全体の判定。拒否が1件でもあれば deny、制限付きが1件でもあれば restricted、無ければ allow",
    "trust": "入力された信頼状態",
    "policy": "使った方針の名前（Security Profile の名前）",
    "package_reasons": "パッケージ全体に対する理由（trust_blocked のみ）",
    "permissions": "権限要求の判定一覧（種類の列挙順、同じ種類では対象の昇順）",
    "resources": "資源要求の判定一覧（種類の列挙順）",
    "missing": "allow でなかった要求の安定した名前の一覧（例: network:api.example.com、cpu_cores、runtime:onnxruntime-1.18）"
  },
  "補足": [
    "missing は、利用者が許可すれば通る可能性のある不足の一覧である"
  ]
}
*/
struct PackageSecurityCheck {
    CheckDecision verdict{CheckDecision::deny};
    TrustLevel trust{TrustLevel::unverified};
    std::string policy{};
    std::vector<CheckReasonCode> package_reasons{};
    std::vector<PermissionCheck> permissions{};
    std::vector<ResourceCheck> resources{};
    std::vector<std::string> missing{};

    friend bool operator==(const PackageSecurityCheck&, const PackageSecurityCheck&) = default;
};

/*
{
  "責務": {
    "check_decision_name": "判定を機械可読の固定名へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する allow / restricted / deny を返す"
  ],
  "引数": {
    "decision": "変換する判定"
  },
  "戻り値": {
    "name": "allow / restricted / deny。未知の値では空文字列"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::string_view check_decision_name(CheckDecision decision) noexcept;

/*
{
  "責務": {
    "check_reason_code_name": "判定の理由を機械可読の固定名へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する英字の固定名を返す"
  ],
  "引数": {
    "code": "変換する理由コード"
  },
  "戻り値": {
    "name": "permission_kind_denied 等の固定名。未知の値では空文字列"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::string_view check_reason_code_name(CheckReasonCode code) noexcept;

/*
{
  "責務": {
    "check_package_security": "AI Packageの要求権限・資源を、利用者の方針と信頼状態に照らして判定する"
  },
  "処理": [
    "1: 信頼状態が blocked なら、パッケージ全体を trust_blocked で拒否し、以降の判定も全て拒否とする",
    "2: 権限要求を種類の列挙順・対象の昇順に並べ、プロファイルの判断を allow / restricted / deny に写す",
    "3: 信頼状態が unverified なら、allow を restricted に下げ trust_unverified を付ける",
    "4: 資源要求を種類の順に並べ、数量は上限以下か、実行環境は許可一覧にあるかを判定する",
    "5: 拒否が1件でもあれば deny、制限付きが1件でもあれば restricted、無ければ allow とする",
    "6: allow でない要求の名前を missing に集める"
  ],
  "引数": {
    "requested": "AI Packageが要求する権限と資源（検査済みの manifest の内容）",
    "trust": "パッケージの信頼状態",
    "policy": "利用者の判定方針"
  },
  "戻り値": {
    "result": "判定、権限・資源の判定一覧、不足の一覧"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "文字列や一覧の確保に失敗した場合のみ送出する"
  },
  "補足": [
    "プロファイルに無い権限の種類は deny とする（安全側の既定）",
    "同じ入力には常に同じ結果を返す"
  ]
}
*/
[[nodiscard]] PackageSecurityCheck check_package_security(const ai_pkg::ManifestPermissions& requested,
                                                          TrustLevel trust, const CheckPolicy& policy);

/*
{
  "責務": {
    "serialize_package_security_check": "判定結果を機械可読のJSON文字列へ変換する"
  },
  "処理": [
    "1: schema と version を先頭に置き、キーの順序を固定する",
    "2: 権限・資源・不足の一覧を、入力の順序どおりに1件1行で書く",
    "3: 文字列は JSON の規則どおりに escape する"
  ],
  "引数": {
    "result": "直列化する判定結果"
  },
  "戻り値": {
    "json": "kadoka.model_hub_package_security_check の version 1 形式の文字列"
  },
  "副作用": {
    "なし": "表示や外部状態へ書き出さない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
[[nodiscard]] std::string serialize_package_security_check(const PackageSecurityCheck& result);

} /* namespace kadoka::model_registry */
