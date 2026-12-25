# Model Hub のパッケージ Security Checker

- 目的: AI Package が manifest で要求する権限・計算資源を、利用者の Security Profile（strict・standard・permissive・利用者作成のプロファイル）と信頼状態に照らして、allow・restricted・deny の判定と機械可読の結果を返す純粋な判定を定めます。
- 状態: 実装済みの核（判定・理由コード・JSON 出力）の仕様です。パッケージの取得、署名・ハッシュの検証、Model Hub の画面、OS サンドボックスは本書の対象外です（未実装・依存先は「未対応」に記載）。
- 最終確認日: 2026-12-23

> **この文書は日本語正本（canonical document）です。** 判定の規則は、この日本語版を正として扱います。

## 要約

Security Checker は、AI Package の要求（manifest の権限と資源）、利用者の方針（Security Profile・資源上限・実行環境の許可一覧）、パッケージの信頼状態（official・verified・unverified・blocked）を受け取り、次を返します。

- パッケージ全体の判定（`allow`・`restricted`・`deny`）
- 権限と資源の要求ごとの判定と、その理由コード（`trust_blocked` などの固定名）
- 許可されなかった要求の一覧（`missing`）
- 上記を固定の順序で並べた JSON（`kadoka.model_hub_package_security_check` の version 1）

入力だけで結果が決まり、ファイル・時刻・乱数・外部状態には依存しません。

## 目的と範囲

Model Hub は、パッケージを導入または起動する前に、「何を要求し、どの方針でどこまで許されるか」を利用者に示す必要があります。この判定は、その照合を 1 箇所にまとめます。判定結果は画面や配布基盤が読めるように、機械可読の JSON で返します。

範囲に含むもの:

- 要求する権限（種類・対象）と、Security Profile の照合
- 信頼状態による判定の変化（blocked の拒否、unverified の制限）
- 計算資源の上限と、実行環境の許可一覧との照合
- 不足（allow でない要求）の列挙
- JSON への直列化

範囲に含まないもの:

- パッケージの配布・取得（依存: パッケージ配布の仕組み、Issue 未定）
- ハッシュ・署名の検証（依存: 整合性検査の結果を入力する上位の仕組み。既存の `AI_PACKAGE_INTEGRITY_CHECKER.md` の範囲）
- manifest の検査（呼び出し側が事前に行う。既存の `AI_PACKAGE_MANIFEST_PERMISSIONS.md` の範囲）
- OS サンドボックスによる実行時の強制（依存: `AI_PACKAGE_SANDBOX_BACKEND.md` の実装）
- Model Hub の画面（依存: Model Hub UI）
- 方針の保存と読み込み（既存の `MODEL_HUB_SECURITY_PROFILE.md` の範囲。ファイルには触れない）

## 入力

| 入力 | 型 | 出典 |
| --- | --- | --- |
| 要求する権限と資源 | `ai_pkg::ManifestPermissions` | `ai_package/include/kadoka/ai_package/manifest_permissions.hpp` |
| 信頼状態 | `TrustLevel` | `tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp` |
| 利用者の方針 | `CheckPolicy` | この判定が定義する |

`CheckPolicy` は次の 3 項目を持ちます。

- `profile`: `SecurityProfile`。`strict`・`standard`・`permissive` の組み込み、または `SecurityProfileStore::get_profile` で得た利用者作成のプロファイル。プロファイル名が判定結果の `policy` に入ります。
- `limits`: `ResourceLimits`。CPU コア数・メモリ（MiB）・GPU メモリ（MiB）の上限。
- `allowed_runtimes`: 許可する実行環境名の一覧。

入力の manifest は、呼び出し側で検査済みであることを前提にします。重複した要求は、検査せずにそのまま判定します。

## 判定の語

| 判定 | 意味 |
| --- | --- |
| `allow` | 確認なしで許可します。 |
| `restricted` | 利用者の確認、または制限を付けて許可します。 |
| `deny` | 拒否します。 |

Security Profile の判断（`allow`・`ask`・`deny`）は、次のように写します。`ask` は確認が必要なので、`restricted` に対応させます。

| Security Profile | 判定 |
| --- | --- |
| `allow` | `allow` |
| `ask` | `restricted` |
| `deny` | `deny` |

判定の強さは `deny` > `restricted` > `allow` の順です。パッケージ全体の判定は、要求の判定のうち最も強いものにします。

## 組み込みプロファイルでの判定の例

