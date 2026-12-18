# エゴギターマシーン v1 設計

- 目的: 少ない simulation でも探索予算を有望な根の手へ集中させる公式AI「エゴギターマシーン」（Issue #312）の、純粋ロジック層の仕様を定めます。
- 状態: v1 実装（純粋ロジック層のみ。NN接続・対局・学習・GPU計測は未達）
- 最終確認日: 2026-12-18

## 要約

エゴギターマシーンの根（root）探索を、ゲーム非依存の C++ ライブラリ `kadoka::ego_guitar` として実装しました。中核は、Gumbel 雑音による根候補の選択（Gumbel 根選択）と、Sequential Halving による予算の段階的な集中です。比較対象として PUCT の根探索を同じ入出力で用意しました。ほかに、局面の難しさからシミュレーション予算を決める関数、NN 推論のバッチ計画、期限と取消、公式 AI の manifest を含みます。

実戦強度（対局の勝率、Elo、wall-clock の強度曲線、GTX1080 での計測、学習、リーグ比較）は、この版では測っていません。手元で行えたのは、固定 seed の合成問題での最善手一致率の測定だけです。その結果は採用の根拠にしません。

## 対象と範囲

| 項目 | 内容 |
| --- | --- |
| 実装 | `tools/ego_guitar/include/kadoka/ego_guitar/ego_guitar_search.hpp`、`tools/ego_guitar/src/ego_guitar_search.cpp` |
| テスト | `tests/ego_guitar_search_test.cpp`（CMake の `kadoka_ego_guitar_search_test`） |
| 合成ベンチ | `tools/ego_guitar/bench/synthetic_bench.cpp`（CMake の `kadoka_ego_guitar_synthetic_bench`） |
| 欠落リスト | [ego-guitar 欠落リスト](../development/gap_lists/ego-guitar.md) |
| 範囲外 | 合法手の生成、局面の表現、NN 推論、学習、対局、AI Pool・リーグへの登録 |

## 関係する Issue

- #312: 本機能の親 Issue（完了条件の正本）。
- #302: 汎用 Preset / Search Component としての Gumbel 系。エゴギターマシーンは公式個体として、この汎用部品を使う側に位置づけます。
- #16: 賢者メリースライムの Low-budget Search Expert としての接続先（Expert I/F を後述）。
- #498・#500: 完成Q の補完方法、初期値、内部型の原典照合と承認。本版の値は仮値で、この Issue で確定します。

## 探索の流れ

1. 根の合法手ごとの事前確率に、seed から作った Gumbel 雑音を加えて対数スコアを作ります（`log(prior) + gumbel_scale * g`）。
2. 候補を選びます。強制候補（戦術救済用の添字）を先に入れ、次に対数スコアの上位で候補数の目標まで埋め、最後に救済枠（`quota`）を雑音だけの順で加えます。
3. 予算が候補数より少ないときは、対数スコアの上位で予算の数まで縮小します。外れた候補は `evaluated = false` とし、劣位と断定しません。
4. Sequential Halving で、各 round の残り予算を残り round 数で割り、生き残りへ均等に配ります。round が終わるたびに、スコアの高い半数を残します。
5. 最後に残った候補へ残りの予算を使います。
6. 完了した round の生き残りの中から、スコアが最大の手を選びます。途中で止まった場合も、この完了 round の生き残りから選びます。

### スコア

`score(a) = log(prior_a) + g_a + (c_visit + max_visits) * c_scale * completed_Q(a)`

- 未訪問の手の完成Q（completed_Q）は、根の評価値（`root_value`）で補完します。仮の方法です（#498）。
- `c_visit = 50`、`c_scale = 1` は既定値の仮値です（#498）。原典との照合は未実施です。
- 事前確率が 0 の手は、対数スコアが負の無限大になります。強制候補に入れば評価されます。

## 停止と安全性

- 期限（`deadline`）と取消（`CancelToken`）は、シミュレーションを1回行うたびに確かめます。
- 停止しても、合法手が1つでもあれば手を返します。評価が無いときは、事前確率と雑音で決めた手を返し、`fallback_used = true` にします。
- 停止理由は `completed`、`budget_exhausted`、`deadline`、`cancelled`、`no_candidates` の5種類です。
- 不正な入力（負・非有限の事前確率、範囲外の評価値、範囲外の強制候補添字、候補数0など）は `invalid_argument` で拒否します。

## 比較対象（PUCT）

