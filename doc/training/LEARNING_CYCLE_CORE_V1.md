# Learning Cycle Core v1

- 目的: 学習サイクルの段階の順序、学習の契機の判定、学習前後の採用判定、学習コマンドの時間上限と枠（排他・コア固定）の仕様を定義します。
- 状態: 作成中（v1 の一部。学習本体と実測は未実施）
- 最終確認日: 2026-12-25
- 関連: [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[Learning Cycle Record v1](LEARNING_CYCLE_RECORD_V1.md)、[Learning Profile v1](LEARNING_PROFILE_V1.md)

## 要約

`tools/learning_core/` は、学習サイクルを1件ずつ安全に進めるための部品です。`learn_cycle.py` は段階の順序（games、dataset、train、compare、decide、record）、契機（終局ごと、N 局ごと）、採用判定を純粋な関数で提供します。`time_limit.py` は学習コマンドの時間上限を環境変数から読み、超えたら打ち切ります。`learn_slot.py` は学習の枠を flock で1件だけに限り、taskset で1コアに固定し、nice 19 で実行して結果を JSON 行に記録します。学習本体、GPU 学習、対局の実行は行いません。

## 目的と範囲

- 解決する問題: Issue #428 の完了条件 2（契機）、3（前後比較と悪化の不採用）、6（時間・計算資源の上限の設定）の土台を作ります。
- 対象: 段階の順序の検査、契機の判定、採用判定、時間上限の読み取りと打ち切り、学習の枠（排他ロックとコア固定）、結果の JSON 行への記録。
- 対象外: 学習の起動そのもの、対局の実行、学習前後の対局の生成、リアルタイムの契機（後続の単位 C）、3 サイクルの実測（完了条件 5）。

## 段階と契機

- 段階は次の順で進みます。飛ばし、重複、逆順はエラーにします。
  1. `games`: 対局結果を得る
  2. `dataset`: 学習データを作る
  3. `train`: 学習する
  4. `compare`: 学習前後を同じ条件で比べる
  5. `decide`: 採用か差し戻しかを決める
  6. `record`: 記録を書く
- 契機は `game_end`（終局ごと）と `every_n`（N 局ごと）です。`realtime` は本仕様では判定しません（偽を返します）。
- `every_n` の N は必須で、既定値は置きません（「仕様不足（#428）」節の 1 を参照）。

## 採用判定（学習の仕組みの内部関数）

- `decide_adoption` は、目的指標が学習前より大きく、安全指標が学習前から許容量以上に下がっていなければ `adopt`、それ以外は `revert` を返します。
- この判定は、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md) の CLI（`--metric`、`--min-gain`、`--min-games`、`undetermined`）とは別の規則です。どちらを採用するかは「仕様不足（#428）」節の 2 で決めます。

## 時間上限と枠

- 時間上限は環境変数 `KADOKA_LEARN_TIME_LIMIT_SEC`（秒、正の有限な数）で指定します。未設定なら暫定の既定値を使います（「仕様不足（#428）」節の 3）。
- 枠は `KADOKA_LEARN_LOCK`（既定は一時フォルダ内の `kadoka-learn-slot.lock`）の flock で1件だけに限ります。取れなければ待ち時間の後に `SlotBusyError` にします。
- コア番号は `KADOKA_LEARN_CORE`（既定 0）で指定し、`taskset -c <core> nice -n 19` で包んで実行します。
- 時間を超えたら直接の子プロセスを kill し、`timed_out` を真にします。孫プロセスは kill されない場合があるため、学習スクリプトは子を作らない前提です。

## 記録

- `run_in_slot` の結果（`exit_code`、`timed_out`、`elapsed_sec`、`core`、`lock_path`）は `append_result` で JSON 行として追記します。
- サイクルの記録（データセット ID、学習前後のチェックポイント、学習前後の指標、判定）は `build_cycle_record` が組み立てます。ファイルへの保存は [Learning Cycle Record v1](LEARNING_CYCLE_RECORD_V1.md) の CLI が行います。

## 仕様不足（#428）

次の項目は設計書に決まりがなく、コードの暫定値と既存の設計書が食い違っています。推測で決めず、ここに書いて Issue #428 で決めます。

1. **N 局ごとの既定値**: 既存の [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md) は既定値を置かないと定めています。`learn_cycle.py` は既定値を置かず、`every_n` を必須にしました。実測で既定値を決めるかは #428 で決めます。
2. **採用判定の規則**: `learn_cycle.decide_adoption` は「目的指標の厳密な改善と安全指標の許容量」で判定し、`--min-gain` と `undetermined` を持ちません。既存の Adoption Gate は `--metric` と `--min-gain` と `--min-games` で判定します。どちらを正本にするか、または統合するかが未決定です。現時点では `learn_cycle` を既存の CLI の代わりに使ってはいけません。
3. **時間上限の既定値**: `DEFAULT_TIME_LIMIT_SEC`（3600 秒）は暫定値です。学習の種類ごとの上限を、学習プロファイルのどこに書くかも未決定です。
4. **学習の枠のロックの場所**: 既定のロックは一時フォルダに置きます。複数のユーザーや複数のマシンで枠をどう共有するかは未決定です（クラウドに共有キューは無いため、現時点では単一マシンだけを想定します）。
5. **枠の待ち時間**: `DEFAULT_LOCK_WAIT_SEC`（600 秒）は暫定値です。

## Issue #428 の完了条件の状態

状態は、main とこの枝の実装、および試験の有無で判定しました（2026-12-25 時点）。

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| 1. 対局結果を学習データとして保存 | 部分 | `tools/league_dataset/export_games.py` が games.jsonl から `<dataset_id>.games.jsonl` とマニフェストを作ります（main）。学習器が読む npz 形式への変換は未接続です。 |
| 2. 終局ごと・N 局ごとの契機 | 部分 | `tools/league_learning/learning_trigger.py`（`per_game` / `every_n`）は判定のみです（main）。判定から学習を起動する接続は未実装です。本枝の `should_trigger` は別の名前の規則で、重複しています（仕様不足 2）。 |
| 3. 学習前後の比較と悪化の不採用 | 部分 | `tools/league_learning/adoption_gate.py` が summary.json を比べて採用・棄却を出します（main）。本枝の `decide_adoption` は別の規則で、正本は未決定です（仕様不足 2）。 |
| 4. データセットとチェックポイントの記録 | 部分 | `tools/league_learning/learning_cycle_record.py` が記録を作ります（main）。本枝の `build_cycle_record` と統合するかは未決定です。 |
| 5. 1 AI で 3 サイクル以上の実測 | 未着手 | 学習器 `tools/learning_core/trainer.py`（main）は存在しますが、リーグのデータを入力に接続していません。実測はまだ行っていません。 |
| 6. 学習の時間・計算資源の上限を設定で指定 | 部分 | 本枝の `time_limit.py` と `learn_slot.py` が環境変数で時間上限と1コア固定を指定します。既定値は暫定です（仕様不足 3・5）。 |

## 未対応

- 学習本体の起動: `tools/learning_core/trainer.py`（main）の `train` は存在しますが、リーグの対局データ（jsonl）からの入力と、本枠（`run_in_slot`）からの起動はまだ接続していません。
- 対局の実行と、学習前後の対局の生成: usi_match の runner と接続する後続の作業です。
- リアルタイムの契機: 後続の単位 C です。
- 3 サイクルの実測と Issue への結果記録（完了条件 5）: 上の接続が済むまで未実施です。
