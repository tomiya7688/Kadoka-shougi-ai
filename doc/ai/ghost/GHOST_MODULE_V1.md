# Ghost Module v1

- 目的: おばけのゆゆる君（#401）の Ghost Module の形状とコストを、学習なしで計算できる部品として定義します。
- 状態: v1 部品（形状・コスト・順伝播・指標を実装。学習と Board-GhostNet 本体は未実装）
- 最終確認日: 2026-12-28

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

## 順伝播（ghost_module_forward）

- 入力は `input[c * 81 + sq]` の flat 配列、出力は `output[c * 81 + sq]` の flat 配列です（sq は行 r * 9 + 列 c）。
- primary は 1x1 conv で、intrinsic 本数分の線形結合を作ります。活性化関数は掛けません。
- ghost g は intrinsic `g mod intrinsic_channels` に、cheap_kernel の depthwise（ゼロ詰め、stride 1）を掛けて作ります。
- `intrinsic_only` が真なら ghost の位置をゼロで埋めます。形状は full と同じで、ablation に使います。
- 重みは学習せず、呼び出し側が与えた値を使います。長さが形状と合わなければ `std::invalid_argument` を投げます。

## GhostUtility

`GhostUtility = performance(full) - performance(intrinsic-only)` です。単位は呼び出し側が揃えます。差が正なら ghost 特徴が棋力へ寄与しています。有意性の判定は別途行います。

## チャンネル冗長性

`mean_abs_channel_correlation` は、チャンネルの組ごとのサンプル方向の Pearson 相関の絶対値の平均を返します。分散 0 のチャンネルは相関 0 として扱います。`effective_rank` は共分散行列の固有値分布から effective rank（exp(エントロピー)）を返します。全チャンネルが独立で等分散なら C に近づき、同一方向なら 1 に近づきます。

## 未実装（依存先あり）

- BoardGhostNet: 学習基盤（Trainer・Policy/WDL Value）と全体構成に依存します（#382、#205）。
- GhostBottleneck（expand・depthwise・SE・project・residual）: SE と段の構成を #382 の設計で決めてから実装します（#401）。
- Raw/Integrated/Full の評価: 探索の共通基盤と推論経路に依存します（#217、#382）。
- Yuyuru Dashboard: League GUI に依存します（#323）。
- GTX1080・CPU の benchmark、Lyrical・Propeller との matched comparison: 学習済みモデルに依存します（#401）。
