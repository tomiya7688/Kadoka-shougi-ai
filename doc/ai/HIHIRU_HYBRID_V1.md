# 魔女ヒヒル v1（局所 CNN と 81 升 Global Attention の融合）

- 目的: Issue #402 の魔女ヒヒル（局所 CNN で盤面の局所形を抽出し、81 升の全升 Attention で遠距離依存を統合する Hybrid Policy/Value 公式AI）について、モデル構造・比較条件・HybridGain の定義・注意の診断関数の仕様と、実装済み・未実装・依存先を定めます。
- 状態: v1 部分実装（モデル・比較モード・診断関数・単体試験。学習・対局・Rating・GUI・ベンチマークは依存先の到着後）
- 最終確認日: 2026-12-25
- 親ページ: [設計書の目次](../README.md)
- 実装: `tools/learning_core/hybrid_models.py`、試験: `tests/hybrid_models_test.py`

## 要約

ヒヒルは、盤面 `(C, 9, 9)` を残差 CNN で局所特徴にし、81 升のトークンへ変換して全升 self-attention で統合する Policy/Value モデルです。方策は升ごとのトークンから、価値は WDL（勝・分・負）の期待値（勝率 − 敗率）から出します。比較のため、CNN のみ（`cnn_only`）と Attention のみ（`attention_only`）を同じ入出力で作れます。

この版は、モデル構造と比較条件の型、HybridGain の式、注意の診断関数を実装します。Rating の算出、学習、対局、ベンチマーク、GUI は、Issue #402 の依存先（後述）が main に無いため未実装です。

## 目的と非目標

- 目的: 局所 CNN と全升 Attention の融合が、どちらか単独より強いことを同条件で測れる構造を作ること（Issue #402 の成功条件 HybridGain > 0 の入口）。
- 非目標:
  - 注意の重みを「AI の理由」として説明すること。注意は診断（attention diagnostic）としてのみ扱います。
  - kernel を広げる方式（#398 ウィード）や、系列 Transformer を identity にすること（#315 ヒトモドキ）。
  - 81 升の制約を超える盤外情報の完全な表現（持駒の入力形式は依存先で決めます）。

## モデル構造

```
盤面 (C, 9, 9)
 -> LocalBoardCNN（stem 3x3 → 残差ブロック x cnn_blocks → 1x1 で dim へ）  [hybrid / cnn_only]
    または 升ごとの線形埋め込み（attention_only）
 -> 81 トークン (dim)
 -> 位置符号（learned / file_rank / none）
 -> 文脈トークン（global_token のとき先頭に 1 つ）
 -> Transformer エンコーダ（attn_layers 層、全升 self-attention）  [hybrid / attention_only]
 -> 融合（sequential または residual）
 -> LayerNorm
 -> Policy head（升トークン → 方策 policy_dim）
 -> WDL head（文脈トークンまたは升の平均 → 3 値）
 -> value = P(勝) − P(負)
```

| 要素             | 内容           | 既定         | 根拠（Issue #402）                                   |
| -------------- | ------------ | ---------- | ------------------------------------------------ |
| `cnn_blocks`   | 残差ブロック数      | 6          | Hihiru-M 初期候補。sweep は 3/6/10（Issue 本文）           |
| `cnn_channels` | CNN のチャンネル数  | 128        | Hihiru-M 初期候補の CNN channels 128                  |
| `dim`          | トークン幅 D      | 192        | Hihiru-M 初期候補 D=192。CNN 出力は 1x1 畳み込みで D に合わせる    |
| `attn_layers`  | Attention 層数 | 2          | Hihiru-M 初期候補。sweep は 1/2/4                      |
| `heads`        | ヘッド数         | 6          | Hihiru-M 初期候補。192 は 6 で割り切れる（D が heads の約数である必要） |
| `fusion`       | 融合           | sequential | 本命 A。B residual は比較用に実装済み。C interleaved は未実装     |
| `context`      | 文脈トークン       | none       | 比較 A（broadcast 相当は未実装）と比較 B（global_token）の入口     |
| `pos`          | 位置符号         | learned    | learned（学習埋め込み）、file_rank（筋と段の和）、none（対照）        |

既定値は初期値であり、実測で調整します。既定の FFN 比は 4 倍、ドロップアウトは 0 です。Issue #402 に値の指定がないため、初期値として固定し、学習実行（#428）の後に見直します（仕様不足 5）。

## 比較モード

同じ `HybridSpec` の `mode` を変えて、同じ入力・出力契約で比べます。

| mode             | CNN  | 升埋め込み      | Attention | 用途                  |
| ---------------- | ---- | ---------- | --------- | ------------------- |
| `hybrid`         | 使う   | 使わない       | 使う        | 融合（本命）              |
| `cnn_only`       | 使う   | 使わない       | 使わない      | 局所のみの対照。文脈トークンは作らない |
| `attention_only` | 使わない | 使う（升ごとの線形） | 使う        | 全升 Attention のみの対照  |

`cnn_only` は升間の結合を持たないため、受容野（stem と残差ブロックで半径 3）の外の升の入力が、他の升のトークンへ届きません。この性質は試験 `test_local_only_cannot_reach_far_square` で確かめます。

## HybridGain と成功条件

```
HybridGain = Rating(Hybrid) − max(Rating(CNNOnly), Rating(AttentionOnly))
```

