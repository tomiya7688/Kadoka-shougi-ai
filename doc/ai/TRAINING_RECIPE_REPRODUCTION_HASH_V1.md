# 公式学習レシピの再現用hashの既定値 v1

- 目的: 公式学習レシピ（TRAINING_RECIPE_V1）の `config_hash` を再現するための計算方法と既定値、退けた案を記録します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

`compute_config_hash` は、有効設定JSONをcanonical JSONへ正規化し、そのUTF-8バイト列のSHA-256を `sha256:` 付きで返します。学習の実行や対局の評価には関与しません。値の既定は次のとおりです。

## 既定値

- ハッシュ: SHA-256。既存の `kadoka::dataset::sha256_hex`（dataset_registry）を再利用します。新たな実装は作りません。
- 入力: 正規化後の `effective_config` のUTF-8バイト列。正規化は `canonicalize_effective_config` と同じ規則（コンパクト表記、キーの昇順、文字列エスケープ）です。
- 表記: `sha256:` に続けて小文字の16進64桁です。
- 失敗: JSON構文不正またはobject以外は `std::invalid_argument` を送出します。

## 退けた案

- 検証でconfig_hashと設定の一致を強制する案: 退けました。TRAINING_RECIPE_V1 は、ダイジェストの計算を生成側の責任と定めています。検証で再計算すると、生成側の手順を検証側が二重に持つことになるためです。一致の確認は `compute_config_hash` を呼ぶ利用側が行います。
- 正規化せず、受け取った文字列をそのままハッシュする案: 退けました。空白や鍵順だけが違う同じ設定が別のhashになり、再現できないためです。
- ライブラリ内にSHA-256を新たに実装する案: 退けました。既存の実装と重複し、検査の対象が増えるためです。代わりに `kadoka_shogi_dataset_transformer` へ `PRIVATE` でリンクします。

## 検証

- `tests/training_recipe_test.cpp` で、サンプル設定のhashが記録値と一致すること、空白と鍵順が変わっても同じ値になること、値を変えると別の値になること、不正なJSONとobjectでない入力を拒否することを確認します。

## 未解決

- 学習の実行で生成された `config_hash` を、この関数で照合する処理は、世代生成の実行（Issue #69）で扱います。
