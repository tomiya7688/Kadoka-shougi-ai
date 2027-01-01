# 公式モデル 1世代の自動更新 Runner

## 要約

- 目的: selfplay → train → candidate → evaluate → gate → promote の順に公式モデル1世代分の自動更新を実行し、途中で失敗しても失敗した段階から再開できるようにします。
- 状態: 実装済み。学習（train）は既存の trainer_v1 に接続し、CLI `kadoka_official_generation` で1世代を実行できます。実対局の selfplay と evaluate は未接続です（Issue #69）。[未完了](#%E6%9C%AA%E5%AE%8C%E4%BA%86)を参照
- 最終確認日: 2026-12-25
- 親ページ: [設計書の目次](../README.md)
- 関連: Issue #69（本件）、[公式モデル昇格ゲート](CHAMPION_GATE.md)（Issue #50）、[Training Recipe](../training/TRAINING_RECIPE_V1.md)（Issue #14）

## 背景と範囲

- 解決する問題: 既存の評価ゲートと学習・対局の処理は別々に存在し、1世代分を順に流して結果を記録する仕組みがありませんでした。途中で落ちた時に最初からやり直すしかない問題もあります。
- 対象: 段階の呼び出し順、段階ごとの途中結果の保存、失敗の記録と再開、候補モデルの作成、昇格ゲートの呼び出し、公式モデルの差し替え、決定の保存。
- 対象外: 各アルゴリズムの内部（学習の計算、対局の進め方、探索）。これらは注入されるフックの中にあり、本 Runner は関知しません。

## 要件

- 1世代を1回の実行で、selfplay から promote まで順に進めること。
- 各段階の結果を保存し、失敗または中断の後は保存済みの次の段階から再開すること。完了済みの段階は再実行しないこと。
- 昇格条件は既存の [公式モデル昇格ゲート](CHAMPION_GATE.md) に従うこと。Runner 独自の判定をしないこと。
- 失敗は例外で落とさず、状態として残すこと。壊れた状態ファイルは黙って作り直さないこと。

## 設計

### 構成要素と責務

| 要素                                                                  | 役割                                                                   |
| ------------------------------------------------------------------- | -------------------------------------------------------------------- |
| `RunnerHooks`                                                       | selfplay・train・evaluate の外部処理を注入する。各段階の実体はここに入る                      |
| `make_trainer_v1_train_hook`                                        | train の実体。既存の trainer_v1 で JSON Lines の sample を集計し、checkpoint を保存する |
| `make_unconnected_selfplay_hook` / `make_unconnected_evaluate_hook` | 未接続の selfplay・evaluate。呼ばれると例外を送出し、段階の失敗として状態に残す（Issue #69）          |
| `kadoka_official_generation`（CLI）                                   | 1世代を1回実行する入口。終了コードで完了（0）・失敗（1）・引数や設定の誤り（2）を返す                        |
| `RunnerConfig`                                                      | 状態・決定の保存先、世代番号、初期の公式モデル、昇格条件を保持する                                    |
| `GenerationState`                                                   | 世代の進行状況と途中結果を保持する。再開に使う                                              |
| `OneGenerationRunner`                                               | 段階を順に実行し、各段階の後で状態を原子的に保存する                                           |
| `serialize_generation_state` / `deserialize_generation_state`       | 状態と JSON 文書を相互に変換する。版と整合性を検査する                                       |

コードの配置:

- ヘッダー: `tools/official_runner/include/kadoka/official/generation_runner.hpp`、`tools/official_runner/include/kadoka/official/hooks.hpp`
- 実装: `tools/official_runner/src/generation_runner.cpp`、`tools/official_runner/src/hooks.cpp`、CLI は `tools/official_runner/main.cpp`
- テスト: `tests/official_generation_runner_test.cpp`（CTest 名 `official_generation_runner_test`）、`tests/official_hooks_test.cpp`（CTest 名 `official_hooks_test`）、`tests/official_generation_integration_test.cpp`（CTest 名 `official_generation_integration_test`）

### 段階

段階は次の順で進みます。

