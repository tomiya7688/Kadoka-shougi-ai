# Model Hub 安全設計の用語と責務境界

- 目的: Model Hub、AI Package、Runner、Security Profile、信頼状態、権限の用語を1か所にそろえ、各層の責務境界を確認できるようにします。
- 状態: 現行（用語と境界の定義。実装の仕様は各親ページが正本です）
- 最終確認日: 2026-12-25

> **この文書は日本語正本（canonical document）です。** 用語と責務境界は、この日本語版を正として扱います。英語の表記は、identifier・schema field・permission 名として使う場合にのみ残します。

## 要約

Model Hub は、利用者がインストール前に AI Package の要求権限と計算資源を確認し、Security Profile で許可を決め、版ごとの信頼状態を記録する役割を持ちます。AI Package は、実行前に権限から隔離方針を作り、Runner が別プロセスで起動・監視します。ゲーム本体は AI Package をロードせず、Player API を通して見える情報だけを受け渡します。

## 責務境界

| 層                                    | 担当する責務                                              | 担当しないこと                                |
| ------------------------------------ | --------------------------------------------------- | -------------------------------------- |
| Core（engine/）                        | 合法手、局面、対局結果の規則                                      | AI Package、Model Hub、Runner への依存          |
| Runtime（runtime/）                    | 対局の進行、Player 契約（観測と行動）、backend 境界                    | AI Package の内部状態、Model Hub の判定           |
| AI Package（ai_package/）              | manifest の読込、観測から AI 内部状態への変換                        | Runtime / Core から AI Package への逆依存、Core 状態の直接更新 |
| Model Hub                            | 詳細表示、拒否理由の表示、Security Profile の選択、信頼状態の記録、登録              | 推論の実行、子プロセスの起動                         |
| Runner（AI Package サンドボックス実行 runner） | 隔離方針による事前判定、別プロセスの起動・監視、終了・timeout・キャンセルの報告         | 権限の決定（決定は Security Profile と隔離方針が行う）     |
| Sandbox backend                      | 隔離方針の実行環境への適用（OS 別実装は差し替え可能）                       | 対局規則と Model Hub の判断                    |

- ゲーム本体は AI Package をロードしません。AI Package は、ゲーム本体とは別プロセスの Runner を通してのみ実行します。
- 公開境界では、プレイヤーが見える、または知りうる情報だけを渡します。合法手の一覧、千日手の履歴、対局の内部 ID などの非公開情報は、Player API に含めません。
- 依存方向の一覧は [RUNTIME_CORE_ADAPTER_BOUNDARY](../architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md) を正とし、Player API の観測は [ENGINE_RUNTIME](ENGINE_RUNTIME.md) を正とします。

## 用語

| 用語                       | 意味                                                                  | 参照する親ページ                                                        |
| ------------------------ | ------------------------------------------------------------------- | --------------------------------------------------------------- |
| AI Package               | AI の実装、モデル、manifest をまとめた配布単位                                       | [権限と資源](AI_PACKAGE_MANIFEST_PERMISSIONS.md)                     |
| manifest                 | AI Package が要求する権限と計算資源を宣言したファイル                                     | [権限と資源](AI_PACKAGE_MANIFEST_PERMISSIONS.md)                     |
| 権限（permission）           | network、filesystem、child_process、native_library、environment、gpu の6種     | [権限と資源](AI_PACKAGE_MANIFEST_PERMISSIONS.md)                     |
| Security Profile         | 6種の権限それぞれに allow・deny・ask を割り当てた、名前つきの設定                            | [Security Profile](MODEL_HUB_SECURITY_PROFILE.md)               |
| 組み込みプロファイル               | strict、standard、permissive の3種。利用者は任意の名前のプロファイルも作れます                  | [Security Profile](MODEL_HUB_SECURITY_PROFILE.md)               |
| 信頼状態（trust state）        | 版ごとの状態。official、verified、unverified、blocked のいずれか                    | [信頼状態ストア](MODEL_HUB_TRUST_STORE.md)                             |
| 版との束縛                    | 信頼状態は「パッケージID」と「版」の組に結び付き、配布物の SHA-256 も保持する                      | [信頼状態ストア](MODEL_HUB_TRUST_STORE.md)                             |
| 拒否理由・要求権限の表示             | 起動やインストールが拒否された理由と、要求権限・計算資源を人向けと機械向けに示す表示                          | [拒否理由と表示 API](MODEL_HUB_SECURITY_VIEW.md)                        |
| 隔離方針（SandboxPolicy）      | manifest の権限から作る既定拒否の方針                                            | [サンドボックス backend](AI_PACKAGE_SANDBOX_BACKEND.md)                 |
| Runner                   | 隔離方針で判定した後に、子プロセスを起動・監視して結果を報告する仕組み                                 | [サンドボックス実行 runner](AI_PACKAGE_SANDBOXED_RUNNER.md)                |
| 停止方針                     | 推論ループを止める条件（時間・推論回数・確信度）                                            | [推論停止方針](AI_PACKAGE_INFERENCE_STOP_POLICY.md)                    |

## 用語の表記ルール

- 権限名（`network`、`filesystem`、`child_process`、`native_library`、`environment`、`gpu`）、信頼状態名（`official`、`verified`、`unverified`、`blocked`）、プロファイル名（`strict`、`standard`、`permissive`）は、JSON の値として英語のまま残します。
- 文章では「権限」「信頼状態」「Security Profile」を使い、同じものを別の語で言い換えません。
- 「ask」は「利用者へ確認する」という判定を表す識別子として英語のまま残し、説明は日本語で書きます。

## 英語版と未移行の部分

- Model Hub と AI Package の対象文書は、いずれも日本語が正本です。英語版は作成していないため、英語の補助翻訳は存在しません。
- 次の部分は本書の対象外、または未実装です。
  - OS 固有の隔離 backend（Linux の seccomp、Windows の job object など）は未実装です。依存先は、各親ページの「状態」と「非対象」の節です。
  - Windows の process launcher は未実装で、起動は失敗として報告されます（[サンドボックス実行 runner](AI_PACKAGE_SANDBOXED_RUNNER.md)）。
  - 配布（download）、署名検証、Security 実装そのものは、本書の範囲外です。

## 仕様不足（#94）

次の項目は、依存先が未実装のため、本書では仕様を確定していません。推測で数値や方式を入れていません。

- OS 固有の隔離 backend（seccomp、job object、namespace、cgroup など）の具体的な方式と強制できる項目の範囲。依存先の実装 Issue 番号が、関連する親ページに記載されていません。Issue 番号が確定するまで、本書は責務の境界だけを定めます。
- Windows の process launcher。未実装のため、起動は失敗として報告されます。親ページでは起動の責務を #63 の範囲としていますが、Windows 版の実装計画は記載されていません。
- 配布（download）、署名検証、Security 実装そのもの。本書の対象外です（#94 の非対象）。

## 関連

- [設計書の目次](../README.md)
- [全体設計（ARCHITECTURE）](../architecture/ARCHITECTURE.md)
- [Model Registry v1](../model_hub/MODEL_REGISTRY_V1.md)
- [文書言語方針](../architecture/DOCUMENTATION_POLICY.md)
