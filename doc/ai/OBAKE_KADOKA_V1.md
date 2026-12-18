# おばけ かどか v1

- 目的: 完全な合法手一覧や本格探索に頼らず、盤面を素朴に見て1手を指す軽量の Player の仕様と実装場所を示します。
- 状態: v1 実装。依存の完了待ちの項目（22・24 と、共通部分の依存）は未了です。下の「未了と依存」を参照。
- 最終確認日: 2026-12-18
- Issue: #216（関連: #84 #87 #203 #6 #8 #13 #14 #16 #217 #305 #428）
- 実装: `engines/obake_kadoka/`、テスト `tests/obake_kadoka_test.cpp`・`tests/obake_kadoka_league_test.cpp`、計測 `tests/obake_kadoka_bench.cpp`・`tests/obake_kadoka_vs_random.cpp`

## 要約

かどかは、完全な合法手一覧に頼らず、盤面を素朴に見て「この駒を、ここ」と指す Player です。
提案は Core（TurnRunner）が判定し、違法手は状態を変えずに拒否されます。拒否された時は同じ手番で再計算して刺し直します。
対局中だけ、拒否と受理の経験を `KadokaEpisodeMemory` に覚え、新しい対局の開始で空へ戻します。
無関係な思考（みかん等）は `KadokaDistraction` が再現可能に発生させ、記憶とは分けて扱います。
台詞と画像は `KadokaPresenter` が reason code から作り、判断には影響しません。
League へは `make_kadoka_participant`、Dataset Registry へは `make_kadoka_dataset_metadata` で接続します。

## 配置

| 責務 | 型・関数 | 場所 |
| --- | --- | --- |
| Player（Engine） | `KadokaEngine` | `engines/obake_kadoka/include/kadoka/obake_kadoka/kadoka_engine.hpp` |
| 設定・provenance | `KadokaConfig`、`kadoka_provenance_entries` | `kadoka_config.hpp` |
| 知覚（盤面・持ち駒・到達範囲） | `KadokaPerception` | `kadoka_perception.hpp` |
| 候補生成 | `KadokaCandidateGenerator` | `kadoka_candidate_generator.hpp` |
| 思考の選択 | `KadokaBrain`、`KadokaDecision` | `kadoka_brain.hpp` |
| 思考の軌跡 | `KadokaThoughtTrace` | `kadoka_thought_trace.hpp` |
| reason code | `KadokaReason`、`reason_code` | `kadoka_reason.hpp` |
| 同一手番の拒否記録 | `KadokaRetryState` | `kadoka_retry_state.hpp` |
| 一局限定の経験 | `KadokaEpisodeMemory` | `kadoka_episode_memory.hpp` |
| 無駄な推論 | `KadokaDistraction` | `kadoka_distraction.hpp` |
| 台詞・画像・GUI 接続点 | `KadokaPresenter`、`KadokaPresentationFrame` | `kadoka_presenter.hpp` |
| 拒否・棋譜の telemetry | `serialize_rejected_jsonl`、`serialize_legal_game_jsonl` | `kadoka_telemetry.hpp` |
| League・Dataset への接続 | `make_kadoka_participant`、`make_random_baseline_participant`、`make_kadoka_dataset_metadata` | `kadoka_league_link.hpp` |
| 基準 Engine（Random） | `RandomBaselineEngine` | `kadoka_random_baseline.hpp` |
| 乱数（決定的） | `KadokaRandom` | `kadoka_random.hpp` |

`Core` と `Runtime` には `if (kadoka)` の分岐を入れていません。既存の `Engine` と `run_engine_turn` / `run_headless_match` の契約だけを使います。

## 判断の流れ

1. `KadokaPerception` が局面から自分の駒・持ち駒・空きマスを写し、駒ごとに知覚上の到達マスを求めます（方向表。遮蔽駒は設定の確率で見落とします）。
2. `KadokaCandidateGenerator` が候補手を作ります（移動・成り/不成・打つ）。合法手の生成はしません。
3. 直前の提案と同じ局面が来たら、Runtime が拒否したとみなし、その手を `KadokaRetryState` に記録して除外します。
4. `KadokaDistraction` が無駄な推論の発生を抽選し、起きた時は候補数と探索予算を減らします。
5. `KadokaBrain` が基礎点（取れる・到達マス数・小さな前進の好み・揺れ）と一局の経験の好みを合わせ、評価対象の上位から選びます。
6. 選んだ手を `SearchResult` で返し、`KadokaThoughtTrace` に理由・予算・無駄な推論・記憶の更新を書きます。