| 段階          | 処理                                                                          | 保存される出力                                      |
| ----------- | --------------------------------------------------------------------------- | -------------------------------------------- |
| `selfplay`  | `hooks.selfplay` で対局データを作り、参照文字列を受け取る                                       | `dataset_ref`                                |
| `train`     | `hooks.train` で学習し、チェックポイント識別子を受け取る。既定の接続は `make_trainer_v1_train_hook`（後述） | `checkpoint_id`                              |
| `candidate` | 候補を作る。ID は `official-gen-<世代>`、版はチェックポイント識別子                                | `candidate`                                  |
| `evaluate`  | `hooks.evaluate` で候補と公式を評価し、2つの評価集計を受け取る                                    | `champion_evaluation`・`candidate_evaluation` |
| `gate`      | 既存の `evaluate_champion_gate` で判定し、決定を `decision_path` へ保存する                 | `outcome`                                    |
| `promote`   | 結果が `promoted` の時だけ、公式モデルを候補へ差し替える                                          | `champion`                                   |

各段階の出力が空の時（空のデータ参照、空のチェックポイント識別子など）は、その段階の失敗として扱います。

### フックの接続状況

| 段階         | 接続先                                                                                                                                          | 状態                                         |
| ---------- | -------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------ |
| `selfplay` | 対局実行部品（runtime の headless match）と公式モデルの Engine 生成口の対応付けが無い。対局データの書き出しも未実装                                                                    | 未接続（Issue #69）。呼ばれると失敗として記録する              |
| `train`    | `make_trainer_v1_train_hook`: `dataset_ref`（JSON Lines のパス）を `add_json_lines` で trainer_v1 へ取り込み、`save_trainer_checkpoint` で保存する。取り込みが0件なら失敗 | 接続済み。`checkpoint_id` は保存された checkpoint のパス |
| `evaluate` | モデルIDから Engine を生成して対局させ、`tally_match_results` で集計する口が無い                                                                                     | 未接続（Issue #69）。呼ばれると失敗として記録する              |
| `promote`  | 外部フックは無い。Runner が状態の `champion` を候補へ差し替える                                                                                                    | Runner 内部で完結                               |

`selfplay` と `evaluate` が未接続のため、CLI の現状の実行結果は selfplay 段階の失敗です。失敗は状態ファイルに残り、接続後に同じ設定で再実行すると selfplay から再開します。

### CLI

```
kadoka_official_generation --state PATH --decision PATH --checkpoint-dir DIR \
  --champion-id ID --champion-version VERSION [--generation N] \
  [--min-games-champion N] [--min-games-candidate N] [--min-score-rate R] [--min-rating-margin X]
```

- 終了コード: 0 は完了、1 は段階の失敗（失敗段階を標準出力に表示。状態ファイルに記録済み）、2 は引数や設定の誤り。
- 閾値のオプションを省略すると `GateThresholds` の既定値を使います。

### 昇格結果

| 決定（ゲート）            | 結果（`outcome`）      | 公式モデル         |
| ------------------ | ------------------ | ------------- |
| `promote`          | `promoted`         | 候補へ差し替える      |
| `keep_champion`    | `kept_champion`    | 変えない          |
| `needs_more_games` | `needs_more_games` | 変えない（追加対局が必要） |

ゲートが入力を拒否した時（対局数の下限が0など）は、`gate` 段階の失敗です。決定は作らず、`outcome` は `none` のままです。

### 状態と保存

状態は `kadoka.official_generation_state` の version 2 の JSON（版 2 で `previous_champion` を追加した） です。

- 主な項目: `generation`・`status`（`running`・`failed`・`completed`）・`next_stage`・`outcome`・`champion`・`previous_champion`・各段階の出力・`failure_count`・`error_stage`・`error_message`。
- 保存のたびに、一時ファイル（`<state_path>.tmp`）へ書いてから置き換えます。途中で止まっても、読めない文書は残りません。
- 決定の文書は `decision_path` に保存します。形式は [公式モデル昇格ゲート](CHAMPION_GATE.md) の決定文書そのままです。

### 実行フロー

