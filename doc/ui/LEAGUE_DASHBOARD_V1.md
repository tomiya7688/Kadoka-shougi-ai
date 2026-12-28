# League GUI / Ranking Dashboard v1

- 目的: 多数の AI・checkpoint を選んで League を組み、順位・勝率・相性・学習世代の強さを観測する画面の設計と契約を定めます。
- 状態: 部分実装（v1。Issue #323 は未完了。League 本体との接続は #302 待ち）
- 最終確認日: 2026-12-28
- 関連: [GUI 技術の決定（ADR-0003）](../adr/0003-gui-technology.md)、[Rating Store](../ai/LEAGUE_RATING_STORE_V1.md)、[対局結果ストア](../specifications/MATCH_RESULT_STORE_V1.md)、Issue #323（親 #205）

## 要約

画面は `ui/league_dashboard/`（静的 HTML・CSS・JavaScript）です。ロジックは DOM に触れない `model.js` に集め、Node で検査します。データは LeagueBundle（JSON）で受け取り、League Engine や #302 が無くても、この形の JSON があれば全機能が動きます。CLI/headless の対局結果 JSONL も読み込めます。

## 技術の決定

- 採用: ADR-0003 の静的画面（既存の `ui/alpha_beta_preset/` と同じ方式）。ビルド工程と依存が増えず、既存の配信サーバー（`tools/ui_server/serve.py`）でそのまま配れます。
- 退けた案: Qt と Dear ImGui（ADR-0003 で却下済み）。League 画面のためだけに SPA フレームワークを足す案（ビルド工程が増えるため）。

## データの契約（LeagueBundle `kadoka.league_view.v1`）

League Engine → 対局記録 → Rating/統計集計 → League Store → ViewModel → GUI の流れのうち、GUI は ViewModel の JSON だけを読みます。

| 項目 | 内容 |
| --- | --- |
| participants[] | id・ai_id・family・kind（official/pure/custom/checkpoint）・version・generation・checkpoint_id・config_hash・search・time_control・ruleset・hardware・promoted・resources・dataset_provenance・training_step/loss |
| matches[] | match_id・sente・gote・result（win_sente/win_gote/draw/incomplete）・time_control・time_ms・failure{kind,who}・suite・benchmark_mode・eval_trace・decisive_position・record_reference |
| promotions[] | checkpoint・decision（promoted/hold/rollback）・gates[{name,pass,detail}] |
| hall_of_fame[] | participant_id・category |
| live | state・scheduled・games_per_second・workers・errors |

participant の同一性は `participantKey` が、ai_id・checkpoint・config hash・探索設定・持ち時間・ルール・ハードウェアの複合で決めます。表示名だけを ID にしません。matches は [対局結果ストア](../specifications/MATCH_RESULT_STORE_V1.md) の行と上位互換です。

## 画面と完了条件の対応

| 完了条件 | 実装 |
| --- | --- |
| League Builder・multi-select・世代選択 | Builder タブ。`buildLeagueConfig`（selected/latest/best/latest+previous、kind・family・hardware・Hall of Fame の絞り込み） |
| 順位表・Rating 不確実性 | Ranking タブ。`buildRanking`（Rating・RD・W/L/D・直近・vs Prev・平均手時間・失敗率・並べ替え・絞り込み） |
| AI 詳細・checkpoint 履歴・来歴 | AI Detail タブ。`aiDetail` |
| latest と best の分離 | `bestAndLatest`。best は promoted のうち Rating 最大で、最新を自動で最強扱いしません |
| 版比較・直接対戦 | Versions タブ。`versionTable` と、Builder の latest+previous。Versions タブの「直接対戦」欄で 2 版（A・B）を選ぶと `buildDirectMatchConfig` で設定と検査結果を表示します（対局の実行は #302 待ち） |
| Rating グラフ | `ratingGraph`（95% 区間・損失・昇格/ロールバック印） |
| 対戦表・版行列 | `headToHead`（checkpoint 単位と AI 名単位）、`versionMatrix`（退行と 3 すくみ） |
| Match Explorer・来歴 | `listMatches`・`matchDetail`・`matchProvenance` |
| Live・pause/resume | `liveStatus`・`applyControl`（制御要求 `kadoka.league_control.v1` を作る。Engine が受け取る部分は #302 に依存） |
| 公平性 | `generatePairings`・`checkFairness`（先後均等・同一持ち時間・シード固定・鏡像対局）。ハードウェア比較は benchmark_mode（same_hardware・native_hardware・same_wallclock・cost_normalized）を分け、混在は拒否します |
| 退行検出・昇格 | Versions タブの「退行検出（latest 対 best）」で `detectRegressions`（全体・相手別・持ち時間別・旧失敗スイート）を表示。Promotion タブで `promotionWorkflow`（ゲート結果と閾値設定、自動昇格は `auto_promote` 設定時のみ） |
| Hall of Fame | `hallOfFame`。Builder の「Historical Champions（Hall of Fame のみ）」絞り込みで `buildLeagueConfig` の `hall_of_fame` を使って再投入 |
| プリセット | `BUILTIN_PRESETS`（9 種）と `savePreset`/`loadPreset`（`kadoka.league_preset.v1`） |
| CLI/headless 取り込み | 対局 JSONL は `parseMatchJsonl` で読み、参加者は対局から作ります（設定は無し）。`importHeadlessResult` は participants JSON 付きの取り込み関数で、画面からはまだ使っていません（参加者 JSON の入力欄は未定。#323） |
| プリセットの保存・読込 | 現在の設定を `kadoka.league_preset.v1` の JSON ファイルへ書き出し、同じ形式のファイルを読み込みます（画面内の一時保存は同じ画面の中だけ有効） |

