# Ghost Module v1

- 目的: おばけのゆゆる君（#401）の Ghost Module と Board-GhostNet の形状、順伝播、診断、接続口を定義します。
- 状態: 部分実装（順伝播、Board-GhostNet、診断、Raw/Integrated/Full、PyTorch 版を実装。学習済み重み、GTX1080 の測定、他系統との実測比較は未実施）
- 最終確認日: 2026-12-28

## 要約

Ghost Module は、1x1 の primary conv で少数の intrinsic 特徴を作り、depthwise の cheap op で ghost 特徴を増やす構造です。これを 9x9 のまま積んだ Board-GhostNet に、共通の形の Policy と WDL Value を付けます。CPU の C++ 版と、学習と GPU 測定に使う PyTorch 版があり、出力の一致を試験で確かめます。特徴 schema と着手番号は共通契約（#397、#382）の担当のため、接続口として受け取ります。棋力と軽量性は、まだ実測で示せていません。

## 対象読者と使い方

Board-GhostNet を使う開発者向けの仕様です。`ghost_module_spec_error` で形状を検査し、`ghost_module_cost` で本数とコストを得ます。学習後の評価では `ghost_utility` と `mean_abs_channel_correlation` を使います。

## 形状

- `ratio` は 1, 2, 3, 4 のいずれかです。既定は 2 です（#401 の暫定値。実測後に見直します）。
- `cheap_kernel` は 3 か 5 です。既定は 3 です（#401 の暫定値。実測後に見直します）。
- intrinsic 本数は `ceil(out_channels / ratio)`、ghost 本数は残りです。
- 盤面は 9x9 のまま保持し、ダウンサンプリングは行いません（no-downsample の v0）。

## コスト計算

- primary conv（1x1）の重み数は `in * intrinsic` です。
- cheap op（depthwise）の重み数は `ghost * k * k` です。
- dense 基準（同じ入出力の 1x1 conv）の重み数は `in * out` です。
- 積和数は重み数に盤面 81 マスを掛けた値です。バイアスは数えません。
- FLOPs だけで軽量性は判定しません。wall-clock は GTX1080 と CPU の benchmark で測ります（未実装、#401）。

## 特徴の生成規則（#401）

- `ghost_feature_plan` は出力チャンネルごとに `GhostFeatureSlot`（種別、元の intrinsic 番号、ghost の番号）を返す純粋関数です。学習には依存しません。
- 出力の並びは、先頭に intrinsic（`intrinsic_channels` 本）、続けて ghost（`ghost_channels` 本）です。
- intrinsic 1 本から `ratio - 1` 本の ghost を作る規則です。ghost 番号 `g` の元は `g / (ratio - 1)` です。ratio 1 では ghost が 0 本です。
- `ceil` の切り上げで余った枠は末尾で切り詰めます。`ghost_channels <= intrinsic_channels * (ratio - 1)` が常に成り立つため、元の番号は intrinsic の範囲に収まります。
- 何が ghost かは手で決めません。この規則は本数と対応だけを定め、cheap op（depthwise）の重みは学習で決めます。
- 試験: `tests/ghost_net_test.cpp` で ratio 1 から 4、カーネル 3 と 5、出力 1 から 33 の組み合わせについて、本数、番号の範囲、ratio - 1 の上限を確かめます。

## GhostUtility

`GhostUtility = performance(full) - performance(intrinsic-only)` です。単位は呼び出し側が揃えます。差が正なら ghost 特徴が棋力へ寄与しています。有意性の判定は別途行います。

## チャンネル冗長性

`mean_abs_channel_correlation` は、チャンネルの組ごとのサンプル方向の Pearson 相関の絶対値の平均を返します。分散 0 のチャンネルは相関 0 として扱います。

`effective_rank` は、サンプル方向に中心化した活性の特異値 `sigma_i` から `p_i = sigma_i / sum(sigma)` を作り、`exp(-sum(p_i log p_i))` を返します。値は 1（1 本に潰れている）からチャンネル数（全て独立）の間に入ります。特異値は Gram 行列の Jacobi 固有値分解で求めます。分散 0 の全チャンネルは 0 を返します。

