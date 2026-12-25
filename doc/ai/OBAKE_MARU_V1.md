# おばけ まる v1 設計

- 目的: Issue #203 の「おばけ まる」（意図的に弱い Obake AI）の親ページとして、責務、局所推論、予算、再試行、係数の扱い、データ provenance を定義します。
- 状態: v1 実装（段階1・段階2）。relabel の接続点と、リーグ対局の集計・手動評価の入口は実装済みです。係数の自動更新はしません（学習による自動更新なし）。relabel の差の指標は未定です。
- 最終確認日: 2026-12-25

## 要約

まるは、観測局面から自前の移動知識だけで候補を作り、局所的な特徴で採点して手を選びます。合法手生成器は使いません。そのため、二歩などの違法手を提案することがあります。違法手は Runtime が `IllegalMove` として拒否し、局面と手番は変えません。まるは拒否された候補を同じ局面では再提案せず、再試行します。

駒の価値表は持ちません。取った駒種による価値差も付けません。果物の思考は有限の予算を消費し、予算が足りなければ採点を途中で止めます。係数は学習やリーグの結果で自動的に変えません。人が係数を設定し、リーグ対局の集計で評価します（「係数の扱い」節）。目的値は定めません。

## 責務と境界

| 部品                    | 場所                                                             | 責務                                    |
| --------------------- | -------------------------------------------------------------- | ------------------------------------- |
| 候補生成・採点・再試行除外・手動の候補作成 | `engines/obake_maru/include/kadoka/obake_maru/obake_maru.hpp`  | 1手の決定を `MaruTrace` として返す              |
| リーグ集計・係数の手動評価         | `engines/obake_maru/include/kadoka/obake_maru/maru_tuning.hpp` | 係数を与えて headless 対局の集計を作る。係数は変えない      |
| 対局データの変換              | `engines/obake_maru/include/kadoka/obake_maru/maru_record.hpp` | `TrainingRecord` と拒否 sidecar を作る      |
| 発話文                   | 同ヘッダーの `character_line` と `reason_line`                        | presentation 側だけで使う。decision には影響させない |

Core / Runtime には `if (maru)` の分岐を入れません。依存は `kadoka_shogi_core` と `kadoka_shogi_runtime` だけです。

## 局所推論

候補ごとの特徴は次の通りです。値は `MaruWeights` で決まります。

- `capture`（取る手）、`promotion`（成る手）、`forward`（前進）、`attack`（敵駒に隣接）、`self_loss`（取られそうな手、負の値）、`king_pressure`（敵玉に近い）、`abundance_step` と `scarcity`（見えている駒の数）、`maru_intuition`（seed 由来の揺らぎ）。

見えている数は盤上の自駒と持ち駒の合計です。これは希少性の感覚であり、駒の価値ではありません。

## 予算と果物の思考

- 予算は `thought_budget` です。候補1件の採点は1を消費します。
- 果物の思考は `distraction_percent` の確率で seed と手数から発火します。りんご（14）、なし（17）、比較（11）の3種を順に消費します。
- `node_limit` は予算の上限として使います。
- `time_limit` は上限の確認だけに使います。超えた時だけ、記録 `time_limit_hit` を真にして途中で止めます。この時だけ決定は時刻に依存します。
- 同じ版・設定・局面・seed・拒否履歴なら、果物の発火と着手は同じになります。

## 再試行

- `report_rejection` で拒否候補を記録します。局面が変わると記録は破棄されます。
- 同じ局面で拒否された候補は、採点の対象から外します。
- 全候補が拒否済みの時の扱い（設計で確定。承認: 主担当 / 承認日: 2026-12-22）:
  - 同じ決定サイクル（同じ局面・同じ手番）で拒否された候補が全部なら、記録を消して全候補を再び対象にします。`trace.retry_cycle_restarted` を真にし、同じ決定の中で採点して手を選びます。
  - この時、まるは投了しません。投了は候補が1つも無い時だけです。
  - まるは試行回数を数えません。無限反復は Runtime の `MatchLimits.max_engine_attempts_per_turn`（既定 3）が止めます。これは二重の上限を作らないためです。
  - 上限に達すると、Runtime は対局を未終局（`Unresolved`）にし、理由を `EngineAttemptLimit`、停止した手番を記録します。違法提案だけでは敗北になりません。
  - 集計（`tally_match`）では、未終局の対局は対局数に入れません。違法提案数は別に数えます。
  - 関連テスト: `kadoka_obake_maru_test` の全拒否の再開と、`kadoka_obake_maru_runtime_test` の上限の扱い。

