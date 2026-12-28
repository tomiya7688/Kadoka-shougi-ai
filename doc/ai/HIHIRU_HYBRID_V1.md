# 魔女ヒヒル v1（局所 CNN と 81 升 Global Attention の融合）

- 目的: Issue #402 の魔女ヒヒル（局所 CNN で盤面の局所形を抽出し、81 升の全升 Attention で遠距離依存を統合する Hybrid Policy/Value 公式AI）について、モデル構造・比較条件・HybridGain の定義・注意の診断関数の仕様と、実装済み・未実装・依存先を定めます。
- 状態: v2（モデル・比較条件・長距離課題集・3 段階の指し手選択・ベンチマーク・Dashboard を実装。実データでの学習、Rating、GTX1080 の実測は未実施）
- 最終確認日: 2026-12-28
- 親ページ: [設計書の目次](../README.md)
- 実装: `tools/learning_core/hybrid_models.py`、`tools/hihiru/`
- 試験: `tests/hybrid_models_test.py`、`tests/hihiru_test.py`、`tests/hihiru_long_range_suite_test.cpp`

## 要約

ヒヒルは、盤面 `(C, 9, 9)` を残差 CNN で局所特徴にし、81 升のトークンへ変換して全升 self-attention で統合する Policy/Value モデルです。方策は升ごとのトークンから、価値は WDL（勝・分・負）の期待値（勝率 − 敗率）から出します。比較のため、CNN のみと Attention のみを同じ入出力で作れます。

v2 では、盤外の文脈値、相対位置バイアス、比較実験、長距離課題集、Raw / Integrated / Full の指し手選択、ベンチマーク、Dashboard を追加しました。他の Issue が決める部分は接続部分として口だけを置きます。学習・対局の実測はまだ無く、ヒヒルが強いことは未確認です。

## 目的と非目標

- 目的: 局所 CNN と全升 Attention の融合が、どちらか単独より強いことを同条件で測れる構造を作ること（Issue #402 の成功条件 HybridGain > 0 の入口）。
- 非目標:
  - 注意の重みを「AI の理由」として説明すること。注意は診断（attention diagnostic）としてのみ扱います。
  - kernel を広げる方式（#398 ウィード）や、系列 Transformer を identity にすること（#315 ヒトモドキ）。
  - 盤外情報の共有形式の確定（現在の符号化は暫定です）。

## モデル構造

