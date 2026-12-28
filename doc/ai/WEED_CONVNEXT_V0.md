# ウィードスライム（ConvNeXt 系 Policy/Value）v0 設計

- 目的: ConvNeXt の block（大きい depthwise conv・channel LayerNorm・pointwise 展開・GELU・任意の GRN・pointwise 射影・LayerScale・残差）を、9x9 の盤面を縮小せずに保つ Policy/Value モデルとして実装し、同じ入力から Policy と WDL を出す入口を定める。
- 状態: v0 実装（Issue #398 の一部）。盤面 trunk、Policy/Value head、S/M/L 設定、頭部の教師あり学習、共有の符号化、Raw/Integrated/Full、比較と計測の道具を実装済み。泉の本体との接続、GPU の実測、自己対局、全層の誤差逆伝播は未完了。
- 最終確認日: 2026-12-28
- 承認: 未承認（主担当の判断待ち）
- 関連文書: [ISSUES_428-357（#398 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[メタルスライムのロム v0](ROM_DISENGAGEMENT_V0.md)（既存 AI の設計書の書式の参考）

## 要約

ウィードスライムは ConvNeXt 系の modern ConvNet を将棋盤の Policy/Value 向けに組んだ公式AIです。v0 では、9x9 の盤面を trunk の中で一度も縮小しない（downsample は NONE のみ）構成を基準にします。Policy は合法手の集合の中で softmax を取り、Value は勝ち・引き分け・負けの3クラスを出します。

着手は Raw・Integrated・Full の3段階です。学習は、trunk を固定して Policy と Value の全結合層だけを教師データで更新する方式です。対局結果で数値を変える仕組み（自己対局、再解析）は v0 では入れません。理由は後述の「学習の扱い」にあります。

## 範囲

- 対象: `tools/weed_convnext`（ライブラリ `kadoka_shogi_weed_convnext`）、`tests/weed_convnext_test.cpp` と `tests/weed_convnext_play_test.cpp`（試験 `weed_convnext_test`・`weed_convnext_play_test`）、`CMakeLists.txt` への登録。
- 実装済み（v0）:
  - `BoardConvNeXtSpec` の検証（kernel は 3・5・7、downsample は NONE、channels・blocks・expansion_ratio・入力 planes・Policy の数は正）。
  - S/M/L/XL の設定（`make_weed_spec`）。
  - 盤面 trunk（stem の 3x3 same conv、BoardConvNeXt block を blocks 個）。
  - Policy head（1x1 conv と GELU のあと全結合で Policy の logits）、Value head（盤面の平均プーリングのあと全結合で WDL の logits）。
  - 合法手だけの softmax（`legal_policy_probabilities`）。
  - 頭部の教師あり学習（`train_heads`）。
  - パラメータ数（`count_parameters`）と推論の積和数（`estimate_inference_macs`）の算出。
  - 基の構成を保ったまま目標のパラメータ数に近い channels を探す（`find_channels_for_param_budget`）。泉との matched-param 比較の入口です。
  - 共有の符号化、Raw/Integrated/Full、固定時間の対局、CPU 計測、Pure/Reference 登録、Dashboard 用 JSON（下の節）。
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

## 泉と共有する符号化

特徴量は `shogi_resnet_features_v1`（43 面）、行動符号化は `shogi_action_v1`（13689 通り）です。正本は #397 の `tools/crystal_slime` で、main に未統合のため同じ割り当てを C++（`shared_schema`）に実装しました。WDL は手番側から見た勝ち・引き分け・負けの順です。独自の符号化を作る案は、同一条件の比較ができなくなるため退けました。

## Raw・Integrated・Full

評価の口は `PolicyValueModel` です。泉も同じ口に接続すると、同じ探索を使えます。

| 段階 | 内容 |
| --- | --- |
| Raw | 合法手の中で Policy が最大の手 |
| Integrated | PUCT を固定の回数だけ回し、訪問回数が最大の手 |
| Full | 同じ PUCT を時間予算まで回す。時間は `time_budget_ms` で決める |
| ValueOnly | 1手先の Value が最良の手（Pure/Reference 用） |

- 共通の浅い探索が main に無いため、Policy と Value の両方を直接使える PUCT を選びました。alpha-beta の案は、Policy を手の順序にしか使えないため退けました。
- 終局は Core の合法手と千日手（連続王手を含む）で判定します。同点は事前確率、次に合法手の生成順で決めます。取消の時は、その時点の最良の合法手を返します。
- 乱数を使わないため seed は入力にありません。
- 持将棋の宣言は扱いません（#398）。対局は手数の上限で引き分けにします。
- 回数 128、c_puct 1.5、未訪問の Q を 0、時間配分の係数は仮の値です（#398）。

## 比較と計測

- 固定時間の比較: `run_paired_match` が開始局面ごとに先後を入れ替えて2局指し、Elo 差を返します。
- matched-param: `crystal_parameter_count` と `find_channels_for_param_budget` を使います。泉の総数は Policy の全結合（約 8.9M）が大半を占めます。そのため総数を揃えると Weed の channels は S/M/L で 329/293/280 になり、S より L が細くなります。trunk だけを揃える比較は後続で追加します（#398）。
- matched-latency: `find_channels_for_latency_budget` に泉の実測の遅延を与えます。
- CPU 計測: `weed_convnext_bench [回数]` が S/M/L の遅延と毎秒の推論数を JSON で出力します。GTX1080 の実測の代わりにはしません。
- Pure/Reference: `pure_entries` に `pure_convnext_policy_v1`・`value_v1`・`policy_value_v1`（Integrated）・`pure_board_convnext_v1`・`grn_v1`・`guided_search_v1`（Full）を登録します。
- Dashboard: `dashboard_json` が表示項目を出力します。測っていない値は `null` です。

## 依存（未接続の部分）

- #397: 泉の本体を `PolicyValueModel` に接続すること、符号化と `crystal_parameter_count` の一致を統合後に照合すること、同一条件の対局と遅延の比較の実行。
- #317: Pure/Reference の登録表を共通の台帳へ接続すること。
- #323: `dashboard_json` を GUI で表示すること。
- #16: Merry Slime への接続。
- GTX1080 の実機と GPU の推論経路: batch 1 の遅延、スループット、VRAM、カーネルの内訳。

## 未解決事項（#398 で後続）

- 自己対局・再解析・難局 curriculum・昇格（学習 B/C/D）。
- 全層の誤差逆伝播（trunk の学習）。
- GTX1080 の実測（batch 1 の遅延、スループット、VRAM、カーネルの内訳）。FLOPs だけでは採用しません。
- channels-last と NCHW + 1x1 conv の比較、GRN の ablation、kernel 3/5/7 の比較、泉（#397）との matched-param・matched-latency・fixed-time の比較。
- Raw / Integrated / Full の Rating の測定（学習済みの重みが必要）。重みの保存と読み込み。
