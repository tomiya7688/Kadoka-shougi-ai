# おばけ かどか v1

- 目的: 完全な合法手一覧や本格探索に頼らず、盤面を素朴に見て1手を指す軽量の Player の仕様と実装場所を示します。
- 状態: v1 実装（一部は依存のため未了。下の「未了と依存」を参照）
- 最終確認日: 2026-12-18
- Issue: #216（関連: #84 #87 #203 #6 #8 #13 #14 #16 #217 #428）
- 実装: `engines/obake_kadoka/`、テスト `tests/obake_kadoka_test.cpp`、計測 `tests/obake_kadoka_bench.cpp`

## 要約

かどかは、完全な合法手一覧に頼らず、盤面を素朴に見て「この駒を、ここ」と指す軽量の Player です。
提案は Core（TurnRunner）が判定し、違法手は状態を変えずに拒否されます。拒否された時は同じ手番で再計算して刺し直します。
対局中だけ、拒否と受理の経験を `KadokaEpisodeMemory` に覚え、対局開始時に空へ戻します。
無関係な思考（みかん等）は `KadokaDistraction` が再現可能に発生させ、記憶とは分けて扱います。
台詞と画像は `KadokaPresenter` が reason code から作り、判断には影響しません。

## 配置

| 責務 | 型 | 場所 |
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
| 台詞・画像の可否 | `KadokaPresenter` | `kadoka_presenter.hpp` |
| 乱数（決定的） | `KadokaRandom` | `kadoka_random.hpp` |

`Core` と `Runtime` には `if (kadoka)` の分岐を入れていません。既存の `Engine` と `run_engine_turn` の契約だけを使います。

## 判断の流れ

1. `KadokaPerception` が局面から自分の駒・持ち駒・空きマスを写し、駒ごとに知覚上の到達マスを求めます（方向表。遮蔽駒は設定の確率で見落とします）。
2. `KadokaCandidateGenerator` が候補手を作ります（移動・成り/不成・打つ）。合法手の生成はしません。
3. 直前の提案と同じ局面が来たら、Runtime が拒否したとみなし、その手を `KadokaRetryState` に記録して除外します。
4. `KadokaDistraction` が無駄な推論の発生を抽選し、起きた時は候補数と探索予算を減らします。
5. `KadokaBrain` が基礎点（取れる・到達マス数・小さな前進の好み・揺れ）と一局の経験の好みを合わせ、評価対象の上位から選びます。
6. 選んだ手を `SearchResult` で返し、`KadokaThoughtTrace` に理由・予算・無駄な推論・記憶の更新を書きます。

### 受理と拒否の判定

`Engine::search` は履歴を受け取らないため（`runtime` は `run_engine_turn` で履歴なしに呼ぶ）、次の規則で判定します。

- 直前の提案と同じ局面で再び呼ばれた → 拒否（IllegalMove）。`KadokaEpisodeMemory::record_rejected` と `KadokaRetryState::reject`。
- 別の局面で呼ばれ、直前の手を適用すると今の局面になる → 受理。`record_accepted`。
- 初期局面で呼ばれた、または最初の呼び出し → 新しい対局。記憶・乱数・拒否記録を初期化。

Runtime の変更は行いません。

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
`many_places` は駒名を使わず、到達マス数が `mobility_many_threshold` 以上かで決めます。

## 設定（`KadokaConfig`）

既定値は `kadoka_config.hpp` にあります。主な項目は次のとおりです。

- `seed`: 対局開始ごとに乱数を作り直す。同じ seed と同じ入力なら同じ提案列になる。
- `distraction_enabled` / `distraction_rate_per_10000` / `distraction_candidate_cut` / `distraction_exploration_cost`: 無駄な推論。
- `presentation_enabled`: 発言と画像の可否だけに効く。提案は変わらない。
- `episode_memory_enabled`: 一局限定の経験を候補順位へ反映するか。
- `occlusion_miss_per_10000`、`exploration_per_10000`、`exploration_budget`、`candidate_limit`: 不完全理解と探索性。
- `capture_weight`、`mobility_weight`、`memory_weight`、`noise_amplitude`: 採点の係数。

確率は整数の1万分率で持ち、浮動小数の丸め差で提案列が変わらないようにしています。
係数の既定値は仕様の初期値であり、League 測定で確定します（未実施。「未了と依存」）。

## 完了条件と実装場所

Issue #216 の完了条件ごとの対応です。

