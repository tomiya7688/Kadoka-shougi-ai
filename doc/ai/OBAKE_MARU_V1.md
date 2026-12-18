# おばけ まる v1（Obake Maru）

- 状態: v1 実装（#203）
- 最終確認日: 2026-12-18

## 要約

まるは、将棋をよく知らない「わざと弱い」公式 Obake AI です。ランダムには指さず、観測した局面から自前の不完全な移動知識で候補を作り、素朴な局所評価（Maru Brain）で選びます。その手は違法なこともあり、Core（Runtime の run_ai_turn）が拒否したら、同じ局面で拒否された候補を避けて提案し直します。Fruit Thought（りんご・なし）は有限の思考予算を実際に消費し、それが弱さになります。発話（キャラクター）は engine の判断と分離し、文言を変えても着手と予算は変わりません。

実装は `engines/obake_maru/`（C++、ライブラリ `kadoka_shogi_obake_maru`）にあります。テストは `obake_maru_engine_test` と `obake_maru_runtime_test` です。

## 目的と非目標

- 目的: 局所的には理由のある手を指すが、全体として明確に弱いこと。違法手の拒否経路、珍しい局面・負例のデータ源、UI のキャラクターに使えること。
- 非目標: 棋力の最大化。駒価値の事前知識（飛車は強い等）。完全な合法手生成器の複製。本格的な探索（minimax・MCTS・詰み探索）。学習による係数の自動更新。

## 責務と公開・内部の境界

| 宣言 | 種別 | 責務 |
| --- | --- | --- |
| `MaruEngine` | 公開（Engine 派生） | 1 手の提案を決める。違法手を含み得る |
| `MaruRuntimeBackend` | 公開（AIBackend 派生） | MaruEngine を Runtime の TurnRunner へ接続する |
| `run_maru_turn` | 公開 | 提案を Core で検証し、拒否なら提案し直す |
| `MaruConfig` / `MaruWeights` / `validate_maru_config` | 公開 | 版・seed・係数・予算・再試行上限 |
| `MaruCandidateGenerator` | 公開 | 不完全な移動知識で候補を作る |
| `MaruLocalScorer` | 公開 | Maru Brain。寄与一覧・合計・理由を作る |
| `MaruThoughtTrace` | 公開 | 候補・寄与・Fruit Thought・予算・決定状態の記録 |
| `MaruBudget` / `run_fruit_episode` | 公開 | step 予算と Fruit Thought の消費 |
| `MaruRetryState` | 公開 | 同じ局面で拒否された候補の記録 |
| `MaruPresenter` / `detect_own_piece_captured` | 公開（表示側） | 理由・イベントを発話文へ変換する。engine は呼ばない |
| `MaruRejectedActionRecord` / `analyze_belief_gap` | 公開（データ側） | 拒否記録の JSON 行と、強いエンジンとの順位差 |
| `MaruRandom`、候補の内部表 | 内部 | 乱数・駒の動きの知識（ヘッダの外へ出さない） |

- Core / Runtime へ `if (maru)` の分岐は入れていません。Maru は Engine と AIBackend の既存境界だけを使います。
- Core の合法手生成（`generate_legal_moves`）は、候補生成では呼びません。合法性の判定は `run_ai_turn` の内部でだけ行われます。
- 発話文は `MaruPresenter` が理由コードから作ります。engine は文言を見ません。

## 決定の流れ

