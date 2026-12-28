# Learning Cycle Core v1

- 目的: 学習サイクルの段階の順序、学習の契機の判定、学習前後の採用判定、学習コマンドの時間上限と枠（排他・コア固定）の仕様を定義します。
- 状態: 作成中（v1 の一部。学習本体と実測は未実施）
- 最終確認日: 2026-12-28
- 関連: [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[Learning Cycle Record v1](LEARNING_CYCLE_RECORD_V1.md)、[Learning Profile v1](LEARNING_PROFILE_V1.md)

## 要約

`tools/learning_core/` は、学習サイクルを1件ずつ安全に進めるための部品です。`learn_cycle.py` は段階の順序（games、dataset、train、compare、decide、record）、契機（終局ごと、N 局ごと）、採用判定を純粋な関数で提供します。`time_limit.py` は学習コマンドの時間上限を環境変数から読み、超えたら打ち切ります。`learn_slot.py` は学習の枠を flock で1件だけに限り、taskset で1コアに固定し、nice 19 で実行して結果を JSON 行に記録します。`learn_update.py` は勾配法の更新式、学習率（BB 式と Armijo 条件）、安全指標の許容量（雑音からの推定）を、データから決めます。学習本体、GPU 学習、対局の実行は行いません。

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

## 更新式と学習率・許容量の推定（Issue #428）

`learn_update.py` は、損失 L(θ) を最小化する勾配法の1ステップと、その学習率・安全指標の許容量を、固定の値を置かずにデータから推定します。

- 更新式: θ ← θ − lr × 勾配。引数の配列は変えず、新しい配列を返します。
- 初期の学習率（前回の情報が無い最初の1歩）: `1 / |勾配|`。移動量が長さ 1 になる、スケールに依らない推定です。
- 2回目以降の学習率: Barzilai-Borwein 式 `(s·s) / (s·y)`（s はパラメータの変化、y は勾配の変化）。曲率の逆数の推定で、`s·y` が正でなければ初期式に戻します。
- 後退探索（Armijo 条件）: 学習率を半分ずつ縮め、`L(新) < L(旧)` かつ `L(新) ≤ L(旧) − c × lr × |勾配|²` を満たす最初の学習率で採用します。満たさなければ θ を変えず、不採用を返します（上限は 60 回）。`c = 1e-4` と縮小率 `0.5` は Nocedal & Wright の標準値で、学習結果から調整していません。
- 安全指標の許容量: 学習していない同じチェックポイントを、同じ条件で繰り返し測った値の標本標準偏差 × `k`（`k = 2`、正規分布の約 95% の慣習）で推定します。`guards_from_noise` が `decide_adoption` の `guards` を作ります。測定が 2 件未満なら推定できないため、エラーにします。

この節の推定は、学習の仕組みの部品です。実際の損失・測定の値は学習本体（未実装）から得るため、3 サイクルの実測（完了条件 5）は未実施です。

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
6. **学習率と許容量**: 固定値は置かず、`learn_update.py` の推定（BB 式、Armijo 条件、雑音の標準偏差）で決めます。残るのは推定の係数 `k = 2` と Armijo の `c = 1e-4`、縮小率 `0.5` の 3 つで、いずれも統計・最適化の標準値です。学習本体の実測で妥当性を確かめるまで、この節の採用は未確認です。

## 完了条件の判定（Issue #428、2026-12-28 時点）

main の既存部品（`tools/league_dataset`、`tools/league_learning`）と、このブランチの `tools/learning_core` を合わせて判定しました。判定は実装と試験の有無に基づき、学習の実測は含みません。

| 完了条件 | 判定 | 根拠 | 未解決・依存先 |
|---|---|---|---|
| 1. 対局結果を学習データとして保存する | 一部 | `tools/league_dataset/export_games.py`（games.jsonl から学習データと manifest を作る） | Dataset Registry への接続が未実施（単位 A） |
| 2. 終局ごと・N 局ごとの契機が動く | 一部 | `tools/league_learning/learning_trigger.py`（per_game、every_n）、`learn_cycle.should_trigger` | 契機で学習サイクルを起動する部分が無い。N の既定値は仕様不足 1 |
| 3. 学習前後を同じ条件で比べ、悪化した更新を採用しない | 一部 | `tools/league_learning/adoption_gate.py`（1 指標の改善判定）、`learn_cycle.decide_adoption`（安全指標の許容量） | 同一条件の対局の自動生成が未実施（usi_match との接続）。判定規則の統合は仕様不足 2 |
| 4. 使ったデータセットとチェックポイントを記録する | 達成（部品） | `tools/league_learning/learning_cycle_record.py`、`learn_cycle.build_cycle_record` | 実サイクルの記録は完了条件 5 の後 |
| 5. 1 つの AI で 3 回以上の学習サイクルを回す | 未実施 | 学習本体が main に無い（`reference_trainer` は煙試験のみ） | 依存: 学習本体。関連 Issue は [#43](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/43) と [#100](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/100)。実学習を担当する Issue は未確認 |
| 6. 学習の時間・計算資源の上限を設定で指定できる | 達成 | `time_limit.py`（`KADOKA_LEARN_TIME_LIMIT_SEC`）、`learn_slot.py`（flock、taskset、nice 19、`KADOKA_LEARN_CORE`） | 既定値 3600 秒と 600 秒は暫定（#428） |

重複について: `learn_cycle` の契機と採用判定は、main の `learning_trigger` と `adoption_gate` と同じ役割を持ちます。どちらを正本にするかは仕様不足 2 で決めるまで、既存の CLI を置き換えません。

## 未対応

- 学習本体（学習器の起動、GPU の使用）: 学習器（[Reference Trainer v1](REFERENCE_TRAINER_V1.md) など）と、学習基盤の runner が main に無いため、未実装です。
- 対局の実行と、学習前後の対局の生成: usi_match の runner と接続する後続の作業です。
- リアルタイムの契機: 後続の単位 C です。
- 3 サイクルの実測と Issue への結果記録（完了条件 5）: 学習本体が無いため未実施です。