`strict` は全権限を拒否します。`standard` は network・filesystem・native_library・environment を制限付きにし、child_process を拒否し、gpu を許可します。`permissive` は child_process と native_library だけを制限付きにし、他は許可します（詳細は [Model Hub の Security Profile](MODEL_HUB_SECURITY_PROFILE.md)）。

## 信頼状態の規則

| 信頼状態 | 規則 |
| --- | --- |
| `official` | 方針どおりに判定します。 |
| `verified` | 方針どおりに判定します。 |
| `unverified` | `allow` を `restricted` に下げ、理由 `trust_unverified` を付けます。`deny` は変えません。 |
| `blocked` | パッケージ全体を拒否し、理由 `trust_blocked` を付けます。全ての権限と資源を `deny` にします。 |

`unverified` を制限付きにするのは、確認が済んでいないパッケージを、利用者の確認なしに許可しないためです。`blocked` は失効または遮断された状態なので、要求の有無に関わらず拒否します。

## 資源の規則

- `cpu_cores`・`ram_mb`・`vram_mb` は、要求量が上限以下なら `allow`、超えれば `deny` です（理由 `resource_over_limit`）。上限と等しい要求は許可します。
- `runtime` は、実行環境名が `allowed_runtimes` にあれば `allow`、無ければ `deny` です（理由 `runtime_not_allowed`）。

## 判定の手順

1. 信頼状態が `blocked` なら、パッケージ全体の理由に `trust_blocked` を入れます。
2. 権限要求を、種類の列挙順（network、filesystem、child_process、native_library、environment、gpu）と対象の昇順に並べます。各要求を方針と信頼状態で判定します。方針に種類の判断が無い場合は `deny` とします（安全側の既定）。
3. 資源要求を、種類の列挙順（cpu_cores、ram_mb、vram_mb、runtime）に並べ、上限と実行環境を判定します。
4. 判定の最大の強さを、パッケージ全体の `verdict` にします。ただし `trust_blocked` があれば `deny` です。
5. `allow` でない要求の名前を `missing` に集めます。名前は `種類:対象`（対象が空なら種類のみ。例: `gpu`）、資源は `cpu_cores` などの英字名、実行環境は `runtime:名前` の形です。

同じ入力には、常に同じ結果と同じ JSON を返します。入力の並びを変えても結果は変わりません。

## 理由コード

| コード（`check_reason_code_name`） | 意味 |
| --- | --- |
| `permission_kind_denied` | 方針がその権限の種類を `deny` にしている、または方針に判断が無い。 |
| `permission_kind_restricted` | 方針がその権限の種類を `ask` にしている。 |
| `trust_blocked` | 信頼状態が `blocked` である。 |
| `trust_unverified` | 信頼状態が `unverified` のため、`allow` を制限付きに下げた。 |
| `resource_over_limit` | 資源の要求が利用者の上限を超えている。 |
| `runtime_not_allowed` | 実行環境名が許可一覧にない。 |

判定の語（`check_decision_name`）は `allow`・`restricted`・`deny` の固定名です。

## JSON 形式

```json
{
  "schema": "kadoka.model_hub_package_security_check",
  "version": 1,
  "policy": "permissive",
  "trust_level": "unverified",
  "verdict": "restricted",
  "package_reasons": [],
  "permissions": [
    {"kind": "network", "target": "api.example.com", "decision": "restricted", "reasons": ["trust_unverified"]},
    {"kind": "gpu", "target": "", "decision": "restricted", "reasons": ["trust_unverified"]}
  ],
  "resources": [
    {"kind": "cpu_cores", "requested": 4, "limit": 8, "decision": "allow", "reasons": []},
    {"kind": "runtime", "runtime": "onnxruntime-1.18", "decision": "allow", "reasons": []}
  ],
  "missing": ["network:api.example.com", "gpu"]
}
```

- キーの順序は `schema` → `version` → `policy` → `trust_level` → `verdict` → `package_reasons` → `permissions` → `resources` → `missing` で固定です。
- 文字列は JSON の規則どおりに escape します（引用符・反斜線・制御文字）。
- 固定の文字列とした値は、`verdict` などの判定語、`trust_level` の名前、理由コードの固定名です。

## エラーと副作用

- 副作用はありません。入力を変更せず、ファイルや外部状態を読み書きしません。
- 例外は `std::bad_alloc` のみです（文字列や一覧の確保に失敗した場合に限る）。
- 不正な入力を例外にはしません。不足は判定の `deny` として返します。

## 実装の配置

