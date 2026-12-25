# 再評価バッチ実行 v1

- 目的: Issue #38 のqueue、予算付き実行、部分結果の保存、再開cursorを定義します。
- 状態: v1 仕様
- 最終確認日: 2026-12-25

Issue #38 のqueue、予算付き実行、部分結果の保存、再開cursorを扱います。
公開APIは `kadoka/relabel/batch.hpp` と `kadoka/relabel/batch_file_store.hpp`、
リンク先は `kadoka_shogi_relabeler` です。

## queueと再開

`RelabelBatchQueue` は元sampleの順序とrevisionを固定します。
Priority Samplerの結果順に `RelabelSource` を詰めることもできます。
同じdataset ID・dataset revision・sample IDの重複は拒否します。
全sampleの識別子・SFENと評価個体情報を、最初のbackend呼び出し前に検証します。

初回cursorは `{queue.revision, 0}`。次回は保存済みcursorを渡します。
revision不一致と範囲外indexは拒否します。呼び出し元はsampleの内容・順序、
個体ID・model version・config hash、探索設定のいずれかを変更したらrevisionを更新してください。
revision自体の内容hash計算は保存層の責務です。実行中のqueueや設定の変更は禁止です。

## 予算

- `max_samples` は今回保存するsample数。既定値0では評価しません。
- `max_time` と `max_nodes` は未指定なら無制限、0なら評価しません。
- 再開のたびに予算を新しく割り当てます。過去の消費量を含むjob全体の予算は呼び出し元が減算してください。
  減算には `remaining_relabel_job_budget(total, consumed)` を使います。未指定の上限は無制限のまま、残量は0に飽和し、負の消費時間は拒否します（#38）。
- 残時間と残nodeを評価個体数で割り、各AIへの上限にします。個別 `search_limits` の方が小さければそちらを使います。
- 各AIに1msまたは1nodeすら割り当てられなければ次sampleを開始しません。
- 時間計測は入力検証と保存処理を含みます。入力検証そのものは途中で打ち切りません。
- node合計はAIが返した `SearchResult.nodes` を使い、整数overflow時は最大値で飽和させます。
- AI例外によりnode数が不明になった場合、部分結果を保存し、node予算指定時は `unaccounted_nodes` で停止します。

既存の単一sample APIは全AIを同期的に呼び出します。探索制限はbackendが守る協調的な予算です。
このAPIは実行中のbackendや保存処理を強制中断しません。制限を無視するAI、例外前の未報告node、
検証・Runtime・保存の実行時間により上限を超える可能性があります。
厳密なCPU時間制限やプロセス強制終了はプロセス管理層で行ってください。

## 部分結果の保存契約

`RelabelBatchSink` はsampleごとに `RelabelRecord` と次cursorを受け取ります。
元ラベル、成功したAI、失敗したAIの情報をまとめて、**recordとcursorを原子的に永続化してから** trueを返してください。
成功・失敗が混在していても、保存できたsampleは再開位置を進めます。
返却結果は全recordをメモリへ蓄積せず、保存済み件数とcursorだけを保持します。

falseなら停止理由は `persistence_failed`。cursorは進めず、`pending_record` に未保存結果を返します。
未保存結果を再保存して対応cursorを確定するか、元cursorから再評価できます。
sinkが例外を投げた場合はそのまま伝播します。保存の成否が不明な場合もあるため、
保存先は `(queue revision, sample index)` を一意keyとして冪等に実装してください。
先行sampleの保存結果は維持されます。

## ファイル保存と再開

`RelabelBatchFileStore(directory, queue.revision)` はqueue専用ディレクトリを作成し、
`0000000000000000.batch` から始まる連続した確定ファイルを読んでcursorを復元します。
各ファイルは形式version、queue revision、次cursor、元source、探索制限、全AI評価結果を含みます。
新規保存は探索制限を含む `KRB2` 形式です。旧 `KRB1` は読み取れますが、探索制限は保存されていないため未指定として復元します。
16MiBを超えるrecord、欠番、不正形式、revision不一致は復元時に拒否します。
評価個体数の保存・読み取り上限は1024です。超過したrecordは確定前に例外で拒否し、cursorを進めません。

