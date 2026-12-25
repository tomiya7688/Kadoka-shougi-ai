# ノットマイナス v1

- 目的: 合法手をseed付きランダム順に並べ、根の手番側の評価値が0以上になった最初の手を即採用する公式AIの選択器の仕様を定めます。
- 状態: v1 実装（Issue #358）。完了条件は一部が達成、一部が部分、残りが未実装です（後述の状態表）。
- 最終確認日: 2026-12-19

## 要約

ノットマイナスは、最善手を探すのではなく「負けていない手」を最初に見つけた時点で探索を止めるAIです。候補の順は seed から決まり、同じ seed なら同じ順で再現します。候補の評価には既存の αβ 探索（`AlphaBetaSearch`）と評価関数の境界（`Evaluator`）を使います。根の評価値が0以上の手が見つかったら、残りの候補は評価せずにその手を返します。全候補が負なら、評価した中で最大の手を返します。

v1 では、採用の後で全候補を再評価して選んだ手の順位と後悔を測る機能（`reanalyze`）、深さを1つ増やした時の評価の安定性を記録する機能（`stability`）、複数局面の集計（`benchmark`）、記録の JSON 化（`trace_to_json`）を加えました。

## 対象読者と使い方

AIの方式を比べる開発者と、対局の記録を再現したい開発者向けです。`NotMinusSelector` に `Evaluator` と `NotMinusOptions` を渡し、次の操作を使います。

- `select`: 局面の1手と記録（`NotMinusResult`）を得ます。
- `reanalyze`: 全候補を再評価し、選んだ手の順位と後悔を得ます。
- `stability`: 1手について、深さ `child_depth` と `child_depth + 1` の評価の安定性を得ます。
- `benchmark`: 複数局面の指標を集計します。
- `trace_to_json`: 記録を可視化（#323）用の JSON 文字列にします。

## 境界

| 境界                 | 役割                           | v1 の実装                         |
| ------------------ | ---------------------------- | ------------------------------ |
| `Evaluator`        | 局面を手番側の視点の整数スコアにする           | `KingSafetyEvaluator` などを差し替え可 |
| `AlphaBetaSearch`  | 候補の着手後の局面を探索して評価する           | 反復深化のαβ探索（既存）                  |
| `NotMinusSelector` | 候補順・逐次評価・0境界の採用・fallback・再評価 | 本書の仕様                          |
| `shuffled_order`   | seed から候補順を作る                | Fisher-Yates（mt19937_64）       |

- 合法手と局面遷移は、ルールのコア（`generate_legal_moves` と `Position::after_move`）だけを使います。
- 選択器は局面を変えません。`Position` は値として扱います。

## 候補順

1. 根の合法手を `generate_legal_moves` で得ます。
2. `shuffled_order(moves, seed)` で並べ替えます。乱数は `std::mt19937_64` の規格上の出力だけを使い、処理系によらず同じ順になります。添字は剰余 `% i` による近似で一様ではありませんが、偏りは約 `i/2^64` で影響は無視できる大きさです。
3. 大域 seed・参加者番号・対局番号・手数から seed を作るときは `derive_seed` を使います（大域 seed を splitmix64 で混ぜ、参加者・対局・手数を順に混ぜ込みます。単純な加算だと参加者と対局を入れ替えた組が同じ seed になり、#531 の確認で見つかったため変更）。

## 評価と採用

- 候補 `m` の評価は、着手後の局面 `child` を `child_depth` の深さでαβ探索し、その符号を反転した値です（根の手番側の視点）。
- 着手後に相手の合法手が無い時（詰み）は、評価を `kMateScore` として確定します。探索は行いません。
- 探索が指定の深さまで完了した時だけ、評価値を確定します。`node_limit` で途中で切れた結果は確定値にしません（未完了）。
- 確定した評価値が0以上なら、その手を即採用します（`score >= 0`。0ちょうども採用します）。採用後の候補は評価しません。

## 全負・未完了時の扱い

| 状況                 | 採用する手                   | 停止理由 (`reason`)         |
| ------------------ | ----------------------- | ----------------------- |
| 0以上の手が見つかった        | その手                     | `accepted`              |
| 全候補が確定し、すべて負       | 確定した評価が最大の手（同点は順の先の手）   | `all_negative_fallback` |
| 未完了の候補があり、0以上の手が無い | 確定した評価が最大の手。確定が無ければ順の先頭 | `incomplete_fallback`   |
| 合法手が無い             | 手は返さない                  | `no_legal_move`         |

