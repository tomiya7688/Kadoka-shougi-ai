# Model Hub Security Checker v1

- 目的: AI Package が manifest で宣言した権限と計算資源の要求を、信頼状態・利用者の Security Profile・利用可能な資源に照らして判定し、機械可読な結果を返す仕様を定めます。
- 状態: 実装済みの核（判定と結果の直列化）の仕様です。ファイルの読み書き、パッケージの取得、ハッシュ・署名の検証、UI は対象外です。
- 最終確認日: 2026-12-23

> **この文書は日本語正本（canonical document）です。** Security Checker の仕様については、この日本語版を正として扱います。

## 要約

Security Checker は、AI Package の要求（権限 6 種と計算資源）を、パッケージの信頼状態（official・verified・unverified・blocked）と、利用者の方針（strict・standard・permissive、または利用者が作った名前つきの方針）に照らして判定します。判定は allow（許可）・restricted（確認を経て許可）・deny（拒否）の 3 つで、個別判定のうち最も厳しいものを全体の判定にします。結果は `kadoka.model_hub_security_check` の version 1 として、決定的な JSON にします。

判定は規則だけで行い、学習はしません。同じ方針と同じ入力からは、常に同じ結果を返します。

## 対象と参照

- 権限の種類は `kadoka::shogi::ai_package::PermissionKind`、資源の種類は `ResourceKind` を再利用します（[AIパッケージのmanifest権限](AI_PACKAGE_MANIFEST_PERMISSIONS.md) を参照）。
- 方針は [Security Profile](MODEL_HUB_SECURITY_PROFILE.md) の `SecurityProfileStore` から取り出します。
- 信頼状態は [信頼状態ストア](MODEL_HUB_TRUST_STORE.md) の `TrustLevel` を使います。
- 実装は `tools/model_registry/include/kadoka/model_registry/model_hub_security_checker.hpp` と `tools/model_registry/src/model_hub_security_checker.cpp` にあります。
- 検査は `tests/model_hub_security_checker_test.cpp`（CTest 名 `model_hub_security_checker_test`）で行います。

## 入力と判定の規則

入力は `SecurityCheckRequest` です。

| 項目             | 内容                                      |
| -------------- | --------------------------------------- |
| `requested`    | manifest の権限と資源の要求                      |
| `trust`        | 信頼状態。既定は unverified                     |
| `profile_name` | 方針の名前。既定は standard                      |
| `overrides`    | 権限ごとの判断の上書き（custom override）。空なら方針の値を使う |
| `capacity`     | 利用可能な資源（CPU コア数、RAM・VRAM の MB、実行環境名の一覧） |

権限の判定は次の順に決めます。

1. 上書きがあれば上書きの判断を使い、なければ方針の判断を使います。方針に無い権限は deny とします。
1. 判断 `allow` は allow、`ask` は restricted（理由 `profile_requires_confirmation`）、`deny` は deny（理由 `profile_denied`）とします。
1. 信頼状態が unverified なら、allow を restricted へ格下げします（理由 `unverified_downgraded`）。
1. 信頼状態が blocked なら、方針に関係なく全要求を deny にします（理由 `blocked_package`）。

資源の判定は次のとおりです。

- cpu_cores・ram_mb・vram_mb は、要求量が利用可能量を超えたら deny にします（理由 `resource_exceeds_limit`）。
- runtime は、利用可能な実行環境名の一覧に無ければ deny にします（理由 `runtime_unavailable`）。
- 信頼状態が blocked なら、資源も deny にします（理由 `blocked_package`）。

全体の判定は、権限と資源の個別判定のうち最も厳しいものです（deny > restricted > allow）。要求が無ければ allow です。

## 判定の理由

| 理由                              | 意味                    |
| ------------------------------- | --------------------- |
| `granted`                       | 方針が許可し、追加の制限が無い       |
| `profile_requires_confirmation` | 方針が都度確認とした            |
| `profile_denied`                | 方針が拒否した               |
| `unverified_downgraded`         | 未検証のため許可を制限付きへ格下げした   |
| `blocked_package`               | 信頼状態が blocked のため拒否した |
| `resource_exceeds_limit`        | 要求量が利用可能量を超えた         |
| `runtime_unavailable`           | 要求した実行環境が無い           |

## 結果の形式

結果は `serialize_security_check_result` で次の形の JSON にします。字下げは 2 個の空白です。

```json
{
  "schema": "kadoka.model_hub_security_check",
  "version": 1,
  "profile": "standard",
  "trust": "unverified",
  "overall": "restricted",
  "permissions": [
    {
      "kind": "network",
      "target": "example.com",
      "decision": "ask",
      "verdict": "restricted",
      "reason": "profile_requires_confirmation"
    }
  ],
  "resources": [],
  "not_granted_permissions": ["network"]
}
```

- `not_granted_permissions` は、許可されなかった権限の種類を定義順に重複なしで並べたものです（不足権限の列挙）。
- 文字列は JSON の規則に従って escape します。

## 仕様の未確定点と既定値

次の点は Issue [#24](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/24) の意図から安全側に既定値を選びました。

- unverified の allow を restricted に格下げする。未検証のパッケージを確認なしで許可しないため。（#24）
- blocked は方針と関係なく全要求を拒否する。遮断された版を通さないため。（#24）
- 方針に無い権限は deny とする。判断が無い権限を黙って許可しないため。（#24）
- 利用可能な資源は呼び出し側が渡す。実機の検出は本仕様の対象外のため。（#24）

## 未対応

- OS のサンドボックス、パッケージの取得、ハッシュと署名の検証、Model Hub の UI。
- manifest の JSON からの入力（呼び出し側が `ManifestPermissions` を渡す）。
- 確認 UI の結果を受けて restricted を許可に変えること。