### 受理と拒否の判定

`Engine::search` は履歴を受け取らないため（`run_engine_turn` は履歴なしに呼ぶ）、次の規則で判定します。

- 直前の提案と同じ局面で再び呼ばれた → 拒否（IllegalMove）。`KadokaEpisodeMemory::record_rejected` と `KadokaRetryState::reject`。
- 別の局面で呼ばれ、直前の手を適用すると今の局面になる → 受理。`record_accepted`。
- 初期局面で呼ばれた、または最初の呼び出し → 新しい対局。記憶・乱数・拒否記録を初期化。

Runtime の変更は行いません。

### 記憶の初期化（完了条件 13 の仕様）

記憶は「初期局面の出現」で空に戻します。これが仕様です。
Engine の API に終局通知は無く、追加もしません（Runtime と Engine の契約を変えないため）。
終局後にこの Engine が呼ばれることは通常の対局では無く、次の対局の初期局面で必ず空に戻るので、対局をまたいだ持越しは起きません。
最初の呼び出しが途中の局面だった時も、対局の開始として扱います。

## reason code と台詞

| reason code | 思考の言葉（debug 用） | 公開発言 |
| --- | --- | --- |
| `selected_here` | 「....ここ」 | 着手時「ここ」（発言 ON のみ） |
| `can_capture` | 「取れる」 | — |
| `many_places` | 「これ沢山動く」 | — |
| `mikan_found` | 「みかんある」 | — |
| `mikan_eat` | 「みかん食べる」 | — |
| `mikan_tasty` | 「おいしい」 | — |
| `no_candidate` | （空） | — |

勝利「かった うれしい」、敗北「まけた」は `KadokaPresenter::speech` が返します（発言 OFF なら空）。
`KadokaPresenter::frame_for_turn` が1手分の表示内容（発言・画像の可否・脳内の言葉）をまとめます。GUI はこの値を描画するだけでよいです。
`many_places` は駒名を使わず、到達マス数が `mobility_many_threshold` 以上かで決めます。
IllegalMove の演出は GUI 側の担当（#87）で、ここには含めません。

## telemetry と棋譜の分離

- 合法手の棋譜（Runtime の `accepted_moves`）は `serialize_legal_game_jsonl` で、schema `kadoka.obake_legal_move` の行にします。
- 拒否された提案は `KadokaEngine::rejected_log()` を `serialize_rejected_jsonl` で、schema `kadoka.obake_rejected` の行にします。
- 2 つは別ストリームで、互いに混ざらないことをテストしています。
- 正式な TrainingRecord schema は #6 の担当です。

## League と Dataset Registry への接続

- `make_kadoka_participant(config)`: family `obake_kadoka`。探索設定 hash に設定の識別値、対局設定 hash に headless の固定条件、時間設定 hash に `no_clock`。ID は `participant_id` が作ります。
- `make_random_baseline_participant()`: family `random_baseline`。Random 基準を同じ仕組みで登録します。
- テスト `obake_kadoka_league_test` は、両者を `ParticipantRegistry` に登録し、`create_schedule` の対局カードで `run_headless_match` を実行します。
- `make_kadoka_dataset_metadata(config, id, created_at)`: source_type `self_play`、生成元 `obake_kadoka`、設定 hash。`DatasetRegistry::add` が検証して保存します（テストで保存と重複拒否を確認）。
- 実際のプールへの登録は #305 の担当です。

## 設定（`KadokaConfig`）

既定値は `kadoka_config.hpp` にあります。主な項目は次のとおりです。

- `seed`: 対局開始ごとに乱数を作り直す。同じ seed と同じ入力なら同じ提案列になる。
- `distraction_enabled` / `distraction_rate_per_10000` / `distraction_candidate_cut` / `distraction_exploration_cost`: 無駄な推論。
- `presentation_enabled`: 発言と画像の可否だけに効く。提案は変わらない。
- `episode_memory_enabled`: 一局限定の経験を候補順位へ反映するか。
- `occlusion_miss_per_10000`、`exploration_per_10000`、`exploration_budget`、`candidate_limit`: 不完全理解と探索性。
- `capture_weight`、`mobility_weight`、`memory_weight`、`noise_amplitude`: 採点の係数。

確率は整数の1万分率で持ち、浮動小数の丸め差で提案列が変わらないようにしています。

## 測定

### 軽量性（完了条件 20）

