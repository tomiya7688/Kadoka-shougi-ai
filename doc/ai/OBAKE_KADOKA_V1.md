# おばけ かどか v1 設計

- 状態: 段階 1 と段階 2 の一局の記憶・気散らし・headless 接続を実装（承認: 主担当 / 承認日: 2026-12-22）
- 最終確認日: 2026-12-22
- 関連: Issue #216、[欠落リスト](../development/gap_lists/obake-kadoka.md)、[Player API](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)、#84、#87、#203、#217、#428

## 要約

かどかは、完全な合法手一覧を使わず、盤面を素朴に見て「この駒を、ここへ」と指す軽量な Player です。段階 1 では、sfen から粗い候補を作り、seed 付き乱数で選び、Core に拒否された直前の候補を除く純粋ロジックを実装します。拒否時の再試行上限は 3 回です。上限に達した場合は、呼び出し側が Core から渡す合法手一覧から直前拒否候補を除いて選びます。league の結果から設定を自動で更新する経路は置きません。league の集計は人が読み、設定を手で決めます。段階 2 では、一局限定の記憶（`KadokaEpisodeMemory`）と、みかん等の気散らし（`KadokaDistraction`）を、手の選択とは別の乱数で足します。残りは未完了節に書きます。

## 目的

- 盤面の局所的な見方で候補を作り、将棋規則を完全には理解しない Player を作る。
- 同じ sfen、同じ seed、同じ拒否の列なら、同じ提案の列を再現する。
- 数値（重みや揺れ）は固定の推測値で済ませず、league の集計を人が読んで手で決める。league の結果で設定を自動的に変えない（#203 の仕様と同じく学習による自動更新は行わない）。
- 盤面評価を賢くしない。強さは不完全な認識と揺れで出し、評価関数や深い探索は追加しない（#216 の非目標）。

## 段階 1 の範囲

| 項目   | 内容                                                                                                                                                    |
| ---- | ----------------------------------------------------------------------------------------------------------------------------------------------------- |
| 入力   | `PlayerObservation`（sfen と手番）。Core の合法手一覧は入力にしない                                                                                                      |
| 候補   | 手番側の駒の粗い移動先（自駒の上は除く）。駒打ち、成り、二歩、打ち歩詰め、王手の判定は行わない                                                                                                       |
| 評価   | 取る駒の駒価値 × `material_weight` + 指した後に玉の隣に見える自駒数 × `king_guard_weight` + 粗い機動性 × `mobility_weight`                                                       |
| 揺れ   | 候補ごとに seed 付き乱数で `noise_weight` 倍の一様な値を足す                                                                                                             |
| 選択   | 直前拒否候補を除き、総合点が最大の候補を選ぶ。同点は乱数で決める                                                                                                                      |
| 再試行  | Core が `Illegal` を返したら、その候補を直前拒否として記録する。`Accepted` で空に戻す                                                                                              |
| 上限   | 同一手番の上限は 3 回（`max_attempts_per_turn`）。到達後は合法手一覧（呼び出し側が渡す）から直前拒否候補を除いて選ぶ。一覧が無ければ投了する                                                                   |
| 終局   | 手番側の玉が無い局面は提案しない（`nullopt`）                                                                                                                           |
| 候補が空 | 玉はあるが動ける駒が無い場合は投了し、理由 `no_candidate` を付ける                                                                                                             |
| 理由   | `selected_here`（選択）、`can_capture`（取る手）、`many_places`（粗い移動先が閾値以上）、`legal_fallback`、`no_candidate`、`retry_exhausted`                                    |
| 記憶   | 一局の中で拒否された候補 1 回ごとに `memory_weight` の減点（段階 2）。受理は回数だけ数える。終局・新規対局で `reset_episode` により完全に空へ戻す                                                          |
| 気散らし | 1 手番ごとに `distraction_rate` の確率で `mikan`、`window`、`sound` のいずれかの理由を付ける（段階 2）。手は変えず、探索予算に掛ける倍率（`budget_scale`）を 1 から `distraction_budget_drop` を引いた値にする |

### 拒否情報の受け渡し（決定）

