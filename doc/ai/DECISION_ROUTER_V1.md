# 決定ルータ（Meta-selector / Confidence Router / Compute Orchestrator）v1

## 要約

- 目的: 局面の確信度と残りの計算資源に応じて、使う Strategy（探索・評価方式）を切り替え、予算超過やキャンセルの時は退避先で手を決める共通部品を定めます。
- 状態: 実装済み（コア部品とテストを CTest に登録済み）。#209・#210 への接続と、ゲーム別の予算配分は未実装です。
- 最終確認日: 2026-12-28
- 親ページ: [設計書の目次](../README.md)
- 関連: Issue #213（親は #205）。[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[AI パッケージ推論停止方針](../specifications/AI_PACKAGE_INFERENCE_STOP_POLICY.md)、[評価の統合（Score Fusion）](../training/SCORE_FUSION_V1.md)

> この文書は日本語正本です。

## 背景と範囲

将棋・チェス（持ち時間）、オセロ（終盤読み）、麻雀（難しい判断）、テトリス（リアルタイムの予算）は、同じ考え方で「使う方式と計算量を動的に決める」問題を抱えます。ゲームごとに別の仕組みを作ると、停止・退避・キャンセルの扱いがずれるため、ゲーム非依存の入出力と予算の契約を1つにします。

- 対象: 文脈（DecisionContext）、予算の契約（BudgetContract）、停止判定（BudgetMeter）、Strategy の登録と試行、確信度による振り分け（ConfidenceRouter）、予算と退避を管理する実行（ComputeOrchestrator）。
- 対象外: ゲーム固有の盤面・合法手の生成（各ゲームの Adapter）、既存探索の Strategy 化（#210）、手法の manifest（#209）、共通 Strategy 契約の確定（#208）、既存の推論停止方針との統合（#204）。

## 構成

```mermaid
flowchart LR
    Ctx[DecisionContext: 局面の文脈] --> Router[ConfidenceRouter: 試行の順序を作る]
    Router --> Order[Strategy名の列: 主と退避]
    Ctx --> Orch[ComputeOrchestrator: 予算を切り詰めて順に試す]
    Budget[BudgetContract: 時間・計算量・キャンセル・退避予約] --> Orch
    Order --> Orch
    Orch --> Meter[BudgetMeter: 停止理由を判定する]
    Orch --> Strat[Strategy: 登録された方式]
    Strat --> Meter
    Orch --> Dec[Decision: 手・採用した方式・試行の記録]
```

線は「入力として渡す」を表します。`Strategy` は `BudgetMeter` の停止判定を定期的に呼び、使った節点数を加算します。

## 共通の入出力

| 名前                | 役割       | 主な項目                                                                                                     |
| ----------------- | -------- | -------------------------------------------------------------------------------------------------------- |
| `DecisionContext` | 1回の決定の文脈 | `state_key`、`legal_move_count`（1以上）、`ply`、`confidence`（0から1、未知は無し）、`remaining_time_ms`、`remaining_nodes` |
| `BudgetContract`  | 1手の予算    | `time_ms`、`node_limit`（1以上）、`cancel`（外部のフラグ）、`fallback_reserve_ms`、`fallback_reserve_nodes`              |
| `Strategy`        | 1手を選ぶ方式  | `name()`、`select(ctx, meter)` が `StrategyResult`（手と確信度）を返す                                               |
| `Decision`        | 決定の結果    | `move_index`（無ければ `nullopt`）、`strategy`、`confidence`、`used_fallback`、`attempts`、合計の節点数と時間                |

`move_index` は 0 から `legal_move_count - 1` の番号です。合法手の集合はゲーム側（Adapter）が作ります。この部品は盤面の型を持ちません。

## 予算の規則

1. 1手の予算は、`DecisionContext` の残りの値で切り詰めます（時間は小さい方、計算量は小さい方）。
1. 停止理由は、キャンセル、時間、計算量の順に判定します。
1. 停止した Strategy が返した手は採用しません。停止は「予算超過」として記録し、退避へ進みます。
1. 試行は順番に行い、各試行には使い残した予算だけを渡します。開始前に予算が尽きていれば、Strategy を呼ばずに記録します。
1. 先頭の Strategy には、`fallback_reserve_*` を差し引いた予算を渡します。試行が2つ以上の時だけ予約を残します。予約が無いと、先頭が予算を使い切った後は退避先が動けません。
1. 全ての試行が失敗したら手を返しません（`move_index` は無し）。呼び出し側が合法な既定手を選びます。例外で止めないのは、予算切れを通常の結果として扱うためです。
1. Strategy の例外は失敗として記録し、退避します。範囲外の手番号も失敗です。

## 判定規則の部品との関係

