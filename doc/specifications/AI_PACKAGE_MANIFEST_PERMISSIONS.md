# AI Package manifest の権限・資源 schema v1

- 目的: AI Package が要求する権限（network、filesystem、child process、native library、environment、GPU）と計算資源（CPU、RAM、VRAM、runtime）を manifest に宣言する形式を定めます。
- 状態: 現行（v1）
- 最終確認日: 2026-12-05

> **この文書は日本語正本（canonical document）です。** manifest の権限・資源 schema については、この日本語版を正として扱います。

## 要約

AI Package は、動作に必要な権限と計算資源を manifest に宣言します。各宣言には理由（reason）を必ず付けます。宣言は `kadoka.ai_package_manifest_permissions` の version 1 として、固定の順序の JSON に直列化します。読み込み時は、未対応の schema・version、未知の権限・資源の種類、理由の欠落、範囲外の数量を拒否し、問題の場所と種類を一覧で返します。

## 目的と範囲

この schema は、利用者や配布基盤が「このパッケージが何を要求するか」を実行前に確認できるようにするための宣言です。権限の付与や強制は、この schema の範囲外です。実行時の強制は、各実行環境の仕組みに任せます。

範囲に含むもの:

- 要求する権限の一覧（種類・対象・理由）
- 要求する計算資源の一覧（種類・数量または実行環境名・理由）
- JSON への直列化、JSON からの復元、構造化された検査

範囲に含まないもの:

- 権限の実行時の強制、サンドボックス、承認 UI
- 資源の実測、割り当て、スケジューリング
- manifest 全体（モデル・チェックポイント等）の schema

## JSON 形式

```json
{
  "schema": "kadoka.ai_package_manifest_permissions",
  "version": 1,
  "permissions": [
    { "kind": "network", "target": "api.example.com", "reason": "モデル配布元から重みを取得するため" },
    { "kind": "gpu", "target": "", "reason": "探索の行列演算を高速化するため" }
  ],
  "resources": [
    { "kind": "cpu_cores", "amount": 4, "reason": "並列探索に使うため" },
    { "kind": "vram_mb", "amount": 6144, "reason": "評価ネットワークを載せるため" },
    { "kind": "runtime", "runtime": "onnxruntime-1.18", "reason": "推論の実行環境のため" }
  ]
}
```

直列化された出力は、キーの順序が固定です。`schema` → `version` → `permissions` → `resources` の順になります。

### 権限（permissions）