`obake_kadoka_bench`（500 手、初期局面、1 手ごとに新しい Engine）:

- Release: 約 3.8〜11.7 us / 手（2 回の実行。実行環境に依存します）。
- Debug: 約 98 us / 手。

### Random との対局（完了条件 21）

`obake_kadoka_vs_random <対局数> [遮蔽見落とし確率]`。固定条件は次のとおりです。

- 先後を交互にする。Kadoka の seed は局ごとに 1, 2, … とする。Random の seed は 1000 から。
- 最大手数 512（Runtime の既定）、拒否後の再試行 3 回（Runtime の既定）、時計なし、探索制限なし。
- 決着は勝ち負けだけを数え、勝率は決着局の中の勝率とします。

| 遮蔽見落とし | 対局 | Kadoka 勝 | Kadoka 負 | 引き分け | Kadoka が試行上限で停止 | Random が停止 | Kadoka 違法手 / 提案 | 勝率（決着局） |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1500（既定） | 200 | 0 | 0 | 0 | 190 | 2 | 1574 / 5960（26%） | 測定不能（決着 0） |
| 500 | 200 | 5 | 0 | 0 | 78 | 8 | 2736 / 36597（7.5%） | 1.00（95%下限 0.57） |
| 0 | 200 | 3 | 0 | 0 | 36 | 10 | 764 / 43552（1.8%） | 1.00（95%下限 0.44） |

結果: 既定の設定では、Random に勝ち越せていません（決着 0 局）。
大半の局は、Kadoka が 3 回続けて違法手を出して試行上限で止まる形で終わります。
この原因（王手を見ないことで王手中の手が続けて拒否されることが多い）は推定で、詳細な確認は未実施です。
既定値は変えていません。既定の変更は設計上の判断なので、この表を根拠に決めます。

「明確に勝ち越す」の判定には、決着局数の不足（最大でも 5 局）を解消する必要があります。
試行上限で止まる局の扱い（負け扱いにするか、未決着にするか）も決めていません。

### Maru との比較（完了条件 22）

未了。依存: #203（`engines/obake_maru/` が無いため）。

## 完了条件と実装場所

Issue #216 の完了条件 25 項目と、実装場所・状態の対応です（状態の正本は [欠落リスト](../development/gap_lists/obake-kadoka.md)）。

| 項目 | 実装場所 | 状態 |
| --- | --- | --- |
| 1. 不完全候補生成 | `kadoka_perception.cpp`、`kadoka_candidate_generator.cpp` | 実施 |
| 2. Brain / Thought Trace | `kadoka_brain.cpp`、`kadoka_thought_trace.cpp` | 実施 |
| 3. reason code | `kadoka_reason.hpp`、`kadoka_presenter.cpp` | 実施 |
| 4. IllegalMove → 同一手番 retry | `kadoka_engine.cpp`（同一局面の再呼び出しで判定。Runtime 変更なし） | 実施 |
| 5. GUI 接続（「ここ」・勝敗発言・画像） | `KadokaPresenter::frame_for_turn`（`kadoka_presenter.cpp`）。描画は ui/ の担当 | 一部（依存: #87） |
| 6. presentation 無効時も同じ提案 | `KadokaPresenter::speech` が無効時に空、テストで提案列の一致を確認 | 実施 |
| 7. headless league に参加 | `make_kadoka_participant`（`kadoka_league_link.cpp`）、`obake_kadoka_league_test`（schedule と `run_headless_match`） | 一部（実プールへの登録は依存: #305） |
| 8. legal game data と rejected telemetry を分離 | `kadoka_telemetry.cpp`（`serialize_legal_game_jsonl`、`serialize_rejected_jsonl`）、テストで混ざらないことを確認 | 一部（正式 TrainingRecord は依存: #6） |
| 9. Dataset Registry の provenance へ接続 | `make_kadoka_dataset_metadata`（`kadoka_league_link.cpp`）、`DatasetRegistry::add` と重複拒否をテスト | 一部（依存: #13 #14） |
| 10. 一局限定の KadokaEpisodeMemory | `kadoka_episode_memory.cpp` | 実施 |
| 11. accepted / IllegalMove から粗いルール推定を更新 | `KadokaEpisodeMemory::key_of`、`record_accepted`、`record_rejected` | 実施 |
| 12. EpisodeMemory を次の手番へ反映 | `KadokaBrain::choose` の記憶の点（履歴付き探索 #217 は未使用） | 実施 |
| 13. 新規対局で EpisodeMemory を空にする | `KadokaEngine::start_game`。仕様は下の「記憶の初期化」 | 実施 |
| 14. EpisodeMemory の更新を Trace へ記録 | `KadokaThoughtTrace::memory_update` | 実施 |
| 15. fixed seed reproducibility | `kadoka_random.hpp`、テスト「同じ seed」 | 実施 |
| 16. KadokaDistraction | `kadoka_distraction.cpp` | 実施 |
| 17. Distraction が探索 budget へ軽微に影響 | `candidate_cut`、`exploration_cost`（`kadoka_brain.cpp`） | 実施 |
| 18. EpisodeMemory と Distraction を分離 | `KadokaDistraction::roll` は記憶を引数に取らない（テストで確認） | 実施 |
| 19. Distraction を seed/config で再現 | テスト「無駄な推論」 | 実施 |
| 20. lightweight benchmark | `tests/obake_kadoka_bench.cpp`。Release 約 3.8〜11.7 us / 手、Debug 約 98 us / 手（「測定」節） | 実施 |
| 21. Random baseline へ勝ち越す | `tests/obake_kadoka_vs_random.cpp`、「測定」節の表。既定の設定では勝ち越せていない | 未了（判断待ち。決着局の不足と試行上限の扱い） |
| 22. Maru baseline へ僅かに勝ち越す | 未実装 | 未了（依存: #203） |
| 23. 高性能評価関数を持たない | 評価関数・探索・完全合法手生成を持たない | 充足 |
| 24. League balance benchmark | 未実装（provenance の項目は `kadoka_provenance_entries`） | 未了（依存: #428、#305） |
| 25. tests / docs | `tests/obake_kadoka_test.cpp`、`tests/obake_kadoka_league_test.cpp`、本書、欠落リスト | 実施 |