1. 決定 seed = 設定の seed、局面の SFEN、再試行回数から導く（`derive_decision_seed`）。
2. 予算（`budget_steps`、step 数）から観測と候補生成の分を払う。
3. 手番側の駒の動きを、まる自身の知識で列挙する。滑る駒は、自駒で止まることを常に知っている。敵駒で止まることは、seed 由来の確率（`enemy_blocker_miss_permille`）で見落とし、その先の違法な候補を作る。持ち駒は空きマスへ打つ候補にする。行き所のない駒（歩・香の最奥段、桂の最奥 2 段）は避ける。二歩は、自分の歩がある筋ごとに seed 由来の確率（`nifu_miss_permille`）で見落とす。候補は seed 由来の順に混ぜる。
4. 拒否済みの候補は、評価せずに除く（`rejected_by_maru`）。
5. 候補を順に採点する。2 件目以降の前に、千分率 `fruit_fire_permille` で Fruit Thought が発火する。果物は予算を払い、払えなければ途中終了する。
6. 予算が尽きたら、その時点までの候補から選ぶ（`decision_status = partial`）。採点が 1 件も無ければ `no_candidate` で、提案は空の Move になる。
7. `run_maru_turn` は `run_ai_turn` で Core に提出する。拒否なら拒否記録を作って提案し直す。上限（`max_attempts_per_turn`）で止める。
8. 拒否の原因が二歩（同じ筋に自分の歩がある打ち）か、敵駒で止まる見落とし（途中に駒がある滑り）と分かれば、同じ局面の残りの候補から同じ原因の候補を除く（同一手番内の学習。#203）。次の手番には持ち越さない。

## Maru Brain（局所評価）

特徴は次の 11 項目です（`feature_name` の名前）。

- `capture_bonus`: 何かを取れたこと。取った駒の種類は見ない（駒価値表なし）。
- `promotion_bonus`、`forward_bonus`: 成り・前進に小さく加点する。
- `attack_bonus`: 敵駒に隣接する移動先。
- `abundance_bias`: 同種の駒が `abundance_threshold` 枚以上見える（「歩はたくさんいるのだ！」）。
- `scarcity_bias`: 同種の駒が 1 枚だけ見える（希少感。駒価値には使わない）。
- `king_pressure_bonus`: 敵玉に隣接する移動先。
- `self_loss_penalty`: 非玉の駒が敵駒に隣接する移動先（すぐ取られそう）。
- `king_danger_penalty`: 玉が敵駒に隣接する移動先。
- `check_response_bonus`: 自玉が王手を受けている時に、その手で王手が解ける移動先（玉の逃げ、取る、合駒）。王手の認識は完全に行う（`is_in_check`）。候補生成で王手を解く候補だけを残した後の選択に効く加点（#203 仮の値 40）。
- `maru_intuition`: seed 由来のノイズ（±`intuition_amplitude`）。

理由コードは、寄与の絶対値が最大の特徴から決めます。同値なら一覧の先に並ぶ特徴を選びます。

## Thought Trace

`MaruThoughtTrace::to_json` は 1 行の JSON です。版・seed・再試行回数・生成数と採点数・予算・決定状態（`complete` / `partial` / `no_candidate`）・提案手・Fruit Thought（`fruit.apple` などの思考名と理由コード）・各候補の寄与と Core 提出結果（`unvalidated` / `accepted` / `illegal`）を含みます。Core の状態には影響しません。

## 違法手の意図的な割合（固定条件の測定）

違法手は設計の意図ですが、割合の値は Issue 本文に無く、設計書にも値はありませんでした。そのため、次の範囲を目安として定めます（#203 仮の値。確認が必要です）。

- 合否: 平手の初手が 1 回目で受理されること（ctest の判定はこれだけ）。
- 違法率の帯（5〜25%）は削除しました。設計上の根拠がなく、Issue 本文にも既存の設計書にも値の根拠が無いためです。違法率は測定値として記録するだけで、合否には使いません。
- 測定: `obake_maru_illegal_rate 200 120`（seed 1〜200、まるは先手、後手は seed 由来で合法手を指す相手、最大 120 手）。ctest `obake_maru_illegal_rate` が範囲と初手の受理を検査します。

### 原因と修正

最初の版（#203 初版）では、違法率が 89.8% になり、平手の初手も 200 局中 21 局しか 1 回目で受理されませんでした。原因は次の 2 つです。

