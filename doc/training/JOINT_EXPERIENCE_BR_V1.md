# Joint Experience Best Response v1

- 目的: League 対局の joint trajectories を、Main・Exploiter・Specialist の best-response 学習へ共有し、分布ずれ対策の方式（conservative・exploration-augmented・hybrid）を比べられるようにする設計を定義します。
- 状態: 一部実装（対局データの共有と方式ごとのデータ選択は実装済み。学習器と同条件の勝率比較は未実装）
- 最終確認日: 2026-12-23
- 親 Issue: [#238](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/238)（親 [#205](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/205)）
- 関連: [League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[Training Sample v1](TRAINING_SAMPLE_V1.md)、[設計書の目次](../README.md)

## 要約

JBR（2026、arXiv:2602.06599）は、PSRO で joint trajectories を一度集め、それを複数エージェントの best-response 計算へ offline RL として再利用し、sample efficiency を上げる手法です。Kadoka では、League の対局を 1 つの学習に一度使って終わりにせず、Main・Exploiter・Specialist の response 学習で共有します。その際の分布ずれ（対局データと学習者の現在の方策のずれ）は、方式を3つ用意して比べます。

実装済みなのは、対局データの共有（1局を両方の学習者へ渡す）、局面と手の支持数の数え方、探索サンプルの上限、方式ごとのデータ選択と統計、学習者ごと・方式ごとの学習データ（JSONL、`--out-dir`）の書き出しです。学習データは学習器の入力として使えますが、学習器はまだ読みません。学習器（offline RL 本体）と、方式を同条件の対局で比べる評価は、依存先が未実装のため未実装です。

## 背景と範囲

- 解決する問題: League の対局データは、1 つの学習者の学習に使うだけでは、他の学習者の response 学習に活かされません。また、他の学習者の手を含む対局の分布は、学習者自身の方策と一致しません。
- 対象: joint trajectory の作成、学習者ごとのサンプル、方式ごとのデータ選択と統計、方式の比較表、CLI。
- 対象外: offline RL の学習アルゴリズム、学習済み重みの作成、対局による勝率の測定（依存先は下の「未実装と依存先」を参照）。

## 要件と実装の対応

Issue 本文の要求と、その実装状態です。完了条件は Issue のチェックボックスで管理し、この表は実装の所在を示します。

| 要求（Issue 本文・カタログの完了条件）                                  | 状態                         | 実装場所                                                                               | テスト                                                                                            |
| ------------------------------------------------------- | -------------------------- | ---------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------- |
| 共通対局データを Main・Exploiters・Specialists の response 学習へ共有する | 一部実装（データの共有まで。学習器は未実装）     | `tools/joint_experience/joint_experience.py` の `build_shared_pool`、`compare_modes` | `tests/joint_experience/joint_experience_test.py` の `test_one_game_is_shared_by_both_learners` |
| 分布ずれ対策として conservative を比較する                            | 一部実装（データ選択まで。学習器と勝率比較は未実装） | `apply_mode`（mode=`conservative`）                                                  | `test_conservative_drops_actions_below_support`                                                |
| 分布ずれ対策として exploration-augmented を比較する                   | 一部実装（データ選択まで）              | `apply_mode`（mode=`exploration_augmented`）                                         | `test_exploration_augmented_caps_exploration_weight`                                           |
| 分布ずれ対策として hybrid を比較する                                  | 一部実装（データ選択まで）              | `apply_mode`（mode=`hybrid`）                                                        | `test_hybrid_combines_support_and_exploration`                                                 |
| 3方式の結果を同じ条件で比べる                                         | 未実装（依存: 学習器、評価対局）          | 比較の入口は `compare_modes`（データの統計のみ）                                                   | 統計の比較は `test_compare_modes_uses_same_pool_for_all_modes`                                       |
| 共通データが複数の response 学習に使われる                              | 実装（データ側。学習データの JSONL 書き出しまで）、学習側は未実装 | `build_shared_pool`（1局が両方の学習者のサンプルになる）                                             | `test_one_game_is_shared_by_both_learners`                                                     |

## 入力と共有の規則

- 入力は usi_match の games.jsonl です。使うキーは `moves`、`opening_moves`、`result`（`a_win`・`b_win`・`draw`）、`a_is_black`、`plies` です。
- joint trajectory は、定跡手（`opening_moves`）と本譜の手（`moves`）を連結した1局です。先手は開始局面で手番を持ちます（偶数手が先手）。
- 手ごとに、指した側の学習者（learner）と相手（opponent）を決めます。報酬は指した側から見た局の結果（勝ち 1、引き分け 0.5、負け 0）です。これが結果による経験の情報になります。
- 局面は、開始局面からの手順の sha256 で表します（局面の同一性を手順で代える）。
- 手の出自は2つです。定跡手の区間は `exploration`（乱数で選んだ手）、それ以外は `league`（League の思考による手）です。
- 1局は両方の学習者のサンプルになります。学習者ごとの view は、その学習者が指した手だけを読みます。

## 分布ずれ対策の3方式

すべての方式は、同じ共有サンプルと同じ設定で比べます。League サンプルの重みは 1 のままです。

| 方式（mode）                | League サンプル                                       | 探索サンプル                                                        | 目的                     |
| ----------------------- | ------------------------------------------------- | ------------------------------------------------------------- | ---------------------- |
| `conservative`          | 支持数（同じ局面で同じ手が League で指された回数、全学習者の合計）が下限以上のものだけ使う | 使わない                                                          | 共有データで支持されていない手を学習させない |
| `exploration_augmented` | すべて使う                                             | 使う。重みの合計は `L * cap / (1 - cap)` 以下に縮める（L は League サンプルの重みの合計） | 定跡の乱数手で得た多様な局面を加える     |
| `hybrid`                | 支持数で絞る                                            | 使う（上限は上と同じ）                                                   | 両方の効果を組み合わせる           |

探索サンプルの上限は、重みの合計が全体の `cap` 割合を超えないように一様に縮める方式です。探索サンプルが少ない時は重みを上げません。学習者の League データを主とし、外部や乱数由来のデータは上限で抑えます（ユーザー指示 D-46・D-47 の方針。記録は [ユーザー指示の記録](../development/USER_DIRECTIVES.md) を参照）。

## 既定値と根拠

| 設定                                | 既定値 | 根拠                                                 |
| --------------------------------- | --- | -------------------------------------------------- |
| `min_support`（支持数の下限）             | 2   | 1 回しか指されていない手は、偶然の選択かもしれません。2 回以上指されたものを支持とします。    |
| `exploration_share_cap`（探索の重みの上限） | 0.3 | 学習者の League データの重みを 70% 以上に保ちます。探索の割合は学習の評価で見直します。 |

既定値は CLI の引数で変えられます。どちらの値が強さを上げるかは、学習器と評価対局で確かめます（未実施。依存: 学習器と評価対局）。

## インターフェース

CLI は `tools/joint_experience/joint_experience.py` です。

```
python3 tools/joint_experience/joint_experience.py \
  --match <games.jsonl> <a の学習者 ID> <b の学習者 ID> \
  --learner-role <ID>=main --learner-role <ID>=exploiter \
  [--min-support 2] [--exploration-share-cap 0.3] [--out-dir <DIR>]
```

- `--match` は games.jsonl と、その対局の a・b の学習者 ID を1組として繰り返し指定します。
- `--learner-role` は学習者の役割（`main`・`exploiter`・`specialist`）を指定します。役割のない学習者はエラーにします（推測しません）。
- 出力は JSON です。学習者ごとに、役割と3方式の統計（League と探索の件数・重み、探索の割合、支持数で落とした件数、関わった局数）を書きます。
- `--out-dir` を指定すると、学習者ごと・方式ごとに `learner{番号}.{方式}.jsonl` を書きます（番号は学習者 ID の昇順。ファイル名に ID を使わず、各行の `learner` に ID を書きます）。各行は1サンプルで、`mode` と `weight` を持ちます。書いたパスは出力 JSON の `written` に並びます。
- 終了コードは、合格 0、不正な入力や設定 1、ファイルの読み込み失敗 2 です。

関数の一覧は `tools/joint_experience/joint_experience.py` の宣言直前の JSON コメントを正本とします。

## 失敗時の扱い

- JSON と手数が合わない行、`moves` がない行、結果が未知の行は除外し、理由ごとに件数を出します（`skipped`）。
- 学習者 ID が空、または a と b が同じ場合は、エラーにします。
- 支持数が 1 未満、探索の上限が 0 以上 1 未満でない場合は、エラーにします。
- League サンプルが 0 の学習者には、探索サンプルを入れません（比率を作れないため）。

## 仕様不足（#238）

Issue #238 の本文には、学習アルゴリズムと評価の手順が書かれていません。次の項目は推測で決めず、未定として残します。

- offline RL の学習アルゴリズム（conservative 系の損失の形、学習率、ステップ数など）は未定です。学習器の方式は [Learning Profile v1](LEARNING_PROFILE_V1.md) の選定で決めます。
- 支持数の数え方（全学習者の合計か、学習者ごとか）は、Issue に指定がありません。現状は全学習者の合計です。学習者ごとに数える案は、評価の結果を見て決めます。
- 勝率比較の対局数、相手の組み合わせ、有意差の判定基準は未定です。
- Main・Exploiter・Specialist の役割ごとに、どの方式を使うかは未定です。
- 既定値 `min_support = 2` と `exploration_share_cap = 0.3` の値は、学習と評価の結果が出るまでの暫定値です（#238）。

## 未実装と依存先

| 項目                                     | 状態  | 依存先                                                                                                                                                       |
| -------------------------------------- | --- | --------------------------------------------------------------------------------------------------------------------------------------------------------- |
| offline RL の best-response 学習器（3方式の学習） | 未実装 | 学習基盤（[#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428)、[Trainer v1](TRAINER_V1.md)）、学習器の選定（[Learning Profile v1](LEARNING_PROFILE_V1.md)） |
| 3方式の勝率の比較（同じ相手・同じ条件）                   | 未実装 | League の対局実行（[LEAGUE_MATCH_SCHEDULER_V1](../ai/LEAGUE_MATCH_SCHEDULER_V1.md)）、学習前後の採用判定（[LEAGUE_LEARNING_ADOPTION_V1](LEAGUE_LEARNING_ADOPTION_V1.md)）    |
| Main・Exploiter・Specialist の役割ごとの既定値    | 未実装 | exploiter と specialist の設計（[#282](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/282)）                                                             |
| 学習者 ID の正本（対局記録から自動で取る）                | 未実装 | 参加者登録（[PARTICIPANT_REGISTRY_V1](../ai/PARTICIPANT_REGISTRY_V1.md)）。現状は CLI で指定します                                                                         |

## 検証

- 単体テスト: `python3 -I tests/joint_experience/joint_experience_test.py`（18件。報酬、不正行の除外、手番の割り当て、定跡の探索区分、共有、3方式の選択と上限、学習データの書き出し、CLI の終了コード）。
- CTest: `joint_experience_test`（CMake の `BUILD_TESTING` 内で登録。`ctest -R joint_experience_test` で実行）。
- Python の整形ツールは、リポジトリで固定されていません。
- 完了条件: 学習器と勝率比較が入るまで、Issue #238 の完了条件は閉じません。
