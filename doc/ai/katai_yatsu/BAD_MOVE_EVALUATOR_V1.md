# かたいやつ用 Badness / Risk / Collapse 評価I/F（v1）

- 目的: 公式AI「かたいやつ」の核として、合法手ごとの badness / risk / collapse / confidence を返す交換可能な評価I/F `BadMoveEvaluator` と、安全手選択 helper を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。学習Evaluator・Score Fusion・Full Engine は後続Issueです。
- 最終確認日: 2026-12-25
- 親ページ: [悪手ラベル生成器 v1](../../training/BAD_MOVE_LABEL_GENERATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」は、最善手を当てるAIではなく、**危険な手を除外するAI**です。そのため評価の主値は「高いほど危険」な badness です。値域はすべて `[0, 1]` に固定します。評価器は合法手の列を受け取り、入力と同じ順序で各手に1件ずつ評価を返します。安全手選択は、badness 中心の決定的な helper で行います。risk と collapse は未計算を `nullopt` で表し、v1 の helper は固定重みで加算しません。

## 値の意味

| 項目           | 0 の意味         | 1 の意味            | 未計算           |
| ------------ | ------------- | ---------------- | ------------- |
| `badness`    | 悪手の根拠なし       | 重大悪手             | 不可（必須）        |
| `risk`       | 相手に咎められる危険が低い | 強い応手で大きく崩れる危険が高い | `nullopt` を許す |
| `collapse`   | 崩壊予測なし        | ほぼ破綻             | `nullopt` を許す |
| `confidence` | 評価を信用できない     | 高信頼              | 不可（必須）        |

`confidence` は安全である確率ではなく、そのスコア自体の信頼度です。`badness = 0.9`、`confidence = 0.2` は「危険そうだが判定に自信がない」を意味します。既存の `ConfidenceScorer` とは意味が異なるため、必要になったら後続Issueで adapter を定義します。

## I/F

- `BadMoveScore`: `move`、`badness`、`risk`（任意）、`collapse`（任意）、`confidence`。
- `BadMoveEvaluation`: `moves`（入力の合法手と1対1に対応する `BadMoveScore` の列）。
- `BadMoveEvaluator`: `name()` と `evaluate(position, legal_moves)` を持つ抽象基底。

### 契約

- 入力は合法手のみです。合法手の生成は評価器の担当ではありません。
- 出力は入力の各合法手につきちょうど1件です。入力と同じ順序で並べます。
- 重複・欠落・未知の手を返してはいけません。`validate_evaluation` が件数と順序の一致で検出します。
- 空の候補には空の結果を返します。
- 同じ局面・同じ候補なら同じ結果を返します。v1 の評価器は局面を変更しません。
- 値はすべて有限で `[0, 1]` の範囲です。NaN、無限大、範囲外は `std::invalid_argument` で拒否します。

## 安全手選択

`SafetySelectionConfig` は `unsafe_threshold`（既定 0.5）と `min_confidence`（既定 0.0）を持ちます。`select_safe_move` は次の順で選びます。

1. `confidence >= min_confidence` の評価を有効とします。
2. `badness < unsafe_threshold` の有効な手があれば、その中で badness が最小の手を選びます。
3. 無ければ有効な手の中で badness 最小（least-bad）の手を選びます。全手が危険でも投了せず、最もマシな手を返します。
4. 同点は入力順で先の手を選びます。
5. 有効な候補が無ければ `nullopt` を返します。

## 参照評価器（RuleBasedBadMoveEvaluator）

学習不要で決定的な参照実装です。目的は棋力ではなく、I/F を実戦経路へ接続できることを示し、テストの fixture として使い、後から学習Evaluatorへ交換できることです。

- v1 では「着手後の即時駒損」だけを計算します。着手後の局面で相手の合法手を生成し、相手が取れる自駒の価値の最大を求めます。
- badness は `駒損 / full_loss_value` を `[0, 1]` に丸めた値です。既定の `full_loss_value` は 10（飛車相当）です。
- 駒の目安価値は歩 1、香・桂 3、銀・金・成駒 5、角 8、飛・馬 10、龍 12、玉 0 です。
- confidence は 1、risk と collapse は `nullopt` です。
- 玉周辺の守備変化と「取られ得る駒の総量の増加」は v1 では含みません。盤面からの特徴量（#217 の履歴付き局面・特徴量）に依存するため、#217 の後続で追加します。
- 犠牲の正当性は断定しません。駒損が出る手も、後続の評価で扱えるように別の特徴として出力する設計です。

## Risk Search との接続境界

既存の `RiskSearchStrategy`（worst-case / CVaR）は「高いほど良い応手評価」を集約します。`BadMoveEvaluator` は「高いほど危険」なので、両者を同じ score として直接扱いません。後続の adapter で明示的に変換します。

```text
応手ごとの効用（高いほど良い）
    ↓ WorstCase / CVaR で集約
危険調整後の効用
    ↓ 符号反転と正規化（adapter で明示的に行う）
risk ∈ [0, 1]
    ↓
BadMoveScore.risk
```

符号反転と正規化を暗黙に行いません。

換算は純粋関数 `risk_from_utility(utility, lowest, highest)` が担い、`(highest - utility) / (highest - lowest)` を返します。換算範囲の両端は呼び出し側が指定し、この関数は既定値を持ちません（範囲の決め方は探索の効用の分布に依存するため、接続Issueで定めます）。範囲外・非有限・`lowest < highest` を満たさない入力は `std::invalid_argument` で拒否し、黙って丸めません。

## Mistake Collector / Blame Assignment との学習フロー

本Issueでは学習しません。後続の流れは次のとおりです。

```text
BadMoveEvaluator の予測
        ↓
実戦 / league
        ↓
Multi-engine Relabeling
        ↓
collapse 検出
        ↓
Blame Assignment（崩壊直前の手への責任配分）
        ↓
教師 badness / collapse
        ↓
Mistake Collector（false negative / false positive の収集）
        ↓
学習 BadMoveEvaluator
```

特に false negative（安全と判定したのに崩壊した手）は、「かたいやつ」で最重要の hard sample です。

## 非対象

- 学習モデル本体、neural architecture、Dataset Recipe
- Blame Assignment 本体、Mistake Collector 本体、CVaR / Worst-case 本体（既存を利用）
- badness / risk / collapse の固定融合式、Auto Tuning、Champion 昇格
- Full Engine、USI 統合

## テスト

`tests/bad_move_evaluator_test.cpp`（CTest 名 `bad_move_evaluator_test`）で次を検証します。

- 安全候補から最小 badness を選ぶ。全候補が危険なら least-bad を返す。同点は先頭を返す。
- 信頼度が閾値未満の評価を除外する。全候補が低信頼度なら `nullopt`、空候補も `nullopt`。
- badness・confidence・閾値の NaN、無限大、範囲外を拒否する。
- `validate_evaluation` が欠落・重複・順序違い・未知の手・risk の範囲外を検出する。
- 参照評価器が決定的で、入力局面を変えず、risk と collapse を未計算のままにする。
- 参照評価器の駒損（歩 1 を 0.1）と、安全手の選択を確かめる。
- 初期局面で評価件数と順序が入力と一致し、駒損が 0 になる。
- 駒損の上限価値に 0 以下や非有限値を指定すると拒否する。
- risk と collapse の NaN・無限大・負値・1超を `validate_evaluation` が拒否する。
- 先後を入れ替えた（盤を180度回転した）同形の局面で、参照評価器の badness が手ごとに一致する。
- 犠牲攻撃の fixture（白飛車と向かい合う黒飛車）で、筋上に動かす手は駒損 1.0、白飛車を取る手と横移動は 0.0 になり、安全手選択は犠牲の手を選ばない。
- 詰みの局面（白番）では合法手も評価も無く、安全手は `nullopt` になる。
- `risk_from_utility` の境界値（上端は 0、下端は 1、中点は 0.5）と、範囲外・非有限・不正な範囲の拒否。

## 既定値と退けた案

- 仮の値（#15）`full_loss_value = 10`（飛車相当）: 駒損を badness に換算する上限。根拠は既存の駒価値表（歩 1 から飛 10）に合わせた目安です。退けた案は、公式モデルの Auto Tuning で決めることです。Auto Tuning は後続Issueの対象のため、本Issueでは固定の既定値にしました。
- 仮の値（#15）`unsafe_threshold = 0.5`: 安全候補の境界。根拠は badness の中点で、実測後に見直します。退けた案は、risk や collapse を含めた固定式で決めることです。固定式は後続の Score Fusion の対象のため退けました。
- 仮の値（#15）`min_confidence = 0.0`: 既定では全評価を有効とします。退けた案は、既存 `ConfidenceScorer` の値を流用することです。意味が異なるため（`BadMoveScore.confidence` は安全確率ではない）退けました。
- 仮の値（#15）駒の目安価値（歩 1、香・桂 3、銀・金・成駒 5、角 8、飛・馬 10、龍 12）: 将棋の一般的な相対価値に合わせた仮の値です。調整は学習Evaluatorまたは Score Fusion の後続Issueで行います。

## 依存して未実装の項目

- 玉周辺の守備変化（king exposure）と取られ得る駒の総量の増加: #217（盤面からの特徴量）に依存するため、本Issueでは作りません。
- 着手後の駒損と玉周辺変化を別特徴として出す出力: 現行の `BadMoveScore` には特徴量の欄が無いため、#217 の後続で契約を広げます。
- `RiskSearchStrategy` との接続: 効用から risk への換算関数 `risk_from_utility` は実装済みです。換算範囲の決め方（探索の効用のどの範囲を [0, 1] に写すか）と、応手集合を集約して換算へ渡す処理は、探索に依存するため後続です（仮の値はありません）。
- 探索予算と取消（cancel）: v1 の参照評価器は探索を行わず、予算を使わないため作りません。予算・取消は「かたいやつ」Full Engine（後続Issue）で定めます。
- 学習の実行: runner（`tools/heavy_job/run_heavy_slot.sh`）が main に入るまで実行しません。runner 未着のため、本Issueでは学習を行いません（#15）。
- 探索・対局評価・GUI（#323）・統合（#16）: 本Issueの対象外です。

## 関連

- [悪手ラベル生成器 v1](../../training/BAD_MOVE_LABEL_GENERATOR_V1.md)
- [着手選択器（Move Selector）v1](../../training/MOVE_SELECTOR_V1.md)
- [RiskSearchStrategy v1](../../training/RISK_SEARCH_STRATEGY_V1.md)