## 再評価・安定性・集計

- `reanalyze(position, options, selected)`: 全合法手を `child_depth` で評価します。全候補が確定した時だけ、選んだ手の順位（1 + 評価が厳密に高い候補の数。同点は同順位）と後悔（最大評価との差）を求めます。`positive_move_density` は確定した候補の0以上の割合です。選んだ手は合法手でなければ例外にします。
- `stability(position, move, options)`: 同じ手を `child_depth` と `child_depth + 1` で評価します。両方が確定し、0以上か否かが一致すれば `stable` とします。`zero_distance` は両評価の絶対値の小さい方です。
- `benchmark(positions, options)`: 各局面で `select` と `reanalyze` を行い、平均と割合にまとめます。指標は `mean_evaluated`、`mean_search_savings`、`all_negative_rate`、`fallback_rate`、`incomplete_count`、`mean_satisfaction_margin`、`mean_positive_density`、`mean_selected_rank`、`mean_regret`、`nodes` です。
- `incomplete_count` は完了した評価（`complete`）が1つも無い局面の数です（合法手が無い局面を含みます）。`mean_satisfaction_margin` はこの局面を平均から除き、完了した評価がある局面だけで割ります。未完了の候補があっても完了した評価があれば、その最善の余裕は平均に入ります。平均の対象が無ければ 0 です。
- `mean_positive_density` は再評価が確定した局面（`reanalysis.complete`）だけで平均し、未確定の局面と合法手が無い局面は含めません。対象が無ければ 0 です。

統計の補助関数として、次を提供します。

- `positive_move_density(scores)`: 評価値のうち0以上の割合（PositiveMoveDensity）。
- `search_savings(evaluated, legal)`: 評価を省略できた割合 `1 - evaluated / legal`（SearchSavings）。

## 記録（trace）

`NotMinusResult` は次の記録を持ち、同じ入力で同じ記録を再現します。

- `order`: seed で並べた合法手の全体の順
- `evaluated`: 実際に評価した順の接頭辞（手・評価値・確定の有無）
- `accepted_index`: 採用した手の `order` 上の添字（採用が無ければ空）
- `satisfaction_margin`: 選んだ手の根の視点の評価値（0以上なら満足の余裕）
- `nodes`: 評価に使った探索ノード数の合計
- `reason`: 停止理由

`trace_to_json(result)` は、これらを1行の JSON にします。キーは `reason`、`move`、`accepted_index`、`satisfaction_margin`、`nodes`、`order`（USI 文字列の配列）、`evaluated`（`move`・`score`・`complete` の配列）です。

## 設定

| 項目            | 既定値     | 意味                        |
| ------------- | ------- | ------------------------- |
| `child_depth` | 2       | 候補の着手後の局面を探索する深さ（1以上64以下） |
| `node_limit`  | 1000000 | 候補1手あたりの探索ノード数の上限（1以上）    |
| `seed`        | 0       | 候補順の seed                 |

不正な値（`child_depth` が0以下か64超、または `node_limit` が0以下）は `std::invalid_argument` を投げます。`child_depth` の上限 64 は、1手の評価に使う探索時間の上限として置いた値です。`stability` は `child_depth + 1` まで読むため、実際に探索される最大の深さは 65 です。

## 完了条件の対応状況（Issue #358）

状態は「達成」「部分」「未実装」です。部分と未実装には理由を書きます。

