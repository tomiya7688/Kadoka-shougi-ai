# かたいやつ用 Uncertainty-aware Abstention / Escalation（v1）

- 目的: 悪手評価が低信頼、または候補間で迷う局面で、低信頼な安全判定を採用せず、対局時間の範囲で追加探索へ budget を回す方針を定めます。
- 状態: 実装済み（方針層とテストのみ。L1・L2 の実探索は Full Engine（#200）で接続するまで未接続）。
- 最終確認日: 2026-12-23
- 承認: 未承認（主担当の判断待ち）
- 親ページ: [Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連: [CONFIDENCE_SCORER_V1](../CONFIDENCE_SCORER_V1.md)、[RISK_SEARCH_STRATEGY_V1](../../training/RISK_SEARCH_STRATEGY_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

「分からない = 安全」にはしません。`BadMoveEvaluator` の結果から不確実性の信号を作り、迷いの理由があれば L1（浅い応手探索）、L2（worst-case / CVaR の深い探索）へ段階的に進みます。budget を使い切っても不確実な候補は安全として採用せず、信頼度が閾値以上の候補から least-bad（全危険時）または最小リスクの手へ戻します。対局時計は読まず、入力と seed が同じなら結果も同じになります。

## 不確実性の信号（UncertaintySignal）

| 項目                       | 意味                                                 |
| ------------------------ | -------------------------------------------------- |
| `candidate_count`        | 合法手の件数                                             |
| `best_confidence`        | badness が最小の候補の confidence（同点は入力順で先）               |
| `best_badness`           | 全候補の最小 badness                                     |
| `threshold_margin`       | `\|best_badness - unsafe_threshold\|`。小さいほど閾値近傍で迷う |
| `top_gap`                | badness が小さい上位2候補の差（候補が2件未満なら未計算）                  |
| `evaluator_disagreement` | 評価器間の不一致（[0, 1]。呼び出し側が与える。単一評価器なら 0）               |
| `head_conflict`          | collapse と badness の判定が矛盾するか（呼び出し側が与える）            |
| `all_unsafe`             | 全候補の badness が安全閾値以上か                              |
| `critical_state`         | 王手や詰み近傍か（呼び出し側が与える）                                |

`top_gap` は本文の「上位候補の fused risk 差」の代わりに badness の差を使います。fused risk を候補ごとに持つ入口は未実装のため、#300 の仮の値として扱います。

## escalation 条件（理由）

| 理由                       | 条件（既定の閾値は下表）                                       |
| ------------------------ | -------------------------------------------------- |
| `low_confidence`         | `best_confidence < confidence_threshold`           |
| `near_threshold`         | `threshold_margin < near_margin`                   |
| `close_top`              | `top_gap < close_gap`                              |
| `evaluator_disagreement` | `evaluator_disagreement >= disagreement_threshold` |
| `head_conflict`          | `head_conflict` が真                                 |
| `all_unsafe`             | `all_unsafe` が真                                    |
| `critical_state`         | `critical_state` が真                                |

## escalation level と要求規則

| レベル | 内容                                | 要求される条件                                                 |
| --- | --------------------------------- | ------------------------------------------------------- |
| L0  | 評価器だけ                             | 理由が無い                                                   |
| L1  | 浅い応手探索（`EscalationExecutor` の L1） | 理由が1つだけ                                                 |
| L2  | worst-case / CVaR の深い探索（同 L2）     | `all_unsafe` か `head_conflict` を含む、または理由が2つ以上           |
| L3  | 任意の複数評価器（同 L3）                    | `evaluator_disagreement` かつ `allow_l3` が真。偽なら L2 までに抑える |

## budget（時間管理の接続点）

`make_budget` は次の入力から単位数と最大レベルを決めます。時計は読みません。

1. `remaining_ms + byoyomi_ms` が `min_time_ms` 未満なら単位は 0（L0 のみ）。
1. 合計を `ms_per_unit` で割って単位に換算します。
1. `critical_state` なら `critical_bonus_units` を加えます。
1. `units_per_candidate × candidate_count` と `max_units` の小さい方で頭打ちにします。
1. 単位数で最大レベルを決めます（`l1_cost`、`l2_cost`、`l3_cost` 以上で L1、L2、L3。L3 は `allow_l3` が真の時だけ）。

Full Engine の time-control（[TIME_CONTROL_V1](../../development/TIME_CONTROL_V1.md)）から `TimeContext` を作る処理は #200 で接続します。

## 判断手順

1. L0 の評価を求め、不確実性の信号と理由を作ります。
1. 要求レベルと budget の最大レベルの小さい方まで、コストを払える範囲で順に深めます。理由が消えた時点で止めます。
1. 深めた評価を使い、信頼度が `confidence_threshold` 以上の候補だけで安全手を選びます（`select_safe_move` の `min_confidence` に同じ値を渡します）。
1. 安全手が無ければ、信頼度を問わず badness が最小の手を返します。この手は安全と記録しません（`MinRiskUnknown`）。
1. 安全手が見つかったが badness が閾値以上なら least-bad（`LeastBadAllUnsafe`）。閾値未満なら `SafeConfident`（深めていない）か `SafeAfterEscalation`（深めた後）です。
1. 合法手が無ければ `NoLegalMove` で手を返しません。投了や棄権はしません。

## 既定値（すべて #300 の仮の値）

| 設定                                | 既定値          | 意味                                     |
| --------------------------------- | ------------ | -------------------------------------- |
| `safety.unsafe_threshold`         | 0.5          | 安全と危険の境（[0, 1]）。`BadMoveEvaluator` と同じ |
| `confidence_threshold`            | 0.5          | これ未満の confidence は信頼しない                |
| `near_margin`                     | 0.05         | 閾値近傍とみなす幅                              |
| `close_gap`                       | 0.05         | 上位2候補が接近しているとみなす差                      |
| `disagreement_threshold`          | 0.3          | 評価器間の不一致の閾値                            |
| `allow_l3`                        | false        | L3 を使うか（複数評価器が無い間は使わない）                |
| `ms_per_unit`                     | 100          | 単位1つに換算する時間（ミリ秒）                       |
| `max_units`                       | 200          | 1手の単位の上限                               |
| `units_per_candidate`             | 4            | 候補1件あたりの単位の上限                          |
| `critical_bonus_units`            | 20           | critical 時に加える単位                       |
| `min_time_ms`                     | 1000         | これ未満の残り時間では深めない                        |
| `l1_cost` / `l2_cost` / `l3_cost` | 10 / 40 / 80 | 各レベルの単位コスト                             |

これらの数値は、リーグの結果から自動調整される入口として扱います。実測後に定義し直すまでは上表の値を使います。

## 決定性

- 時計・乱数・グローバル状態を読みません。同じ局面、合法手、評価器、executor、設定、`TimeContext`、`UncertaintyExtras`、seed なら同じ手と同じ telemetry になります。
- executor へ渡す seed は `seed + レベル番号` です。
- 対局時間に応じた budget は `TimeContext` を通して呼び出し側が決めます。固定 budget・固定 seed の profile では同じ入力から同じ結果になります。

## telemetry

`EscalationTelemetry` に次を記録します。

- `seed`、`required_level`（要求）、`reached_level`（到達）、`budget_units`（与えた単位）、`spent_units`（使った単位）
- `reasons`（最初の評価で立った理由）、`signal`（最初の評価の不確実性）、`kind`（最終判断）

## 残り（#300 の未完了）

- L1・L2 の実探索（浅い応手探索、CVaR 探索）の実装と、Full Engine（#200）への接続。
- `TimeContext` と Full Engine の time-control の統合。
- 候補ごとの fused risk を使う `top_gap` への置き換え（#199 の融合器を接続したとき）。
- 既定値の実測と、リーグ結果による自動調整。
- 全候補危険時の本番経路への接続（#379 の範囲）。

## テスト

`tests/uncertainty_escalation_test.cpp` で次を検査します。

- 迷いの無い局面は L0 のまま安全手を選ぶこと。
- 低信頼の安全に見える候補を安全扱いしないこと。
- 全候補の信頼度が低い時に `MinRiskUnknown` になること。
- 追加探索で不確実性が消え、`SafeAfterEscalation` になること。seed がレベルごとにずれること。
- 持ち時間不足で深めず、未確認の候補を採用しないこと。
- 全候補危険の局面で least-bad の手へ戻ること。
- 理由から要求レベル・budget・最大レベルを決める規則。
- 同じ入力で同じ結果になること。
- 合法手が無い場合と不正な設定・値の拒否。