```mermaid
flowchart TD
    A[run] --> B{状態ファイルはあるか}
    B -- 無い --> C[初期の公式モデルで状態を作る]
    B -- ある --> D{世代は一致し完了済みか}
    D -- 完了済み --> R[保存済みの結果を返す]
    D -- 未完了 --> E[保存済みの next_stage から再開]
    C --> E
    E --> F[段階を1つ実行し状態を保存]
    F --> G{失敗したか}
    G -- はい --> H[failed と失敗段階を保存して返す]
    G -- いいえ --> I{finished か}
    I -- いいえ --> F
    I -- はい --> J[completed を保存して返す]
```

### 状態遷移

- 初回: `running` → 各段階 → `completed`。
- 失敗: `running` → `failed`（`next_stage` は失敗した段階のまま）。
- 再開: `failed` や中断された `running` は `running` に戻り、`next_stage` から実行します。
- 完了: `completed` は `next_stage = finished` でだけ保存されます。完了後に再実行しても、フックは呼ばれません。

## インターフェース

- 呼び出し元: CLI `kadoka_official_generation`（1回の実行のみ。selfplay・evaluate は未接続のため完了しない。下記の未完了を参照）。
- 呼び出し先: `best::evaluate_champion_gate`、`best::serialize_champion_gate_decision`。
- 注入: `RunnerHooks` の3つの関数。例外を送出すると、その段階の失敗になります。
- 永続化: `state_path`（状態）と `decision_path`（決定）。保存先は呼び出し側が決めます。
- 互換性: 状態の版は2です。項目を変える時は版を上げ、未知の版は読み込みません。
- 例外: `OneGenerationRunner` の生成時に `state_path`・`decision_path` が空、世代が0、フックが未設定なら `std::invalid_argument` です。

## 失敗時・運用

- 段階の失敗: 状態を `failed` にし、失敗段階（`error_stage`）と理由（`error_message`）を保存して返します。`run` は例外を送出しません。
- 再試行: 同じ設定で `run` を呼び直すと、失敗した段階から再開します。前の段階の結果は再利用します。
- 設定を直した後の再開: 昇格条件を直した場合も、評価の結果は保存済みのものを使います。評価をやり直すには、状態ファイルを削除します。
- 破損した状態ファイル: `std::runtime_error` を送出し、黙って作り直しません。原因を調べてから、状態ファイルを削除または修復します。
- 別の世代の状態: `std::invalid_argument` を送出します。次の世代は新しい状態ファイルで始めます。

## 検証

- 正常系: 昇格（公式が候補へ差し替わり、決定が保存され、完了後は再実行されない）、据え置き、追加対局。
- 失敗と再開: 学習の失敗後に失敗段階から再開し、selfplay と evaluate が再実行されないこと。
- ゲートの拒否: 対局数の下限が0の時に `gate` で失敗し、修正後は評価を再実行せずに完了すること。
- 状態の往復: 文字列のエスケープ、安全指標、rating の値が保たれること。段階と状態の矛盾、未知の版を拒否すること。
- 設定と状態の不備: 空の保存先、フック未設定、壊れた状態ファイル、別の世代の状態を拒否すること。
- train フック: 正常系（checkpoint を保存し、復元して件数を確かめる）、空の参照・0件・不正行の拒否。
- 未接続フック: selfplay・evaluate は呼ばれると例外になること、Runner が selfplay 段階で failed を記録し train を呼ばないこと。
- 統合: `tests/official_generation_integration_test.cpp`。selfplay の代替（検査を通る JSON Lines を書く）と、実 trainer_v1 の train フック、既存のゲートを接続し、1世代を promote まで通す。完了後の再実行でフックが呼ばれないこと、0件データの train 失敗後に selfplay を再実行せず train から再開できることを確かめる。実対局は使わない。
- テスト: `ctest -R "official"`。

## 既定値と退けた案

