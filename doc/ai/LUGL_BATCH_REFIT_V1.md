# LUGL型 バッチ再学習 v1

- 目的: Issue #227 の、非incremental learner（LightGBM 等の GBDT）を Self-play に組み込む実験のうち、依存のない純粋部分の仕様を定めます。
- 状態: v1 純粋部分の実装（学習の実行・外部ライブラリ・Self-play 接続は未実装。達成状況は後述）
- 最終確認日: 2026-12-23

## 要約

LUGL は、局所的な表の更新と、全件を使うバッチ学習を分けて扱う方式です。GBDT のような非incremental learner は、新しい対局が来るたびに部分更新できないため、一定の周期で全件から作り直します。本書は、その周期の判定、対局単位の学習データの窓、学習器と対局源の口を定めます。実際の学習は起動しません。

## 構成

実装は `tools/league_learning/lugl_batch_refit.py` にあり、次の3つからなります。

| 部品               | 役割                                         | 依存                                                                                 |
| ---------------- | ------------------------------------------ | ---------------------------------------------------------------------------------- |
| `TrainingWindow` | 直近 `max_games` 局ぶんの学習データを、対局単位の FIFO で保持する | なし（純粋）                                                                             |
| `decide_refit`   | 周期の契機と最低サンプル数から、再学習するかを決める                 | 周期は [学習契機](../../tools/league_learning/learning_trigger.py) の `should_trigger` を使う |
| `refit_if_due`   | 判定が再学習ありのときだけ、窓の全サンプルで学習器の `fit` を1回呼ぶ     | 学習器の口（`LearnerProtocol`）                                                           |

`GameBlock`（対局ID と学習サンプル列）、`LearnerProtocol`（`fit` と `predict`）、`GameSourceProtocol`（`iter_games`）は口です。

## 窓の規則

- 窓の単位は対局（`WINDOW_UNIT = "games"`）です。対局の途中で切らず、古い対局から丸ごと捨てます。
- 同じ `game_id` の二重追加は拒否します。同じ対局の学習データが窓に二重に入らないようにするためです。
- 窓から捨てられた `game_id` は、窓から消えたものとして再び追加できます。
- 窓の全サンプルは古い対局から新しい対局の順に並べ、学習器へ渡します。

## 再学習の判定

判定は次の順で行います。

1. `learning_trigger.should_trigger` で周期の契機（`per_game` または `every_n`）を見ます。契機が無ければ再学習しません。
1. 契機があっても、窓のサンプル総数が `min_samples` 未満なら再学習しません。
1. 両方を満たしたときだけ再学習します。

`min_samples` と `every_n` は呼び出し側が指定します。この層は既定値を持ちません。

## 失敗の扱い

- 学習器の `fit` が `None` を返した場合は失敗として `RefitError` を送出し、前回再学習の累計を進めません。モデルなしの成功扱いを防ぐためです。
- 窓の上限、対局IDの空・重複、判定の入力の不正は `RefitError`（`ValueError` の派生）で拒否します。

## 完了条件の達成状況（Issue #227）

- 達成: バッチ再学習の周期、学習データの窓の管理、再学習の判定の式を実装し、`tests/league_learning/lugl_batch_refit_test.py` で検査しています。
- 未達（依存待ち）:
  - Shougi handcrafted features + GBT、Othello、Mahjong の各ゲームの学習: 学習器の実装（LightGBM 等の外部ライブラリ導入の判断が必要）と、各ゲームの特徴量の抽出が前提です。
  - NN teacher から GBT への蒸留の比較: 学習器の実装と、教師モデルの出力の接続が前提です。
  - GTX1080 での CPU 学習 baseline の計測: 学習の実行（重い学習は 1 件ずつの順次実行）が前提で、この担当では扱いません。
  - Self-play 側の対局源の接続: `GameSourceProtocol` の実装が前提です。

## 関連

- [学習契機（learning_trigger）](../../tools/league_learning/learning_trigger.py): 周期の契機の判定。
- [Issue #227 の仕様要約](../ai_catalog/ISSUES_251-203.md): Issue カタログの記録。
