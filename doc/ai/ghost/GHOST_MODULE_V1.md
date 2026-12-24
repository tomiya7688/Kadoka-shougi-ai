# Ghost Module v1

- 目的: おばけのゆゆる君（#401）の Ghost Module の形状とコストを、学習なしで計算できる部品として定義します。
- 状態: v1 部品（学習・Board-GhostNet 本体は未実装。effective rank、GhostBottleneck v0 のコスト計算、Board-GhostNet の連結検査を追加）
- 最終確認日: 2026-12-24

## 要約

Ghost Module は、1x1 の primary conv で少数の intrinsic 特徴を作り、depthwise の cheap op で ghost 特徴を増やす構造です。本文書は、その形状（入出力チャンネル、ghost ratio、cheap op のカーネル）の検査と、パラメータ数・積和数の計算、GhostUtility、チャンネル相関の指標を定めます。

## 対象読者と使い方

Board-GhostNet を組む開発者向けの仕様です。`ghost_module_spec_error` で形状を検査し、`ghost_module_cost` で本数とコストを得ます。学習後の評価では `ghost_utility` と `mean_abs_channel_correlation` を使います。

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
- 仕様不足のため v0 に含めないもの（#401）: optional な spatial depthwise op のカーネルと位置、SE の縮約率。これらは仕様が決まってから追加します。

## Board-GhostNet の連結規則（v0）

- `BoardGhostChainSpec` は `stem_channels`、`board_size`、`stride`、`stages`（`GhostBottleneckSpec` の列）を持ちます。BoardGhostNet 本体は作らず、連結の形だけを検査する依存なしの純粋な形状です（#401）。
- `board_ghost_chain_spec_error` は次を検査します。
  - `stages` が 1 段以上であること。
  - `board_size` が 9 であること（9x9 を維持します）。
  - `stride` が 1 であること（downsample なし、no-downsample の v0）。
  - `stem_channels` が 1 以上であること。
  - 各段が `ghost_bottleneck_spec_error` に通ること。違反は段番号つきで返します。
  - 先頭段の `in_channels` が `stem_channels` と一致し、各段の `out_channels` が次段の `in_channels` と一致すること。
- 違反は例外を投げず、最初の理由を日本語で返します。

## 未実装（依存先あり）

- BoardGhostNet 本体（stem の実装、Policy/WDL Value の接続）: 学習基盤（Trainer・Policy/WDL Value）に依存します（#401）。
- GhostBottleneck の学習済み動作、spatial depthwise と SE: 仕様不足（#401）のため未定義です。
- Raw/Integrated/Full の評価、intrinsic-only の推論切替、Yuyuru Dashboard: 推論経路と UI に依存します（#401）。
- GTX1080・CPU の benchmark、Lyrical・Propeller との matched comparison: 学習済みモデルに依存します（#401）。