`tools/confidence_router`（[AI手法カタログ](AI_TECHNIQUE_CATALOG_V1.md) 参照）は、状態を持たない判定規則です。確信度の4区分（採用、標準、延長、退避）と、手数による段階（序盤、中盤、終盤）の手法選択を返します。本書の `decision_router` は、予算つきの実行と退避を受け持ちます。段階で Strategy を変える呼び出し側は、`select_specialist` の添字から Strategy 名を選び、`ComputeOrchestrator::run` の試行順の先頭に置きます。

| 案                 | 採否と理由                           |
| ----------------- | ------------------------------- |
| 2つの部品を1つに統合する     | 不採用。判定規則には登録簿も時計も要らず、単独で試験できるため |
| 2つを分けて試行順の文字列でつなぐ | 採用。型の依存が増えず、どちらも単独で差し替えられるため    |

## 比較した案と採用理由

| 論点    | 案                                         | 採否と理由                                                    |
| ----- | ----------------------------------------- | -------------------------------------------------------- |
| 時計    | (a) 内部で実時計を読む (b) 時計を注入する                 | (b) を採用。テストを決定的にするため。実時計は `make_steady_clock` で渡す        |
| キャンセル | (a) 例外で中断する (b) `std::atomic<bool>` を読む   | (b) を採用。Strategy が協調的に止められ、途中の結果を残せるため                   |
| 退避と予算 | (a) 予約なし (b) 固定の予約を契約に持つ (c) 手法ごとに予算を配分する | (b) を採用。予約は契約の一部で、値の決め方は (c) として #210 に残す。既定の予約は 0（予約なし） |
| 振り分け  | (a) 関数で書く (b) 上限つきの規則の表で書く                | (b) を採用。規則を設定として読み書きでき、境界の試験が書けるため                       |
| 全失敗時  | (a) 例外 (b) 手が無い結果を返す                      | (b) を採用。予算切れは通常の結果で、既定手は呼び出し側の責務のため                      |

## 検証

テスト `kadoka_decision_router_test`（`tests/decision_router_test.cpp`）は次を確かめます。

- 確信度の境界（上限ちょうどは次の規則）と未知の確信度で、試行の順序が決まること。
- 時間予算の退避（予約を除いた時間で主が止まり、退避先が残りで完了すること）。
- 計算量の退避（予約を除いた節点数で主が止まり、退避先が残りで完了すること）。
- 予約が無い時、主の超過後に退避先が呼ばれず、手が無いこと。
- 停止後に返された手が採用されないこと。
- キャンセルで全ての試行が止まり、手が無いこと。
- 対局全体の残り時間で1手の予算が切り詰められること。
- 範囲外の手と例外が失敗として退避に回ること。
- 同じ入力で同じ方式が選ばれ、確信度で切り替わること。
- 不正な規則・文脈・予算・試行順・同名の登録が拒否されること。
- 時計が戻った時に経過が0になること、節点数が飽和すること。

## 依存先と未解決事項

| 依存先                                    | 未実装の部分                                                                    | 扱い                                            |
| -------------------------------------- | ------------------------------------------------------------------------- | --------------------------------------------- |
| #209 AI Technique Manifest v1          | `Strategy::name()` を手法の technique_id・version・checkpoint に結びつけること          | 本書では名前の文字列だけを使う。manifest との接続は #209 の完了後に行う   |
| #210 探索ファミリの共通 Strategy                | Alpha-Beta・MCTS・Expectimax・Beam を `BudgetMeter` の停止判定へ接続すること、手法ごとの予約量の決め方 | 既存の探索は Strategy 化しない。予約量は既定 0 のまま（値の決定は #210） |
| #208 共通 Strategy / Game Adapter 契約     | `Strategy` を #208 の select・rank・evaluate の契約へ置き換えること                      | 本書の `Strategy` は最小の形。#208 の確定時に置き換える          |
| #204 Adaptive Search（time / con / inf） | 既存の推論停止方針（`inference_stop_policy`）との統合                                    | 本書では統合しない。両者は別の部品として残す                        |
| #205（親）                                | AI 手法カタログへの登録                                                             | 本書の範囲外                                        |

## 実装の配置

| ファイル                                                                       | 役割                 |
| -------------------------------------------------------------------------- | ------------------ |
| `tools/decision_router/include/kadoka/decision_router/decision_router.hpp` | 公開の型と関数の宣言         |
| `tools/decision_router/src/decision_router.cpp`                            | 予算の検査、停止判定、振り分け、実行 |
| `tests/decision_router_test.cpp`                                           | 上記の検査群             |

CMake では `kadoka_shogi_decision_router`（ライブラリ）と `kadoka_decision_router_test`（CTest 登録）として登録しています。外部の依存は標準ライブラリだけです。
