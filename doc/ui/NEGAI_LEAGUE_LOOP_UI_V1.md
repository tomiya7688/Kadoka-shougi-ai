# 願いの大樹 ループ画面 v1（学習・対局・再学習）

- 目的: 願いの大樹の「学習▶対局▶再学習」のループを、AI 作成ツールの画面から開始・停止・結果確認できるようにします（D-55、Issue #197）。
- 状態: 実装済み（v1。AI 側の接続、N 局ごとの学習、学習データの元の選択、統合画面に組み込む部品と統合画面の外枠）。統合の画面の各タブの中身（#98・#99・#323）は未実装です。
- 最終確認日: 2026-12-18
- 関連: [木の学習の土台](../ai/tree/TREE_TRAINING_BASE_V1.md)、[GUI 技術の決定（ADR-0003）](../adr/0003-gui-technology.md)、[αβ探索プリセット画面](ALPHA_BETA_PRESET_UI_V1.md)

## 要約

画面の部品（`ui/negai_league/panel.js`）は、条件を入れて「開始」を押すと、常駐プロセス `negai_league_service` がループ（`run_league_loop`）を別スレッドで実行します。画面は 1 秒ごとに進捗と結果を取得して表を更新し、「停止」で実行を止められます。画面サーバー（`tools/ui_server/serve.py`）に `--negai-service <実行ファイル>` を付けた時だけ、API（`POST /api/negai`）が有効になります。

## API 仕様（#98・#99 の画面が呼ぶ口）

ADR-0003 に従い、サーバーは常駐プロセスを 1 つ起動し、1 行 1 リクエスト・1 行 1 応答の JSON で往復します。リクエストごとのプロセス起動はしません。HTTP は `POST /api/negai`（本文は JSON、4096 バイトまで）です。

| cmd | 条件 | 応答 |
| --- | --- | --- |
| `start` | `rounds`（1〜1000、既定 3）、`games`（1〜10000、既定 8）、`learn_every_n_games`（N。1〜`games`、既定 8。`games` が 8 未満なら `games`。仮の値: #197）、`data_source`（`league_all`・`own_games`・`auto`・`league_random_mix`。既定 `own_games`）、`mix_ratio`（0〜1、既定 0.5。仮の値: #197）、`auto_own_games_threshold`（既定 32。仮の値: #197）、`max_plies`（1〜2048、既定 128）、`opening_plies`（0〜64、既定 4）、`simulations`（0〜4096、既定 16）、`seed`、`compare_pairs`（1〜1000、既定 8）、`compare_opening_plies`（0〜64、既定 8）、`min_score_rate`（0〜1、既定 0.5。仮の値: #197） | 状態。実行中なら `ok: false`（HTTP 409） |
| `status` | なし | `state`（`idle`・`running`・`stopping`・`done`・`stopped`・`failed`）、`total_rounds`、`current_round`、`rounds_done`、`accepted_rounds`、`learn_every_n_games`、`data_source`、`message` |
| `stop` | なし | 状態。対局の途中でも局の境界で打ち切り、そのラウンドは学習も記録もしません |
| `result` | なし | `state` と、確定したラウンドごとの記録（`league_loop_to_json` と同じ形式。勝敗・終局理由・取り込み局数・同条件比較・採用） |
| `start` の任意項目 | `league_games_dir`（リーグの棋譜フォルダ。中の `.jsonl`（usi_match の games.jsonl と同じ行の形式）を名前順に読み、学習データの元の `league_pool` にする。無ければ空。読めない時は 400。`status` に `league_pool_games`（読んだ局数）と `league_skipped_rows`（形式が合わず対象外にした行数）を出す。#323） |
| `trigger` | `league_games`（リーグの対局数の現在値）、`every_games`（1 以上）、`start` と同じ条件 | リーグの対局数が前回の起動から `every_games` 局以上増え、ジョブが実行中でなければ `start` と同じ条件で起動します。応答は `started`（真偽）と `state` です（yuki_job.py の `trigger` と同じ形） |

- 範囲外・不正な値は HTTP 400（`ok: false` と理由。N が 0 や局数超過、未知の `data_source` を含む）、常駐プロセスが応答しない時は 502 です。数値以外の条件と、未知の命令は常駐プロセスへ渡しません。
- 同時に走るジョブは 1 件です。実行中の `start` は拒否します。

## 共通の学習の入口（全 AI の雛形、D-57、Issue #197）

学習の入口（起動・停止・進捗・結果）の命令は、全 AI で同じ形にします。`negai_league_service` の形を、共通の雛形として次に書きます。他の AI は、`start` の条件のうち AI 固有のものだけを変え、命令の名前と応答の形は変えません。

