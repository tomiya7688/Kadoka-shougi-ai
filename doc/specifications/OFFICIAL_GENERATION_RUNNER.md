# 公式モデル 1世代の自動更新 Runner

## 要約

- 目的: selfplay → train → candidate → evaluate → gate → promote の順に公式モデル1世代分の自動更新を実行し、途中で失敗しても失敗した段階から再開できるようにします。
- 状態: 実装済み（フック接続まで。実学習・実対局の本体への接続は未完了です（Issue #69）。[未完了](#未完了)を参照）
- 最終確認日: 2026-12-20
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

| 要素 | 役割 |
| --- | --- |
| `RunnerHooks` | selfplay・train・evaluate の外部処理を注入する。各段階の実体はここに入る |
| `RunnerConfig` | 状態・決定の保存先、世代番号、初期の公式モデル、昇格条件を保持する |
| `GenerationState` | 世代の進行状況と途中結果を保持する。再開に使う |
| `OneGenerationRunner` | 段階を順に実行し、各段階の後で状態を原子的に保存する |
| `serialize_generation_state` / `deserialize_generation_state` | 状態と JSON 文書を相互に変換する。版と整合性を検査する |

コードの配置:

- ヘッダー: `tools/official_runner/include/kadoka/official/generation_runner.hpp`
- 実装: `tools/official_runner/src/generation_runner.cpp`
- テスト: `tests/official_generation_runner_test.cpp`（CTest 名 `official_generation_runner_test`）

### 段階

段階は次の順で進みます。

| 段階 | 処理 | 保存される出力 |
| --- | --- | --- |
| `selfplay` | `hooks.selfplay` で対局データを作り、参照文字列を受け取る | `dataset_ref` |
| `train` | `hooks.train` で学習し、チェックポイント識別子を受け取る | `checkpoint_id` |
| `candidate` | 候補を作る。ID は `official-gen-<世代>`、版はチェックポイント識別子 | `candidate` |
| `evaluate` | `hooks.evaluate` で候補と公式を評価し、2つの評価集計を受け取る | `champion_evaluation`・`candidate_evaluation` |
| `gate` | 既存の `evaluate_champion_gate` で判定し、決定を `decision_path` へ保存する | `outcome` |
| `promote` | 結果が `promoted` の時だけ、公式モデルを候補へ差し替える | `champion` |

各段階の出力が空の時（空のデータ参照、空のチェックポイント識別子など）は、その段階の失敗として扱います。

### 昇格結果

| 決定（ゲート） | 結果（`outcome`） | 公式モデル |
| --- | --- | --- |
| `promote` | `promoted` | 候補へ差し替える |
| `keep_champion` | `kept_champion` | 変えない |
| `needs_more_games` | `needs_more_games` | 変えない（追加対局が必要） |

ゲートが入力を拒否した時（対局数の下限が0など）は、`gate` 段階の失敗です。決定は作らず、`outcome` は `none` のままです。

### 状態と保存

状態は `kadoka.official_generation_state` の version 1 の JSON です。

- 主な項目: `generation`・`status`（`running`・`failed`・`completed`）・`next_stage`・`outcome`・`champion`・各段階の出力・`failure_count`・`error_stage`・`error_message`。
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

- 呼び出し元: 1世代の更新を起動する上位の処理（未接続。下記の未完了を参照）。
- 呼び出し先: `best::evaluate_champion_gate`、`best::serialize_champion_gate_decision`。
- 注入: `RunnerHooks` の3つの関数。例外を送出すると、その段階の失敗になります。
- 永続化: `state_path`（状態）と `decision_path`（決定）。保存先は呼び出し側が決めます。
- 互換性: 状態の版は1です。項目を変える時は版を上げ、未知の版は読み込みません。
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
- テスト: `ctest -R official_generation_runner_test`（テスト件数は `official_generation_runner_test` の出力で確認する）。

## 未完了

- 実学習・実対局との接続（Issue #69）: 本 Runner は `RunnerHooks` の注入まで実装しています。既存の selfplay・train の実行処理をフックとして接続する作業は未完了です。接続しない限り、1世代の自動更新は実行できません。
- 1世代の起動口（CLI や上位の定期実行）（Issue #69）: 未実装です。
- 世代をまたぐ公式モデルの引き継ぎ: 次の世代では、直前の完了済み状態の `champion` を `initial_champion` に渡す運用です。自動化は未実装です（Issue #69）。
