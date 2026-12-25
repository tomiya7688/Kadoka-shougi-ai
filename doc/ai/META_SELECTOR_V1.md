# Meta-selector / Budget Contract の共通部品（v1）

- 目的: 局面・確信度・残り計算量に応じて使う方式（Strategy）を切り替える上位の判断を、ゲームに依らない形で定めます。文脈 `DecisionContext`、計算資源の上限 `BudgetContract`、順序つきルールの `StrategyRouter` を提供します。
- 状態: 実装済み（テスト付き、CMake に登録済み）。ゲーム側の Strategy 実体と adapter への接続は未実装です（後述）。
- 最終確認日: 2026-12-23
- 親ページ: [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[評価の統合（Score Fusion）の共通I/Fと加重平均（v1）](../training/SCORE_FUSION_V1.md)、[着手選択器（Move Selector）の共通I/Fと2方式（v1）](../training/MOVE_SELECTOR_V1.md)、[AI Package 推論停止方針](../specifications/AI_PACKAGE_INFERENCE_STOP_POLICY.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

上位の判断は「文脈」と「予算」を見て、使う方式の名前を1つ選びます。`StrategyRouter` は、予算が切れた、または取消しされたときは代わりの方式（fallback）を選びます。それ以外は、順序つきのルールを先頭から見て最初に一致した方式を選びます。どれにも一致しなければ代わりを選びます。同じ文脈と同じ予算の状態なら、同じ方式を選びます。

本部品は標準ライブラリだけに依存し、ゲーム固有の型を持ちません。将棋の持ち時間、チェスの持ち時間、オセロの終盤読み、麻雀の難しい判断、テトリスのリアルタイム予算は、ゲーム側が `DecisionContext` と `BudgetContract` を作って同じ `StrategyRouter` に渡す形で扱います。

## 範囲

- 対象: 判断の文脈（ゲーム名、局面の区分、合法手数、確信度）、予算（時間上限、計算量の単位数の上限、取消しの合図）、予算の計測（`BudgetMeter`）、順序つきルールによる切替（`StrategyRouter`）、代わりへの fallback、検査と決定性。
- 対象外: 各 Strategy の実体（探索や評価の本体）、ゲーム側 adapter、対局結果を使った方式の選び直し（経験・結果からの調整）。これらは後続の作業で扱います（下の「未実装」）。

## インターフェース

| 名前 | 種類 | 役割 |
| --- | --- | --- |
| `DecisionContext` | 構造体 | ゲーム名 `game`、局面の区分 `situation`、合法手数 `legal_move_count`、確信度 `confidence`（無ければ nullopt）を持ちます。不確実性は `1 - confidence` で求めます。 |
| `BudgetContract` | 構造体 | 時間上限 `time_limit`（ms、0 以上）、計算量の単位数の上限 `unit_limit`（1 以上）、取消しの合図 `cancel` を持ちます。すべて無指定なら制限はありません。 |
| `BudgetMeter` | クラス | 予算の使用量を記録します。生成時に時計を1回読み、開始時刻にします。`charge(units)` で計算量を加え、`status()` で状態を判定します。 |
| `BudgetStatus` | 列挙型 | `available`、`cancelled`、`time_exhausted`、`units_exhausted`。取消しは時間切れより優先します。 |
| `RouteRule` | 構造体 | 一致したときに選ぶ方式の名前 `strategy` と、条件（ゲーム、局面の区分、確信度の範囲、合法手数の範囲）を持ちます。指定した条件をすべて満たすときに一致します。 |
| `StrategyRouter` | クラス | 順序つきの `RouteRule` の列と、代わりの方式の名前 `fallback` を持ちます。`route(context, meter)` で `RouteDecision` を返します。 |
| `RouteDecision` | 構造体 | 選ばれた方式の名前 `strategy`、理由 `reason`、一致したルールの位置 `rule_index` を持ちます。`is_fallback()` で代わりかどうかを判定します。 |
| `RouteReason` | 列挙型 | `rule_matched`、`no_rule_matched`、`cancelled`、`time_exhausted`、`units_exhausted`。 |

名前は `kadoka::meta_selector` の下にあります。ソースは `tools/meta_selector/` にあります。

## 規則

- 予算の判定は、取消し、時間切れ、計算量切れの順に行います。いずれかなら、ルールを見ずに代わりを選びます。
- 時間切れは、経過（現在時刻から開始時刻を引いた値）が時間上限以上になったときです。時計が戻った場合は経過を 0 とみなし、予算切れにしません。
- 計算量切れは、使用量が上限以上になったときです。`charge` は飽和加算で、桁あふれしません。
- ルールは先頭から順に見て、最初に一致したものを採用します。順序は呼び出し側が決めます。
- 確信度の範囲を指定したルールは、確信度が無い文脈に一致しません。
- 空のゲーム名、NaN・無限大・範囲外の確信度は拒否します。時間上限が負、計算量の上限が 0、時計が空、代わりの名前が空、ルールの方式名が空、下限が上限を超える範囲は拒否します。
- 不正な入力は `std::invalid_argument` にします。失敗は例外で伝え、代わりの方式を黙って選ぶことはありません。

## 既存部品との関係

- 重み付きの統合（Ensemble）は、既存の `ScoreFusion`（[SCORE_FUSION_V1](../training/SCORE_FUSION_V1.md)）を使います。本部品は統合を行いません。
- 候補手の選択は、既存の `MoveSelector`（[MOVE_SELECTOR_V1](../training/MOVE_SELECTOR_V1.md)）を使います。本部品は、どの選択器を使うかを決める層です。
- 確信度は、既存の `DefaultConfidenceScorer`（[CONFIDENCE_SCORER_V1](CONFIDENCE_SCORER_V1.md)）が出す値を `DecisionContext::confidence` に渡します。
- 将棋の持ち時間と推論回数の停止は、既存の `InferenceStopPolicy`（[AI_PACKAGE_INFERENCE_STOP_POLICY](../specifications/AI_PACKAGE_INFERENCE_STOP_POLICY.md)）が持っています。本部品の `BudgetMeter` とは未統合です（後述）。

## 検査

`kadoka_meta_selector_test`（CTest 登録）で次を確かめます。

- 同じ文脈と同じ予算の状態で、何度呼んでも同じ方式と理由が返ること。
- ルールが先頭から最初に一致したものを選ぶこと。確信度が無い文脈は確信度の範囲に一致しないこと。ゲームと局面の区分の条件が他のゲームに一致しないこと。
- 時間上限に達すると、一致するルールがあっても代わりを選ぶこと。時間上限の手前では一致したルールを選ぶこと。時計が戻っても予算切れにならないこと。
- 計算量の上限に達すると代わりを選ぶこと。大きい値を加えても桁あふれせず、切れの状態が続くこと。
- 取消しの合図で代わりを選ぶこと。時間切れと取消しが同時のときは取消しを報告すること。
- 空のゲーム名、NaN・範囲外の確信度、負の時間上限、計算量の上限 0、空の時計、空の代わり名、空の方式名、範囲の逆転が拒否されること。

## 未実装（依存: 各項目に書いた依存先）

- ゲーム側の Strategy 実体と adapter（依存: 将棋・チェス・オセロ・麻雀・テトリスの各 Strategy 実体。方式名から実体への対応表を各ゲーム側で持つ）。
- 対局の経験・結果からのルールの調整（依存: 対局結果と再評価結果を記録する仕組み。リーグの Rating Store と再評価の記録）。
- 将棋の推論停止（con/full 相当）との統合（依存: `InferenceStopPolicy` を `BudgetMeter` の上に載せる作業。`ai_package` 側の変更を伴います）。
- specialist の学習による選択（依存: specialist の学習と評価。ルールは手で書いたものだけです）。
- 残り計算量を探索の途中で `charge` する配線（依存: 各ゲームの探索器の計測点）。

## 仕様不足（#213）

Issue #213 の本文は目的と完了条件だけを書いています。次の項目は本文に定義がないため、本部品では決めていません。推測で決めず、後続の作業で仕様を定めます。

- con/full 相当の停止ポリシー: Issue が指す「con/full inference相当」の意味（どの条件で探索を止め、どの方式へ移るか）が未定義です。既存の `InferenceStopPolicy` との対応も定まっていません（対応先: [AI_PACKAGE_INFERENCE_STOP_POLICY](../specifications/AI_PACKAGE_INFERENCE_STOP_POLICY.md)）。
- 計算量の単位（`unit_limit` の1単位）: ゲームごとに何を1単位とするかが未定義です（依存: 各ゲームの探索器の計測点）。
- 時間上限の粒度: Tetris のリアルタイム budget で必要な粒度（ms 固定で足りるか）が未定義です。
- 方式名の対応表: 将棋・チェス・オセロ・麻雀・テトリスの Strategy の一覧と、方式名から実体への対応が未定義です（依存: 各ゲームの Strategy 実体）。
- ルールの既定値: 確信度のしきい値や、既定の fallback 先の方式名は定めていません。呼び出し側が毎回指定します。
- specialist selection と weighted ensemble の選択規則: 本部品のルールは手で書いたものだけです。学習や評価による自動の選択規則は定めていません。

## 決定性

- 判断は、文脈・ルール・予算の状態（時計の値を含む）だけで決まります。乱数は使いません。
- 時計は `MillisecondClock` として注入します。テストでは決定的な時計に差し替えます。
