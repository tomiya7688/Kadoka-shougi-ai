# Learning Cycle Core v1

- 目的: 学習サイクルの段階の順序、学習の契機の判定、学習前後の採用判定、学習コマンドの時間上限と枠（排他・コア固定）の仕様を定義します。
- 状態: 作成中（v1 の一部。学習本体と実測は未実施）
- 最終確認日: 2026-12-28（#428 の起動部品と学習前後の設定の作成を追加）
- 関連: [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[Learning Cycle Record v1](LEARNING_CYCLE_RECORD_V1.md)、[Learning Profile v1](LEARNING_PROFILE_V1.md)

## 要約

`tools/learning_core/` は、学習サイクルを1件ずつ安全に進めるための部品です。`learn_cycle.py` は段階の順序（games、dataset、train、compare、decide、record）、契機（終局ごと、N 局ごと）、採用判定を純粋な関数で提供します。`time_limit.py` は学習コマンドの時間上限を環境変数から読み、超えたら打ち切ります。`learn_slot.py` は学習の枠を flock で1件だけに限り、taskset で1コアに固定し、nice 19 で実行して結果を JSON 行に記録します。`learn_update.py` は勾配法の更新式、学習率（BB 式と Armijo 条件）、安全指標の許容量（雑音からの推定）を、データから決めます。学習本体と GPU 学習は行いません。学習前後の対局は `tools/league_learning/compare_cycle.py` が実行します。

## 目的と範囲

- 解決する問題: Issue #428 の完了条件 2（契機）、3（前後比較と悪化の不採用）、6（時間・計算資源の上限の設定）の土台を作ります。
- 対象: 段階の順序の検査、契機の判定、採用判定、時間上限の読み取りと打ち切り、学習の枠（排他ロックとコア固定）、結果の JSON 行への記録。
- 対象外: 学習本体の実行、リアルタイムの契機（後続の単位 C）、3 サイクルの実測（完了条件 5）。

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
- この判定は、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md) の CLI（`--metric`、`--min-gain`、`--min-games`、`undetermined`）とは別の規則です。採用の正本は Adoption Gate の CLI とし、この関数は正本の判定には使いません（「仕様不足（#428）の決定」節の 2）。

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

## 仕様不足（#428）の決定

次の項目は、選べる案を比べて決めました。決定の根拠は各項の「根拠」に書きます。学習本体の実測で結果が変わる場合は、同じ項に Issue #428 を書いて再決定します。

1. **N 局ごとの既定値**: 決定: 既定値を置かず、`every_n` を必須にします。
   - 案 A: 既定値を置く（例: 10 局）。案 B: 必須にする。
   - 根拠: [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md) が既定値を置かないと定めています。既定値を決めるには学習の実測が要り、実測は学習本体（依存: #43）が無いと行えません。根拠の無い既定値は手抜き禁止の規則に反するため、案 B を採ります。
2. **採用判定の規則**: 決定: 採用の正本は [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md) の CLI（`adoption_gate.py`）とします。
   - 案 A: `learn_cycle.decide_adoption` を正本にする。案 B: Adoption Gate を正本にする。案 C: 両方を統合する。
   - 根拠: Adoption Gate は対局数が `min-games` に満たないとき `undetermined` を返し、少ない対局の雑音で採用しません。`decide_adoption` には対局数の下限が無く、雑音で採用しうるため、正本にしません。統合（案 C）は変更が大きく、学習本体の無い今は行いません。
   - 追加（#428、完了条件 3）: Adoption Gate に任意の `--guard <指標>=<許容量>` を加え、悪化量が許容量を超えた更新を `reject` にします。許容量は呼び出し側が決めて渡し、既定値は置きません。`decide_adoption` の許容量の規則（雑音からの推定）は、呼び出し側が `guards_from_noise` で作って渡す形で使います。案として、Gate の中で雑音から許容量を推定する案も比べましたが、測定の繰り返しを Gate が持つと入力の形が増えるため退けました。
   - 未解決: 許容量の値そのもの（`k = 2` を含む）は、学習本体の実測で妥当性を確かめるまで未確認です。
   - `learn_cycle.decide_adoption` は、この決定の後も正本の判定には使いません。