| 項目 | 共通の形 |
| --- | --- |
| 通信 | 常駐プロセス 1 つ。1 行 1 リクエスト・1 行 1 応答の JSON（ADR-0003）。HTTP は `POST /api/<AI の識別子>` |
| 命令 | `start`・`status`・`stop`・`result` の 4 つだけ。ジョブは AI ごとに 1 件 |
| `start` の共通条件 | `rounds`、`games`、`seed`、`learn_every_n_games`（N）、`data_source`（学習データの元）、`min_score_rate`（採用の下限） |
| `start` の AI 固有条件 | 探索や学習器の条件（ネガイは `max_plies`・`opening_plies`・`simulations`・`compare_pairs`・`compare_opening_plies`） |
| `status` の応答 | `ok`、`state`（`idle`・`running`・`stopping`・`done`・`stopped`・`failed`）、`total_rounds`、`current_round`、`rounds_done`、`accepted_rounds`、`message`。局単位の進捗（`games_learned`）を足す |
| `stop` の応答 | `status` と同じ形。停止は局の境界で効く |
| `result` の応答 | `ok`、`state`、`result`（ラウンドごとの記録: 勝敗・終局理由・取り込み局数・同条件比較・採用・使った N と学習データの元） |
| エラー | `{"ok": false, "error": "…"}`。不正な値は HTTP 400、常駐プロセスの不応答は 502 |

## AI ごとの N（何局ごとに学習するか）（D-57）

- N は AI ごとに個別に設定します。学習の重さは AI によって違うため、共通の定数にしません。`start` の `learn_every_n_games` で上書きでき、画面にも AI ごとの入力欄を置きます。
- ネガイの N の既定値は 8 です（仮の値: #197）。理由は、木への取り込みが軽く（1 局の取り込みは手の数だけの加算）、同条件比較は 1 回に 16 局（組 8）の対局が要るため、比較の費用に見合う局数をまとめるためです。現行 v1 は N=ラウンドの局数（既定 8）と同じ動きです。実測で決め直します（#197、#428）。
- 範囲は 1 以上、ラウンドの局数以下です。1 は終局ごと、リアルタイム（対局中の取り込み）は後続です（#428）。

## 学習データの元の選択（D-57）

`data_source` で、次のいずれかを選びます。

| 値 | 意味 |
| --- | --- |
| `league_all` | リーグ全体のデータ（全参加者の対局）から学習する |
| `own_games` | リーグの中で自分の対局だけから学習する |
| `auto` | 自動選択。次の規則で、ラウンドごとに `league_all` か `own_games` を選ぶ |
| `league_random_mix` | リーグ内から seed で無作為に取った一部を、自分の対局に混ぜる（混ぜる割合 `mix_ratio`。同じ計画なら同じ分割） |

- 自動選択の規則（案。閾値は仮の値: #197）: 自分の対局の局数が閾値 M（既定 32）未満なら `league_all`、M 以上なら `own_games` を選びます。選んだ元と理由は結果の記録に残します。他の規則（直前の A/B の結果で切り替える等）は実測してから決めます（#428）。
- リーグの棋譜（`league_pool`）は `start` の `league_games_dir` で渡します（#323）。空の時は、`league_all`・`league_random_mix`・`auto` も `own_games` に落ち、記録の `effective_sources` に `own_games:league_pool_empty` と理由を残します。`league_all` は league_pool 全体、`league_random_mix` は league_pool から seed で `mix_ratio` 分を無作為に取って自分の対局に混ぜ、`auto` は自分の対局の累計が閾値未満で league_pool があれば `league_all`、それ以外は `own_games` を選びます。`auto` の規則の実測による見直しは残件です（#197、#428）。
- ネガイの既定の選択は `own_games` です。理由は、木が自分自身の対局で強くなる設計（学習▶対局▶再学習）で、他者の対局を混ぜると木の統計が自分の指し方から離れるためです。現行 v1 の動きもこれと同じです（自己対局だけを取り込みます）。
- 軽量リーグのデータを初期データに使う場合も、ここでの選択とは別に、必要な AI だけが使います。

## 画面

条件の入力欄、開始・停止ボタン、進捗（状態とラウンドの進み・採用回数）、結果の表（ラウンドごとの自己対局の勝敗・終局理由・取り込み局数・同条件比較・得点率・採用）です。採用の下限の既定 0.5 は仮の値です（#197）。強さの実測は、リーグの稼働後に行います。

## 起動と検査

```
python3 tools/ui_server/serve.py --negai-service build/negai_league_service
```

- 検査: `NEGAI_LEAGUE_SERVICE=<実行ファイル> python3 tests/ui_negai_league_test.py`。開始・進捗・結果・停止・`trigger`・N の既定と範囲外の 400・`data_source` の記録を実プロセスで確かめます。環境変数が無い時は、画面の配信だけを確かめ、実プロセスの項目はスキップします。
- ループの本体は `tree_learning_cycle_test` の `test_league_loop` と `test_league_loop_every_n`（N ごとの学習回数、範囲外の拒否、学習データの元の選択と記録）で確かめます。

## 学習の契機（N 局ごと）（D-56・D-57、Issue #197・#428）