## GhostBottleneck v0

- `GhostBottleneckSpec` は `in_channels`、`mid_channels`、`out_channels`、`ratio`、`cheap_kernel` を持ちます。`ratio` と `cheap_kernel` は expand と project で共通です（#401 の暫定値）。
- 構造は `GhostModule(in -> mid)` の expand、`GhostModule(mid -> out)` の project、残差接続です。残差は `in_channels == out_channels` のときだけ付きます。
- 盤面は 9x9 のまま、stride 1 です（no-downsample）。
- `ghost_bottleneck_spec_error` が形状を検査し、`ghost_bottleneck_cost` が expand と project のコストの合計（重み数・積和数）を返します。
- `GhostBottleneckSpec` は expand と project の形だけを持ちます。任意の spatial depthwise と SE は `BoardGhostNetConfig` で指定します。

## Board-GhostNet の連結規則（v0）

- `BoardGhostChainSpec` は `stem_channels`、`board_size`、`stride`、`stages`（`GhostBottleneckSpec` の列）を持ちます。連結の形だけを検査する依存なしの形状で、`BoardGhostNet` の設定検査に使います（#401）。
- `board_ghost_chain_spec_error` は次を検査します。
  - `stages` が 1 段以上であること。
  - `board_size` が 9 であること（9x9 を維持します）。
  - `stride` が 1 であること（downsample なし、no-downsample の v0）。
  - `stem_channels` が 1 以上であること。
  - 各段が `ghost_bottleneck_spec_error` に通ること。違反は段番号つきで返します。
  - 先頭段の `in_channels` が `stem_channels` と一致し、各段の `out_channels` が次段の `in_channels` と一致すること。
- 違反は例外を投げず、最初の理由を日本語で返します。

## Ghost Module の順伝播

- 入力と出力は `c * 81 + sq` の 1 次元配列です。ghost `g` は intrinsic `g / (ratio - 1)` から作ります（生成規則と同じです）。
- expand は intrinsic と ghost の両方に ReLU を掛け、project は線形です。GhostNet の元の構造に合わせました。
- 全ての畳み込みはバイアスを持ちます。積和数とコスト表のパラメータ数はバイアスを数えず、`parameters()` は数えます。
- `intrinsic_only` は ghost の位置を 0 にします。形を変えないため、後段の重みをそのまま使えます。

## Board-GhostNet

- 構造は、3x3 stem と ReLU、GhostBottleneck を N 段、Policy（1x1 conv）、Value（全マス平均、全結合、ReLU、全結合 3、softmax）です。`value` は勝ちの確率から負けの確率を引いた値です。
- 段の中は expand、任意の depthwise（0、3、5）、任意の SE（hard sigmoid）、project、残差です。順序は Issue #401 の図と GhostNet に合わせ、spatial の後に SE を置きます。全段を同じ幅にするため、残差は常に付きます。
- 規模は次の表です。値は全て仮の値です（#401）。幅と段数は Lyrical（#400）の規模と揃え、matched 比較をしやすくします。

| 版            | 幅   | 段数  | expand | SE  |
| ------------ | --- | --- | ------ | --- |
| yuyuru-xs-v1 | 16  | 2   | 32     | なし  |
| yuyuru-s-v1  | 24  | 3   | 48     | なし  |
| yuyuru-m-v1  | 32  | 4   | 64     | 1/4 |
| yuyuru-l-v1  | 40  | 5   | 80     | 1/4 |

- Policy の出力は `81 * policy_channels`（channel 優先、行優先）です。既定の 8 は Lyrical の仮の値と揃えました（#401）。着手との対応は共通の action encoding が決まるまで固定しません。

## 学習と重みの受け渡し

