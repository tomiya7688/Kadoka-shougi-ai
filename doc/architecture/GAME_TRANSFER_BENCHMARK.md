# ゲーム横断AI移植ベンチマーク（Game Transfer Benchmark）

- 状態: 現行（純粋部分の実装あり。ゲーム別 Adapter は未実装）
- 目的: 他ゲームで効いた手法が、移植先のゲームでも効くかを定量評価する共通の実験 manifest、結果 schema、集計、#77 への Review 記録の流れを定めます。
- 関連 Issue: #214（本体）、#205（親）、#77（横展開 Review 記録）
- 最終確認日: 2026-12-23

> 要約: 手法ごとに、baseline と technique-added の差をゲームごとに測ります。rating と score はゲーム間で直接比べません。両腕は同じ計算予算と同じ seed・設定版で動かし、失敗した試行も除外せず記録します。実装は `kadoka_shogi_transfer_benchmark`（`tools/transfer_benchmark/`）にあり、Adapter の口（`TransferAdapter`）と純粋な検証・集計・計画だけを持ちます。

この文書が日本語の正本です。

## 方針

- rating と score はゲーム間で直接比較しません。集計は必ずゲーム単位で行い、ゲームをまたぐ平均は作りません。
- 評価は baseline と technique-added の差分（同じ seed の対応づけ）で行います。
- 両腕に同じ計算予算（`ComputeBudget`）を適用します。試行の使用量が予算を超えれば不正な記録として拒否します。
- seed・設定の識別子・設定の版（`config_version`）を manifest に固定し、同じ入力で結果が再現するようにします。
- 失敗した移植も結果として保存します。欠損は `Failed` の記録として残し、黙って除外しません。

## 実験 manifest

`ExperimentManifest` は1つのゲーム・1つの手法の実験条件を固定します。

| フィールド | 内容 |
| --- | --- |
| `experiment_id` | 実験の識別子（空は不可） |
| `game_id` | 対象ゲーム（`shougi`, `chess`, `othello`, `mahjong`, `tetris`） |
| `technique` | 手法の系統（`alpha_beta`, `mcts`, `td_value`, `uncertainty_routing`, `beam_value`, `opponent_modeling`） |
| `config_id` / `config_version` | 設定の識別子と版（空は不可） |
| `budget` | 両腕に適用する計算予算（`unit` と `amount`。`amount` は0不可） |
| `seeds` | 使う seed の一覧（空と重複は不可） |
| `score_unit` | ゲーム固有の得点の単位（空は不可） |

`validate_manifest` が上記の検査を行い、違反は `std::invalid_argument` にします。

## 結果 schema

1試行（seed と腕の組）を1件の `TrialRecord` にします。JSON に書くときは次の形です。

```json
{
  "experiment_id": "exp-001",
  "game_id": "othello",
  "seed": 3,
  "arm": "technique_added",
  "outcome": "Failed",
  "score": 0.0,
  "compute_used": 1000,
  "failure_reason": "timeout"
}
```

- `outcome` が `Completed` のときは `score` が有限値で必要です。`Failed` のときは `failure_reason` が必要です。
- `compute_used` は予算の `amount` を超えてはいけません。

## 集計

`summarize` は seed ごとに両腕を対応づけ、次の値を `GameSummary` に作ります。

- `pairs_total`: manifest の seed 数
- `pairs_compared`: 両腕が `Completed` で差を計算できた seed 数
- `failed_pairs` / `failure_rate`: どちらかの腕が `Failed` の seed 数と割合（除外せず数えます）
- `mean_difference`: 比較できた差（technique_added − baseline）の平均
- `standard_error`: 標本標準偏差を √n で割った値（比較数が2未満なら未測定）
- `win_rate`: 差が正になった割合

比較できる seed が無いときは、平均差・標準誤差・勝率を未測定（空）にします。

## 判断の下書きと #77 への記録

`suggest_decision` は `DecisionPolicy` の閾値で「採用」「不採用」「保留」の下書きを決めます。