- ヘッダー: `tools/model_registry/include/kadoka/model_registry/package_security_checker.hpp`
- 実装: `tools/model_registry/src/package_security_checker.cpp`
- テスト: `tests/model_hub_package_security_checker_test.cpp`（CTest 名 `model_hub_package_security_checker_test`）

既存の `security_view`（`build_security_view`）は、許可・拒否の 2 値の判定で、信頼状態と制限付きを扱いません。本書の判定は、それを置き換えるものではなく、信頼状態と制限付きを扱う別の判定です。

## テスト

テストは次の観点を検査します。

- `strict`・`standard`・`permissive` の各判定、不足（`missing`）の列挙
- 利用者作成のプロファイルによる上書き（gpu だけを拒否する例）
- `blocked` の全拒否（要求が無い場合を含む）
- `unverified` の制限付きへの変更と、`strict` の拒否が変わらないこと
- 資源の上限超過、上限と等しい要求、実行環境の不許可
- 入力の並びを変えても同じ結果になること
- 小さな例の JSON が固定の文字列と一致すること、引用符と反斜線の escape

## 未対応

- パッケージの取得と配布（仕様不足（#24）。依存: パッケージ配布の仕組み）。
- ハッシュ・署名の検証を、この判定の入力にする結線（仕様不足（#24）。依存: 整合性検査の結果を受け取る上位の仕組み）。
- Model Hub の画面（仕様不足（#24）。依存: Model Hub UI）。
- OS サンドボックスによる実行時の強制（仕様不足（#24）。依存: AI Package のサンドボックス実装）。
- 方針の読み込み・保存（仕様不足（#24）。依存: Model Hub の保存先の決定。`MODEL_HUB_SECURITY_PROFILE.md` の未対応と同じ）。
- 権限の対象ごとの方針（`allowed_targets` 相当）は、この判定では扱いません。種類ごとの判断だけを扱います。
- ファイルの読み取りと書き込みの区別（Issue #24 の候補「filesystem read/write」）。manifest に書き込みの宣言が無いため（`sandbox_policy.hpp` の規則: filesystem の対象は読み取りとして扱う）、本判定は種類 `filesystem` を 1 つで扱います。区別は manifest への書き込み宣言の追加（依存: manifest の仕様変更）の後に行います。仕様不足（#24）。

## 決定事項

- 判定語は既存の Security Profile（`allow`・`ask`・`deny`）を再利用し、`ask` を `restricted` に写します。語を増やすと方針の保存形式を変える必要があるため、写像で済ませます。
- `unverified` は `allow` だけを制限付きに下げます。`deny` を緩めることはありません。
- `blocked` は要求の有無に関わらず拒否します。
- 方針に種類の判断が無い場合は `deny` とします（安全側の既定）。
- 判定結果の JSON は、画面を含む利用側が固定の順序で読めるように、キーの順序を固定します。
- 既定の方針は全拒否とします（`CheckPolicy` の既定値は空の profile と上限 0 と空の実行環境一覧）。退けた案は「既定を standard にする」です。利用者が方針を選ぶ前に、ゲームや AI Package の権限を許してしまうため退けました。
- 資源の上限 0 は「利用を許さない」を表します。退けた案は「0 を無制限として扱う」です。0 を未設定の印にすると、設定漏れのとき全資源が許可されるため退けました。
- 信頼状態 `unverified` は、`allow` だけを `restricted` に下げ、`deny` は変えません。退けた案は「unverified を deny にする」です。確認を求める経路を残すため退けました。
- 理由コードは `CheckReasonCode` の末尾に追加のみ行います。退けた案は「理由を文字列で自由に書く」です。機械可読の固定名を保つため退けました。
- 判定の強さは deny > restricted > allow の順で、パッケージ全体の判定は最も強いものにします。退けた案は「件数の多い判定を採る」です。1件の拒否を多数の許可で打ち消せないようにするため退けました。
- filesystem は読み取りと書き込みを分けず 1 種類とします。退けた案は「manifest に書き込みの種類を足す」です。manifest の仕様を本判定の作業で変えると、manifest 検査とサンドボックス方針に波及するため退けました。
- 上限値の既定値（CPU・メモリ・GPU メモリ）は本判定で決めず、利用者の方針で与えます。退けた案は「環境の実測値を既定にする」です。実測は判定の純粋性（入力のみで決まる性質）を崩すため、本判定の対象外としました（依存: 実行環境の測定。仕様不足（#24））。
