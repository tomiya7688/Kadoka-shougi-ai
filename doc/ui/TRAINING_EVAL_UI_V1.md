# 学習・評価画面 v1（学習用出力の生成とAI仮対戦）

- 目的: 学習データ生成と、AI 同士の仮対戦・評価対戦を、画面から設定して実行し、結果を確認できるようにします。
- 状態: 画面と契約は実装済み。実バックエンドの接続は未了です（Issue #69）。
- 最終確認日: 2026-12-28
- 関連: [Issue #99](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/99)、[GUI 技術の決定（ADR-0003）](../adr/0003-gui-technology.md)、[UI Analyzer 設計](UI_ANALYZER_V1.md)、[対局履歴 Record v1](../specifications/GAME_HISTORY_RECORD.md)、[αβ探索プリセット画面](ALPHA_BETA_PRESET_UI_V1.md)

## 要約

`ui/training_eval/` に、ビルド工程のない静的な画面を置きます。基盤は ADR-0003 と既存の `tools/ui_server/serve.py`、共通の `ui/alpha_beta_preset/style.css` に合わせています。利用者は、参加モデル 2 つ・対局数・seed・1 手の時間・持ち時間・BoardState / GameAux の出力の ON/OFF を選び、仮対戦を開始・停止できます。進捗、勝敗・中断・エラーの概要、出力先を表示し、完了後は Dataset・学習工程へのリンクが有効になります。

実際の対局は常駐バックエンドが行う想定で、本書の「バックエンド契約」を定めました。バックエンドは未実装のため、画面は決定的な疑似バックエンド（`createDemoBackend`）で動きます。実バックエンドへの置き換えは Issue #69 で行います。

## 画面の構成

1. 対局の設定: 対戦の種類（仮対戦 / 評価対戦）、参加モデル A・B、対局数、seed、1 手の時間（秒）、持ち時間（秒・片側）、BoardState / GameAux の出力 ON/OFF、「仮対戦を開始」と「停止」。
2. 進捗と結果: 状態、進捗バー、勝敗・中断・エラーの概要、出力先、出力ファイル、「Dataset・学習工程へ進む」リンク。

既定値は、対局数 10、seed 1、1 手 10 秒、持ち時間 300 秒です（ユーザー指示 D-52 に合わせた値）。

## 入力の検査

- 対局数は 1〜10000、seed は 0〜4294967295、1 手の時間は 1〜600 秒、持ち時間は 1〜86400 秒の整数です。
- 1 手の時間は持ち時間以下です。
- 参加モデルは一覧にあるものだけです。同じモデル同士の対戦は許します（自己対戦）。
- 仮対戦では、BoardState と GameAux を両方 OFF にすると開始しません。学習用データを作る対戦で、出力が無いと目的を果たせないためです（Issue #99）。評価対戦では両方 OFF を許します（結果だけを見る対戦のため）。
- 不正な時は、理由を日本語で出し、開始しません。

## バックエンド契約（ADR-0003 の 1 行 1 JSON）

要求（画面から 1 行）:

```json
{"cmd":"start","schema":"kadoka.match_job","version":1,"mode":"provisional","players":{"a":"id","b":"id"},"games":10,"seed":1,"clock":{"move_seconds":10,"total_seconds":300},"outputs":{"board_state":true,"game_aux":true}}
```

`{"cmd":"stop"}` で実行中のジョブを中断します。

応答（バックエンドから 1 行ずつ）:

| event      | 主なフィールド                                                  | 意味                                      |
| ---------- | -------------------------------------------------------- | --------------------------------------- |
| `started`  | `total`, `output_dir`                                    | 開始。出力先を通知                               |
| `progress` | `done`, `wins_a`, `wins_b`, `draws`, `aborted`, `errors` | 1 局ごとの集計                                |
| `finished` | `output_dir`, `files`                                    | 完了。出力ファイル（BoardState / GameAux の JSONL） |
| `stopped`  | `files`                                                  | 利用者の中断                                  |
| `error`    | `message`                                                | 失敗。理由を画面に出す                             |

出力ファイルの形式は [対局履歴 Record v1](../specifications/GAME_HISTORY_RECORD.md) の BoardState JSONL・GameAux JSONL です。実バックエンド、モデル一覧の取得、履歴の再読込確認は Issue #69 と Issue #85 に依存します。

## 完了後の導線

- 開始時に、出力設定（BoardState / GameAux の ON/OFF）をジョブ状態の `outputs` へ写します（Issue #99）。導線の判断は、この写しと出力ファイルの数で行います。完了後に画面の設定を変えても、導線は変わりません。
- 状態が「完了」で、出力ファイルが 1 つ以上ある時だけ、リンクが有効になります。
- リンク先は AI 作成画面の Dataset 選択で、`dataset_source` に出力先を渡します。AI 作成画面（`ui/ai_create/`）は Issue #98 で作るため、現時点ではリンク先が存在しません。#98 の完了まで、リンクは画面に出るだけで開けません。

## 依存と未実装の範囲（Issue #99）

| 完了条件            | 状態                         | 依存先と理由                                                         |
| --------------- | -------------------------- | -------------------------------------------------------------- |
| 仮対戦実行           | 疑似バックエンドで画面の動作まで実装。実対局は未実装 | 常駐バックエンド（match job の runner）が未着のため。接続は Issue #69               |
| 履歴出力            | 出力先とファイル名を画面に表示。実ファイルは未生成  | 対局履歴の書き出しは runner（Issue #69）と対局履歴 Record v1 の再読込（Issue #85）に依存 |
| 結果確認            | 進捗・勝敗・中断・エラーの概要まで実装        | 実値は runner の progress に依存（#69）                                 |
| UI tests        | 実装済み（下の「検査」）               | —                                                              |
| UI Analyzer 対象化 | testid の定義まで実装             | Analyzer 本体は Issue #103                                        |

学習の実行は、学習 runner が未着のため行っていません（Issue #99 の指示）。疑似バックエンドの値（勝敗・出力先 `runs/demo_seed…/`）は実際の結果ではなく、画面の動作確認用です。疑似だけは決定性のため固定名を使い、実バックエンドは下の表の形式に従います。

## UI Analyzer の対象化

画面は [UI Analyzer 設計](UI_ANALYZER_V1.md) の「学習・評価画面」に当たります。次の `data-testid` を持ちます: `mode`, `model-a`, `model-b`, `games`, `seed`, `move-seconds`, `total-seconds`, `emit-board-state`, `emit-game-aux`, `start-button`, `stop-button`, `progress-bar`, `job-state`, `result-summary`, `job-error`, `output-dir`, `output-files`, `dataset-link`。Analyzer 本体は Issue #103 で実装します。

## 仕様不足（#99）

次の表は、仕様不足の項目について比べた案と、選んだ案・根拠です。選んだ案は画面の現在の実装と契約に合わせています。実測が必要な数値は、測るまで暫定値とし、同じ行に Issue 番号を書きます。

| 項目 | 選んだ案 | 比べた案 | 根拠 | 残る依存 |
| --- | --- | --- | --- | --- |
| 出力先のパス規則 | `runs/<UTC の開始時刻 YYYYMMDDTHHMMSSZ>_seed<seed>/`。`started` の `output_dir` で通知する | 固定名 `runs/demo_seed…/`（同じ seed の再実行で上書きする）、ジョブ番号の連番（runner に状態が要る） | 再実行で既存の出力を壊さず、seed で再現条件を追える。画面は通知された値を読むだけで済む | 実際に作るのは #69 の runner |
| 進捗の通知間隔 | 1 局ごと（`progress` の `done` 単位） | 1 手ごと（通知量が多く、画面の更新が重い） | 既存の契約と疑似バックエンドが 1 局単位のため、変更の範囲が最小 | #69 で契約どおりに送るか確認 |
| 持ち時間切れの扱い | 対局の終局理由は対局履歴 Record v1 の `terminal.reason` に残す。画面の勝敗は通常どおり数える | `errors` に数える（異常扱い） | [時間制御 v1](../development/TIME_CONTROL_V1.md) では時間切れは「その時点の最善の合法手を返す」扱いで、異常ではない。`errors` は実行の異常だけに使う | `terminal.reason` の値の一覧は #69 で確定 |
| 中断時の出力ファイル | 途中まで書いたファイルを残し、`stopped` の `files` に載せる。導線は出さない | 削除する（データを失う）、残して導線を出す（途中のデータを学習に使う危険がある） | 既存の `stopped` 契約（`files` を持つ）と `canProceedToDataset`（完了時だけ真）に合う。途中の結果は調べに使える | ファイルを書くのは #69 |
| 参加モデルの候補一覧 | バックエンドが返す一覧を正とし、未接続の間は画面の `DEFAULT_MODELS` を使う | 画面に固定（モデル追加のたびに改修が要る） | 一覧の正本をバックエンドに一つにし、疑似の値と実値を分ける | 一覧の取得は #69（Model Hub の一覧と合わせる） |
| 対局数・1 手の時間・持ち時間の上限 | 10000 局、600 秒、86400 秒（暫定） | 測って決める | 性能と保存量を測った記録が無い。根拠のない値のため #69 で測って決め直す | #69 |
| Dataset 導線の遷移先 | `../ai_create/index.html?dataset_source=<出力先>` | 別の受け渡し方（保存領域を経由する等） | URL の引数で足り、AI 作成画面の受け口（#98）と合わせやすい | AI 作成画面は #98 |

## 検査

- `python3 -m unittest tests/ui_training_eval_test.py -v`（ctest 名 `ui_training_eval_test`）: 配信、testid、ラベル、JavaScript 関数テストの実行。
- `node tests/ui_training_eval_js_test.js`: 設定検査、要求の形、イベントによる状態遷移、疑似バックエンドの決定性・停止・出力 OFF。

## 非対象

高度なリーグ管理 UI、全 Rating の可視化。
