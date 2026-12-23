# AIリーグ League GUI / Ranking Dashboard v1

- 目的: リーグの結果（参加者・対局結果・Rating）を、順位表・版の比較・相性表で観測できる League GUI / Ranking Dashboard の設計と、その最初の実装範囲を定めます。
- 状態: 設計案 + 第1実装（Issue #323）。承認: 未承認（主担当の判断待ち）
- 最終確認日: 2026-12-23
- 関連: #323（本件）、#205（親。AI手法カタログ）、AIリーグ Rating Store v1（[LEAGUE_RATING_STORE_V1.md](LEAGUE_RATING_STORE_V1.md)）、AIリーグ対局 Scheduler v1（[LEAGUE_MATCH_SCHEDULER_V1.md](LEAGUE_MATCH_SCHEDULER_V1.md)）、対局結果ストア v1（[MATCH_RESULT_STORE_V1.md](../specifications/MATCH_RESULT_STORE_V1.md)）、Preset 選択画面（`ui/preset_select`）

## 要約

League GUI / Ranking Dashboard は、リーグの結果を人が読める画面にします。単純な AI 名の順位ではなく、版（checkpoint）ごとの比較、学習世代の回帰検知、相性の発見までを扱います。

- 第1実装は、リーグの結果を表す契約 JSON `kadoka.league_view` v1 を読み、順位表（Rating・不確実性・W/L/D・勝率・局数）、最新版と最良版の分離、版の比較（前の版との対局・最良版との対局）、相性表（参加者単位・AI 名単位）を表示する静的画面です。
- 計算（集計・順位・区間・回帰の警告）は、画面と切り離した純粋な関数（`ui/league_dashboard/league_model.js`）にまとめ、Node で検査します。
- 対局の実行、Rating の更新、結果の保存はこの画面の担当外です（[LEAGUE_RATING_STORE_V1.md](LEAGUE_RATING_STORE_V1.md)、[MATCH_RESULT_STORE_V1.md](../specifications/MATCH_RESULT_STORE_V1.md) が担当）。画面は値を受け取って表示するだけです。
- 最新版を自動的に最強として扱いません。最良版（`is_best`）は昇格の履歴から外部で決めたフラグを受け取り、画面は表示と比較だけをします。
- 仮の値（閾値・区間の z 値など）は、この文書の「仮の値」表に Issue 番号 `#323` を付けて記載します。

## 参加者の同一性（Participant identity）

表示名だけを ID にしません。参加者は次の項目の組で同一とみなします。

```
participant =
  ai_id
+ model/checkpoint id
+ config hash
+ search settings
+ time control
+ ruleset/game
+ hardware profile where relevant
```

第1実装では、契約 JSON の `participant_id` を一意な ID とし、`ai_id`、`version`、`config_hash` を参加者の属性として持ちます。同じ `participant_id` の重複は拒否します。上の項目の組（checkpoint、search settings、time control、ruleset、hardware profile）を `participant_id` にまとめる生成は、Registry / League Engine が担当します（#323 の残り）。

同じ AI でも v12 / v18 / v24、Direct / Search、Standard / Strong などを別の参加者として同時に載せられます。

## 契約 JSON: kadoka.league_view v1

画面が読む入力です。League Engine、CLI / headless の結果取り込みが作ります（取り込み口は #323 の残り）。

| フィールド            | 型   | 意味                      |
| ---------------- | --- | ----------------------- |
| `schema`         | 文字列 | 常に `kadoka.league_view` |
| `schema_version` | 整数  | 常に `1`                  |
| `league_id`      | 文字列 | リーグの ID（表示のみ）           |
| `participants`   | 配列  | 参加者の一覧（下表）              |
| `games`          | 配列  | 対局結果の一覧（下表）             |

参加者（`participants` の1件）:

| フィールド            | 型          | 意味                                                  |
| ---------------- | ---------- | --------------------------------------------------- |
| `participant_id` | 文字列        | 参加者の一意な ID                                          |
| `ai_id`          | 文字列        | AI の ID（版をまたいで同じ）                                   |
| `display_name`   | 文字列        | 表示名                                                 |
| `version`        | 整数または null | 版の番号（v12 なら 12）。版のない AI は null                      |
| `kind`           | 文字列        | `official` / `pure` / `custom` / `checkpoint` のいずれか |
| `family`         | 文字列        | AI の系統（例: `alpha-beta`、`mcts-puct`）                 |
| `rating`         | 数値または null | RatingStore の Rating。未評価は null                      |
| `rd`             | 数値または null | RatingStore の不確実性（RD）。未評価は null                     |
| `is_latest`      | 真偽         | 最新の版かどうか                                            |
| `is_best`        | 真偽         | 最良版として外部で決めたかどうか（自動判定しない）                           |
| `avg_move_ms`    | 数値または null | 1手あたりの平均思考時間（ミリ秒）                                   |
| `failures`       | 整数の表       | `timeout` / `error` / `illegal` の件数（任意）             |
| `config_hash`    | 文字列        | 設定の hash（表示のみ）                                      |

