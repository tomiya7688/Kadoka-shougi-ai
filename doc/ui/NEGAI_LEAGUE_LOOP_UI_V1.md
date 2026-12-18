# 願いの大樹 ループ画面 v1（学習・対局・再学習）

- 目的: 願いの大樹の「学習▶対局▶再学習」のループを、AI 作成ツールの画面から開始・停止・結果確認できるようにします（D-55、Issue #197）。
- 状態: 実装済み（v1。AI 側の接続と単独の画面）。AI 作成UI（#98）と学習・評価UI（#99）への組み込みは未実装です。
- 最終確認日: 2026-12-18
- 関連: [木の学習の土台](../ai/tree/TREE_TRAINING_BASE_V1.md)、[GUI 技術の決定（ADR-0003）](../adr/0003-gui-technology.md)、[αβ探索プリセット画面](ALPHA_BETA_PRESET_UI_V1.md)

## 要約

画面（`ui/negai_league/`）は、条件を入れて「開始」を押すと、常駐プロセス `negai_league_service` がループ（`run_league_loop`）を別スレッドで実行します。画面は 1 秒ごとに進捗と結果を取得して表を更新し、「停止」で実行を止められます。画面サーバー（`tools/ui_server/serve.py`）に `--negai-service <実行ファイル>` を付けた時だけ、API（`POST /api/negai`）が有効になります。

## API 仕様（#98・#99 の画面が呼ぶ口）

ADR-0003 に従い、サーバーは常駐プロセスを 1 つ起動し、1 行 1 リクエスト・1 行 1 応答の JSON で往復します。リクエストごとのプロセス起動はしません。HTTP は `POST /api/negai`（本文は JSON、4096 バイトまで）です。

| cmd | 条件 | 応答 |
| --- | --- | --- |
| `start` | `rounds`（1〜1000、既定 3）、`games`（1〜10000、既定 8）、`max_plies`（1〜2048、既定 128）、`opening_plies`（0〜64、既定 4）、`simulations`（0〜4096、既定 16）、`seed`、`compare_pairs`（1〜1000、既定 8）、`compare_opening_plies`（0〜64、既定 8）、`min_score_rate`（0〜1、既定 0.5。仮の値: #197） | 状態。実行中なら `ok: false` |
| `status` | なし | `state`（`idle`・`running`・`stopping`・`done`・`stopped`・`failed`）、`total_rounds`、`current_round`、`rounds_done`、`accepted_rounds`、`message` |
| `stop` | なし | 状態。対局の途中でも局の境界で打ち切り、そのラウンドは学習も記録もしません |
| `result` | なし | `state` と、確定したラウンドごとの記録（`league_loop_to_json` と同じ形式。勝敗・終局理由・取り込み局数・同条件比較・採用） |

- 不正な命令・値は HTTP 400（`ok: false` と理由）、常駐プロセスが応答しない時は 502 です。数値以外の条件と、未知の命令は常駐プロセスへ渡しません。
- 同時に走るジョブは 1 件です。実行中の `start` は拒否します。

## 画面

条件の入力欄、開始・停止ボタン、進捗（状態とラウンドの進み・採用回数）、結果の表（ラウンドごとの自己対局の勝敗・終局理由・取り込み局数・同条件比較・得点率・採用）です。採用の下限の既定 0.5 は仮の値です（#197）。強さの実測は、リーグの稼働後に行います。

## 起動と検査

```
python3 tools/ui_server/serve.py --negai-service build/negai_league_service
```

- 検査: `NEGAI_LEAGUE_SERVICE=<実行ファイル> python3 tests/ui_negai_league_test.py`。開始・進捗・結果・停止を実プロセスで確かめます。環境変数が無い時は、画面の配信だけを確かめ、実プロセスの項目はスキップします。
- ループの本体は `tree_learning_cycle_test` の `test_league_loop` で確かめます。

## 未実装・残り

- #98（AI 作成UI）と #99（学習・評価UI）の画面への組み込み。この画面は単独で動き、上の API を #98・#99 が呼べば同じ操作ができます（#98・#99）。
- 進捗は、ラウンド単位です（局単位の進捗は未実装。#197）。
- 実行結果の保存と再開（ジョブの永続化）は未実装です（#197）。