```
盤面 (C, 9, 9)
 -> LocalBoardCNN（stem 3x3 → 残差ブロック x cnn_blocks → 1x1 で dim へ）  [hybrid / cnn_only]
    または 升ごとの線形埋め込み（attention_only）
 -> 81 トークン (dim)
 -> 位置符号（learned / file_rank / none。relative は Attention のスコアに足す）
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
| `context`      | 文脈トークン       | none       | 対照（none）、比較 A（broadcast）、比較 B（global_token） |
| `pos`          | 位置符号         | learned    | learned、file_rank（筋と段の和）、relative（相対位置バイアス）、none（対照）        |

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

## 採用した仕様と理由

| 点             | 採用                                                                                       | 退けた案と理由                                                               |
| ------------- | ---------------------------------------------------------------------------------------- | --------------------------------------------------------------------- |
| 持駒などの入力       | 入力行の末尾に `context_dim` 個の値を並べる。`features.py` は持駒 14・手番 1・同一局面回数 1 の 16 個                     | 持駒を升の面に固定する案は、broadcast と文脈トークンの比較ができません                              |
| 盤面の向き         | 常に手番側から見た向き（後手番は 180 度回転）                                                                | 絶対座標の案は、同じ形を先後で 2 回学ぶことになります                                          |
| 相対位置バイアス      | ヘッドごとに 17×17 の表を全層で共有し、Attention のスコアに足す。文脈トークンには足さない                                    | 層ごとの表は重みが増え、位置符号の比較が同 parameter から離れます                                |
| 同 parameter 比較 | 融合の重み数に近い整数の CNN ブロック数・Attention 層数を選ぶ                                                    | 幅を変える案は、D の比較と混ざります。`cnn_only` は文脈トークンを使えないため、文脈値がある時は 3 条件とも broadcast |
| 長距離課題         | 7 分類の 1 手詰め。期待手は Core の合法手で数えた全ての詰み手                                                     | 人手で「最善手」を決める案は、正解を機械で確かめられません                                         |
| Integrated    | 方策の上位 8 手を 1 手読みし、方策確率と子局面の価値を半々で混ぜる（初期値は Issue #402 で調整）                                 | 独自の深い探索は Full の比較と重なります                                               |
| 効率の王者         | 同じ持ち時間と装置で、batch1 の推論時間が予算内の融合の最高レーティング                                                  | レーティングを時間で割る案は、レーティングの原点に結果が左右されます                                    |
| Dashboard     | 静的 HTML を 1 枚出力する                                                                         | 専用サーバは #323 の画面方針と重なります                                               |
| C（interleaved） | 作らない（Issue 本文で research 扱い）                                                              | —                                                                     |

注意の距離（チェビシェフ）、ヘッド間の違い（全変動距離）、FFN 比 4、ドロップアウト 0、比較実験の学習率 1e-3 は初期値で、Issue #402 の実測で見直します。

## 追加した部分

- `features.py`: SFEN から面（28×9×9）と文脈値を作ります。共有 feature schema が決まったら差し替えます。
- `experiments.py`: `matched_ablation_specs`、位置符号と文脈の条件、同じデータ・同じ順序の `compare_variants`、長距離課題の採点 `run_long_range_suite` と差 `suite_delta`。
- `long_range_suite.tsv`: 角・飛の長い利き、開き王手、遠くの守り駒の遮断、逆翼からの攻め、遠くから抑えた逃げ道、持駒と遠くの利き、複数の戦線の 7 問です。CNN のみとの差は学習後に測ります。
- `tiers.py`: `choose_move`（raw / integrated / full、同点は合法手の順、合法手なしと取消は停止理由で返す）、参加者 ID 8 件、`champions`。
- `benchmark.py`: batch 1 / 8 / 32 の推論時間と eval/s、CNN・QKV 射影・注意行列・FFN の時間、重み数、積和の見積り、VRAM の最大値。`cd tools && python3 -m hihiru.benchmark --device cuda` で実行します。
- `dashboard.py`: 構造、計算量、時間、Rating、HybridGain、注意の診断、3 条件の比較を表示します。無い値は「未計測」です。

## 接続部分（未接続）

| 接続先                                                | 口                                       | 接続後に測るもの                                             |
| -------------------------------------------------- | --------------------------------------- | ---------------------------------------------------- |
| #397〜#401 の feature schema・action encoding・WDL 教師   | `features.py`、`Adapter.action_index`、`policy_dim`（CLI の 2187 は仮の値、Issue #402） | 実データでの 3 条件・文脈・位置符号の比較                               |
| #428 の学習実行                                          | `compare_variants` に渡す教師テンソル              | 学習比較、Elo                                             |
| #217 Core の局面・合法手・終局                                | `Adapter`、`run_long_range_suite` の選択器     | 対局                                                   |
| #397〜#401 の共有探索                                     | `choose_move` の `search`                | Full の Rating と eval/s、search batching latency        |
| #317 の Registry                                    | `PARTICIPANTS`                          | 参加登録                                                 |
| #323 の GUI                                         | `render_dashboard` の出力                  | 画面への組み込み                                             |
| GTX1080 の実機                                        | `benchmark --device cuda`               | GTX1080 benchmark（この環境に GPU が無く未計測）                    |

## 完了条件の状態

| 完了条件（Issue #402）                                    | 状態                                       |
| --------------------------------------------------- | ---------------------------------------- |
| LocalBoardCNN、tokenizer、full self-attention、PV heads | 実装済み                                     |
| context token experiment                            | 比較の仕組みは実装済み。実データの実験は未実施                  |
| positional encoding comparison                      | 4 条件と比較の仕組みは実装済み。実データの比較は未実施              |
| CNN-only / Attention-only ablation                  | 実装済み                                     |
| HybridGain                                          | 式と判定は実装済み。Rating の実測は未実施                 |
| long-range challenge suite                          | 実装済み                                     |
| Raw / Integrated / Full                             | 実装済み（Full の探索は接続部分）                      |
| batch1 / batched benchmark                          | 実装済み                                     |
| GTX1080 benchmark                                   | 未実施（実機が必要）                               |
| Pure / Reference、Hihiru Dashboard                   | 実装済み（Registry と GUI への接続は未接続）             |

## 検証

- `python3 tests/hybrid_models_test.py`: 形状、価値の範囲、mode ごとの層、到達範囲、設定値の検査、HybridGain、注意の診断。
- `python3 tests/hihiru_test.py`: 文脈、相対位置と注意マップ、同じ順序の比較、課題集の採点、3 段階、王者、ベンチマーク、Dashboard。CPU の小さな設定で確かめます。
- CTest `hihiru_long_range_suite_test`: 課題集の期待手が全ての 1 手詰め手と一致することを確かめます。
- 到達範囲の試験は、非一様な重みの重み付き和を使います。LayerNorm の出力の和は定数なので、`sum()` を目的関数にすると勾配が常に 0 になるためです。

## 関連資料

- Issue #402（魔女ヒヒル）と [ISSUES_428-357 の #402 項目](../ai_catalog/ISSUES_428-357.md)
- 残差ブロックは `tools/learning_core/models.py` の `_ResBlock` を使います。
- 関連 Issue: #16, #205, #302, #304, #305, #315, #317, #320, #323, #382, #397〜#401
