# Forgetting-aware Replay v1

- 目的: 局面ごとに「忘れかけているか」を数値で表し、忘れかけた局面を再学習の材料へ優先して戻す純粋な規則を定義します。
- 状態: 現行（v1、純粋部分のみ）
- 最終確認日: 2026-12-23
- 関連: [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)、[再評価Priority Sampler v1](../ai/RELABEL_PRIORITY_SAMPLER_V1.md)

## 要約

`tools/league_learning/forgetting_replay.py` は、局面ごとの「過去最高の正答率からの低下量」と「最終学習からの経過」から忘却度を計算します。忘却度が閾値以上の局面を、忘却度の高い順に上限件数まで選びます。選んだ件数から、再学習での再生割合を計算します。学習の実行と局面の収集は行いません。昔は正答できたが今は外している局面だけを優先し、最初から正答できなかった局面（単純な hard example）は選ばない点が目的です。

## 目的と範囲

- 解決する問題: Issue #271 の「昔は正しかったが現在忘れた」局面を、再学習の材料へ優先して戻すための判定規則を作ります。
- 対象: 忘却度の計算、忘却度の高い局面の選択（上限件数つき）、選んだ局面の再生割合の計算。
- 対象外（未実装）:
  - 学習の実行（依存: 学習基盤）。再生割合を学習データの混ぜ方へ接続する作業もここに含みます。
  - 局面の収集と、過去 sample の loss・value・policy・confidence の定期監査（依存: 局面収集）。
  - forgetting event count、historical best margin、current regression、source diversity の追加指標。本 v1 は低下量と経過の 2 つだけを使います。

## 入力

局面 1 件は次の 4 項目を持つ辞書です。

| 項目                     | 型            | 意味                  |
| ---------------------- | ------------ | ------------------- |
| `position_id`          | 空でない文字列      | 局面の識別子。一覧内で重複させません。 |
| `cycles_since_trained` | 整数（0 以上）     | 最終学習から経過した学習サイクル数。  |
| `best_accuracy`        | 数（0 以上 1 以下） | 過去最高の正答率。           |
| `current_accuracy`     | 数（0 以上 1 以下） | 現在の正答率。             |

bool、有限でない数、範囲外の値、項目の欠落はエラーにします。

## 忘却度

- 低下量: `drop = max(0, best_accuracy - current_accuracy)`

- 時間要素: `time_factor = min(1, cycles_since_trained / ELAPSED_FULL_CYCLES)`

- 忘却度: `forgetting = drop * time_factor`（0 以上 1 以下）

- 学習直後（経過 0）の局面は忘却度 0 です。まだ忘れていないものとして扱います。

- 過去最高より現在が高い局面（低下なし）は忘却度 0 です。

- `ELAPSED_FULL_CYCLES = 10` は Issue #271 で決めた既定値です。既存の対応する値がないため、実データで調整します。

## 選択規則

`select_forgetting_positions(positions, max_count, min_forgetting)` は次の順で選びます。

1. `max_count`（0 以上の整数）と `min_forgetting`（0 以上 1 以下）を検査します。
2. 各局面の忘却度を計算し、`position_id` の重複を拒否します。
3. 忘却度が 0 より大きく、かつ `min_forgetting` 以上の局面だけを残します。
4. 忘却度の高い順に並べ、同点は `position_id` の昇順にします。
5. 先頭から `max_count` 件を返します。

`max_count` と `min_forgetting` には既定値を置きません。呼び出し側が必ず指定します。

## 再生割合

`replay_share(replay_count, regular_count, max_share)` は次の式で再生割合を求めます。

- `share = min(max_share, replay_count / (replay_count + regular_count))`

- `replay_count` は選んだ忘れかけた局面の件数、`regular_count` は通常の局面の件数です。

- `max_share` は上限割合（0 以上 1 以下）です。通常の局面が再生で埋もれないように制限します。

- 両方の件数が 0 のときはエラーにします。

- 戻り値は [curriculum](../../tools/learning_core/curriculum.py) の `light_replay_ratio` と同じ 0 以上 1 以下の割合として扱えます。ただし、この v1 では接続しません（学習基盤の依存）。

## 関数と戻り値

| 関数                            | 戻り値                                            |
| ----------------------------- | ---------------------------------------------- |
| `forgetting_score`            | 忘却度（float）                                     |
| `select_forgetting_positions` | `position_id` と `forgetting` を持つ辞書の並び（忘却度の高い順） |
| `replay_share`                | 再生割合（float）                                    |

入力エラーは `ReplayError`（`ValueError` の派生）で示します。

## 既存実装との関係

- 再生割合の表現は、`tools/learning_core/curriculum.py` の `light_replay_ratio` と `Group.keep_ratio` の割合の意味に合わせました。
- 選択の方式は、`tools/priority_sampler` の確率的な抽選（信頼度の帯と重み）とは別です。本規則は忘却度による決定的な上位選択なので、そのまま流用せず、新しく定義しました。
- `pure_continual_learning`（[#557](../development/PURE_43_CANDIDATE_SPEC.md)）は、このリポジトリの `tools` に実装がないため、再利用できる replay 実装はありませんでした。

## テスト

- `tests/league_learning/forgetting_replay_test.py` は、忘却度の計算、学習直後と低下なしが 0 になること、hard example だけが選ばれないこと、忘却度の高い順と上限件数、閾値、再生割合の上限と例外を検査します。

## 失敗時の扱い

- 入力が不正なら `ReplayError` を送出し、何も選びません。学習の起動や局面の収集は行いません。