## 統計

Rating の既定は Glicko-1 形式で、[Rating Store](../ai/LEAGUE_RATING_STORE_V1.md) と同じ式（初期 1500・RD 350・RD 下限 30）です。`computeRatings(participants, matches, method)` と `buildRanking(bundle, {method})` で方式を切り替えます。方式は `glicko1`（既定）・`elo`（K=32。RD は持たないため null。区間は出さない）・`glicko2`（Glickman 2013、τ=0.5、初期 σ=0.06）です。Elo の K（32。1500 同士の対局で勝敗ごとに ±16）は一般的な既定値で、repo に既存の Elo K が無いため、League での確定は #323 で行います。Glicko-2 の τ（0.5）と初期 σ（0.06）は Glickman（2013）の標準値で、League での τ の確定も #323 で行います。TrueSkill 風・Bayesian paired は拒否します（#323）。順位表で選んだ方式は、版表（`versionTable`・`bestAndLatest`）・Rating グラフ（`ratingGraph`）・AI 詳細（`aiDetail`）・比較（`compareParticipants`）にも渡します。引数を省略した時は glicko1 です。elo は RD を持たないため、Rating グラフの 95% 区間は null（描かない）です。勝率は Wilson 区間、再現可能な bootstrap 区間も用意します。30 局未満、または区間が 50% をまたぐ時は警告を出し、少数局の全勝を確定扱いにしません。

## 未達・今後（Issue 番号つき）

- TrueSkill 風・Bayesian paired 方式の追加（#323。依存先の定義が無いため、指定は拒否のままです）。Elo・Glicko-2 は実装済みです。
- League の実行・pause/resume の実処理、worker 状態の供給（#302 の League 本体に依存。GUI は契約の JSON と制御要求だけを扱います）。
- 「この対局群を dataset へ送る」導線（#323 で将来検討。来歴の項目の用意までです）。
- UI Analyzer による画面の自動検査への登録（#103）。

## 仕様不足（#323）

次の項目は、仕様や根拠が repo に無いため推測で決めていません。現状の扱いを示し、確定は #323 で行います。

- TrueSkill 風・Bayesian paired 方式: 入力・更新式・区間の定義が無いため、指定は拒否のままです。
- Elo の K（現在 32）と Glicko-2 の τ（現在 0.5）: 一般的な既定値です。League の実データに基づく確定値は未定です。
- 自動昇格の閾値: `auto_promote` の既定は無効です。各ゲートの数値（最低対局数・Rating 差など）の既定値は未定です。
- Rating 方式の適用範囲: 本版で順位表・版表・Rating グラフ・AI 詳細・比較に広げました。対戦表と版行列は勝率だけを使うため方式に依存しません。Rating を使う新しい画面を足す時は、同じ引数を渡す必要があります（#323）。
- cost_normalized（費用・電力の正規化）: 費用と電力の測定元と単位が未定です。現在は正規化の計算を行わず、入力の値をそのまま比べます。
- dataset への送信導線: 送信先・形式・承認の流れが未定です。来歴の項目だけを用意しています。

## 検査

`tests/ui_league_dashboard_js_test.js`（model.js の関数）と `tests/ui_league_dashboard_test.py`（画面ファイル・サーバー・JS テストの呼び出し、app.js の配線の確認）を、CTest の `ui_league_dashboard_test` から実行します。app.js の操作そのものは DOM を使わないため、配線は文字列の検査までです（画面の実操作の試験は #103 の対象）。