対局結果（`games` の1件）:

| フィールド          | 型   | 意味                                                     |
| -------------- | --- | ------------------------------------------------------ |
| `match_id`     | 文字列 | 対局の ID                                                 |
| `sente`        | 文字列 | 先手の `participant_id`                                   |
| `gote`         | 文字列 | 後手の `participant_id`                                   |
| `result`       | 文字列 | `win_sente` / `win_gote` / `draw` / `incomplete` のいずれか |
| `time_control` | 文字列 | 持ち時間の設定名（表示と時間制御別の集計に使う）                               |

`result` が `incomplete` の対局は、勝率と局数に入れません（件数だけ数えます）。

## 集計の規則

- 勝率（Win%）は `(勝ち + 0.5 × 引き分け) ÷ 完了局数` です。完了局数は `incomplete` を除いた局数です。
- 先手・後手の内訳（first / second split）は、その参加者が先手だった局と後手だった局を別々に数えます。
- 勝率の区間は Wilson の区間（95%、z = 1.96）で計算します。少数局の100%勝率を「確定最強」に見せないため、局数が `MIN_GAMES_FOR_RANKING` 未満の行には「少数局」の警告を付けます。
- Rating の不確実性（RD）は、そのまま表示します（画面で再計算しない）。
- 順位（Rank）は、Rating があれば Rating の高い順、同じなら勝率、局数、`participant_id` の順です。Rating がない行は Rating のある行の後ろに並べます。
- 版の比較:
  - `vs Prev`: 同じ `ai_id` で、版の番号が一つ前の参加者との対局の勝率です。前の版との局が無い場合は表示しません。
  - `vs Best`: 同じ `ai_id` の `is_best` の参加者との対局の勝率です。自分が最良版の時は表示しません。
- 回帰の警告（regression suspect）: `vs Prev` の局数が `MIN_GAMES_FOR_RANKING` 以上で、勝率が `REGRESSION_WIN_RATE` 未満の時に付けます。全体・時間制御別・失敗スイートの回帰検知は #323 の残りです。
- 相性表（head-to-head）: 行と列は参加者です。各セルは行の参加者から見た勝ち・負け・引き分け・局数・勝率を持ちます。AI 名単位の表は、`ai_id` ごとに対局を合算して作ります。同じ AI 同士の対局は、AI 名単位の表と版の比較では数えません（版の比較は別の表で扱います）。版の比較は `ai_id` の完全一致で絞り、版の番号順に並べます。

## 画面の構成

第1実装（`ui/league_dashboard/index.html`）:

1. 入力: 契約 JSON を入力欄に貼るか、サンプル（`ui/league_dashboard/sample_league_view.json`）を読みます。
1. 順位表: Rank、AI、版、Rating（±RD）、W、L、D、Win%（区間）、局数、先手勝率、後手勝率、vs Prev、vs Best、最新・最良の印、回帰の警告、平均思考時間、失敗件数。列の見出しで並べ替えができます。
1. 絞り込み: 種別（`kind`）、AI の ID、最低局数。
1. 相性表: 参加者単位の表。AI 名単位の表は切り替えで表示します。

## 完了条件（Issue #323 の対応）

Issue #323 の完了条件を、この v1 で扱う範囲と、残りの範囲に分けます。残りは #323 の中で続けて実装します。