### 記憶の初期化（完了条件 13）

- 仕様: 初期局面（`Position::startpos()`）の出現、または最初の呼び出しで、記憶・乱数・拒否記録を空に戻します。
- Engine の API に終局通知は無く、追加もしません。Runtime と Engine の契約を変えないためです。
- 1 局の途中で初期局面が出ることは無いため、対局をまたいだ持越しは起きません。

## 共通部分への依存

AI_BUILD_QUEUE の共通部分のうち、次の 2 件を依存として記録します（Kadoka の評価関数は使わないが、キューの規則に従う）。

- リーグ対局の時間切れの修正（キューの状態「作業中」。番号未確認）。
- 駒損と玉の安全度のコマンド（キューの状態「未着手」。番号未確認）。

## 未了と依存

- 22（Maru との勝ち越し）: 依存 #203。
- 24（League balance benchmark）: 依存 #428（学習と測定の枠）、#305（実際のプールへの登録）。
- 依存: リーグ対局の時間切れの修正（AI_BUILD_QUEUE の共通部分。状態「作業中」。番号未確認）。
- 依存: 駒損と玉の安全度のコマンド（AI_BUILD_QUEUE の共通部分。状態「未着手」。番号未確認）。
  - Kadoka 自体は評価関数を使わないため、この 2 件が無くても v1 の提案は動きます。対局の時間切れ（21・24 の League 実対局）には時間切れの修正が要ります。
- 21 の決着局の少なさと、試行上限で止まる局の扱い: 未決定（上の測定を参照）。

## テスト

`obake_kadoka_test` と `obake_kadoka_league_test`（ctest 登録）は次を確認します。

- 設定の検査、provenance、乱数の再現。
- 知覚の到達マス（飛車 13 マス）と取れる手の検出、`many_places`・`can_capture`・`selected_here` の理由。
- 同じ seed と同じ入力での提案列の一致、表示 ON/OFF で提案列が変わらないこと。
- 遮蔽の見落としで違法手を出させ、盤面と手番が変わらないこと、同じ局面で拒否された手を再提出しないこと。
- 拒否の記録（記憶と telemetry）、受理の記録、初期局面での記憶の初期化。
- 記憶の好みが候補順位へ反映されること（減点・記憶無効・探索抽選）。
- 無駄な推論の発生・予算への影響・記憶への非混入。
- 候補が尽きた時の投了。
- 表示内容（GUI 接続点）の発言・画像・脳内の言葉。
- 棋譜と拒否の telemetry の分離。
- 参加者 ID の再現性、Registry への登録、対局計画による headless 対局、Dataset Registry への登録と重複拒否。