- `tools/learning_core/ghostnet.py` が同じ構造の PyTorch 版です。学習基盤の `--kind ghostnet` で使えます。出力は共通の `(policy_logits, value)` で、WDL の logit は `forward_wdl` で得ます。
- 学習側は BatchNorm を持ち、`export_parameters` が重みとバイアスへ畳み込んで C++ の `load_parameters` と同じ順の float32 列にします。C++ 側に正規化層を持たせる案は、推論の時間とメモリ移動が増えるため退けました。
- 学習基盤は value の回帰だけを使います。WDL の引き分け目標を使う学習は、共通の目標形式（#397、#382）への接続が必要です。

## Raw / Integrated / Full と Pure / Reference

- Raw は合法手の中で Policy の logit が最大の手です。
- Integrated は、1 手先の Value の符号反転と Policy の事前分布（重み 1.0 は仮の値、#401）の和が最大の手です。
- Full は `GhostEvaluator` を共通の反復深化 αβ探索へ渡します。評価値は value の 10000 倍です（仮の値、#401）。時間とノードの上限は共通探索に従います。独自の探索は作らない方針のため、Policy を使う PUCT は退けました。
- 同点は合法手の列で先の手、合法手が無い局面は空を返します。
- Pure / Reference は `kGhostReferenceVariants` の 6 件です。`pure_ghost_module_v1` は Module 単体の参照で、着手は選びません。参加者 Registry への登録は #317 の接続です。

## 診断、比較、Dashboard

- `ghost_redundancy_diagnostics` は、Module ごとの相関、実効ランク、intrinsic と ghost の RMS、ablation 感度と、full と intrinsic-only の出力差（policy の全変動距離、value の差）を返します。
- 出力差は寄与の代理指標です。棋力の GhostUtility は、full と intrinsic-only の対局結果を `ghost_utility` に渡して求めます。
- `tools/ghost_net/report.py` は benchmark の JSON から静的な HTML の Dashboard を作ります。`--compare` に同じ entries 形式の JSON を渡すと、params と遅延が 10% 以内（仮の値、#401）の組を並べます。Rating と GhostUtility は、対局結果が無い間は「未測定」です。

## benchmark の実行

```sh
taskset -c 0 ./kadoka_shogi_ghost_net_bench --runs 100 > yuyuru_cpu.json
python3 tools/ghost_net/bench_torch.py --device cuda > yuyuru_gtx1080.json
python3 tools/ghost_net/report.py yuyuru_cpu.json --output yuyuru.html
```

- CPU 版は、params、積和数、batch 1 の遅延、eval/s、primary と cheap の時間、コピー時間、メモリ帯域、探索の nodes/s、診断を出します。
- 開発環境の CPU は負荷が高く（4 コアで load 11 以上）、p95 が約 50 ms へ揺れました。測定値は採用しません。無負荷の機で再測定します（#401）。
- GTX1080 はこの環境に無いため、未測定です（#401）。VRAM は `--device cuda` でだけ出ます。

## 試験

- `tests/ghost_net_test.cpp`: 形状、コスト、生成規則、順伝播の手計算値、指標。
- `tests/board_ghost_net_test.cpp`: 4 規模、ratio 1 から 4、cheap 3 と 5、重みの読み書き、診断、Raw/Integrated/Full、Pure/Reference、同点と終局。
- `tests/ghostnet_torch_test.py`: 学習 1 step 後の重みで PyTorch 版と C++ 版の出力が一致すること、比較と Dashboard。

## 未接続と未実施

- 特徴 schema と着手番号の接続（#397、#382）。試験の encoder は共通 schema の代わりではありません。
- Pure / Reference の参加者登録（#317）、Dashboard の GUI 組み込み（#323）、Merry Slime の routing（#16）。
- 学習済み重み、対局による GhostUtility と Rating、Lyrical（#400）と Propeller（#399）の実測値を使った比較（#401）。
- GTX1080 の測定と、無負荷の CPU の測定（#401）。
- cheap op の研究項目（shift、線形変換、grouped）と GPU 向けの束ね方。acceptance の外の research 項目です（#401）。
