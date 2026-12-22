# おばけ まる v1 設計

- 目的: Issue #203 の「おばけ まる」（意図的に弱い Obake AI）の親ページとして、責務、局所推論、予算、再試行、調整、データ provenance を定義します。
- 状態: v1 実装（段階1・段階2）。relabel の接続点は実装済みです。差の指標は未定です。
- 最終確認日: 2026-12-22

## 要約

まるは、観測局面から自前の移動知識だけで候補を作り、局所的な特徴で採点して手を選びます。合法手生成器は使いません。そのため、二歩などの違法手を提案することがあります。違法手は Runtime が `IllegalMove` として拒否し、局面と手番は変えません。まるは拒否された候補を同じ局面では再提案せず、再試行します。

駒の価値表は持ちません。取った駒種による価値差も付けません。果物の思考は有限の予算を消費し、予算が足りなければ採点を途中で止めます。係数はリーグの結果で調整できる入口を持ちますが、目的値はまだ定めていません。

## 責務と境界

| 部品                 | 場所                                                             | 責務                                    |
| ------------------ | -------------------------------------------------------------- | ------------------------------------- |
| 候補生成・採点・再試行除外・調整入口 | `engines/obake_maru/include/kadoka/obake_maru/obake_maru.hpp`  | 1手の決定を `MaruTrace` として返す              |
| 対局データの変換           | `engines/obake_maru/include/kadoka/obake_maru/maru_record.hpp` | `TrainingRecord` と拒否 sidecar を作る      |
| 発話文                | 同ヘッダーの `character_line` と `reason_line`                        | presentation 側だけで使う。decision には影響させない |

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
- 全候補が拒否済みなら、除外をリセットします。無限反復の上限は Runtime の安全上限に任せます。この扱いは仕様が未確定です（#203）。

## 調整（自動調整の入口）

- `propose_next(current, generation)` は、世代と seed から各パラメータを決まった幅で動かした候補を作ります。範囲は `tunables` の表に従います。
- `select_better(current, candidate, current_score, candidate_score)` は、目的値が高い方を採用します（1+1 の探索）。
- 目的値はリーグの集計で決めます。どの指標を使うかは #203 の「改善判定」で未確定です。勝率だけでは採用しません。
- 採用した設定は `config_hash` で識別します。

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

## テスト

- `kadoka_obake_maru_test`: 違法手の提案、局所採点、予算、果物の再現性、再試行除外、全拒否の再開、投了、時間上限、調整の範囲・再現、発話の分離、設定検査。
- `kadoka_maru_belief_gap_test`: まるの手と強いAIの最善手の一致、失敗した個体の扱い、候補が無い時の一致の無し。
- `kadoka_obake_maru_runtime_test`: 違法提案の `IllegalMove`、局面と手番の不変、再試行による受理、provenance の直列化と復元、拒否 sidecar の直列化・不正入力の拒否・JSONL の追記と読み込み。

## 未実装と未確定

- 「まるの信念と評価の差」の指標（cp と採点合計の比べ方）は未定です。接続点と一致の記録までは実装済みです。
- 調整の目的値（指標と閾値）は未確定です。
- 設計書の完了条件の一部（採用条件の閾値）は、実測後に定めます。