## 係数の扱い（学習による自動更新なし）

- 承認: 主担当 / 承認日: 2026-12-22
- 係数は、学習やリーグ対局の結果で自動的に変えません。係数を変えるのは、人が設定を書き換えた時だけです。
- `make_headless_league_runner` は、与えた係数で headless 対局を行い、集計（`LeagueTally`）を返します。係数は変えません。同じ係数と同じ入力なら、同じ集計になります。
- 係数は人が設定します。係数の候補を作る処理と採否を決める処理（調整の入口）は持ちません。そのため `obake_maru.hpp` に候補生成・採否の関数はありません。
- 集計の項目は、終局数、まるの勝ち・負け・引き分け、まるの提案数（受理された手と違法提案の合計）、違法提案数（Runtime の `IllegalMove`）です。未終局は終局数に入れません。
- 勝率（引き分けは0.5）と違法提案率（違法提案 / 提案数）は、人が読んで判断する材料です。目的値（スコア）は定めず、自動の採否には使いません。
- 目標勝率や違法提案率の上限を定める時は、実測を基に設計書と承認欄を書き直します。
- 採用した設定は `config_hash` で識別します。
- 係数の値は推測値で固定しません。

## provenance と拒否 sidecar

- `make_training_record` は、source を `obake_maru` と層（self_play・league・external）で示します。provenance には版（`obake_maru.v1`）と `config_hash` を入れます。受理された行動だけを `observed_action` に入れます。`training_target` は空のままです。
- 拒否された提案は `MaruRejectedAction` として別に記録します。TrainingRecord schema v1 には拒否の欄が無いためです。canonical な行動列には入れません。
- sidecar は1行1件の JSON（`kadoka.obake_maru.rejected_action` の version 1）にします。提案手は USI 文字列で書くため、違法手も表せます。`serialize_rejected_action` と `deserialize_rejected_action` で往復します。
- 永続化は JSONL への追記（`append_rejected_actions_jsonl`）と読み込み（`load_rejected_actions_jsonl`）で行います。ファイルが無い時は空の列を返します。

## strong-engine relabel との接続

- 入口は #8 の `evaluate_relabel_sample`（[複数AI再評価 v1](MULTI_ENGINE_RELABELING_V1.md)）です。#8 の入口は既にあるため、新しい評価器は作りません。
- 接続点は `tools/relabeler`（ライブラリ `kadoka_shogi_maru_belief_gap`）に置きます。`engines/obake_maru` は core と runtime だけに依存し、relabeler には依存しません。
- `make_maru_relabel_source` は、まるが選んだ手を観測着手（USI）にした元サンプルを作ります。観測評価値は空にします。まるの採点合計は cp と単位が違うため、ラベルにしません。
- `analyze_maru_belief_gap` は、完了した強いAIの最善手がまるの手と一致したかを個体ごとに記録し、完了数と一致数を数えます。失敗した個体は `completed=false` で残します。
- 強いAIは2個以上（#8 の契約）が必要です。評価値の差は、まるの採点合計と単位が違うため v1 では比べません。差の指標は実測後に定めます。

## 表示の接続（presentation hook）

発話と出来事は decision から分けます。どの関数も `Position`・候補・予算を変えず、戻り値は表示にだけ使います。