- `HybridGain > 0` をこのアーキテクチャの重要な成功条件にします（`is_hybrid_success`）。
- Rating の算出は共有評価（#397-#401 と共通の対局条件）に依存します。この版の `hybrid_gain` は Rating を受け取るだけです。
- 同 parameter または同 near-compute の比較条件は、`count_parameters` で重みの総数を数えて確かめます。

## 注意の診断

いずれも diagnostic であり、注意の重みを因果説明として扱いません。

- `attention_entropy`: 各問い合わせ升の注意分布のエントロピー（nat）。一様な注意で最大 ln 81、自分だけを見ると 0。
- `average_attention_distance`: 注意の重み付き平均の升間距離。距離は**チェビシェフ距離（筋と段の差の大きい方）を初期値**とします（Issue #402 の診断で見直し）。升 0（1 一）から升 80（9 九）への距離は 8。

## 仕様不足（推測で決めていない点）

以下は Issue 本文から読み取れないため、この版では決めていません。

1. 持駒の入力形式。共有 feature schema（#397-#401）が未確定のため、この版は盤面面だけを使います。持駒を broadcast するか文脈トークンにするかの比較（Issue の「context token experiment」）は、schema の確定後に行います。
2. 文脈トークンに入れる値（手番・持駒・千日手の文脈）。この版では学習する 1 個のトークンだけを置き、入力の値は与えません。
3. `policy_dim`（方策の次元）と指し手の符号化（action encoding）。共有契約が main に無いため、呼び出し側が与えます。
4. 注意の距離の定義。チェビシェフを初期値としましたが、マンハッタン距離など別の定義との比較は未決定です。
5. Attention の FFN 比と学習時のドロップアウト。Issue に値の指定がありません。
6. 相対位置バイアス（Issue の比較候補）。実装方式が未決定のため未実装です。

## 依存先（main に無いもの）

| 依存先                                    | 影響する完了条件                                        | 状態        |
| -------------------------------------- | ----------------------------------------------- | --------- |
| 共有 feature schema（#397-#401）           | 持駒の入力、入力形式の統一                                   | 未着        |
| 共有 action encoding と WDL 教師（#397-#401） | `policy_dim` の決定、学習の目標                          | 未着        |
| 学習実行（#428 runner）                      | CNN-only / Attention-only / Hybrid の学習比較、Elo 測定 | runner 未着 |
| 共有 Rating と対局（#397-#401 の共通条件）         | HybridGain の実測、Raw / Integrated / Full          | 未着        |
| 探索との統合（PUCT の batch 推論）                | batch1 / batched 性能、Full の eval/s               | 未着        |
| GTX1080 の計測環境                          | GTX1080 benchmark                               | 未着        |
| Hihiru Dashboard（#323）                 | 可視化、attention diagnostic の表示                    | 未着        |

学習・対局は実行していません（runner 未着のため）。

## 完了条件の状態

| 完了条件（Issue #402）                        | 状態                                                     | 試験                                                                           |
| --------------------------------------- | ------------------------------------------------------ | ---------------------------------------------------------------------------- |
| LocalBoardCNN                           | 実装済み                                                   | `test_shapes_for_all_combinations`、`test_local_only_cannot_reach_far_square` |
| 9x9 から 81 への tokenizer                  | 実装済み（`BoardTokenizer` の位置符号は別。トークン化は `forward_tokens`） | `test_token_count_and_global_token`                                          |
| context token experiment                | 入口のみ（`global_token`）。値の実験は仕様不足 1 のため未実施                | `test_token_count_and_global_token`                                          |
| full self-attention                     | 実装済み                                                   | `test_local_only_cannot_reach_far_square`                                    |
| positional encoding comparison          | 3 種類を実装（learned / file_rank / none）。相対位置は未実装           | `test_shapes_for_all_combinations`                                           |
| Policy / WDL heads                      | 実装済み                                                   | `test_shapes_for_all_combinations`                                           |
| CNN-only / Attention-only ablation      | 実装済み（mode）                                             | `test_mode_selects_layers`                                                   |
| HybridGain と long-range challenge suite | HybridGain の式と判定は実装済み。suite は未実装（盤面データと Rating が依存先）   | `HybridGainTest`                                                             |
| batch1 / batched benchmark と GTX1080    | 未実装（依存先）                                               | なし                                                                           |
| Pure / Reference と Hihiru Dashboard     | 未実装（依存先 #323）                                          | なし                                                                           |

## 検証

- 単体試験: `python3 -m unittest tests/hybrid_models_test.py`（10 件）。対象は形状・価値の範囲・mode ごとの層・到達範囲・設定値の検査・HybridGain・注意の診断です。
- 到達範囲の試験は、非一様な重みの重み付き和を使います。LayerNorm の出力の和は定数なので、`sum()` を目的関数にすると勾配が常に 0 になり、試験が意味を失うためです。
- 学習・対局・ベンチマークは未実施です（依存先の未着）。

## 関連資料

- Issue #402（魔女ヒヒル）と [ISSUES_428-357 の #402 項目](../ai_catalog/ISSUES_428-357.md)
- 残差ブロックは `tools/learning_core/models.py` の `_ResBlock` を使います。
- 関連 Issue: #16, #205, #302, #304, #305, #315, #317, #320, #323, #382, #397〜#401
