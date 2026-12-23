# Security Checker（AI Package の要求権限と方針の照合）

- 目的: AI Package が manifest で宣言する要求権限・計算資源と、利用者の Security Policy（strict / standard / permissive / 利用者作成のプロファイル）を照合する Security Checker の入口を示します。
- 状態: 一部実装済み。方針の写し、権限の判定（allow / restricted / deny）、信頼状態 blocked の拒否、機械可読の結果は実装済みです。Model Hub 画面への組み込みは未実装（依存: Model Hub の画面と、パッケージ記録への信頼状態の入力）です。
- 最終確認日: 2026-12-23

> **この文書は日本語正本（canonical document）です。** 判定の仕様は、各設計書の日本語版を正として扱います。

## 要約

Security Checker は、AI Package を起動またはインストールする前に、次の4つを照合します。

1. manifest が宣言する権限（network / filesystem / child_process / native_library / environment / gpu）と対象
2. manifest が宣言する計算資源（CPU・メモリ・GPU メモリ・実行環境）
3. 利用者の方針。名前つきの方針（strict / standard / permissive / 利用者作成）の6種の判断（allow / deny / ask）を、許可一覧へ写したもの
4. 配布元の信頼状態（official / verified / unverified / blocked）と、整合性検査の結果

結果は次のいずれかです。

- `allow`: 拒否理由が無く、利用者の確認も要らない
- `restricted`: 拒否理由が無く、利用のたびに利用者の確認が要る（方針の `ask`）
- `deny`: 拒否理由が1件以上ある

`ask` は `restricted` として扱います。確認の画面や承認操作は、この判定の範囲外です。

## 構成

| 文書 | 内容 |
| --- | --- |
| [Model Hub Security Profile](../specifications/MODEL_HUB_SECURITY_PROFILE.md) | 名前つき方針（strict / standard / permissive / 利用者作成）と保存形式 |
| [Model Hub の拒否理由と要求権限の表示 API](../specifications/MODEL_HUB_SECURITY_VIEW.md) | 判定、拒否理由コード、名前つき方針の写し方、機械可読の結果 |
| [AI Package manifest の権限・資源の宣言](../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md) | manifest の権限・資源の書式と検査 |
| [Model Hub の信頼状態ストア](../specifications/MODEL_HUB_TRUST_STORE.md) | 版ごとの信頼状態（blocked の扱いを含む） |

## 実装の場所

- 方針: `tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp`（`SecurityProfile`、`SecurityProfileStore`）
- 判定: `tools/model_registry/include/kadoka/model_registry/security_view.hpp`（`build_security_view`、`apply_security_policy`、`serialize_security_view`）
- テスト: `tests/model_hub_security_profile_test.cpp`、`tests/model_hub_security_view_test.cpp`、`tests/ai_package_manifest_permissions_test.cpp`

## 未実装（依存: 先行する記録と画面の作業）

- パッケージ記録へ信頼状態を渡す経路: 未実装（依存: パッケージ詳細の記録側）。現在の `build_package_detail` は信頼状態なしの判定を使い、blocked による拒否は行いません。
- Model Hub の画面での表示と、`restricted` の確認操作: 未実装（依存: Model Hub UI）
- package download、hash・signature 検証、OS サンドボックス: 非対象です。

## 決定事項

- `ask` は `restricted` に写します。`ask` を `allow` とみなさず、利用のたびに確認する前提を保ちます。
- 信頼状態は `blocked` のみを拒否に使います。`official`・`verified`・`unverified` による追加の制限は、利用者の方針が決めるまで行いません。
- 方針は権限の種類だけを決めます。対象と上限は、利用者が別に登録した許可一覧で判定します。
