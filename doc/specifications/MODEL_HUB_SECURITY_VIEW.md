# Model Hub の拒否理由と要求権限の表示 API

- 目的: AI Package の起動やインストールが拒否された理由と、パッケージが要求する権限・計算資源を、人向けと機械向けの両方で返す純粋な API を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。信頼状態つきの判定と確認つきの権限（restricted）は実装済み。Model Hub 画面への組み込みは未実装（依存: #81。パッケージ詳細へ信頼状態を渡す経路）
- 最終確認日: 2026-12-28

> **この文書は日本語正本（canonical document）です。** 判定の仕様については、この日本語版を正として扱います。

## 要約

この API は、AI Package の権限・資源の宣言（manifest）、整合性検査の結果、利用者の許可方針（profile）を受け取り、次の 3 つを返します。

- 判定: 許可、または拒否理由の一覧（機械可読のコードと日本語の説明つき）
- 表示用の権限要求一覧（種類、対象、理由、許可の有無）
- 必要な計算資源の合計

入力だけで結果が決まり、ファイルの読み書き、時刻、乱数、外部状態には依存しません。同じ入力には常に同じ結果を返します。

## 目的と範囲

Model Hub は、パッケージを起動またはインストールできないとき、「何を要求し、何が拒否されたか」を利用者に示す必要があります。この API は、その判定と説明を 1 箇所にまとめます。

範囲に含むもの:

- 整合性検査の Error を拒否理由にする判定
- manifest の検査問題を拒否理由にする判定
- 権限の種類と対象の許可判定
- 計算資源の上限と実行環境の許可判定
- 表示用の一覧の作成と、日本語テキストへの整形

範囲に含まないもの:

- 権限の実行時の強制、サンドボックス、承認 UI
- 利用者の許可方針の保存と読み込み
- 許可方針の緩和前後の差分（diff）の計算
- 資源の実測と割り当て

## 入力

| 入力       | 型                             | 出典                                                              |
| -------- | ----------------------------- | --------------------------------------------------------------- |
| 権限と資源の宣言 | `ai_pkg::ManifestPermissions` | `ai_package/include/kadoka/ai_package/manifest_permissions.hpp` |
| 整合性検査の結果 | `ai_pkg::IntegrityReport`     | `ai_package/include/kadoka/ai_package/integrity_checker.hpp`    |
| 利用者の許可方針 | `UserSecurityProfile`         | この API が定義する                                                    |
| 配布元の信頼状態 | `TrustLevel`（任意）           | `tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp`。信頼状態つきの版だけが使う |
| 名前つき方針     | `SecurityProfile`（任意）       | `model_hub_security_profile.hpp`。`apply_security_policy` で `UserSecurityProfile` へ写す |

`UserSecurityProfile` は次の項目を持ちます。

- `allowed_kinds`: 許可する権限の種類
- `allowed_targets`: 種類ごとに許可する対象（種類と対象の組）
- `limits`: CPU コア数、メモリ（MiB）、GPU メモリ（MiB）の上限
- `allowed_runtimes`: 許可する実行環境名
- `confirm_kinds`: 利用のたびに利用者の確認が必要な権限の種類（判定は `restricted`）。対象の判定は `allowed_targets` で行います。

既定値は何も許可しない設定です。権限は一覧にある種類と対象だけ、資源は要求量が上限以下の場合に許可されます（上限 0 に対する要求量 0 は許可）。

## 出力

### 判定（SecurityDecision）

- `allowed`: 拒否理由が 1 件も無ければ true です。
- `denials`: 拒否理由の一覧です。判定の順序（後述）で並びます。

### 総合判定（CheckVerdict）

- `allow`: 拒否理由が無く、確認つきの権限も無い。
- `restricted`: 拒否理由が無く、`confirm_kinds` の権限を1件以上含むか、配布元の信頼状態が `unverified` である。利用のたびに利用者の確認が必要です。
- `deny`: 拒否理由が1件以上ある。

権限ごとの判定（`permissions[].verdict`）も同じ語を使います。拒否なら `deny`、確認つきの種類または `unverified` の配布元なら `restricted`、それ以外は `allow` です。

### 機械可読の結果

`serialize_security_view` は、総合判定・可否・信頼状態（`trust_level`。信頼状態なしの版では `null`）・拒否理由・権限・資源・必要資源・警告を、固定の順序の JSON 文字列にします。文字列は引用符・反斜線・制御文字だけを escape します。判定名は `check_verdict_name` で `allow` / `restricted` / `deny` の固定名にします。

拒否理由（Denial）は次の 4 項目を持ちます。

- `code`: 機械可読の拒否理由コード
- `subject`: 拒否の対象を表す安定した文字列（例: `network:evil.example.net`、`cpu_cores`、指摘のパス）
- `message`: 人が読むための日本語の説明
- `hint`: 利用者が取れる対応の案内

### 表示用の一覧

- `permissions`: 権限要求の一覧です。種類の列挙順に並べ、同じ種類では対象の昇順にします。各要素は種類、日本語名、対象、理由、許可の有無を持ちます。
- `resources`: 資源要求の一覧です。種類の列挙順（CPU、メモリ、GPU メモリ、実行環境）に並べます。

### 必要資源（ResourceRequirements）

CPU コア数、メモリ（MiB）、GPU メモリ（MiB）の合計と、実行環境名を返します。

### 警告

Warning 重大度の整合性指摘は、拒否せず `warnings` に写します。