実装済みです。`learn_every_n_games`（N）は 1 つの仕組みで、ラウンドの自己対局の N 局ごとに、学習データの元から棋譜を選び、候補の木へ学習し、同条件で採用中の木と比べ、改善した時だけ採用します。N=1 は終局ごと、N=ラウンドの局数はラウンド単位、N 未指定（API では既定の 8、`games` が少なければ `games`）です。ラウンドの記録には、使った N、学習の回数（`learn_events`）、採用の回数（`accepted_events`）、要求した学習データの元と実際に使った元（`effective_sources`）を残します。ラウンドの比較の欄は、そのラウンド内の全イベントの合計です。

- N は AI ごとに設定でき、ネガイの既定は 8 です（仮の値: #197。木への取り込みは軽く、同条件比較は 1 回に組の数×2 局かかるため、比較の費用に見合う局数をまとめます）。範囲は 1 以上、ラウンドの局数以下で、範囲外は 400 です。
- リアルタイム（対局の進行中に取り込む方式）は未実装です（#428）。現在の対局は、ラウンドの局を生成し終えてから N 局ごとに学習します。
- 「リーグの対局から N 局ごと」の起動は、`trigger`（`league_games` と `every_games`）で行います。リーグの棋譜の読み込みは `start` の `league_games_dir` で行います（#323。`trigger` の `league_games` は対局数の現在値で、フォルダの指定ではありません）。

## 統合の画面への組み込み（D-58）

GUI は AI ごとの個別画面を作らず、統合の画面 1 つにします。統合の画面は #98（AI 作成UI）・#99（学習・評価UI）・#323（リーグ画面）から入ります。ネガイの画面は、その部品として組み込めるように、`ui/negai_league/panel.js` が `mountNegaiLeaguePanel(container)` を公開します（戻り値は後片付けの関数）。DOM は部品が container の中に作り、命令は共通の入口（`/api/negai`）へ送ります。`index.html` は、統合の画面ができるまでの確認用の薄い外枠で、ネガイ専用の画面ではありません。統合の画面の外枠は `ui/integrated/index.html` です（下の「統合の画面の構成」）。

## 統合の画面の構成（D-58）

- 入口: `ui/integrated/index.html`（配信: `/integrated/index.html`）。外枠は `ui/integrated/app.js` の `mountIntegratedApp(container)` で作り、タブを切り替えます。URL の `#` の値（`create`・`learn`・`league`）で開くタブを選べます。
- タブの一覧（順序は #98・#99・#323 の順）:

| タブ（id） | 担当 Issue | 中身 | 状態 |
| --- | --- | --- | --- |
| AI作成（`create`） | #98 | 未実装 | 「未実装（#98）」と表示。ダミーの値は出さない |
| 学習・評価（`learn`） | #99 | `ui/negai_league/panel.js` の `mountNegaiLeaguePanel` を組み込む（ネガイの N・学習データの元・開始・停止・結果） | 実装済み（ネガイのみ。他 AI の部品は #98・#99 で追加） |
| リーグ（`league`） | #323 | 未実装 | 「未実装（#323）」と表示 |

- タブごとの状態: タブを離れる時は、組み込んだ部品の後片付け（ポーリングの停止）を先に行います。戻った時は部品を組み直すので、表示は API の状態から取り直します（画面側には保存しません）。
- 命令の経路: 組み込んだ部品は、共通の入口 `POST /api/negai`（start・status・stop・result）だけを呼びます。`serve.py` のルートは変えません。
- 他 AI の画面を足す時: 統合の外枠の `TABS` に、部品を組み込む関数（`mount(container)` が後片付け関数を返す形）を並べます。AI ごとの個別の画面は作りません（D-58）。
- 検査: `tests/ui_negai_league_test.py` の `test_integrated_page_is_served` が、統合の画面の HTML・JS・CSS と部品の配信を確かめます。ブラウザでの実画面の確認は未実施です（完了とは扱いません）。

## 残件（AI のリーグ登録と実行、軽量リーグ）

- 共通の入口の他 AI への展開: 未実装です（D-57。ネガイの形が雛形です）。
- リアルタイムの取り込み、`auto` の規則の実測による見直し: 未実装です（D-56・D-57、#197、#428）。リーグの棋譜の読み込みは実装済みです（#323）。
- 統合の画面（#98・#99・#323）の各タブの中身: 未実装です。統合の外枠とネガイの部品だけが先にあります（D-58）。
- AI のリーグ登録と実行を GUI から行うこと: 未実装です。この画面は木が自分自身と対局するループだけで、リーグへの登録・リーグ戦の実行は含みません（#323、#428、#98・#99）。
- 軽量リーグの参加者数は固定しません。ループが軽量リーグのデータを使う場合も、参加者の数は条件として受け取り、定数にしません（#323）。現在のループは軽量リーグを使っていないため、固定の数はありません。
- ブラウザでの実画面の確認: 未実施です。画面の表示・操作は、ヘッドレスブラウザ（UI Analyzer）での検査を行っていません（#197）。

## 未実装・残り

- 統合の画面の各タブの中身（AI作成 #98、学習・評価で他 AI の部品 #99、リーグ #323）。外枠は `ui/integrated/` にあります。
- 進捗は、ラウンド単位です（局単位の進捗は未実装。#197）。
- 実行結果の保存と再開（ジョブの永続化）は未実装です（#197）。
