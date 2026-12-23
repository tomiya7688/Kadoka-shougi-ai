# Continual Learning Retention v1

- 目的: 新しい世代の学習で古い戦略を忘れないための、世代記録・忘却の検出・過去局面の再生量の純粋な計算を定義します。
- 状態: 一部実装（純粋部分のみ。学習の実行と対局評価への接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)、Issue #270

## 要約

`tools/continual_learning/retention.py` は、世代ごとの評価値（勝率）を記録し、最新世代の値が直近の最良からどれだけ下がったかを求め、下がりすぎていれば学習データに古い局面を一定割合で混ぜる量を計算します。学習は走らせず、数値だけを返します。閾値には既定値がなく、呼び出し側が必ず指定します。

## 目的と範囲

- 解決する問題: Issue #270 の「世代更新・新 dataset 追加で catastrophic forgetting を起こさない」ための判断材料を、学習の前に機械的に求めます。
- 対象（実装済み）: 世代記録の型と追加、直近の最良の選択、低下量と忘却の判定、過去局面の割合の計算、追加行数の計算、およびそれらを一度に行う `plan_replay`。
- 対象外（未実装）:
  - 学習の実行と、過去局面を実際に学習データへ混ぜる処理（依存: 学習基盤）。
  - 旧世代との対局、rare style、specialist benchmark による評価（依存: 対局評価）。評価値は呼び出し側が渡します。
  - distillation、regularization、parameter isolation の候補。この版では扱いません。
  - 既存の `tools/learning_core/curriculum.py` の段階学習（軽量から公式への再提示）は変更しません。

## 既存実装との関係

- 段階学習の再提示割合 `light_replay_ratio`（`build_two_stage_plan`）と同じく、再提示の割合は 0 以上 1 未満の値で表します。本モジュールは忘却量からその割合を決める別の純粋関数で、既存の段階学習の計画には接続しません。
- 有理数で比較する方針は `tools/league_learning/adoption_gate.py` と同じです。
- 「#557 の pure_continual_learning」は、本リポジトリの `tools/` に実装が見当たらず（カタログ上の未実装）、再利用できる部品がありませんでした。

## データ

| 型                  | フィールド                          | 制約                                              |
| ------------------ | ------------------------------ | ----------------------------------------------- |
| `GenerationRecord` | `generation`                   | 0 以上の整数                                         |
|                    | `value`                        | 0 以上 1 以下の Fraction（勝率）。int も受け付け Fraction に揃える |
|                    | `games`                        | 1 以上の整数（評価に使った局数）                               |
| `ForgettingReport` | `latest`、`reference`           | 最新世代と、比較の基準になった直近の最良                            |
|                    | `drop`                         | 低下量。基準の値 − 最新の値。負なら改善                           |
|                    | `forgotten`                    | `drop` が許容量を超えたら真                               |
| `ReplayPlan`       | `report`、`share`、`replay_rows` | 判定結果、過去局面の割合、追加行数                               |

世代記録は世代番号の昇順のタプルで扱います。`append_record` は同じ世代や古い世代の追加を拒否します。

## 計算

1. 直近の最良（`best_reference`）: 最新世代を除く直前 `window` 世代のうち、`value` が最大の記録を選びます。同点は新しい世代を選びます。記録が 2 件未満なら拒否します。
2. 忘却の判定（`detect_forgetting`）: `drop = 直近の最良の value − 最新の value` を求めます。`drop > tolerance` のときだけ忘却とします。`drop == tolerance` は許容側です。
3. 再生の割合（`replay_share`）: `drop <= tolerance` なら 0 です。超えた分を `saturation_drop` までの幅で 0 から 1 に比例させ、`max_share` を掛けます。
4. 追加行数（`replay_row_count`）: 新しい行数を `new_rows` とすると、`floor(new_rows × share ÷ (1 − share))` 行を過去局面から追加します。これで過去局面が全体に占める割合が `share` になります（切り捨てのため、わずかに下回ります）。

## 引数の制約

| 引数                | 制約                | 理由                  |
| ----------------- | ----------------- | ------------------- |
| `window`          | 1 以上の整数           | 比較する世代が無いと基準を決められない |
| `tolerance`       | 0 以上              | 負の許容量は意味を持たない       |
| `saturation_drop` | `tolerance` より大きい | 幅が 0 だと比例計算ができない    |
| `max_share`       | 0 以上 1 未満         | 1 だと追加行数が発散する       |
| `new_rows`        | 0 以上の整数           | 行数                  |

## 値の決め方

- 閾値（`window`、`tolerance`、`saturation_drop`、`max_share`）には既定値を置きません。`adoption_gate` の `--min-gain` と同じく、呼び出し側が必ず指定します。
- 具体的な値は、学習基盤と対局評価が接続される #270 の後続作業で、実験の結果から決めます。この版のテストは計算の正しさだけを確かめ、運用の値は定めません。

## 失敗の扱い

- 型や範囲が不正な引数は `TypeError` または `ValueError` で拒否します。
- 比較する過去世代が無い場合は `ValueError` にします。判定不能を忘却なしとは扱いません。

## テスト

- `tests/continual_learning/retention_test.py`（CTest 名 `continual_retention_test`）で、記録の検査、追加順、直近の最良（window と同点の扱い）、忘却の境界、再生割合の比例と上限、追加行数の切り捨てと、統合関数の結果を確かめます。