初回は `store.cursor()` をrequestへ渡し、sinkから `store.save(record, next)` を呼びます。
再起動後は同じディレクトリ・revisionでstoreを開き、復元したcursorから再開します。
`store.load(index)` で確定済みrecordを読み直せます。
一時ファイルへ書いて閉じた後、同じディレクトリ内で確定ファイル名へrenameします。
未確定の `.tmp` は復元時に無視し、次の保存で上書きします。
1つのディレクトリには同時に1 writerだけを使用してください。
OS・ストレージの電源断耐久性を保証するfsyncは実装していません。

`kadoka_relabel_batch_test` はファイルを開き直した再開、部分成功recordの復元、
件数・node・時間予算、sink拒否、欠番・破損・revision違いの拒否を検査します。
専用のDB adapterや操作用CLIは提供していません。

## Issue #38 完了条件の対応

| 完了条件（#38）       | 実装（#38）                                              | 試験（#38）                                    |
| ---------------- | ---------------------------------------------------- | ------------------------------------------ |
| batch queue      | `RelabelBatchQueue` と `evaluate_relabel_batch`（#38）     | `test_queue_validation` と `test_resume_and_budgets`（#38） |
| budget stop      | `max_samples`・`max_time`・`max_nodes` による停止理由と、job全体の残量計算 `remaining_relabel_job_budget`（#38） | `test_resume_and_budgets` と `test_job_budget_remaining`（#38） |
| partial result persistence | `RelabelBatchSink` と `RelabelBatchFileStore`（#38） | `test_failure_and_corruption`（#38）        |
| tests            | `tests/kadoka_relabel_batch_test.cpp`（#38）            | `kadoka_relabel_batch_test` を CTest に登録（#38） |

## 依存で未対応の部分

- プロセス単位のCPU時間制限と強制終了は、runner `tools/heavy_job/run_heavy_slot.sh` に依存します（#38）。2026-12-25 時点の main には runner がないため、このリポジトリ内では実装しません（#38）。
- 学習の実行は runner の main 取り込み後に行います（#38）。runner 未着の間は学習を起動しません（#38）。
- 再評価の一時停止・再開は、本文書の cursor 契約で扱えます。ジョブ全体の予算の減算は呼び出し元（runner 側）の責務です（#38）。
- runner 未着のため、runner 側の接続は次の規則で行います（#38）。
  1. runner は job 全体の `RelabelJobBudget` と、過去実行の消費量（時間・node の合計）を保持します（#38）。
  2. 再開のたびに `remaining_relabel_job_budget` で残量を求め、`max_time` と `max_nodes` へ渡します（#38）。
  3. 残量の `max_time` が0なら `time_budget`、`max_nodes` が0なら `node_budget` で停止します。runner は残量0で新しい実行を起動しません（#38）。
  4. 実行後の消費量は `RelabelBatchResult` の `reported_nodes` と、実時間の計測値で加算します（#38）。
  5. プロセス単位のCPU時間制限と強制終了は runner 側で行います。この関数はプロセスを止めません（#38）。
- 接続の口は `kadoka/relabel/batch.hpp` の `RelabelJobBudget` と `remaining_relabel_job_budget` です。試験は `test_job_budget_remaining` が検査します（#38）。

## 停止理由

| 値                  | 意味                     |
| ------------------ | ---------------------- |
| completed          | queue末尾まで保存済み          |
| sample_budget      | 今回の保存件数上限              |
| time_budget        | 次sampleへ時間を分配できない      |
| node_budget        | 次sampleへnodeを分配できない    |
| unaccounted_nodes  | node予算指定中に消費量不明のAIが発生  |
| persistence_failed | 保存先が確定を拒否、未保存recordを返却 |

最後のsampleを保存してnode不明が判明した場合は `unaccounted_nodes` を優先します。
cursorが末尾かどうかでqueueの消化状態を確認できます。