拒否の理由は `runtime::ActionResult`（`status` と `reason`）で受け取ります。Player は `report(提案, ActionResult)` で結果を受け、`Illegal` の時だけ候補を記録します。`runtime/include/kadoka/runtime/player_api.hpp` の型をそのまま使い、新しい拒否型は作りません。

### 再試行上限の決定

- 既定の上限は Kadoka 側で 3 回とします。runtime の `max_engine_attempts_per_turn`（既定 3）と同じ値です。
- 直前拒否候補のみを除外します。上限到達時は合法手一覧から直前拒否候補を除いて選びます。合法手一覧は Core 側の責任で渡し、Kadoka は合法手を生成しません。
- 永久に同じ候補を出さないことは、上限による打ち切りと直前除外の組み合わせで保証します。

### 数値と調整

`KadokaConfig` の既定値は次のとおりです。

| 名前                        | 既定  | 根拠                                   |
| ------------------------- | --- | ------------------------------------ |
| `material_weight`         | 30  | 事前登録（#216 の取り込み範囲）                   |
| `king_guard_weight`       | 30  | 事前登録（#216 の取り込み範囲）                   |
| `mobility_weight`         | 4   | 事前登録（#216 の取り込み範囲）                   |
| `noise_weight`            | 8   | #216 の仮の初期値。手で決める（自動更新なし）            |
| `many_places_threshold`   | 4   | #216 の仮の初期値。手で決める（自動更新なし）            |
| `max_attempts_per_turn`   | 3   | #216 で決定                             |
| `memory_weight`           | 6   | #216 の仮の初期値。自動更新なし（拒否の繰り返しを避けるための減点） |
| `distraction_rate`        | 0.2 | #216 の仮の初期値。手で決める（自動更新なし）            |
| `distraction_budget_drop` | 0.1 | #216 の仮の初期値。探索予算への軽微な影響（自動更新なし）      |

設定の値は league の結果で自動的には変わりません。`measure_against` の集計（対局数、勝ち、引き分け、負け）は、人が読んで設定を手で決める材料です。学習による自動更新（勝率に応じた揺れや気散らしの増減、学習率、上限の自動調整）は行いません（#203 の仕様と同じ）。`KadokaConfig` は構築時の値のまま変わらず、設定を変えるには新しい値で `KadokaPlayer` を作り直します。

駒価値の表は次のとおりです。歩 1、香・桂 3、銀 5、金と成駒 6、角と馬 8、飛 10、龍 12、玉 0。

## 処理の流れ

```text
PlayerObservation（sfen, 手番）
  ↓ Position::from_sfen（手番の一致を検査）
  ↓ 玉が無ければ nullopt（終局）
  ↓ 上限に達したか
  ├─ 達した → 合法手一覧から直前拒否を除いて選ぶ（無ければ投了）
  └─ 未達 → 粗い候補を作る（USI 昇順）
        ↓ 候補ごとの総合点 + seed 付きの揺れ
        ↓ 直前拒否候補を除く
        ↓ 最大の候補を選ぶ（同点は乱数）
        ↓ 理由コードを付ける
  ↓ PlayerAction（Move）
Core
  ├─ Accepted → 再試行状態を空へ
  └─ Illegal  → 直前拒否として記録して同じ手番で再提案
```

## 再現性

同じ `KadokaConfig`、同じ seed、同じ観測の列、同じ拒否の列なら、提案の列は同じです。乱数は `std::mt19937_64` の生の出力だけを使い、分布の実装に依存しない一様な値を作ります。候補の順序は USI の昇順に固定します。

## 実装配置

- `tools/obake_kadoka/include/kadoka/obake_kadoka/kadoka_player.hpp`
- `tools/obake_kadoka/src/kadoka_player.cpp`
- `tests/obake_kadoka_player_test.cpp`（CMake の `obake_kadoka_player_test`）
- CMake ライブラリ `kadoka_shogi_obake_kadoka`（依存: `kadoka_shogi_core`、`kadoka_shogi_runtime`）

`Core` / `Runtime` に `if (kadoka)` の分岐は追加しません。

## 試験

`obake_kadoka_player_test` は次を検査します。