1. 滑る駒が、自駒の上も越えるとして、平手でも全候補の 37/67 が違法な滑りでした。自駒で止まるのは駒の利きの基本なので、知らないことにしない設計に直しました（違法な滑りは敵駒で止まる見落としだけ）。
2. 打ちの候補が、行き所のない駒と二歩を含む全マスでした。行き所のない駒の制限は基本の知識として常に使い、二歩だけを筋ごとに見落とすように直しました。打ちの違法候補が 2351/2857 件（82%）を占めていたためです。

ピンの見落としは、設計上の不完全な理解なので残しています。王手については、最初の版は王手を認識しませんでした（下の「王手中の違法手」）。

### 測定結果（200 局、120 手、seed 1〜200）

| 設定（敵駒の見落とし / 二歩の見落とし、千分率） | 違法率 | 初手 1 回目受理 | 試行上限で停止 |
| --- | --- | --- | --- |
| 初版（滑りを全て無視、二歩を全て無視） | 89.8% | 21/200 | 200/200 |
| 300 / 0 | 8.5% | 200/200 | — |
| 300 / 300（既定値） | 16.6% | 200/200 | 105/200 |
| 300 / 600 | 23.4% | 200/200 | — |

- 既定値の内訳（拒否 1798 件、修正前）: 王手放置・ピン 546、駒の利きの誤認 227、打ち（二歩など）1025。

### 王手中の違法手（#216 からの報告への対応）

#216 の対局では、王手を受けている局面の違法率が高く、試行上限で止まる対局が多くなりました。原因を次の 2 つに分けて測定しました。

- (a) まるが王手を認識せず、玉の逃げ・王手を取る・合駒を優先できない。
- (b) 見落としの係数（敵駒で止まる滑りの見落とし、二歩の見落とし）が、王手中にも効いている。

測定では、係数を 0 にした時も王手中の違法率が下がらなかったため、(b) は原因ではありません。修正前は王手中の違法率が 82.7% で、王手外の 13.2% より高いままでした。係数を 0 にした時も、王手中は 84.3% のままでした。よって原因は (a) です。

修正は 2 段です。
1. 候補生成の保証（#216）: 王手を受けている時は、敵駒で止まる滑りと二歩の見落としを使わず（玉に届く利きは見えている）、候補のうち `after_move` の後も玉が取られない手（`is_in_check` で判定）だけを残します。王手を解けない候補は作られても除くため、王手中の違法提案は生成の段階で無くなります。
2. 加点（`check_response_bonus`、既定 40、仮の値 #203）: 残った王手を解く候補の中で、取る・成るなどの他の加点との比較に効きます。候補を除く条件ではありません。重みの値は、違法手の割合とは独立に、対局の結果で調整する余地があります（調整は #216 の対局に依存します）。

### 王手の測定（固定条件、200 局・120 手、seed 1〜200）

| 条件（敵駒の見落とし / 二歩の見落とし） | 全体違法率 | 王手中の違法率 | 王手外の違法率 | 王手中の試行上限停止 | 試行上限停止（全体） |
| --- | --- | --- | --- | --- | --- |
| 修正前（300 / 300、既定値） | 16.6% | 82.7% | 13.2% | 87 | 105 |
| 修正前（0 / 0） | 7.4% | 84.3% | 2.7% | 97 | 97 |
| 加点のみ（300 / 300、既定値） | 15.5% | 64.4% | 13.4% | 49 | 67 |
| 加点のみ（0 / 0） | 6.5% | 68.5% | 3.1% | 64 | 64 |
| 候補生成の保証 + 加点（300 / 300、既定値） | 13.4% | 0%（0/252） | 13.7% | 0 | 20 |
| 候補生成の保証 + 加点（0 / 0） | — | 0%（0/261） | — | 0 | 0 |
| 拒否からの同一手番内の学習を追加（300 / 300、既定値） | 13.1% | 0%（0/243） | 13.4% | 0 | 19 |
| 拒否からの同一手番内の学習を追加（0 / 0） | 3.0% | 0%（0/261） | 3.1% | 0 | 2 |