## 拒否理由コード

| コード（`denial_code_name`）         | 発生条件                                  | 対象（subject） |
| ------------------------------- | ------------------------------------- | ----------- |
| `integrity_error`               | 整合性検査の Error 指摘がある                    | 指摘のパス       |
| `manifest_invalid`              | manifest の検査問題がある（空の理由、重複、不正な値など）     | 問題のパス       |
| `permission_kind_not_allowed`   | 権限の種類が `allowed_kinds` に無い            | 権限の種類の英字名   |
| `permission_target_not_allowed` | 種類は許可されているが、対象が `allowed_targets` に無い | `種類:対象`     |
| `resource_over_limit`           | CPU、メモリ、GPU メモリの要求が上限を超える             | 資源の種類の英字名   |
| `runtime_not_allowed`           | 実行環境名が `allowed_runtimes` に無い         | 実行環境名       |
| `trust_blocked`                 | 配布元の信頼状態が `blocked`（信頼状態つきの版のみ）  | `trust_level` |

`trust_blocked` は、信頼状態つきの版で `blocked` を渡したときだけ作られます。`official`・`verified`・`unverified` では拒否に使いません。`unverified` は拒否理由を作らず、総合判定と許可する権限を `restricted` にします。

## 判定の手順

判定は次の順に行い、拒否理由は検出した順に並びます。

0. 信頼状態つきの版で信頼状態が `blocked` なら、`trust_blocked` を最初の拒否理由にします。
1. 整合性検査の Error 指摘を、入力順に `integrity_error` にします。Warning 指摘は警告に写します。
2. manifest の検査（`validate_manifest_permissions`）の問題を、見つかった順に `manifest_invalid` にします。manifest が不正でも、表示用の一覧は作ります。
3. 権限要求を種類と対象の順に並べ、種類が許可されているかを判定します。種類が許可されていなければ `permission_kind_not_allowed` のみを作り、対象は判定しません。種類が許可されていれば、対象が一覧にあるかを判定します。
4. 資源要求を種類の順に並べ、数量は上限以下か、実行環境名は許可されているかを判定します。同じ種類の要求量の合計が桁あふれする場合、あふれた要求は `resource_over_limit` で拒否し、合計へは加えません。
5. 拒否理由が 1 件も無ければ `allowed` を true にします。
6. 総合判定を決めます（`CheckVerdict` の定義を参照）。

## 名前つき方針の写し方

`apply_security_policy` は、名前つき方針（strict / standard / permissive / 利用者作成のプロファイル）の6種の判断を、`UserSecurityProfile` の一覧へ写します。

- 判断が `allow` の種類は `allowed_kinds` に入ります。
- 判断が `ask` の種類は `confirm_kinds` に入ります。
- 判断が `deny` の種類は、どちらにも入りません。
- 対象・上限・実行環境は、利用者が渡した許可一覧（grants）の値をそのまま使います。方針は種類だけを決めます。

## 表示順と決定性

- 権限の並び順は、種類の列挙順（network、filesystem、child_process、native_library、environment、gpu）と、対象の昇順です。
- 資源の並び順は、種類の列挙順（cpu_cores、ram_mb、vram_mb、runtime）です。
- 並べ替えは安定ソートです。
- 同じ入力は、同じ判定、同じ一覧、同じ整形テキストになります。

## 整形

`format_security_view` は、判定、拒否理由（コード付き）、権限要求（理由と許可の有無つき）、資源要求、警告を、日本語の複数行テキストにします。画面表示やログに使えます。

## エラーと副作用

- 副作用はありません。入力は変更せず、ファイルや外部状態を読み書きしません。
- 例外は `std::bad_alloc` のみです。文字列や一覧の確保に失敗した場合に限ります。
- 不正な入力は例外にせず、拒否理由として返します。

## 実装の配置

- ヘッダー: `tools/model_registry/include/kadoka/model_registry/security_view.hpp`
- 実装: `tools/model_registry/src/security_view.cpp`
- テスト: `tests/model_hub_security_view_test.cpp`

依存関係は次のとおりです。

- この API は `kadoka_shogi_ai_package` の検査関数と型を使います。
- テストは、`kadoka_shogi_ai_package` の整合性検査器を実際に動かし、ハッシュ不一致の拒否までを検査します。

## テスト

テストは次の観点を検査します。

- 不足している権限を1件ずつすべて列挙すること
- 組み込みプロファイルを利用者が上書きした内容が判定に使われ、初期化で元の判断に戻ること

- 許可されるケース、空の権限・資源、整合性 Error による拒否、Warning による非拒否
- 信頼状態 blocked の拒否（最初の拒否理由になること）と、他の信頼状態では拒否しないこと、`unverified` が確認つきになり拒否は緩めないこと
- 確認つきの権限の restricted 判定、確認つきの種類でも対象を判定すること
- strict / standard / permissive / 利用者作成のプロファイルの写し方
- JSON 結果の判定・拒否理由・文字列の escape
- 各拒否理由（manifest 不備、種類の不許可、対象の不許可、上限超過、実行環境の不許可）
- 表示順（権限と資源）、拒否理由コードの固定名、整形テキスト
- 決定性、および実際の整合性検査器の結果を入力にした拒否

## 未決定事項

- 許可方針の緩和前後の差分（diff）は、この API の範囲外です。必要になったときに別の API として追加します。
- 利用者向けの画面文言は、この日本語の説明を初期値として、UI 側で調整します。
