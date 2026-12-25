# AI Package サンドボックス backend 共通インターフェース

- 目的: AI Package の権限要求（manifest）から隔離ポリシーを作り、OS別のサンドボックス実装を同じ境界で差し替えられるようにします。
- 状態: 一部実装（共通インターフェースと null backend を実装済み。OS固有の backend は未実装）
- 最終確認日: 2026-12-25

> **この文書は日本語正本（canonical document）です。** サンドボックス backend の仕様については、この日本語版を正として扱います。

## 要約

AI Package は、manifest で要求した権限（network、filesystem、child process、native library、environment、GPU）と計算資源（CPU、RAM、VRAM、runtime）を、実行前に隔離ポリシー（`SandboxPolicy`）へ変換します。OS別の backend は `SandboxBackend` を実装し、自分が強制できる項目を能力報告（`SandboxCapabilityReport`）で示します。`prepare` は、ポリシーが要求する拒否・上限を backend が強制できるかを判定し、強制できない項目があれば拒否します。拒否の項目を強制しない `NullSandboxBackend` は、明示の許可（フラグ）が無い限り、隔離が必要な要求で起動を拒否します。

この版では共通インターフェース、ポリシー変換、null backend までを実装します。Linux の seccomp、Windows の job object などの実 backend は実装しません。これらは将来、同じ `SandboxBackend` の派生クラスとして追加します。

## 目的と範囲

目的は、AI Package の実行を隔離する方式を、OS に依存しない形で定めることです。OS 固有の仕組みは backend に閉じ込め、ポリシーの作り方と判定の仕方は共通にします。

範囲に含むもの:

- manifest 権限からの `SandboxPolicy` の作成（`PolicyBuilder`）
- 強制が必要な項目の一覧化（`required_enforcement`）
- backend の共通インターフェース（`SandboxBackend`）と能力報告（`SandboxCapabilityReport`）
- 起動前の判定（`prepare`）と、未対応項目の報告（`SandboxPrepareResult`）
- 隔離しない null backend（`NullSandboxBackend`）
- 起動設定（`SandboxLaunchConfig`）の形式検査（`validate_launch_config`）。詳細は [起動設定の検査](../ai/SANDBOX_LAUNCH_CONFIG_V1.md)

範囲に含まないもの:

- OS 固有の隔離（seccomp、job object、namespace、cgroup など）
- プロセスの生成と通信。起動は今後の runner（#63 の範囲）の責務です
- 許可一覧の中身（ホスト名、読み取りパス、プログラム名）の強制。これは実 backend の責務です
- manifest の schema そのもの。権限と資源の形式は `AI_PACKAGE_MANIFEST_PERMISSIONS.md` を正本とします

## 全体の流れ

```mermaid
flowchart LR
    M[manifest 権限・資源] --> PB[PolicyBuilder]
    PB --> P[SandboxPolicy]
    P --> RE[required_enforcement]
    RE --> PR[SandboxBackend::prepare]
    CR[SandboxCapabilityReport] --> PR
    PR --> R{判定}
    R -->|accepted| RUN[起動（今後の runner）]
    R -->|accepted_unisolated| RUN
    R -->|refused| NG[起動しない]
```

図の意味: 矢印はデータの流れです。`PolicyBuilder` が manifest から方針を作り、`prepare` が backend の能力報告と方針を比べて判定します。

## 権限から方針への対応

`PolicyBuilder::build` は、既定で全て拒否したポリシーへ、manifest が要求した項目だけを反映します。

| manifest の権限   | ポリシーの反映先                                          | 既定（要求なし）         |
| -------------- | ------------------------------------------------- | ---------------- |
| network        | `network.allowed`、`network.allowed_hosts` に対象を追加  | 拒否               |
| filesystem     | `filesystem.read_roots` に対象を追加（書き込みは付与しない）        | 読み取り・書き込みとも空（拒否） |
| child_process  | `child_process.allowed`、`allowed_programs` に対象を追加 | 拒否               |
| native_library | `native_library.allowed`、`libraries` に対象を追加       | 拒否               |
| environment    | `environment.allowlist` に変数名を追加                   | 空（渡さない）          |
| gpu            | `gpu.allowed` を真にし、`gpu.device` に対象（空なら既定デバイス）    | 拒否               |

| manifest の資源 | ポリシーの反映先                | 既定（要求なし） |
| ------------ | ----------------------- | -------- |
| cpu_cores    | `limits.cpu_cores`      | 未設定      |
| ram_mb       | `limits.memory_mb`      | 未設定      |
| vram_mb      | `limits.vram_mb`        | 未設定      |
| runtime      | `limits.runtime`（実行環境名） | 空文字列     |

判断: manifest には読み取りと書き込みの区別がありません。そのため filesystem の対象は読み取りとして扱い、書き込みは付与しません。書き込みを許すには、manifest の schema に区別を加える必要があります。これは schema の版を上げる変更として別に扱います。

## 不正な入力の扱い

- 未知の権限・資源の種類は、列挙値として解釈できないため、検査より先に `SandboxPolicyError` で拒否します（fail closed）。問題の種類は `unknown_permission` または `unknown_resource` です。
- それ以外の不備（理由の欠落、重複、範囲外の数量など）は `validate_manifest_permissions` の結果をそのまま `SandboxPolicyError` に入れて拒否します。

## 強制が必要な項目

`required_enforcement` は、ポリシーが「拒否」または「上限」を要求している項目を、固定の順序で返します。