- 段 1 の前の段階（加点のみ）では、王手中の違法提案 325 件のうち 274 件が王手放置として拒否されていました。加点だけでは、取りなどの加点に負けて王手を解けない手が選ばれたためです。そのため段 2 に加えて段 1（候補生成の保証）を入れました。
- 段 1 の後の王手中の違法は、既定値でも 0 件です（下の表）。
- 平手の初手は、全ての条件で 200/200 が 1 回目で受理されました。
- 王手外の違法率 13.1%（既定値）の根拠: #203 の本文は「違法手を提案してよい」とだけ書き、割合を定めていません。そのため、見落とし係数（300）と同じく仮の値です（#203）。
- 試行上限停止（既定値で 19 局、王手中は 0）の内訳は、拒否 76 件のうち二歩 58、敵駒の見落とし 5、ピン 13 です。二歩の拒否は、筋ごとの見落とし（仮の値 300、#203）に当たり、拒否のたびに別の筋が見つかるため、上限 4 回に達します。同一手番内の学習で 1 筋ずつは除けるようになりましたが、残りの筋は除けません。上限の値（4、#203）と見落とし係数（#203）が仮の値なので、停止は残ります。
- 停止の扱いは、勝敗に数えないで別に数えます。上限到達時の扱いは #203 本文のとおり共通方針に従い、決定は依存: #84・#85。
- 係数 0/0 の停止 2 件は、ピンの拒否（8 件）によるものです。ピンは設計上の不完全な理解（#203）なので残します。
- 王手中の割合は、#216 の対局（王手中 56%、王手外 6.4%）とは相手が違うため一致しません。ここでは本ツールの固定条件の値を記録します。
- 上限到達の対局は、勝敗に数えず `RetryLimitReached` として別に数えます。処理は依存: #84・#85。
- 平手の候補は 30 件で、違法候補は 0 件です。
- 停止は、試行上限（既定 4 回）まで拒否が続いた対局です。勝敗には数えず、`RetryLimitReached` として別に数えます（停止の扱いは #216 の記録形式に合わせます）。上限到達時の勝敗処理は依存: #84・#85。

## Fruit Thought

- りんご（`fruit.apple`、既定 14 step）、なし（`fruit.pear`、17 step）、比較（`fruit.compare`、11 step）を扱います。
- 発火・種類・比較の有無は、seed から決まる乱数で決めます。同じ入力なら同じ消費になります。
- 理由コードは `apple` などの安定した名前です。発話文は含まず、文言を変えても消費 step と着手は変わりません。
- 将棋上の有益な情報は返しません。

## 拒否と再試行

- `MaruRetryState` は、局面の SFEN を鍵に拒否された指し手を記録します。
- 再試行では、同じ局面の拒否済み候補を評価前に除きます。これにより同じ提案の即時反復を防ぎます。
- 拒否記録は `MaruRejectedActionRecord` として残します。`accepted` は常に偽で、合法手の履歴とは別の行になります。

## 発話（表示側）

- `MaruSpeechCatalog` の既定文言は次のとおりです。勝ち「勝ったのだ！まるつよいのだ！」、負け「負けたのだ！しょんぼりなのだ...」、自駒を取られた「ひどいのだ！」（駒の種類によらず同じイベント）。
- `MaruPresenter` は `enabled` が偽なら全て無言です。headless・benchmark・training では無効にします。

## 完了条件と実装場所

