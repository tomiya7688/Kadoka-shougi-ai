# League 順位・相性ダッシュボード v1

- 目的: 対局結果ストアの結果を、AI（参加者）を選んで順位・勝率・区間・相性で見る画面を定めます。
- 状態: 部分実装（v1）。完了条件 24 件のうち、基本の閲覧だけを実装しています。残りは「未実装」に依存先を書きます。
- 最終確認日: 2026-12-28
- 関連: [GUI 技術の決定（ADR-0003）](../adr/0003-gui-technology.md)、[対局結果ストア v1](../specifications/MATCH_RESULT_STORE_V1.md)、[AIリーグ Rating Store v1](../ai/LEAGUE_RATING_STORE_V1.md)、[AIリーグ対局 Scheduler v1](../ai/LEAGUE_MATCH_SCHEDULER_V1.md)、[αβ探索プリセット画面 v1](ALPHA_BETA_PRESET_UI_V1.md)、Issue [#323](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/323)

> 要約: 対局結果ストア（JSON Lines）を `tools/league_dashboard/league_view.py` で表示データ（JSON）にします。画面は、その JSON を選んで読み、参加者と持ち時間を選ぶと、順位表・相性の表・1人の詳細を描きます。対局の実行と Rating の更新は行いません。

この文書の日本語版が正本です。

## 構成

| 部品       | 場所                                                    | 役割                                                |
| -------- | ----------------------------------------------------- | ------------------------------------------------- |
| 表示データの作成 | `tools/league_dashboard/league_view.py`               | 結果ストアを検査し、参加者の組・持ち時間ごとに集計する（標準ライブラリのみ）            |
| 計算       | `ui/league_dashboard/league_logic.js`                 | 選んだ参加者の組の集計を足し合わせ、勝率・Wilson 区間・相性・詳細を作る（描画に依存しない） |
| 描画       | `ui/league_dashboard/index.html`、`app.js`、`style.css` | 読み込み・選択・表の描画だけを行う                                 |
| 配信       | `tools/ui_server/serve.py`                            | 既存の静的サーバーで `ui/` を配る（127.0.0.1 のみ）                |

作成手順は、次の 2 つです。

```
python3 tools/league_dashboard/league_view.py --matches <結果.jsonl> --out <view.json>
python3 tools/ui_server/serve.py
# ブラウザで /league_dashboard/index.html を開き、view.json を選ぶ
```

## 表示データ（kadoka.league_dashboard v1）

| 項目                      | 型        | 意味                                                                       |
| ----------------------- | -------- | ------------------------------------------------------------------------ |
| schema / schema_version | 文字列 / 整数 | `kadoka.league_dashboard` と `1`。画面は違う版を拒否します                             |
| game_count              | 整数       | 集計に入れた対局数（incomplete を除く）                                                |
| incomplete_count        | 整数       | 結果が incomplete の対局数（集計から外す）                                              |
| participants            | 文字列の配列   | 参加者 ID（昇順）                                                               |
| time_controls           | 文字列の配列   | 持ち時間のキー（例: `byoyomi_ms=5000,main_ms=60000`）                              |
| pairs                   | 配列       | 参加者の組（a < b）と持ち時間ごとの集計。`a_wins`、`b_wins`、`draws`、`games`、`a_sente_games` |

入力は [対局結果ストア v1](../specifications/MATCH_RESULT_STORE_V1.md) の規則で検査します。空行・JSON 不正・規則違反・match_id の重複は、行番号付きで拒否します。

## 計算の規則

- 勝率 = (勝ち + 0.5 × 引き分け) ÷ 対局数。
- 区間 = 勝ち点の割合に対する 95% の Wilson 区間。引き分けを 0.5 勝とする近似で、Rating の不確実性ではありません。
- 順位表は、選んだ参加者どうしの対局だけで集計します。対局数 0 の参加者は末尾です。
- 少数局: 対局数が 30 未満の行には「少数局（確定とみなさない）」と出します。30 は表示の既定値で、仮の値のため #323 で調整します。
- 相性の表は、行から見た勝ち・負け・引き分けと勝率です。対角は「-」です。
- 詳細は、相手ごと（対局数の多い順）と持ち時間ごと（選択に関係なく全件）に分けて出します。

## 完了条件の判定（#323）

| 完了条件                            | 判定  | 内容・依存先                                                      |
| ------------------------------- | --- | ----------------------------------------------------------- |
| League Builder                  | 未   | 参加者と持ち時間の選択のみ。リーグの実行・ラウンド数・組み方・seed・保存は未実装（対局実行側の仕様が必要）     |
| participant multi-select        | 済   | 表示データの参加者から複数選択（全選択・全解除つき）                                  |
| checkpoint/version selection    | 未   | 結果ストアに checkpoint 情報が無い。依存: #428（リーグ対戦と AI の紐付け）            |
| ranking table                   | 部分  | 順位・W・L・D・勝率・区間・対局数・先後・少数局の印。Rating・Version・平均思考時間・失敗率は未実装   |
| Rating uncertainty              | 部分  | Wilson 区間で代用。Rating 自体は C++ の RatingStore にあるが、表示データへの出力が無い |
| AI detail                       | 部分  | 全体・相手ごと・持ち時間ごと・先後。Rating 履歴・config・学習世代は未実装                 |
| checkpoint history              | 未   | 依存: #428                                                    |
| latest vs best separation       | 未   | 昇格（promotion）の記録が無い。依存先は未確定（昇格の仕様が必要）                       |
| Rating graph                    | 未   | Rating 履歴の出力が無い（RatingStore の履歴出力が必要）                       |
| head-to-head matrix             | 部分  | 参加者単位の相性表。AI 名単位への集約は未実装                                    |
| version matrix                  | 部分  | 参加者単位の表で代用。世代の並べ替え・回帰の検知は未実装                                |
| direct version match            | 未   | 画面から対局を組む機能は無い（Scheduler と対局実行の仕様が必要）                       |
| Match Explorer                  | 未   | 1局の棋譜・評価の表示は未実装（GameRecord の参照が必要）                          |
| live standings                  | 未   | 実行中のリーグを扱わない（対局実行側が必要）                                      |
| pause/resume                    | 未   | 同上                                                          |
| fairness controls               | 未   | 先後・seed の釣り合いの表示は未実装（Scheduler の仕様は存在）                      |
| historical Hall of Fame         | 未   | 依存: #428                                                    |
| regression detection            | 未   | 世代間の比較の仕組みが無い                                               |
| promotion workflow              | 未   | 依存先は未確定                                                     |
| provenance                      | 未   | 結果ストアに出所の情報が無い                                              |
| saved League presets            | 未   | 保存機能は未実装                                                    |
| CLI/headless result import/view | 部分  | CLI で結果ストアから表示データを作り、画面で閲覧する。結果の取り込み（import）は未実装            |

## 仕様の選択

- 画面の作り: 静的な HTML・JavaScript を、既存の `ui/` 配信サーバーから配る（ADR-0003 に従う）。採用理由は、新しい外部依存とビルドが要らず、既存の画面と同じ仕組みで動くためです。退けた案は、API サーバーを作る案（配信範囲を広げる）と、フレームワークを入れる案（外部依存が増える）です。
- 表示データの読み込み: 利用者がファイルを選びます。配信サーバーは `ui/` の外を配らないため、任意のパスを読む API は作りません。
- 集計の場所: Python で組ごとの集計を作り、JavaScript で選択された参加者の分を足し合わせます。選択を変えても Python を再実行せず、対局の全件はブラウザへ送りません。
- Rating の扱い: Python で Glicko を再実装せず、Wilson 区間を不確実性の代用にします。退けた案は、JavaScript で Rating を計算する案（C++ の RatingStore と二重になる）です。Rating の履歴を出力する仕組みを入れた時に差し替えます。
- 参加者の識別: 表示名ではなく結果ストアの参加者 ID を使います。model/checkpoint・config hash・探索設定の合成 ID は、結果ストアに無いため未対応です。依存: #428。

## 依存と備考

- #428 の現在の題名は「Kadokaリーグ対戦から各AIを学習させる」です。リーグ登録の仕様そのものは、この Issue の依存先として扱いました。checkpoint と AI の紐付けは #428 の決定を待ちます。
- #217（履歴を持つ探索の共通基盤）は、この画面の表示には使いません。

## 検査

- `python3 -m unittest tests/league_dashboard_test.py`（検証、集計、CLI、画面の配信、画面の計算の Node 検査）
- `node tests/league_dashboard_js_test.js`（画面の計算）