| 完了条件                                | v1 の扱い       | 備考                                                                          |
| ----------------------------------- | ------------ | --------------------------------------------------------------------------- |
| League Builder                      | 未実装（#323 残り） | 参加者の選択、局数、時間制御などの設定画面。本体はリーグ起動の API が要る                                     |
| participant multi-select            | 未実装（#323 残り） | Builder と一緒に作る                                                              |
| checkpoint / version selection      | 未実装（#323 残り） | 契約 JSON の `version` を表示するまで。選択は Builder で行う                                 |
| ranking table                       | 実装           | 順位表（既定の並びと並べ替え）                                                             |
| Rating uncertainty                  | 実装           | RD を表示。Rating の計算は RatingStore                                              |
| AI detail                           | 一部実装         | 参加者の W/L/D、先後の内訳、平均思考時間、失敗件数。Rating 履歴のグラフは #323 残り                         |
| checkpoint history                  | 未実装（#323 残り） | 版の履歴の一覧。昇格の履歴の取り込みが要る                                                       |
| latest vs best separation           | 実装           | `is_latest` と `is_best` の印を分けて表示。最良版は自動判定しない                                |
| Rating graph                        | 未実装（#323 残り） | 版ごとの Rating の折れ線。学習ステップ・損失の重ねは任意                                            |
| head-to-head matrix                 | 実装           | 参加者単位と AI 名単位の2種                                                            |
| version matrix                      | 一部実装         | 相性表の絞り込み（同じ AI）で代用。`vs Prev` / `vs Best` は実装                                |
| direct version match                | 未実装（#323 残り） | 版を指定して対局を組む操作。Scheduler と Builder が要る                                       |
| Match Explorer                      | 未実装（#323 残り） | 個々の対局の詳細。対局記録（GameRecord）の参照が要る                                             |
| live standings                      | 未実装（#323 残り） | 実行中のリーグの更新。実行 API が要る                                                       |
| pause / resume                      | 未実装（#323 残り） | 実行 API が要る                                                                  |
| fairness controls                   | 未実装（#323 残り） | 先後・開始局面・乱数の釣り合いの検査                                                          |
| historical Hall of Fame             | 未実装（#323 残り） | 殿堂入りの一覧と再投入                                                                 |
| regression detection                | 一部実装         | `vs Prev` に基づく警告のみ。時間制御別・失敗スイートは #323 残り                                    |
| promotion workflow                  | 未実装（#323 残り） | 昇格の各ゲート（[CHAMPION_GATE.md](../specifications/CHAMPION_GATE.md) の規則を含む）の結果表示 |
| provenance                          | 未実装（#323 残り） | データセットへの参照。データ側の契約が要る                                                       |
| saved League presets                | 未実装（#323 残り） | 保存と読み込み。Builder と一緒に作る                                                      |
| CLI / headless result import / view | 未実装（#323 残り） | 契約 JSON をそのまま読めるため、取り込み口を作れば閲覧できる                                           |

## Participant の統計、比較の要件（設計のみ）

Issue の以下の要件は、v1 では扱わず、設計として残します（#323 残り）。

- Rating の方式: Elo に固定しません。Glicko、TrueSkill 風、ベイズの対比較モデルを候補にします（方式は Rating Store の担当）。
- 公平性: 同じ持ち時間、先後の釣り合い、開始局面の釣り合い、乱数 seed の釣り合い、鏡像の対局を保証できるようにします。
- ハードウェアの特化: 同一ハードウェア、推奨ハードウェア、同じ実時間、費用・電力で正規化、を別の比較として混同しません。
- 比較（Comparison）: Rating、勝率、遅延、ノード数・シミュレーション数、メモリ・VRAM、電力・費用、較正を並べ、強さだけでなくパレート前線を見られるようにします。
- Match Explorer、データセットへの導線、Hall of Fame の再投入は、上の完了条件表のとおり残りです。

## 仮の値（Issue #323 で定めた値）

仮の値は、この表の同じ行に Issue 番号（#323）を書きます。

| 項目                      | 仮の値                       | 理由                   | 確定させる Issue                 |
| ----------------------- | ------------------------- | -------------------- | --------------------------- |
| `MIN_GAMES_FOR_RANKING` | 30 局（#323）                | 少数局の勝率を確定扱いしないための下限  | #323 残り（統計の設計）              |
| 勝率の区間                   | Wilson の区間、z = 1.96（#323） | 閉じた式で求められ、JS で即計算できる | #323 残り（bootstrap との比較）     |
| `REGRESSION_WIN_RATE`   | 0.5（#323）                 | 前の版に勝ち越せない時に回帰の疑いとする | #323 残り（held-out との組み合わせ）   |
| 最良版の判定                  | 外部の `is_best` を受け取る（#323） | 最新版を自動的に最強扱いしない方針のため | #323 残り（promotion workflow） |

## 検査

- `ui/league_dashboard/league_model.js` の関数は、`tests/ui_league_dashboard_js_test.js`（Node）で検査します。
- 画面の配信と契約 JSON の読み込みは、`tests/ui_league_dashboard_test.py`（unittest）で検査し、CTest に `ui_league_dashboard_test` として登録します。
- 契約 JSON の例は `ui/league_dashboard/sample_league_view.json` にあります。
- 実装ファイル: `ui/league_dashboard/league_model.js`（計算）、`ui/league_dashboard/app.js`（表示）、`ui/league_dashboard/index.html`（画面）。