- 比較数が `min_pairs` 未満、または失敗率が `max_failure_rate` を超えるなら保留です。
- 平均差が `z_threshold` 倍の標準誤差以上に正なら採用、負なら不採用です。
- それ以外は保留です。

`make_review_draft` は #77 の Review 記録の下書きを作ります。適用可能性（applicability）・ゲーム固有の制約・ライセンスは `pending_fields` に残し、人が埋めるまで確定しません。判断は下書きであり、最終判断は人が行います。

## 初期マトリクス

`initial_matrix` は #214 の初期マトリクスを返します（19セル）。`plan_matrix` は利用可能なゲームの一覧を受け取り、実行可能なセルと待ちのセル（`blocked_by` に不足している `game_id`）に分けます。依存の有無は利用可能なゲームの一覧で判断し、Issue 番号の言及だけでは依存とみなしません。

| 手法 | 対象ゲーム |
| --- | --- |
| Alpha-Beta | shougi, chess, othello |
| MCTS | shougi, othello, chess, mahjong |
| TD/Value | 全5ゲームの候補 |
| Uncertainty routing | 全5ゲームの候補 |
| Beam+Value | tetris（他ゲームへの応用は実験後に追加） |
| Opponent modeling | mahjong（対戦ゲームへの応用は検討後に追加） |

## Adapter の口

`TransferAdapter` は、ゲームごとの Adapter が実装する口です。`game_id()` と `run_trial(manifest, seed, arm)` を持ちます。`run_trial` は失敗を例外ではなく `Failed` の `TrialRecord` として返します。本モジュールは具体的な Adapter を持ちません。

## 仮の値

| 項目 | 既定値 | 根拠 |
| --- | --- | --- |
| `DecisionPolicy::min_pairs` | 30 | 仮の値（#214）。実験で見直す |
| `DecisionPolicy::max_failure_rate` | 0.2 | 仮の値（#214）。実験で見直す |
| `DecisionPolicy::z_threshold` | 2.0 | 仮の値（#214）。実験で見直す |

## 前提と未完了

- main には `TransferAdapter` の実装がありません。どのゲームのセルも、そのゲームの Adapter（手法ごと）が揃うまで実行できません。`plan_matrix` に渡す利用可能なゲームの一覧は、実装された Adapter の数に応じて増やします。
- 未接続のゲームは chess, othello, mahjong, tetris です。将棋は Adapter の実装が揃うまで同じく未接続です。
- 将棋の既存 AI と本モジュールの間の接続は未実装です。
- #205 の manifest との接続は未実装です。
- #77 の Review 記録テンプレートと記録先は未作成です。本モジュールは下書きの型だけを持ちます。
- 実際の学習・大規模な実験の実行は、この文書の範囲外です。

## 仕様不足（#214）

次の項目は依存先が未実装のため、本モジュールでは実装していません。推測で値や形式を入れず、依存先の決定を待ちます。

- #77 の Review 記録テンプレートと記録先（保存場所・項目の正式な形式）が未決定です。依存先: #77（open）。`make_review_draft` の `pending_fields` は、この決定後に項目名を合わせます。
- #209（AI Technique Manifest v1）との接続が未決定です。本モジュールの `ExperimentManifest` の項目と #209 の項目の対応づけが未定義です。依存先: #209。
- 手法カタログ #205 の子 Issue #208（Strategy / Trainer / Game Adapter 契約）が未実装のため、`TransferAdapter` の口は本文書の暫定形です。依存先: #208。

## テスト

`tests/transfer_benchmark_test.cpp`（ターゲット `kadoka_transfer_benchmark_test`）が次を検証します。

- 初期マトリクスの形と、利用可能なゲームによる待ちの分け方
- manifest と試行記録の検証（空・重複・予算超過・失敗理由の必須）
- seed ごとのペア差分、欠損と重複の拒否
- 失敗の数え上げ、平均差・標準誤差・勝率
- 比較不足時の未測定、判断の下書き、#77 の欠け項目