| 完了条件                        | 状態  | 根拠・理由                                                                                                                                                  |
| --------------------------- | --- | ------------------------------------------------------------------------------------------------------------------------------------------------------ |
| random candidate order      | 達成  | `shuffled_order`（mt19937_64 の Fisher-Yates）と `derive_seed`。並べ替えの試験あり                                                                                   |
| strong sequential evaluator | 部分  | αβ探索と既存の評価関数（`KingSafetyEvaluator`）を使う。NNUE は未接続のため「強い」評価は未達（#305 系の接続が必要）                                                                             |
| exact zero threshold        | 達成  | `score >= 0` で採用する。0ちょうども採用し、試験あり                                                                                                                      |
| first-accept early exit     | 達成  | 採用した時点で評価を止める。評価数が採用添字+1であることを試験で確かめる                                                                                                                  |
| all-negative best fallback  | 達成  | 全候補が確定して全て負の時のみ、最大評価の手を選ぶ。試験あり                                                                                                                         |
| deterministic seed/replay   | 達成  | 同じ seed と設定で、順・評価・ノード数が一致する。記録は `trace_to_json` で出力できる                                                                                                 |
| PositiveMoveDensity         | 達成  | `positive_move_density`。`reanalyze` と `benchmark` の指標に使う                                                                                               |
| SatisfactionMargin          | 達成  | `satisfaction_margin`。再評価の値と一致することを試験で確かめる                                                                                                             |
| SearchSavings               | 達成  | `search_savings`。`benchmark` の `mean_search_savings` に使う                                                                                               |
| accepted-rank reanalysis    | 達成  | `reanalyze` が全候補を評価し、順位・後悔を求める。再評価の深さは呼び出し側の設定（既定は選択と同じ深さ）                                                                                             |
| threshold stability         | 部分  | `stability` が深さ `child_depth` と `child_depth+1` の符号一致を記録する。深さ以外の揺らぎや margin 付きの採用（安全版）は未実装                                                             |
| threshold-proving search    | 未実装 | 研究項目。αβ探索 `AlphaBetaSearch` は探索窓（下限・上限）を受け取れないため、境界だけを証明する探索は作れない。探索の拡張（#305 系）が必要                                                                     |
| #322 reuse/integration      | 未実装 | #322 の汎用の逐次受理の実装が本リポジトリに無い（`doc/ai_catalog` の #322 の記録による）。再利用できる境界が無い                                                                                 |
| Random Family benchmark     | 部分  | `benchmark` でノットマイナス方式だけを集計する。Uniform・RandomAvoid・Top-K・猫の手・Median-Band との比較は未実装                                                                       |
| Pure/Reference              | 部分  | 参照版の名前 `kPureReferenceName` と既定設定 `pure_reference_options()` を置く。別名の3つは同じ方式の別名ではなく未実装。`pure_threshold_proving_search_v1` は threshold-proving 未実装のため未実装 |
| #323 visualization          | 部分  | `trace_to_json` で記録を JSON にする。画面（GUI）は未実装（`ui/` は変更していない）                                                                                              |
| AI creation component       | 未実装 | 作成部品としての登録（AI の登録簿への追加）は未着手。登録先の仕様を確かめていない                                                                                                             |

## 未解決事項

- 時間制限（deadline）と、時間切れ時の扱いは v1 に含めません。中央の時間管理の仕様が決まった後に定めます。
- 評価値0付近の不確かさ（margin 付きの採用）は、安全版の研究項目として残します。
- 上の状態表で「部分」「未実装」の項目は、Issue #358 の完了条件を満たしていません。次の作業で埋めます。

## 検証

- `kadoka_not_minus_selector_test`（`tests/not_minus_selector_test.cpp`）で、次を確かめます。
  - seed 付きの順が再現し、元の合法手の集合と一致すること
  - 評価値がちょうど0の手が即採用されること
  - 全候補が負の時に全候補を評価し、同点は順の先の手になること
  - 採用後に評価が止まり、同じ設定で同じ記録になること
  - 合法手が無い局面で `no_legal_move` になること
  - 不正な設定で例外になること
  - 統計の補助関数の値
  - 再評価の順位・後悔が記録と矛盾しないこと
  - 安定性の記録と、合法でない手の例外
  - 全負の局面の集計（全負率・fallback率・順位）
  - 再評価が未確定の局面が密度の平均に入らず、確定した局面は入ること
  - 記録の JSON が契約のキーを含むこと

## 退けた案

- 再評価が未確定の局面を別の件数として数える: 定義に無い指標を増やすため退けた（`incomplete_count` は完了した評価が無い局面の数で、意味が違う）。
- 未確定の局面の、確定した候補だけの密度を平均に入れる: 確定した候補だけの密度は全候補の密度と一致しないため退けた（従来の動作）。
- 剰余の添字を拒否サンプリングで一様にする: 乱数の消費順が変わり、既存の seed の候補順と記録が変わるため退けた。
- `kMaxChildDepth` の理由を溢れ防止にする、または上限を変える: 溢れの危険は無いため理由から外し、上限 64 は変えない（探索時間の上限として置く）。
- `mix64` をヘッダに公開する: 内部の関数で公開 API を増やさないため、無名名前空間に置いた。