- 既定値: 再開は保存済みの段階（`next_stage`）から行い、完了済みの段階の出力（`dataset_ref` など）は再利用する。評価をやり直す時だけ状態ファイルを削除する。
- 退けた案: 失敗のたびに最初からやり直す案は、selfplay の対局を無駄に繰り返すため退けた。状態ファイルが壊れた時に黙って作り直す案は、前の結果が消えるため退けた。
- 既定値: 統合検査の selfplay は、実対局の代わりに検査を通る sample を書く代替とする（実対局の接続は未完了のため）。

## 接続の決定（Issue #69）

- 決定 1（sample）: 対局記録から `kadoka.training_sample`（format_id `kadoka.path_history.full`）の sample を作る。1手に1 sample。`candidates`（候補手と評価値）は探索の根の候補一覧を使う（上位 `kDefaultRootCandidateCount` = 8 件。出力の上限を残すため）。実装: `build_game_samples`（`selfplay_records.hpp`）。
- 決定 2（Engine 解決）: `ArtifactReference`（id・version）から対局用 Engine を解決する口を1つ作る。CLI 引数は追加しない。既存の `tools/user_model_e2e` の `load_registered_engine` を一般化して使う（trainer_v1 の統計から指し手を選ぶアダプタを1つ作る。公式候補はモデルレジストリに `kind=official_candidate` で登録する）。
- 決定 3（selfplay の相手）: 現在の champion と直前の champion（状態の `previous_champion`）。先後を入れ替えて対局し、データは job の出力ディレクトリに書く。
- 決定 4（既定値）: `max_plies = 512`（既存の上限、`MatchLimits` の既定値。Issue #69）。対局数 `100`（Issue #69 の暫定値。先後を交互にする）。

### 実装済み（Issue #69 の決定に基づく）

- 根の候補一覧（決定 1）: `Engine::search_root_candidates` を追加し、`RootSearchResult`（従来の `SearchResult` と候補一覧）を返す。既定は最善手1件のみ（既存エンジンは変えずに動く）。`LinearModelEngine` は採点順の上位 N 件を返す。`search` の結果は変えない。
- 記録つき Engine: `RecordingEngine` が包んだ Engine の探索を1回だけ呼び、候補と最善手を記録する。対局後に `build_game_samples` が手順ごとに sample を作る。
- 直前の champion（決定 3の一部）: 状態に `previous_champion` を保存し、昇格のたびに champion から移す。状態の版は 2 に上げた（項目を変えたため。版 1 の状態は読み込まない）。

### 未解決（実装の前に決定が必要）

以下は決定 2・3 の前提が現在のコードに無いため、推測で実装していない。

- 指し手の履歴（決定 2）: 公式の学習（trainer_v1）の統計の key は `history_aware`（初期局面からの着手列を使う）。しかし実対局の runtime は `Engine::search(position, limits)` を呼ぶだけで、着手列を渡さない（`NativeEngineBackend::decide`）。そのため統計から指し手を選ぶアダプタは、履歴を得る方法を決めるまで作れない。候補は (a) runtime の対局で履歴を渡す口を足す、(b) 統計の key を局面だけにする（学習の定義を変える）のどちらかを決める必要がある。
- 候補の登録（決定 2）: 公式候補の版（`checkpoint_id`）はファイルパスで、モデルレジストリの版の検査（英数字と `._-` のみ、128字以内）に合わない。版を内容の SHA-256 にする案を検討中だが、`checkpoint_id` の意味が変わるため決定が必要。
- 直前の champion が無い時（初回の世代）の selfplay の相手: 未決。champion 同士の対局にする案があるが決定が必要。

### 残り（未実装）

- trainer_v1 統計からの Engine、evaluate の対局接続、selfplay の対局データ書き出し（job の出力先の決定を含む）、CLI の接続。

## 未完了

- 実対局の selfplay・evaluate との接続（Issue #69）: 対局データの書き出しと、モデルIDから Engine を生成する既存の口が無いため、本体は未実装です。接続までは CLI は selfplay 段階で失敗します。
- 上位の定期実行（Issue #69）: CLI は1世代を1回だけ実行します。定期実行は未実装です。
- 世代をまたぐ公式モデルの引き継ぎ: 次の世代では、直前の完了済み状態の `champion` を `initial_champion` に渡す運用です。自動化は未実装です（Issue #69）。