- 固定 sfen と固定 seed で、拒否を挟んだ提案の列が再現する。
- 候補は手番側だけから作られ、白は向きが反転する。
- 取る手は `can_capture` と `selected_here` の理由を持つ（揺れ 0、駒価値の重み 100 で唯一の最善にする）。
- 同点の候補は、seed を変えると別の候補が選ばれる。
- 候補が空の局面は投了（`no_candidate`）になる。
- 玉が無い局面は提案しない（終局）。
- 拒否された候補は直後の提案から除かれ、受理で再試行状態が空に戻る。
- 上限到達後は投了（`retry_exhausted`）になり、合法手一覧を渡すと直前拒否を除いて選ぶ（`legal_fallback`）。
- 観測の手番と sfen の手番が違う場合、不正な重みや上限 0 の場合は `std::invalid_argument` になる。
- 駒価値の表を検査する。
- 一局の記憶（拒否の減点、受理の計数、リセット）を検査する。
- 気散らしは同じ seed で同じ列になり、率 0 では起きず、率 1 では理由と予算倍率を持つ。率を変えても手の選択は変わらない。
- 拒否と受理を重ねても設定の値は変わらず、同じ設定と seed なら提案の列が同じになる。気散らし率を変えても同じ設定から同じ提案の列になる。
- headless 対局で、拒否（IllegalMove）と受理が探索器の `observe_move_feedback` へ正しい順で届く。同じ seed の `KadokaEngine` 同士は同じ手順になる。
- league 個体は検査を通り、設定が同じなら ID が同じで、数値が違えば ID も違う。`measure_against` は同じ引数で同じ内訳になり、測定の前後で設定の値は変わらない。
- `KadokaEngine` は拒否を一局の記憶へ入れ、玉が無い局面では投了を返す。演出は ON/OFF で理由の台詞だけが変わる。

## 段階 2

- 一局限定の `KadokaEpisodeMemory`。拒否された候補は `memory_weight` × 拒否回数だけ減点する。受理は回数を数える。`KadokaPlayer::reset_episode` で終局・新規対局に空へ戻す。
- `KadokaDistraction`。気散らしの乱数は手の選択の乱数と別の seed（`seed` を定数で混ぜる）から作るため、気散らしの有無で手は変わらない。1 回の `roll` で必ず乱数を 2 個引き、列の長さを呼び出し回数だけで決める。
- `KadokaChoice` に `distraction`（理由コード）と `budget_scale`（探索予算の倍率）を追加する。
- headless 接続（`KadokaEngine`）: `shogi::Engine` を実装し、`headless_match` の再試行へ入る。`Engine::observe_move_feedback(局面, 手, 受理か)` を新設し、`run_headless_match` が受理と IllegalMove の度に呼ぶ。既定は何もしない。Runtime は `ActionResult`（Engine 層から見て上位の型）を渡さず、受理の真偽だけを渡す。理由文字列は Kadoka 側で使わない。
- 上限到達時は `KadokaEngine::search` が Core の合法手一覧（`generate_legal_moves`）を `legal_fallback` として渡す。一覧は上限に達した時だけ生成する。
- league 接続: `make_kadoka_participant` が設定から個体（family と model_id は `obake_kadoka`、search_config_hash は重みと上限の hash）を作る。数値が変わると ID も変わる。
- 固定強さの測定: `measure_against` が基準 Engine と先後を交互に対局させ、かどかから見た勝ち、引き分け、負けを集計する。基準は `RandomLegalEngine`（合法手から一様）。
- 試行上限の接続: headless の `max_engine_attempts_per_turn` は、かどかの拒否上限 + 1 にする。Runtime の 3 回（既定）のうち、かどかの拒否が 3 回続くと 4 回目の提案に届かず、合法手一覧（`legal_fallback`）が使われないためである。`measure_against` はこの +1 を自動で設定する。既定の `MatchLimits` のまま `KadokaEngine` を動かすと、拒否が 3 回続いた時点で `EngineAttemptLimit` になる。
- 演出: `presentation_lines` が理由と気散らしを台詞へ変える。`presentation_enabled` が false なら空で、提案は変わらない（演出の ON/OFF で decision を変えない）。

## 段階 2 以降（未完了）

- GUI への表示接続（`ui/` に Kadoka の画面が無いため、画面の追加は別の作業）。`presentation_lines` の結果を表示する側だけが残る。

