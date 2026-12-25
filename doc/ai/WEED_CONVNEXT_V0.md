# ウィードスライム（ConvNeXt 系 Policy/Value）v0 設計

- 目的: ConvNeXt の block（大きい depthwise conv・channel LayerNorm・pointwise 展開・GELU・任意の GRN・pointwise 射影・LayerScale・残差）を、9x9 の盤面を縮小せずに保つ Policy/Value モデルとして実装し、同じ入力から Policy と WDL を出す入口を定める。
- 状態: v0 実装（Issue #398 の一部）。盤面 trunk、Policy/Value head、S/M/L 設定、頭部の教師あり学習、パラメータ数と推論の積和数の算出を実装済み。自己対局・全層の誤差逆伝播・GTX1080 実測・Raw/Integrated/Full・泉との同条件比較は後続単位（下の未解決事項）。
- 最終確認日: 2026-12-22
- 承認: 未承認（主担当の判断待ち）
- 関連文書: [ISSUES_428-357（#398 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[メタルスライムのロム v0](ROM_DISENGAGEMENT_V0.md)（既存 AI の設計書の書式の参考）

## 要約

ウィードスライムは ConvNeXt 系の modern ConvNet を将棋盤の Policy/Value 向けに組んだ公式AIです。v0 では、9x9 の盤面を trunk の中で一度も縮小しない（downsample は NONE のみ）構成を基準にします。Policy は合法手の集合の中で softmax を取り、Value は勝ち・引き分け・負けの3クラスを出します。

学習は、trunk を固定して Policy と Value の全結合層だけを教師データで更新する方式です。対局結果で振る舞いや数値を変える仕組み（自己対局、再解析、時間管理）は v0 では入れません。理由は後述の「学習の扱い」にあります。

## 範囲

- 対象: `tools/weed_convnext`（ライブラリ `kadoka_shogi_weed_convnext`）、`tests/weed_convnext_test.cpp`（試験 `weed_convnext_test`）、`CMakeLists.txt` への登録。
- 実装済み（v0）:
  - `BoardConvNeXtSpec` の検証（kernel は 3・5・7、downsample は NONE、channels・blocks・expansion_ratio・入力 planes・Policy の数は正）。
  - S/M/L/XL の設定（`make_weed_spec`）。
  - 盤面 trunk（stem の 3x3 same conv、BoardConvNeXt block を blocks 個）。
  - Policy head（1x1 conv と GELU のあと全結合で Policy の logits）、Value head（盤面の平均プーリングのあと全結合で WDL の logits）。
  - 合法手だけの softmax（`legal_policy_probabilities`）。
  - 頭部の教師あり学習（`train_heads`）。
  - パラメータ数（`count_parameters`）と推論の積和数（`estimate_inference_macs`）の算出。
  - 基の構成を保ったまま目標のパラメータ数に近い channels を探す（`find_channels_for_param_budget`）。泉との matched-param 比較の入口で、目標値は #397 の確定後に与えます。
- 後続単位（未実装、#398 で管理）: 下の「未解決事項」を参照。

## 構成

```mermaid
flowchart LR
  In[planes 9x9 x input_planes] --> Stem[3x3 same conv]
  Stem --> Blk[BoardConvNeXt block x blocks]
  Blk --> Trunk[trunk 9x9 x C]
  Trunk --> PH[Policy head: 1x1 conv + GELU + FC]
  Trunk --> VH[Value head: GAP + FC]
  PH --> PL[Policy logits]
  VH --> WDL[WDL logits]
  PL --> Mask[合法手の softmax]
```

- `board_convnext`: spec の検証・設定・パラメータ数・積和数、`BoardConvNeXtModel`（trunk・head・infer）。
- `head_trainer`: trunk の出力を一度だけ計算して保存し、Policy と Value の全結合層を SGD で更新する。

## block の仕様

```
x
 -> DWConv(k x k, same padding, zero)
 -> LayerNorm（チャネル方向、各升ごと）
 -> PW expand（C -> rC）
 -> GELU
 -> GRN（use_grn のとき）
 -> PW project（rC -> C）
 -> LayerScale（use_layer_scale のとき）
 -> 残差
```

GRN は ConvNeXt V2 の式（`gamma * (x * Nx) + beta + x`）に従い、チャネルごとの L2 ノルムを使います。LayerNorm の eps は 1e-6 です。

## 盤面の縮小をしない理由

9x9 の盤は画像より小さく、強い stride や downsample は升の位置・駒の線・成り域・端の情報を早く失います。そこで v0 の trunk は全 block を 9x9 のまま通します。Policy の出力は全結合で 81 升の位置を直接使います。downsample の研究（late 5x5、多解像度）は v0 の対象外です。

## 仕様（設定値）

| 名前  | channels | blocks | 備考            |
| --- | -------- | ------ | ------------- |
| S   | 96       | 8      | Issue の初期グリッド |
| M   | 128      | 12     | 同上            |
| L   | 192      | 16     | 同上            |
| XL  | 256      | 20     | 同上            |

- kernel_size の既定値は 5（仮の値 #398。ConvNeXt 標準の 7 を盲目的に使わないという Issue の方針に従い、kernel の比較で確定します）。
- expansion_ratio の既定値は 4（仮の値 #398。ConvNeXt 標準の値で、比較の後に確定します）。
- LayerScale の初期値は 0.1（仮の値 #398。ConvNeXt の 1e-6 は深い学習を前提にするため、頭部だけを学習する v0 では trunk の情報が消えないように大きくしました）。
- 入力 planes の数と Policy の数は引数で与えます（#397 の feature schema と action encoding が main にまだ無いため、#398 で確定します）。

## 学習の扱い

- 入れたもの: Policy と Value の教師あり学習（`train_heads`）。Issue の「Training A supervised/bootstrap」に当たる最小の学習です。教師データ（局面・合法手・教師の手・WDL）で、合法手の softmax の交差エントロピーと WDL の交差エントロピーを最小化します。
- 入れなかったもの: 自己対局、再解析、難局の curriculum、昇格。これらは対局結果で数値や振る舞いを変える仕組みで、v0 の Issue 本文の完了条件には無く、対局の実行基盤（Raw/Integrated/Full）が先に必要です。そのため #398 の後続単位として残します。
- trunk は凍結します。学習対象は Policy の全結合層と Value の全結合層だけです。Policy の 1x1 conv も凍結します。全層の誤差逆伝播は v0 では行いません（#398 の後続単位）。
- 学習率とエポック数は仮の値です（#398）。

## 検証

- 試験 `weed_convnext_test` で次を確認します:
  - spec の検証（kernel 4 と 9 の拒否、0 の値の拒否）。
  - パラメータ数の算出が実際のモデルの配列の大きさの合計と一致すること。
  - 残差: pointwise 射影の重みを 0 にすると block の出力が入力と一致すること。
  - depthwise conv の same padding: 中心だけ 1 のカーネルで入力と一致すること。
  - 推論の出力の大きさと有限性、WDL の確率の和が 1 になること。
  - 合法手の softmax が合法手だけの和で 1 になること。
  - 教師データの検証（合法手の外の教師の手、空の合法手の拒否）。
  - `train_heads` の損失が学習後に下がること、trunk の重みが変わらないこと。
  - `find_channels_for_param_budget` が目標のパラメータ数に近い channels を返すこと、目標 0 を拒否すること。
- 実行環境: GPU が無いため、学習と推論は CPU の小さな設定（8 channels、2 blocks）で動かします。S/M/L/XL は算出だけを試験し、推論はしません。重い学習は同時に起動しません。

## 仕様不足（#398）

次の完了条件は、依存先の未実装部分を待つため v0 では実装していません。

- 依存: #397（泉）の feature schema と action encoding の確定。入力 planes と Policy の数を仮に置かず、#397 の確定後に与えます。shared feature/action schema の完了条件もこれに依存します。
- 依存: #217（Core の履歴・合法手・終局判定）と #397 の action encoding。Raw player（合法手の中から Policy で着手を選ぶ処理）は、この両方が main に入ってから作ります。
- 依存: 探索（Integrated / Full）と time manager の実装。Full の強さの測定はこれが前提です。
- 依存: GTX1080 の実機。batch 1 の遅延、スループット、VRAM、カーネルの内訳はこの環境（GPU なし）では測れません。
- 依存: #397 の泉のモデルと同一条件の評価。matched-param・matched-latency・fixed-time の比較は、泉の目標値と実測値が必要です。
- 依存: #317（Pure/Reference の登録）と #323（Weed Model Dashboard）。
- 依存: #16（Merry Slime）への接続。

## 未解決事項（#398 で後続）

- 自己対局・再解析・難局 curriculum・昇格（学習 B/C/D）。
- 全層の誤差逆伝播（trunk の学習）。
- GTX1080 の実測（batch 1 の遅延、スループット、VRAM、カーネルの内訳）。FLOPs だけでは採用しません。
- channels-last と NCHW + 1x1 conv の比較、GRN の ablation、kernel 3/5/7 の比較、泉（#397）との matched-param・matched-latency・fixed-time の比較。
- Raw / Integrated / Full の接続、Weed Model Dashboard、Pure/Reference の登録、Merry Slime（#16）への接続。
- #397 の feature schema と action encoding の共有（入力 planes と Policy の数の確定）。