| 完了条件 | 状態 | 実装場所・根拠 |
| --- | --- | --- |
| 1. 不完全候補生成 | 実施 | `KadokaPerception`、`KadokaCandidateGenerator`。テスト「知覚と候補生成」 |
| 2. Brain / Thought Trace | 実施 | `KadokaBrain`、`KadokaThoughtTrace`。テスト「取れる・これ沢山動く・ここ」 |
| 3. reason code の定義 | 実施 | `KadokaReason`、`reason_code`、`KadokaPresenter::thought_text` |
| 4. IllegalMove → 同一手番 retry | 実施 | `KadokaEngine::search`（同一局面の再呼び出しで拒否を判定）。テスト「IllegalMove」 |
| 5. GUI への接続（「ここ」・勝敗・画像） | 一部 | 文言と可否は `KadokaPresenter`。描画と拒否の演出は #87 |
| 6. 演出 OFF で再計算 | 実施 | 発言 OFF でも提案列は同じ。テスト「表示の ON/OFF」 |
| 7. headless league 参加 | 一部 | `run_engine_turn` で対局できる（テスト「同じ seed」）。Participant 登録は #305 |
| 8. legal game data と rejected telemetry の分離 | 一部 | `KadokaEngine::rejected_log()` は合法手列と別。sidecar 保存は #6 |
| 9. Dataset Registry の provenance | 一部 | `kadoka_provenance_entries`。Registry への接続は #13 #14 |
| 10. `KadokaEpisodeMemory` | 実施 | `kadoka_episode_memory.hpp` |
| 11. accepted / IllegalMove から粗い仮説を更新 | 実施 | `KadokaEpisodeMemory::key_of`、`record_accepted`、`record_rejected`。テスト「受理と拒否」 |
| 12. 次の手番の探索へ反映 | 実施 | `KadokaBrain::choose` の記憶の点（履歴付き探索 #217 は未使用。千日手判定は対象外） |
| 13. 終局・新規対局で完全リセット | 一部 | 初期局面の出現で `start_game` が記憶を空にする。Engine に終局通知が無いため、終局直後ではなく次の対局開始で破棄する（依存: #217） |
| 14. 更新を Thought Trace へ記録 | 実施 | `KadokaThoughtTrace::memory_update`、`memory_hit`、`memory_preference` |
| 15. fixed seed reproducibility | 実施 | `KadokaRandom`。テスト「同じ seed」 |
| 16. `KadokaDistraction` | 実施 | `kadoka_distraction.hpp`。みかん等は reason code |
| 17. 探索予算への軽微な影響 | 実施 | `candidate_cut`、`exploration_cost`。テスト「無駄な推論」 |
| 18. 記憶と無駄な推論の分離 | 実施 | `KadokaDistraction::roll` は記憶を受け取らない。テストで記憶件数 0 を確認 |
| 19. Distraction の seed/config 再現 | 実施 | テスト「同じ seed」と「無駄な推論」 |
| 20. lightweight benchmark | 一部 | `obake_kadoka_bench`（Debug ビルドで約 98 us / 手）。Release 値と基準比較は未実施 |
| 21. Random baseline へ勝ち越す | 未了 | 依存: League 実対局（#305）、対局数の測定（#428） |
| 22. Maru baseline へ勝ち越す | 未了 | 依存: `engines/obake_maru/`（#203） |
| 23. 高性能評価関数を入れない | 充足 | 評価関数・探索・完全合法手生成は持たない |
| 24. League balance benchmark | 未了 | 依存: #428、#305 |
| 25. tests / docs | 実施 | `tests/obake_kadoka_test.cpp`（ctest）、本文書 |

## 未了と依存

- 21・22・24（勝率の測定）: League の実対局と Random・Maru の baseline が無いため、未了です（#305、#428、#203）。
- 5（GUI の描画と拒否の演出）: #87 の担当です。
- 7・8・9（登録・sidecar・Registry 接続）: #305、#6、#13、#14 の担当です。
- 13（終局時の即時破棄）: Engine に終局通知が無いため、次の対局の初期局面で破棄します。終局通知は #217 の履歴付き契約と合わせて扱います。
- 20（Release の計測値）: 実行環境依存のため、Release ビルドでの計測を残件とします。

## テスト

`obake_kadoka_test`（ctest 登録）は次を確認します。

- 設定の検査、provenance、乱数の再現。
- 知覚の到達マス（飛車 13 マス）と取れる手の検出、`many_places`・`can_capture`・`selected_here` の理由。
- 同じ seed と同じ入力での提案列の一致、表示 ON/OFF で提案列が変わらないこと。
- 遮蔽の見落としで違法手を出させ、盤面と手番が変わらないこと、同じ局面で拒否された手を再提出しないこと。
- 拒否の記録（記憶と telemetry）、受理の記録、初期局面での記憶の初期化。
- 記憶の好みが候補順位へ反映されること（減点・記憶無効・探索抽選）。
- 無駄な推論の発生・予算への影響・記憶への非混入。
- 候補が尽きた時の投了。