| 入力 | 関数 | 出力 |
| --- | --- | --- |
| 果物の思考の種類 | `thought_name` | 安定した reason code（`fruit.apple`・`fruit.pear`・`fruit.compare`） |
| 果物の思考の種類 | `thought_line` | 「りんごなのだ！」「なしもあるのだ！」「どっちがおいしいのだ……？」（無効時は空） |
| 最大寄与の特徴 | `reason_line` | 理由ごとの発話（無ければ「これなのだ！」） |
| 対局結果（`GameOutcome`） | `character_event_from_outcome` | 勝者がまるなら `Win`、敗者がまるなら `Loss`。引き分け・未終局は空 |
| 相手の指し手 | `own_piece_taken_event` | 自駒を取られた時の `OwnPieceTaken`（駒種は問わない） |
| 出来事 | `character_line` | 勝ち・負け・駒損失の発話（無効時は空） |

- 勝敗の変換は `maru_record.hpp` に置きます。`GameOutcome` は runtime の型で、`obake_maru.hpp` は core だけに依存させるためです。
- 文言の変更は `thought_line`・`reason_line`・`character_line` の中だけで行い、`decide` の予算消費・着手には影響させません。試験で発話の ON/OFF による着手の変化が無いことを確かめます。
- 果物の思考の reason code（`thought_name`）は、Thought Trace に `thought: fruit.apple` のように書きます。将棋の特徴（`FeatureKind`）とは別カテゴリです。

## #217（履歴付き探索）との接続規則

#217（履歴付き SearchRequest と千日手・連続王手の探索統合）は未実装です。v1 は `Position` だけを入力にします。接続は次の規則で行います。

- まるの候補生成・採点は履歴を使いません。まるは千日手や連続王手を知らない前提なので、この規則は局所推論の弱さを保ちます。
- Runtime の判定（千日手・連続王手違反・終局）は #217 の履歴付き局面を使います。まるは判定結果を `IllegalMove`・`GameOutcome` として受け取るだけです。
- #217 が入ったら、`MaruRetryState` の局面の鍵（SFEN）を「SFEN と履歴の要約」に広げます。同じ局面でも履歴が違えば拒否記録は別物になるためです。鍵の広げ方は #217 の完了後に決め、この節を書き換えます。
- 同じ版・設定・局面・履歴・seed・拒否履歴なら同じ提案列になる、という再現条件は、履歴を鍵に含めた後も成り立つようにします。
- v1 では履歴を受け取る口を作りません。鍵が SFEN だけでも、現在の試験の範囲（同じ決定サイクル内の拒否除外）は正しく動きます。（#217）

## テスト

- `kadoka_obake_maru_tuning_test`: まるの側の集計、未終局の除外、係数の評価が係数を変えず同じ集計を返すこと、headless 対局の局数。
- `kadoka_obake_maru_test`: 違法手の提案、局所採点、予算、果物の再現性、再試行除外、全拒否の再開、投了、時間上限、発話の分離（果物の発話・名前と、勝敗から出来事への変換を含む）、設定検査。
- `kadoka_maru_belief_gap_test`: まるの手と強いAIの最善手の一致、失敗した個体の扱い、候補が無い時の一致の無し。
- `kadoka_obake_maru_runtime_test`: 違法提案の `IllegalMove`、局面と手番の不変、再試行による受理、provenance の直列化と復元、拒否 sidecar の直列化・不正入力の拒否・JSONL の追記と読み込み、試行上限到達時の未終局。

## 未実装と未確定

- 「まるの信念と評価の差」の指標（cp と採点合計の比べ方）は未定です。接続点と一致の記録までは実装済みです。
- 目的値（目標勝率・違法提案率の上限など）は定めていません。導入する時は、実測を基に設計書と承認欄を更新します。
- 設計書の完了条件の一部（採用条件の閾値）は、実測後に定めます。
- #217（履歴付き探索）は未実装です。v1 は履歴を使わず、接続規則は「#217 との接続規則」の節に書きました。
- 果物の思考の予算（りんご 14・なし 17・比較 11）と、初期の係数・確率・揺らぎの値は、Issue 本文の値または仮の値です。仮の値（#203）の係数は人が実測して決めます。
- Maru 由来の raw データと relabel 後の派生データを区別する欄は未実装です。派生の印は #8 の relabel 側の仕様に合わせて決めます（#203）。
- 表示（#87 の GUI）は、この設計書の範囲外です。発話の文字列は presentation 側で使う関数だけを提供します。
