# League Learning Cycle v1

- 目的: Issue #428 の「リーグ対戦から各 AI を学習させる」ループを、部品ごとの役割・完了条件の状態・依存先で整理します。
- 状態: 一部実装（#428）。学習の起動と、Dataset Registry への登録は未実装です（依存は本文の表に書きます）。
- 最終確認日: 2026-12-26
- 関連: [League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)、[Learning Cycle Record v1](LEARNING_CYCLE_RECORD_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[Learning Profile v1](LEARNING_PROFILE_V1.md)、[Dataset Registry v1](DATASET_REGISTRY_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)

## 要約

学習の1サイクルは「対局 → データ → 学習 → 比較 → 採用か差し戻し → 記録」の順に進みます。順序・契機・採用判定（安全指標つき）・枠・時間上限・記録の部品と、契機に従って学習コマンドを枠の中で起動する経路（`cycle_launch.py`）は実装済みです。ただし、AI ごとの学習コマンドの選定、Registry への登録は未実装です。このため、Issue #428 の完了条件のうち 3 サイクルの実測（完了条件 5）は未実施です。学習は本作業では実行していません。

## 部品と役割

| 部品 | 役割 | 状態 |
| --- | --- | --- |
| `tools/league_dataset/export_games.py` | games.jsonl から学習用の対局データとマニフェストを書き出す | 実装済み |
| `tools/learning_core/registry_entry.py` | マニフェストを Dataset Registry の登録項目へ変換し、規則を検査する | 変換まで実装。C++ への登録は未実装（依存: 下の表の 1） |
| `tools/learning_core/cycle_launch.py` | 契機の判定が真のときだけ、呼び出し元が渡す学習コマンドを枠の中で起動し、結果を 1 行記録する | 実装済み（コマンドの選定は未接続。依存: LEARNING_PROFILE_V1） |
| `tools/learning_core/learn_cycle.py` | 段階の順序、契機の判定、安全指標つきの採用判定、サイクル記録の組み立て | 実装済み |
| `tools/league_learning/learning_trigger.py` | 対局数の累計から、学習を起動すべきかを判定する | 実装済み（起動はしない） |
| `tools/league_learning/adoption_gate.py` | 学習前後の summary.json から、目的の指標1つで採用か差し戻しを判定する。`--guard` で安全指標の悪化の上限も見る | 実装済み（安全指標の既定の組は未接続。依存: LEARNING_PROFILE_V1） |
| `tools/league_learning/learning_cycle_record.py` | データセット・チェックポイント ID・採用判定を、入力の SHA-256 つきの記録にする | 実装済み |
| `tools/learning_core/learn_slot.py` | 学習を1件ずつ、指定したコアに固定して実行する枠（flock・taskset・nice） | 実装済み |
| `tools/learning_core/time_limit.py` | 学習コマンドを時間上限付きで実行する | 実装済み |

## 完了条件の状態

| 完了条件 | 状態 | 根拠と残件 |
| --- | --- | --- |
| 1. 対局結果を学習データとして保存できる | 実装済み（Registry 登録は未実装） | export_games.py で保存する。Registry への登録は未実装（依存: 未採番。Registry の CLI 化）。registry_entry.py で登録項目への変換まで行う |
| 2. 終局ごと・N 局ごとの契機が動く | 判定と起動経路は実装済み（AI ごとの接続は未実装） | learning_trigger.py と learn_cycle.should_trigger が判定し、cycle_launch.launch_if_due が学習コマンドを起動する。どの AI のどのコマンドを渡すかは未接続（依存: 各 AI の学習器の選定。LEARNING_PROFILE_V1）。リアルタイムは後続 |
| 3. 学習前後を同一条件で比べ、悪化した更新を採用しない | 部分実装 | adoption_gate.py の `--guard` で安全指標の悪化の上限を判定に加えた（judge_guards）。learn_cycle.decide_adoption も安全指標を見る。AI ごとの安全指標と許容量の既定値は未接続（依存: 各 AI の採用判定式。LEARNING_PROFILE_V1 の学習プロファイル） |
| 4. 使ったデータセットとチェックポイントを記録する | 実装済み | learning_cycle_record.py が dataset_id、games_file_sha256、checkpoint_id、入力の SHA-256 を記録する。チェックポイントの実体の保存は CHECKPOINT_MANAGER_V1 の範囲（依存: #325） |
| 5. 1 つの AI で 3 回以上のサイクルを回し、結果を Issue に書く | 未実施 | 学習の実行が必要（依存: 2 と 3 の接続、学習器の選定）。本作業では学習を実行していません |
| 6. 学習の時間・計算資源の上限を設定で指定できる | 実装済み | time_limit.py は環境変数 KADOKA_LEARN_TIME_LIMIT_SEC で指定する。learn_slot.py はコアと枠を環境変数で指定する |

## 未実装（依存: 表の番号）

1. Dataset Registry への登録: registry_entry.py の出力を、C++ の DatasetRegistry::add に渡す CLI が必要です。依存: 未採番（Registry の CLI 化の Issue を作成してから対応します）。
2. 学習の自動起動の接続: cycle_launch.launch_if_due で起動経路は実装済み。AI ごとの学習コマンドの選定と、リーグの対局終了からの呼び出しは未実装（依存: AI ごとの学習器の選定。LEARNING_PROFILE_V1）。
3. 安全指標の既定の組の接続: `--guard` は実装済み。AI ごとの安全指標と許容量を学習プロファイルから渡す処理は未実装（依存: AI ごとの採用判定式。LEARNING_PROFILE_V1）。
4. リアルタイムの契機: 対局の終了を待たずに判定する仕組み（LEAGUE_LEARNING_TRIGGER_V1 の後続）。

## 仮の値

値の根拠が本文に無いため、次の値は仮の値です。実測で決めます。

| 値 | 既定値 | 場所 | 扱い |
| --- | --- | --- | --- |
| 学習の時間上限（秒） | 3600 | `DEFAULT_TIME_LIMIT_SEC`（time_limit.py） | 仮の値（#428）。環境変数で上書きできる |
| 枠の取得を待つ秒数 | 600 | `DEFAULT_LOCK_WAIT_SEC`（learn_slot.py） | 仮の値（#428） |
| N 局ごとの局数 | 50 | `DEFAULT_EVERY_N_GAMES`（learn_cycle.py） | 仮の値（#428） |

## 既定の制約

- 学習は1件ずつ、1コアに固定して実行します（learn_slot.py）。同時に複数の学習を起動しません。
- 学習の入力には、学習に使う AI の設計に合うデータだけを使います（LEARNING_PROFILE_V1）。
- 評価は学習に使っていない対局で行います（LEAGUE_DATASET_EXPORT_V1 の role で分けます）。

## 検査

- `python3 -m pytest tests/learning_core tests/league_dataset tests/league_learning` で、部品の単体の検査を実行します。
- 学習の本体（重い計算）は検査に含めません。