| 項目                                    | 必要になる条件                                     |
| ------------------------------------- | ------------------------------------------- |
| network                               | 許可されていない                                    |
| filesystem_read                       | 読み取りのルートが空                                  |
| filesystem_write                      | 書き込みのルートが空（現状は常に該当）                         |
| child_process                         | 許可されていない                                    |
| native_library                        | 許可されていない                                    |
| environment                           | 許可一覧が空                                      |
| gpu                                   | 許可されていない                                    |
| cpu_limit / memory_limit / vram_limit | 上限が指定されている                                  |
| allowlist_contents                    | 許可一覧（ホスト名・読み取りパス・プログラム名・ライブラリ・環境変数名）が1つでもある |

判断: 許可一覧の中身（ホスト名・パスなど）は、`allowlist_contents` として要求します。一覧が1つでもあるのに backend がその中身を強制できなければ、隔離済みとして受理しません（fail closed）。以前は対象外としていましたが、強制できない backend が一覧を無視して受理する穴だったため改めました。

## backend の共通インターフェース

`SandboxBackend` は次の関数を持つ抽象クラスです。

- `name()`: backend の識別名
- `capabilities()`: `SandboxCapabilityReport` を返す。`backend_name`、`provides_isolation`、`enforceable_features` を持つ
- `allows_unenforced_policy()`: 強制できない項目を未隔離で受理してよいかを返す。既定は拒否（`false`）
- `prepare(policy, launch)`: 起動前の判定。派生クラスでは上書きしない

`prepare` の判定は次の順序です。

1. 起動設定の形式（`validate_launch_config`）に問題があれば `refused`（実行ファイルが空を含む）
2. `required_enforcement` で要求項目を求める
3. `capabilities()` が強制できない項目を `unsupported_features` に集める
4. 未対応が無ければ `accepted`
5. 未対応があり、`allows_unenforced_policy()` が偽なら `refused`
6. 未対応があり、`allows_unenforced_policy()` が真なら `accepted_unisolated`（未対応の一覧を残す）

`accepted_unisolated` は、隔離されていない状態での起動を明示的に許可したことを表します。呼び出し側は、この状態を記録する必要があります。

## null backend

`NullSandboxBackend` は、隔離を一切強制しないことを報告します。

- 能力: `provides_isolation=false`、`enforceable_features` は空
- 既定: 拒否の項目を1つでも持つポリシーは `refused`
- 明示の許可: `NullSandboxBackendOptions::allow_unenforced_policy=true` のときだけ `accepted_unisolated`

開発やテストで、隔離なしに動かすための仕組みです。本番の隔離としては使いません。

## 将来の backend

Linux の seccomp、Windows の job object などは、次の条件を満たす派生クラスとして追加します。

- `capabilities()` で、実際に強制できる項目だけを報告する
- `provides_isolation` は、OS レベルの隔離を実際に行う場合だけ真にする
- 許可一覧（ホスト名、読み取りパス、プログラム名、環境変数名）の強制を、実装できた範囲で報告する
- 起動の処理は `prepare` の後に行い、`refused` の場合は起動しない

### OS 固有 backend が未実装の理由と依存先

Issue #79 の完了条件のうち、共通インターフェース・null backend・能力の検査（テスト）はこの版で実装済みです。OS 固有の backend は、次の依存が揃うまで実装できないため、この版では含めません。

- Linux の seccomp / namespace / cgroup の backend: 実機の Linux 環境で実際に隔離が効くことを確かめる必要があり、CI 上の検証環境が未整備のため。依存先は、Linux 実行環境の用意と、runner（#63）による起動経路の確定です。
- Windows の job object の backend: Windows 実機での検証が必要なため。依存先は、Windows 実行環境の用意と、runner（#63）による起動経路の確定です。
- 許可一覧（`allowlist_contents`）の強制: 実 backend が個別に実装する項目のため、共通の判定では強制を主張しません（能力報告に含めない）。依存先は各 OS backend の実装です。

これらが揃うまで、`NullSandboxBackend` は既定で拒否し、隔離を主張しません（`provides_isolation=false`）。

## 検証

テストは `tests/ai_package_sandbox_backend_test.cpp` にあります。次を確かめます。

- manifest の各権限と資源が、ポリシーの対応する項目に反映される
- 未知の権限・資源の種類が、`unknown_permission` / `unknown_resource` で拒否される
- `required_enforcement` が、拒否と上限の項目を固定の順序で返す
- null backend は既定で拒否し、明示の許可があるときだけ未隔離で受理する
- 能力報告に基づき、強制できる項目だけが未対応から外れる
- 起動設定の形式の問題（空の実行ファイル、NUL文字、環境変数名の空・`=`・重複）が、場所つきで報告され、形式不正は許可があっても拒否される

## 判断記録

- filesystem を読み取りのみに割り当てた（manifest に書き込みの区別が無いため）。
- 未知の種類は、検査より先に拒否した（列挙値として扱えないため）。
- null backend は既定で拒否にした（隔離なしでの起動を、明示の許可に限るため）。
- `prepare` は起動しないにした（起動の責務は runner に分けるため）。
- 起動設定の形式が不正なら、許可があっても拒否にした（隔離の有無と無関係に不正な値で起動しないため）。既定値の理由と退けた案は [起動設定の検査 v1](../ai/SANDBOX_LAUNCH_CONFIG_V1.md) を参照。

## 関連文書

- `AI_PACKAGE_MANIFEST_PERMISSIONS.md`: 権限と資源の manifest の形式（正本）
- `AI_PACKAGE_INTEGRITY_CHECKER.md`: AI Package の整合性検査
- [サンドボックス起動設定の検査 v1](../ai/SANDBOX_LAUNCH_CONFIG_V1.md): 起動設定の形式検査と既定値（実装済み）