`PuctRootBaseline` は、同じ入出力で予算分のシミュレーションを行います。各回で `完成Q + c * prior * sqrt(N) / (1 + n)` が最大の手を選び、最後は訪問回数が最大の手を選びます。`c` の既定値は 1.5 としています（合成ベンチでの値。本番の値は #498 で決めます）。

## 予算配分と推論バッチ

- `allocate_budget`: 正規化エントロピー、上位候補の差、価値の不確かさ、戦術指標から難しさ（0〜1）を作り、`min_budget`（既定 10）と `max_budget`（既定 256）の間に線形に写します。重みは仮値です（#498）。
- `plan_batch`: 待機ノード数を 1 以上 `max_batch`（既定 32。仮値 #498）以下に収めます。待ち時間は残り時間の 10% と推論遅延の 25% の小さい方を取り、`max_wait_ms`（既定 2.0 ms。仮値 #498）で頭打ちにします。残り時間が 0 以下なら待ちません。

## Expert I/F（#16 への接続）

`SearchResult` は次を返します。

- `selected`: 選んだ手（添字）。
- `candidates`: 候補ごとの事前確率、Gumbel 雑音、訪問数、完成Q、スコア、評価対象かどうか。
- `simulations_used`、`completed_rounds`、`stop_reason`、`fallback_used`。
- `confidence`: 選んだ手の訪問割合（仮）。
- `marginal_value_estimate`: `1 - confidence`。追加予算の価値の粗い目安（仮。#498）。

賢者メリースライム側の接続（Expert の登録、compute 配分での利用）は、この版では行っていません（#16）。

## manifest

`default_manifest()` は、id `ego_guitar`、表示名「エゴギターマシーン」、版 `v1`、Issue `#312`、汎用 Preset 参照 `#302`、部品の一覧、評価する simulation 数（10・16・32・64・128・256）、時間帯（10-50ms、50-200ms、0.2-1s、1s+）を返します。`validate_manifest` は、空の識別子、公式個体で汎用 Preset 参照が無いこと、simulation 点が昇順の正の値であることを確かめます。AI Pool への登録（#317・#323）は未達です。

## 合成ベンチ（実戦強度ではない）

30 手、200 試行（seed は試行番号から決定）。真の価値は一様乱数、雑音の幅は ±0.4 です。事前確率は一様乱数を正規化したものです。指標は「最善の手を選べた割合」です。

| simulation 数 | Gumbel（候補16） | PUCT（c=1.5） |
| --- | --- | --- |
| 10 | 0.17 | 0.15 |
| 16 | 0.18 | 0.17 |
| 32 | 0.265 | 0.22 |
| 64 | 0.385 | 0.295 |
| 128 | 0.425 | 0.395 |
| 256 | 0.44 | 0.485 |

読み取り: 合成問題では、32〜128 で Gumbel が上回り、256 では PUCT が上回りました。この問題は実戦の局面ではなく、NN の事前確率と価値の質も入っていません。したがって採用の根拠にはなりません。Issue #312 の採用基準（同一時間・同一条件の実戦で強いかどうか）を満たすまで、この結果で設計を変えないでください。

## テスト

`tests/ego_guitar_search_test.cpp` は次を確かめます（18件）。

- 予算ちょうどのシミュレーションが行われる。同じ seed で同じ結果になる。
- 終局の勝ち（+1）の手が選ばれる。評価値の視点（符号）を反転すると、負けの手を避ける。
- 予算が候補数より少ないとき、外れた候補を未評価として残す。
- 予算0は手を返す（フォールバック）。空の候補は `no_candidates` を返す。
- 取消（開始前・途中）と期限切れで、その時点の手を返す。
- 強制候補（戦術救済）が事前確率0でも候補に入る。全手が同点でも予算を使い切る。
- 不正入力（負・NaN・範囲外の添字・評価値・候補数0）を拒否する。
- PUCT 比較が予算を使い、最善の手を選ぶ。予算配分の範囲と単調性。バッチ計画の上限と待ち。manifest の検証。

## 未達と今後

- 実戦の NN・Core への接続（合法手、局面、評価器との接続）は未実装です。
- 強さ曲線（simulation 数・ミリ秒・NN 評価回数）、GTX1080 の計測、同一時間の League A/B は未実施です。
- 学習（search-aware training、low-budget distillation）は未実装です（#498・#500）。
- 戦術の検証器（mate 検出、tactical verifier）は未実装です。強制候補の仕組みだけがあります。
- 仮値（候補数、救済枠、c_visit、c_scale、予算の重み、バッチ上限）はすべて #498 で決めます。