| # | 完了条件（#203） | 実装場所 | テスト |
| --- | --- | --- | --- |
| 1 | 責務と公開・内部の境界を文書化 | 本書「責務と公開・内部の境界」、各ヘッダの JSON コメント | — |
| 2 | 不完全候補生成と naive scorer v1 | `maru_candidate_generator.cpp`、`maru_local_scorer.cpp` | engine: `test_candidates_are_own_knowledge` |
| 3 | Maru Brain が寄与と合計を生成 | `MaruScore`（`maru_local_scorer.hpp`） | engine: `test_feature_contributions_and_trace` |
| 4 | 駒価値表なし・abundance / scarcity | `MaruLocalScorer::score`、`count_own_visible` | engine: `test_capture_bonus_ignores_piece_value`、`test_abundance_and_scarcity` |
| 5 | 「歩はたくさんいるのだ！」 | `MaruPresenter::speech_for_reason`（歩専用文言） | engine: `test_abundance_and_scarcity` |
| 6 | Thought Trace の記録 | `maru_thought_trace.cpp` | engine: `test_feature_contributions_and_trace` |
| 7 | Fruit Thought が予算を消費 | `run_fruit_episode`、`MaruEngine::search` | engine: `test_budget_and_fruit_thought` |
| 8 | 予算不足で途中終了し得る | `decision_status = partial`（`search`） | engine: `test_budget_and_fruit_thought` |
| 9 | 発火・消費量・結果を seed と limits で再現 | `derive_decision_seed`、`MaruRandom` | engine: `test_fruit_thought_is_reproducible` |
| 10 | 発話文の変更が予算と着手列へ影響しない | engine は表示器を参照しない | engine: `test_speech_does_not_change_decision` |
| 11 | 理由コードから発話へ変換、文言変更が decision に影響しない | `maru_presentation.cpp` | engine: `test_speech_does_not_change_decision` |
| 12 | relabel 後に belief と評価の差を分析 | `analyze_belief_gap`（`maru_records.cpp`） | engine: `test_belief_gap`。Relabeler との接続は「未了」を参照 |
| 13 | 固定 seed で再現 | `search`、`run_maru_turn` | engine: `test_same_seed_same_decision` |
| 14 | 意図的な違法手を提案できる | 滑りの見落とし（`sliding_ignores_blockers`、`enemy_blocker_miss_permille`）と二歩の見落とし（`nifu_miss_permille`） | engine: `test_candidates_are_own_knowledge`、`test_nifu_knowledge`。runtime: `test_illegal_proposal_is_rejected_and_retried`。割合: ctest `obake_maru_illegal_rate` |
| 15 | Core が拒否し canonical state を保つ | `run_maru_turn`（`run_ai_turn` を使う） | runtime: `test_illegal_proposal_is_rejected_and_retried`、`test_engine_does_not_touch_core_state` |
| 16 | retry で同一候補の無限反復を防ぐ | `MaruRetryState`、`MaruEngine::search` の除外 | engine: `test_retry_excludes_rejected`。runtime: 同上 |
| 17 | 勝敗・駒損失の event hook を接続 | `MaruCharacterEvent`、`detect_own_piece_captured` | engine: `test_character_events`。UI への接続は「未了」を参照 |
| 18 | 指定 3 セリフを表現 | `MaruSpeechCatalog` の既定値 | engine: `test_character_events` |
| 19 | 発話の ON/OFF が decision に影響しない | `MaruPresenter` は engine から呼ばれない | engine: `test_speech_does_not_change_decision` |
| 20 | provenance 付きのデータ化を設計として固定 | `maru_records.hpp`（`MaruProvenance`、`MaruDatasetKind`） | engine: `test_rejected_record_json` |
| 21 | tests | `tests/obake_maru_engine_test.cpp`、`tests/obake_maru_runtime_test.cpp` | ctest: `obake_maru_engine_test`、`obake_maru_runtime_test` |
| 22 | docs | 本書、`doc/README.md` の表 | `check_docs.py`、`check_links.py` |
| 23 | 王手を受けた時、王手を解く手を候補から確実に選べる | `MaruCandidateGenerator::generate`（王手中の見落としを使わず、`resolves_check` の候補だけを残す） | engine: `test_check_candidates_resolve`。割合: ctest `obake_maru_illegal_rate`（王手中の違法 0） |
| 24 | 王手を解く候補の中での加点 | `MaruLocalScorer::score`（`check_response_bonus`） | engine: `test_check_response_bonus` |
| 25 | まるの対局結果を測る（参考値。#216 の 22 の判定はかどか側） | `tests/obake_maru_match.cpp`（`obake_maru_match`）。相手は合法手のランダム | ctest: `obake_maru_match`（勝敗で合否を決めない） |
| 26 | 拒否から分かった原因（二歩・止まりマス）を同一手番内で学ぶ | `MaruRetryState::record_rejection`、`is_excluded_by_learning`、`MaruEngine::search` | engine: `test_retry_learns_from_rejection` |