- Maru への測定（#203 の実装後）。

- league の定期実行（`ai_league` への本登録）。結果から設定を手で決める運用のみ（自動更新はしない）。

- Random への「明確に勝ち越す」は未達。測定結果は下の判断記録のとおり（段階 2 の候補は、盤面の粗い 1 手先に限るため、詰みや王手を作れない）。

- `KadokaThoughtTrace` の詳細化（理由の寄与、再試行の番号、設定と seed の版）。

- 成りと駒打ちの候補化。

- headless league への登録と、rejected telemetry・Dataset provenance への接続。

- 相対勝率の測定（Random、Maru）。Maru は #203 の実装後に行う。

## 仕様不足（#216）

本文の完了条件のうち、他 Issue の未実装部分を待つもの、または数値・仕様が決まっていないものを、ここに残します。推測の値は置きません。

- 依存: #217（履歴付き局面）: EpisodeMemory を次の手の探索へ反映する部分（千日手や連続王手の判定に履歴が要る）。
- 依存: #6（TrainingRecord schema）・#13・#14（Dataset Registry）: legal game data と rejected telemetry の分離、Dataset provenance への接続。
- 依存: #87（GUI の illegal 表示）・ui/ の画面追加: 「ここ」「かった うれしい」「まけた」の画面表示、画像表示の ON/OFF の接続。
- 依存: #203（Maru の実装）: Maru への相対勝率の測定。
- 依存: #428（League balance の記録）: 先後・複数 seed・version の集計の本登録。
- 仕様不足: 受理された手の正の経験（EpisodeMemory の「いける」）を候補の順位へ反映する重み。本文に数値も式も無いため、重みを決めるまで反映しない（受理は回数を数えるだけ）。
- 仕様不足: Thought Trace の詳細（寄与、再試行の番号、設定と seed の版）の項目と保存先の形式。
- 仕様不足: 気散らし（Distraction）の ON/OFF と、decision へ影響させる設定の単位。本文は設定項目名のみ。
- 仕様不足: 軽量ベンチマーク（microbenchmark）の計測条件（回数、入力局面）。時間で合否を決めるかは未決定。

## 判断記録

- 2026-12-22: league の結果から設定を自動で更新する経路（`adjust_config_from_league`）は削除する。学習による自動更新は行わず、設定は人が手で決める（承認: 主担当）。

- 2026-12-22: 段階 2 の気散らしは手を変えない（予算の倍率と理由だけ）。乱数は手の選択と別の seed から引き、発生の有無で列の長さが変わらないよう 1 回に 2 個引く。

- 2026-12-22: 記憶の重み `memory_weight` は league の調整対象外とする。拒否の繰り返しを避ける減点で、強さの符号が一定しないため。

- 2026-12-22: 固定強さの測定（`RandomLegalEngine` を相手に、平手から 512 手まで、40 局、seed 1000 から、先後交互）: 勝ち 0、引き分け 40、負け 0。かどかは駒を取る手を選べても玉を詰められず、手数の上限で引き分けになる。「Random に明確に勝ち越す」（#216）は未達で、今後の作業で候補（駒打ち、成り、王手）を増やして測る。試行上限を 3 のまま合わせると、拒否の 3 回目の後に負けが出るため（上の headless 接続の項）、league では +1 を入れた。`obake_kadoka_league_test` は 10 局を表示する（同じ関数の 40 局は別の実行で測った）。

- 2026-12-22: 段階 1 では盤面評価を粗い 1 手先の値（駒損、玉の隣の自駒数、機動性）に限る。深い探索、駒の利きの評価、学習による評価関数は追加しない（#216 の 130 行、406 行、427 行と衝突させないため）。

- 2026-12-22: 再試行上限は Kadoka 側 3 回。直前拒否候補のみ除外する。

- 2026-12-26: 本文の「実装時の取り込み範囲」（駒損 `material_weight` 30、玉の隣の自駒 `king_guard_weight` 30、機動性 `mobility_weight` 4）は、`KadokaConfig` の事前登録値として実装済みであり、本文の 427 行（盤面評価を賢くしない）との衝突は #519 に記録する対象とする。#519 への転記は主担当が行い、本作業では Issue へ書き込まない。
