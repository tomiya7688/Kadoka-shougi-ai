# セキュリティの設計書の目次

- 目的: AI Package の権限と、利用者の方針・信頼状態の照合に関する設計書の入口を示します。
- 状態: 現行
- 最終確認日: 2026-12-23

## 要約

AI Package が要求する権限（network・filesystem・child_process・native_library・environment・gpu）と計算資源は、利用者の Security Profile と信頼状態に照らして判定します。判定の仕様は Security Checker の設計書にあります。ゲーム本体は AI Package をロードせず、この判定は Model Hub / AI Package Manager 側で行います。

## 設計書

| 文書                                                                            | 内容                               |
| ----------------------------------------------------------------------------- | -------------------------------- |
| [Model Hub Security Checker](../specifications/MODEL_HUB_SECURITY_CHECKER.md) | 要求権限と方針・信頼状態・資源の照合、判定の理由、機械可読な結果 |
| [Model Hub Security Profile](../specifications/MODEL_HUB_SECURITY_PROFILE.md) | 利用者が選ぶ権限プロファイル                   |
| [AI パッケージの manifest 権限](../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md) | manifest が宣言する権限と資源              |
| [Model Hub の信頼状態ストア](../specifications/MODEL_HUB_TRUST_STORE.md)              | 版ごとの信頼状態                         |

## 対象外

OS のサンドボックス、パッケージの取得、ハッシュと署名の検証、Model Hub の UI は、このページの対象外です。