| kind             | target の意味 | target          | target の形式                                                   |
| ---------------- | ---------- | --------------- | ------------------------------------------------------------ |
| `network`        | 接続先のホスト名   | 必須              | ホスト名の文法に従う（後述）                                               |
| `filesystem`     | 対象のパス      | 必須              | 絶対パスで、`..` と `.` の要素を含まず、空の要素（`//`、末尾の `/`）を含まず、`/` そのものではない |
| `child_process`  | 起動するプログラム名 | 必須              | パス区切り（`/` `\`）と `=` を含まない名前。`.` と `..` は不可                   |
| `native_library` | 読み込むライブラリ名 | 必須              | `child_process` と同じ名前の規則                                     |
| `environment`    | 参照する環境変数名  | 必須              | 英字かアンダースコアで始まり、英数字とアンダースコアのみ                                 |
| `gpu`            | 対象デバイス     | 空可（空は既定デバイスを指す） | 空でなければ英数字と `.` `_` `:` `-` のみ                                |

`network` の対象は、次の文法に従うホスト名だけを受け付けます。

- 全体は 253 バイト以下です。
- ドットで区切ったラベルは、1 から 63 バイトで、英数字とハイフンのみです。
- ラベルの先頭と末尾はハイフンにできません。空のラベル（連続するドット、先頭や末尾のドット）は拒否します。
- 数字だけのラベルは許可します。これにより IPv4 のリテラル（例: `169.254.169.254`）も文法上は通ります。接続先の制限は利用者の許可一覧で行うため、この文法では IP アドレスを特別に拒否しません。
- ホスト名の重複は、大文字小文字を区別せずに判定します（`API.example.com` と `api.example.com` は重複）。
- ワイルドカード（`*`）、CIDR（`/`）、ポート（`:`）、IPv6 は拒否します。

各要素は `kind`、`target`、`reason` を持ちます。`reason` は必須で、空白だけの値は認めません。

### 資源（resources）

| kind        | 項目               | 範囲                                |
| ----------- | ---------------- | --------------------------------- |
| `cpu_cores` | `amount`（コア数）    | 1 以上 4096 以下                      |
| `ram_mb`    | `amount`（MB）     | 1 以上 16777216 以下                  |
| `vram_mb`   | `amount`（MB）     | 1 以上 16777216 以下                  |
| `runtime`   | `runtime`（実行環境名） | 英小文字・数字・`.` `_` `-` のみ、1 から 64 文字 |

`runtime` の資源は `amount` を持たず、`runtime` 以外の資源は `runtime` を持ちません。どの資源も `reason` は必須です。

### 共通の制約

- 文字列は UTF-8 で、制御文字（0x00 から 0x1F、0x7F）を含めません。上限は 512 バイトです。
- 同じ種類と対象の権限は 1 件だけにします。同じ種類の資源も 1 件だけにします。
- 空の一覧は有効で、「何も要求しない」ことを表します。

## 版と互換性

- `schema` は `kadoka.ai_package_manifest_permissions` で固定です。
- `version` は整数の `1` のみを受け付けます。`2` 以上や、整数でない値は拒否します。
- 未知の項目は、トップレベル・権限・資源のどこでも拒否します。権限の宣言を黙って無視すると、利用者の確認を迂回するおそれがあるためです。

## エラー

検査で見つかった問題は、`ManifestIssue` として返します。`ManifestIssue` は、問題の種類（code）、JSON 上の場所（path、例: `$.permissions[0].reason`）、説明（message）を持ちます。

| code                     | 意味                                    |
| ------------------------ | ------------------------------------- |
| `invalid_json`           | JSON の構文が不正、またはキーが重複している              |
| `unsupported_schema`     | schema 名が違う                           |
| `unsupported_version`    | version が 1 でない                       |
| `unknown_field`          | 未知の項目がある                              |
| `unknown_permission`     | 未知の権限の種類                              |
| `unknown_resource`       | 未知の資源の種類                              |
| `missing_field`          | 必須の項目がない                              |
| `invalid_type`           | 値の型が違う                                |
| `missing_reason`         | 理由がない、または空白だけ                         |
| `invalid_target`         | 権限の対象が空（gpu 以外）、または上の target の形式に合わない |
| `invalid_text`           | UTF-8 でない、制御文字がある、上限を超える              |
| `invalid_resource_value` | 数量が範囲外、負数・小数、runtime 名が不正             |
| `duplicate_entry`        | 権限または資源が重複している                        |

`deserialize_manifest_permissions` は、schema と version を確認した時点で未対応なら即座に拒否します。それ以外の問題は、可能な限り集めて 1 回の例外で返します。`serialize_manifest_permissions` は、検査で問題が見つかった manifest を直列化しません。

## 既定値と退けた案

- 既定値（実装の定数）: 文字列の上限 512 バイト、runtime 名の上限 64 バイト、ホスト名の上限 253 バイト、ラベルの上限 63 バイト、CPU コア数の上限 4096、メモリ（RAM・VRAM）の上限 16777216 MB（16 TiB）、JSON のネスト深さの上限 32 です。CPU・メモリ・ネスト深さの上限は実測に基づかない値のため、見直しは #61 で扱います。
- 既定値の根拠: ホスト名とラベルの上限は DNS の規則に合わせました。それ以外の数値は、実測に基づかない固定の上限です（#61）。数量の上限は、誤入力（桁違い）を見つけるための安全側の値として置いています。実際の資源量との照合は行いません。
- 退けた案 1: 資源の数量を実測して照合する案。実測には学習基盤と対局評価が必要で、この schema の範囲外（資源の実測は含まない）のため退けました。実測による照合は未実装です（依存先: 学習基盤と対局評価。対応する open Issue は未確認のため、番号は未記載です）。
- 退けた案 2: 未知の項目を無視する案。権限の宣言を黙って無視すると利用者の確認を迂回するおそれがあるため退けました（「版と互換性」を参照）。
- 退けた案 3: 権限の対象を自由文字列にする案。種類ごとに対象の形式を検査しないと、強制や確認の対象が曖昧になるため退けました。

## 実装

- 公開ヘッダー: `ai_package/include/kadoka/ai_package/manifest_permissions.hpp`
- 実装: `ai_package/src/manifest_permissions.cpp`
- テスト: `tests/ai_package_manifest_permissions_test.cpp`

JSON の読み書きは、この実装の中に閉じています。既存の JSON 処理は無名名前空間の中にあり、再利用できる公開 API がないためです。外部ライブラリは追加していません。

## テスト観点

- 全種類を含む manifest が、直列化と復元で同じ値に戻ること
- 復元後の再直列化が同じ文字列になること
- 空の一覧が有効であること
- 未知の権限、理由の欠落、資源の範囲外、未対応の version と schema、重複、未知の項目、不正な JSON が、それぞれ対応する code で拒否されること
- gpu の権限は1件だけ指定できること（対象が違っても2件目は `duplicate_entry` で拒否し、黙って上書きしない）
- 種類ごとの対象の形式（絶対パスと `..`、`/` そのもの、ホスト名のワイルドカードと CIDR、ラベル長、名前の区切り、環境変数名）が、`invalid_target` で拒否されること
- 特殊文字と `\u` エスケープが失われないこと、生の改行が拒否されること

## 仕様不足（#61）

- 依存: 資源の実測による照合（学習基盤と対局評価）。この schema の範囲外で、未実装です。対応する open Issue は未確認です。
- 依存: Security Checker が manifest を読んで判定する仕様（#24）。この schema は読み取り側の判定を定めません。
- 範囲外: model manifest（モデル・チェックポイント等）の schema は #10 で扱います。この文書では定めません。
- 完了条件の確認: schema、validation、round-trip tests は、本文書、実装（manifest_permissions.cpp）、テスト（ai_package_manifest_permissions_test.cpp）で対応しています。テストは g++ -std=c++20 で単体ビルドし、終了コード 0 で通過することを確認しました。
