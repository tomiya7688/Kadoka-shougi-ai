# 効率的な系列ミキサーの比較 v1 設計

- 目的: 長いaction/observation historyを扱う時の標準 attention（O(n^2)）の代わりになる候補を、同じ interface と同じ計測手順で比べられるようにします。
- 状態: 一部実装（Issue #248）。候補 5 種（softmax 基準、linear、chunked、memory compression、diagonal recurrent）、Technique Manifest、合成課題での計測、採用判定を実装済みです。Mahjong / Tetris の対局履歴での計測と、GPU での VRAM の計測は未実装です（依存先は「未実装」の節）。
- 最終確認日: 2026-12-24
- 関連文書: [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)、[Issue カタログ（#251〜#203）](../ai_catalog/ISSUES_251-203.md)、親 Issue #205（手法カタログ）

## 要約

長い履歴を扱う候補を 1 つの interface（因果的、`(N, T, D)` → `(N, T, D)`）で作り、backend の名前だけを差し替えて、同じ学習と同じ計測で比べます。候補は、標準 attention（softmax、基準）、linear attention、chunked attention、memory compression（過去の区間を平均で要約する）、diagonal の recurrent state-space 系です。最新のモデル名へ固定せず、Technique Manifest の `backend` で選びます。

## 範囲

- 対象: `tools/efficient_sequence/efficient_sequence.py`（モジュール）、`tests/efficient_sequence_test.py`（unittest 10 件）。
- 実装済み: 5 候補の層、`TechniqueManifest`（検査と辞書化）、`build_mixer`、合成の想起課題の学習と計測（`measure_backend`）、中間要素数の見積もり（`estimate_intermediate_elements`）、採用判定（`select_backend`）、CLI（`python3 tools/efficient_sequence/efficient_sequence.py`）。
- 未実装（依存先が必要な部分）は「未実装」の節を参照します。

## 候補と計算量

| backend     | 方式                                            | 1 層の計算量（T は系列長）  | 遠い過去     | 実装                               |
| ----------- | --------------------------------------------- | ---------------- | -------- | -------------------------------- |
| `softmax`   | 因果的 softmax attention（基準）                     | O(T²)            | 全部を直接見る  | `F.scaled_dot_product_attention` |
| `linear`    | linear attention（elu(x)+1 の特徴写像、k と v の外積を累積） | O(T·d²)。状態は固定サイズ | 累積の状態で見る | `causal_linear_attention`        |
| `chunked`   | 区間（chunk_size）の中だけの因果的 attention              | O(T·C)           | 区間をまたがない | `chunked_causal_attention`       |
| `memory`    | 過去の区間を平均で要約し、現在の区間は細かく見る                      | O(T·(T/P + P))   | 要約だけで見る  | `memory_compressed_attention`    |
| `recurrent` | チャネルごとの減衰率を持つ線形再帰（state-space 系）              | O(T) の逐次処理       | 減衰率で薄れる  | `DiagonalRecurrentMixer`         |

- `chunked` と `memory` は、dense 実装（マスクを全体に書いた式）と一致することを単体テストで確かめます。
- `recurrent` の減衰率は、-2 から 6 まで等間隔の初期値（a = sigmoid の値で約 0.12 から約 0.998）にして、短い記憶と長い記憶を両方持たせます。

## Technique Manifest

Preset manifest（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）と同じ項目名を使います。

| 項目                    | 内容                                                                 |
| --------------------- | ------------------------------------------------------------------ |
| id                    | Technique ID。英小文字・数字・ハイフン・アンダースコアのみ。既定は `sequence-<backend>`       |
| version               | 手法の版                                                               |
| kind                  | `technique` 固定                                                     |
| backend               | `softmax` / `linear` / `chunked` / `memory` / `recurrent` のいずれか    |
| compatible_games      | 対応ゲーム（既定 `mahjong`、`tetris`）。1 件以上                                 |
| required_capabilities | 必要な機能（既定 `sequence_history`）                                       |
| learning              | `trainable` 固定                                                     |
| config                | `d_model` `heads` `layers` `chunk_size` `pool_size` の正の整数。未知の項目は拒否 |

`TechniqueManifest.from_dict` は、キーの過不足、値の範囲、`d_model` が `heads` で割り切れることを検査し、不備は `ValueError` で拒否します。backend を変えても、学習と計測の手順は同じです。

## 既定値と根拠

| 項目                       | 値                                | 根拠                                               |
| ------------------------ | -------------------------------- | ------------------------------------------------ |
| d_model / heads / layers | 32 / 4 / 2                       | CPU でも数分で終わる大きさ。heads で割り切れる最小限の組                |
| chunk_size / pool_size   | 16 / 16                          | 区間の長さを同じにし、要約と区間内の細かい見方の span を揃える               |
| 学習率                      | 3e-3（AdamW）                      | 今回の想起課題の CPU 試行で、全候補の loss が有限のまま学習できた値          |
| 採用の精度の許容差                | 0.02                             | 保留 512 件の標準誤差は正解率 0.5 のとき約 0.022。約 1 標準誤差を同点とみなす |
| 不安定な候補                   | 1 ステップでも loss または勾配ノルムが有限でなければ除外 | 採用の前に、学習の安定性を満たすかを見る                             |

これらは比較の既定値です。Issue #248 の本計測は、Mahjong / Tetris の履歴データでの接続後に、系列長と学習量を大きくして行います。

## 計測の項目

`measure_backend` は次を返します。

- `accuracy`: 保留データでの正解率（`chance` は 1 / 語彙数）
- `finite_step_ratio` と `max_grad_norm`: 学習安定性（loss と勾配ノルムが有限だったステップの割合と最大値）
- `loss_head_mean` と `loss_tail_mean`: 先頭 10 ステップと末尾 10 ステップの loss の平均
- `latency_ms_fwd_bwd`: forward と backward の時間の平均（repeats 回）
- `peak_memory_bytes`: CUDA の時だけ測る。CPU では None
- `estimated_intermediate_elements`: 1 層の attention 中間テンソルの要素数の理論見積もり（VRAM の比較用。実測ではない。float32 なら × 4 がバイト数の目安）。式は次のとおり。softmax は N·H·T·T、linear は N·H·T·d_h²、chunked は N·H·T'·C、memory は N·H·T'·(B+P)（T' は区間で切り上げた長さ）、recurrent は N·T·D
- `param_count`: パラメータ数

## 合成課題の結果（参考）

課題は、先頭の記号を末尾の問いで答えさせる想起課題です（語彙 8、正解率の偶然の水準 0.125）。CPU で、系列長 32、200 ステップ、seed 0、保留 512 件で計測しました。これは合成課題の結果で、ゲームの強さの結論ではありません。

| backend   | 正解率   | 有限だったステップ | 末尾の loss | fwd+bwd（ms） |
| --------- | ----- | --------- | -------- | ----------- |
| softmax   | 1.000 | 100%      | 0.007    | 3.8         |
| linear    | 1.000 | 100%      | 0.009    | 10.5        |
| chunked   | 0.145 | 100%      | 2.074    | 12.2        |
| memory    | 0.498 | 100%      | 1.674    | 6.3         |
| recurrent | 0.143 | 100%      | 2.053    | 6.9         |

- 系列長 32 は区間 16 の 2 倍です。chunked は先頭の記号を見られないため偶然の水準になります。memory は現在の区間の記号と、要約に残る範囲だけで答えられるため、中間の値になります。
- recurrent が 200 ステップで学習できなかった原因（学習量、減衰率の初期値、学習率）は、まだ切り分けていません。
- 時間は小さい系列長の CPU での値で、候補の速さの比較としては、系列長を伸ばした計測が必要です。

## 採用判定

`select_backend` は、全ステップが有限の候補だけを対象にします。最も高い正解率から許容差（0.02）以内の候補を同点とみなし、その中で fwd+bwd の時間が最も短い候補を採ります。上の合成課題では `softmax` が採られ、`linear` が同点でした。判定の結果は採用の根拠として JSON に残ります。

## 検証

- 単体テスト: `python3 -I tests/efficient_sequence_test.py`（10 件。因果性、chunked と memory の dense 実装との一致、linear のループ実装との一致、manifest の拒否、backend の差し替え、採用判定、計測の動作、推定要素数の増え方、CLI の JSON 出力）
- 因果性は全 backend で、未来の入力を変えても過去の出力が変わらないことで確かめます。

## 未実装（依存先）

- Mahjong / Tetris の履歴での計測（依存: #245 の系列モデル基盤と、各ゲームの履歴 Adapter。未実装）。精度・latency・VRAM・学習安定性を、同じ課題で比べる本計測はこの依存の後に行います。
- GPU での VRAM の実測（依存: GPU のある実行環境。この作業の環境には GPU が無く、CPU で動かしました。CPU では `peak_memory_bytes` は None です）。CPU では `estimated_intermediate_elements` で代替して比べます。実測の合格基準は未定義です（下の「仕様不足」）。
- Technique Manifest の Preset カタログ登録（依存: #302 の手法ごとの Preset 登録。`tools/preset_catalog` へ登録する作業は、ここでは行っていません）。
- 系列長を伸ばした計測（T=1024 以上など）の既定の条件（未決定。CLI の `--seq-len` で指定すれば実行できます）。

## 仕様不足（推測で作らず飛ばした項目）

- Issue #248 の本文には完了条件の箇条書きがなく、「精度・latency・VRAM・学習安定性を Mahjong / Tetris で計測する」と「Technique Manifest で backend を差し替え可能にする」だけが書かれています。後者は実装済みです。前者の数値の合格基準（例: 精度の下限、latency や VRAM の上限）は仕様がないため作っていません。
- Mahjong / Tetris の本計測の評価条件（系列長の既定値、学習量、保留データの作り方）は未決定です。
- recurrent が合成課題の 200 ステップで学習できなかった原因（学習量、減衰率の初期値、学習率）は、切り分けの仕様がないため未着手です。

## 判断記録

- 候補は、Issue の 4 種（linear、recurrent state-space、chunked、memory compression）と基準の softmax を全部実装しました。実装の手間を理由に省いていません（D-07）。
- Preset の manifest と同じ項目名を使い、名前付き AI の名前には依存させませんでした（PRESET_CONTRACT_V1 の二層構造に合わせる）。
- ゲーム固有の入力は作らず、合成課題で計測しました。ゲームの履歴 Adapter は別の Issue の責務とし、ここでは作りません。