## まるの対局結果（#216 の 22 の判定）

#216 の 22（まるへの勝ち越し）は、かどかとまるの対局で判定します。かどかの実装は #216 のブランチ（`tests/obake_kadoka_vs_maru.cpp`）にあり、本ブランチには含みません（依存: #216）。

- 測定（#216 のブランチの `obake_kadoka_vs_maru 200`、既定の設定。その中の本ブランチ `engines/obake_maru` を載せて実行）: 決着は 89 局（かどか 36 勝、まる 53 勝）。未決着は、最大手数 2、かどかの試行上限停止 4、まるの試行上限停止 38（ツールの出力のとおり）。決着分の勝率は 40.4%、ウィルソン 95% 下限は 30.9%。勝ち越しではありません。
- 参考: #216 のブランチが持つ旧まるでは、まるの試行上限停止が 198 局でした。設定が違うため直接の比較はできません。
- 現在のまるに対して、かどかは勝ち越していません。かどかの調整は #216 の責務です。まるの係数はかどかに合わせて調整しません。

参考値として、まるとランダムの対局（`obake_maru_match 200 120`）は次のとおりです。

- 勝ち 28、負け 3、引き分け 145（最大手数）、停止 24（王手中 0）、勝ち越し +25。合否には使いません。

`obake_maru_match 200 120` は、まると相手（seed 由来の合法手ランダム）を 200 局、先後を入れ替えて対局させ、勝ち・負け・引き分け・停止を別に数えます。停止は勝敗に数えません（依存: #84・#85）。

- 結果（既定値、200 局、120 手）: 勝ち 24、負け 2、引き分け 147（最大手数）、停止 27（王手中 0）、勝ち越し 22（先手勝ち 12、後手勝ち 12）。
- 引き分けが多いのは、最大手数 120 の固定条件のためです。勝ち越しの判定は、#216 のかどかの対局を同じ条件で測った後に行います（依存: #216）。
- 相手はランダムです（参考値）。判定は #216 のかどかとの対局で行います（依存: #216）。

## 未了・依存・未決

- 上限到達時の扱い（負けにするか等）: 依存: 共通方針（#84、#85）。`run_maru_turn` は `RetryLimitReached` を返すだけで、勝敗は決めません。
- 係数・予算・発火率・消費 step・再試行上限の既定値: 仮の値（#203）。実測後に定義します。王手の加点（`check_response_bonus` = 40）も同じです。
- 時間制限（`time_limit`）は使いません。再現性のため step 予算だけで思考量を決めます（#203）。`node_limit` は予算の上限として使います。
- Relabeler（#8）との接続: `analyze_belief_gap` は解析関数だけです。強いエンジンによる再評価の実行は依存: #8。
- TrainingRecord への統合: 拒否記録は独立した JSON 行です。共通の TrainingRecord へ入れるのは依存: #6。
- UI のキャラクター表示と違法手の表示: 依存: #87。本書は表示器の境界と文言までを扱います。
- 共通メタデータ（#22）: `config_version` と `algorithm_version` を記録します。共通スキーマへの登録は依存: #22。
- 王手中の残りの違法手: 候補生成の保証で 0 件になりました（#216）。王手外の幾何・二歩の見落としは意図的な違法手の割合として残します（#203）。
- 候補生成で Core の合法手を使うかどうか（#203 の本文に矛盾あり）: 本文の非目標（完全な合法手生成器を複製しない）を優先し、候補生成では使いません。合法性は Core だけが判定します。退けた案は、候補生成で合法手を絞る案（違法手が出なくなり、目的に反するため）です。
- 欠落リストの本体: doc/development/gap_lists/obake-maru.md の承認は未承認のままです。