3. **時間上限の既定値**: 決定: 既定値は `DEFAULT_TIME_LIMIT_SEC`（3600 秒）のまま暫定とし、Issue #428 で実測して決めます。
   - 根拠: 学習の時間は学習本体が無いと測れません。測らずに値を変えると根拠の無い値になるため、既定値は変えません。学習の種類ごとの上限を学習プロファイルのどこに書くかは、学習プロファイルの設計（[Learning Profile v1](LEARNING_PROFILE_V1.md)）で決めます。
4. **学習の枠のロックの場所**: 決定: 既定は一時フォルダの `kadoka-learn-slot.lock` とし、単一マシンだけを対象にします。
   - 案 A: 一時フォルダ。案 B: リポジトリ内に置く。案 C: 共有の場所に置く。
   - 根拠: クラウドに共有キューは無く、同時に複数の学習を起動しない規則があります。単一マシンでは一時フォルダで十分です。複数マシンの共有は、共有キューの仕組みが決まった後に決めます。
5. **枠の待ち時間**: 決定: `DEFAULT_LOCK_WAIT_SEC`（600 秒）を暫定とし、Issue #428 で決めます。
   - 根拠: 学習 1 件の時間上限（項 3）と揃える必要がありますが、項 3 が未測定のため、先に値を決めません。
6. **学習率と許容量**: 決定: 固定値は置かず、`learn_update.py` の推定で決めます。残る係数（`k = 2`、Armijo の `c = 1e-4`、縮小率 `0.5`）は、統計と最適化の標準値として採ります。
   - 根拠: 標準値は学習結果に依らず、実測での調整は行いません。学習本体の実測で妥当性を確かめるまで、この節の採用は未確認です。

## Dataset Registry への接続（Issue #428）

`cycle_launch.py` は、書き出した学習データを [Dataset Content Manifest v2](DATASET_MANIFEST_V2.md) に公開してから学習します。`--registry-dir` と `--registry-cli` は必須で、既定値は置きません。

| 論点              | 採用                                                                                                     | 退けた案と理由                                                                             |
| --------------- | ------------------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------- |
| Python からの呼び出し  | C++ の CLI `kadoka_dataset_publish` が `ManifestRegistry::publish` を呼びます。                                | Python で保存形式を書き直す案は、漏洩検査と排他が二重になります。                                                |
| `game_id` などの不足 | `export_games.py` が manifest の `games` に `game_id` と `series_id` を足し、取り込み側が局数の一致を検査して、足りなければ公開せずに止めます。 | 取り込み側で止めるだけの案は、接続が常に失敗します。取り込み側で識別子を作る案は、書き出し後のデータに `opening_moves` が無く、連戦を判定できません。 |
| `game_id`       | 入力行の SHA-256 と同じ行の出現回数です。                                                                              | usi_match の `game` は実行ごとに 0 から始まります。行番号は、ファイルを連結すると変わります。                           |
| `series_id`     | 開始局面の手順（`opening_moves`）の SHA-256、無ければ `game_id` です。                                                   | 対局ごとにする案は、先後入替の組が学習と評価に分かれます。同じ開始局面は用途をまたいで使えなくなりますが、安全側を採ります。                      |
| 同じ内容の再公開        | 用途、利用条件、生成元、内容が一致する公開済みの ID を再利用します。                                                                   | 失敗にする案は、学習失敗後の再起動が、新しい対局が無い限り通りません。                                                 |

内容 hash の開始局面は `startpos` です（usi_match は常に平手の初期局面から指します）。出所は `self_play` だけです。出所ごとの上限（`verify_source_quota`）と、学習と評価の分離の事前検査（`verify_separation`）は呼んでいません。公開時の漏洩検査は行われます。

## 完了条件の判定（Issue #428、2026-12-28 時点）

main の既存部品（`tools/league_dataset`、`tools/league_learning`）と、このブランチの `tools/learning_core` を合わせて判定しました。判定は実装と試験の有無に基づき、学習の実測は含みません。

| 完了条件                         | 判定         | 根拠                                                                                                                                                                              | 未解決・依存先                                                                                                                                                                                                 |
| ---------------------------- | ---------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1. 対局結果を学習データとして保存する         | 達成（起動部品）   | `export_games.py`（学習データと manifest）、`registry_publish.py` と `kadoka_dataset_publish`（Dataset Registry への公開）。`cycle_launch.py` が学習の前に両方を実行します。試験 `cycle_launch_test`（CTest、Linux） | 依存先 [#547](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/547)（Content Manifest v2）。実際のリーグ対戦を使う実サイクルは完了条件 5 の後                                                                                   |
| 2. 終局ごと・N 局ごとの契機が動く          | 達成（起動部品）   | `tools/league_learning/cycle_launch.py` が契機判定（`learning_trigger.should_trigger`）→ 学習データの書き出し → 学習コマンドの枠内実行 → 成功時だけ累計を更新、の順に進めます。試験 `tests/league_learning/cycle_launch_test.py` | リアルタイムは後続の単位 C。学習コマンドは利用者が `--train-cmd` で指定し、既定値は置きません（学習本体は依存 #43）                                                                                                                                    |
| 3. 学習前後を同じ条件で比べ、悪化した更新を採用しない | 達成         | `tools/league_learning/compare_cycle.py` が対局、判定、記録、採用中の更新を続けて実行します。試験 `tests/league_learning/compare_cycle_test.py`（CTest、Linux）                                                | 実際の学習結果を使う比較は完了条件 5 の後。学習本体は依存 #43                                                                                                                                                                      |
| 4. 使ったデータセットとチェックポイントを記録する   | 達成（部品）     | `tools/league_learning/learning_cycle_record.py`、`learn_cycle.build_cycle_record`、`cycle_launch.py` の記録（dataset_id と実行結果を JSON 行で追記）                                            | 実サイクルの記録は完了条件 5 の後                                                                                                                                                                                      |
| 5. 1 つの AI で 3 回以上の学習サイクルを回す | 未実施（依存で停止） | 学習本体が main に無い（`reference_trainer` は煙試験のみ）                                                                                                                                      | 依存先: [#43](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/43)（AI作成ツール: Trainer 共通 I/F と reference trainer、open）。CI の煙試験は [#100](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/100)（open） |
| 6. 学習の時間・計算資源の上限を設定で指定できる    | 達成         | `time_limit.py`（`KADOKA_LEARN_TIME_LIMIT_SEC`）、`learn_slot.py`（flock、taskset、nice 19、`KADOKA_LEARN_CORE`）                                                                       | 既定値 3600 秒と 600 秒は暫定（#428、未測定）                                                                                                                                                                          |

重複について: `learn_cycle` の契機と採用判定は、main の `learning_trigger` と `adoption_gate` と同じ役割を持ちます。決定（「仕様不足（#428）の決定」節の 2）により、採用の正本は `adoption_gate` とし、`learn_cycle` の採用判定は既存の CLI を置き換えません。

## 起動の手順（Issue #428）

1. `tools/league_learning/cycle_launch.py` を `--policy per_game` または `--policy every_n --every-n N` で起動します。契機に達していなければ終了コード 1 で何も書きません。
2. 契機に達したら、学習データを `--out-dir` に書き、`--registry-cli`（`kadoka_dataset_publish`）で `--registry-dir` の Dataset Registry に公開します。公開を拒否されたら学習せず、終了コード 3 で止まります。成功したら `--train-cmd`（JSON 配列）を `taskset -c <core> nice -n 19` の枠内で実行します。時間上限は `KADOKA_LEARN_TIME_LIMIT_SEC` です。
3. 学習データの書き出し、Registry への公開、学習コマンドのすべてが成功したときだけ、状態 JSON の `last_trigger_total` を更新します。失敗（終了コード 3）では更新しないため、次の起動で再び契機になります。同じ `--dataset-id` は再利用できません（上書きしない規則）。別の ID で同じ内容を書き出し直した場合は、公開済みの ID を再利用し、記録の `registry_dataset_id` に残します。
4. 学習前後の比較は `compare_cycle.py` で自動化します（次の節）。手動で行う場合は、`match_pair.py --base <config> --before-eval-dir <A> --after-eval-dir <B> --out-dir <D>` で before.json と after.json を作り、`tools/usi_match` に渡して対局し、`adoption_gate.py --guard <指標>=<許容量>` で判定します。許容量は呼び出し側が決めて渡し、既定値は置きません。

## 学習前後の自動比較（Issue #428）

`tools/league_learning/compare_cycle.py` は、`match_pair.py` で前後の設定を作り、`usi_match` を学習前と学習後の順に実行し、`adoption_gate.py` の規則で判定して `<out-dir>/record.json` に記録します。記録には、データセット ID とハッシュ、学習前後のチェックポイント ID と評価先、対局設定と `summary.json` のハッシュを書きます。終了コードは、採用 0、戻す 1、判定不能・入力の不備 2、対局の失敗 3 です。結果の JSON は標準出力の最後の 1 行です。

```text
python3 tools/league_learning/compare_cycle.py --base <config> \
  --before-eval-dir <A> --after-eval-dir <B> --checkpoint-before <ID> --checkpoint-after <ID> \
  --dataset-manifest <manifest.json> --adopted <adopted.json> --out-dir <新しいフォルダ> \
  --metric <win_rate|time_forfeit_rate> --min-gain <数> --min-games <整数> [--guard <指標>=<許容量>]...
```

| 論点      | 採用                                                                                     | 退けた案と理由                                                                |
| ------- | -------------------------------------------------------------------------------------- | ---------------------------------------------------------------------- |
| 差し戻しの方法 | 採用中ファイル（`--adopted`）を採用のときだけ書き換えます。戻すときは何も変えません。                                       | 評価ファイルを上書きして後で戻す案は、途中で失敗すると悪化した版が残ります。                                 |
| 比較の基準   | 採用中ファイルがあるときは、学習前の指定が一致しなければ対局せずに止めます。                                                 | 一致を見ない案は、古い版と比べて、採用中より弱い版を採用しえます。                                      |
| 学習前の対局  | 毎回、学習後と同じ設定でやり直します。                                                                    | 前回の結果を使い回す案は、対局条件や環境が変わると同一条件になりません。                                   |
| 並列数     | `--jobs 1` に固定し、学習の枠（1 コア）の中で実行します。時間上限は 1 回の対局実行ごとに `KADOKA_LEARN_TIME_LIMIT_SEC` です。 | 設定の `jobs` を使う案は、1 コアを分け合い、持ち時間の条件が揺れます。                               |
| 指標      | `win_rate` と `time_forfeit_rate` だけです。                                                 | `dangerous_move_rate` は外部の危険判定ファイルが要るため、手動の `adoption_gate.py` で判定します。 |

## 未対応

- 学習本体（学習器の起動、GPU の使用）: 学習器（[Reference Trainer v1](REFERENCE_TRAINER_V1.md) など）と、学習基盤の runner が main に無いため、未実装です。
- 学習コマンドの成功後に比較を自動で呼ぶ接続: 学習後の評価ファイルの場所とチェックポイント ID は学習本体（依存 #43）が決めるため、未接続です。呼び出し側が `compare_cycle.py` の引数に渡します。
- リアルタイムの契機: 後続の単位 C です。
- 3 サイクルの実測と Issue への結果記録（完了条件 5）: 学習本体が無いため未実施です。
