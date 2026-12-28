# かたいやつ用 Badness / Risk / Collapse 評価I/F（v1）

- 目的: 公式AI「かたいやつ」の核として、合法手ごとの badness / risk / collapse / confidence を返す交換可能な評価I/F `BadMoveEvaluator` と、安全手選択 helper を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。学習Evaluator・Score Fusion・Full Engine は後続Issueです。
- 最終確認日: 2026-12-28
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
1. `badness < unsafe_threshold` の有効な手があれば、その中で badness が最小の手を選びます。
1. 無ければ有効な手の中で badness 最小（least-bad）の手を選びます。全手が危険でも投了せず、最もマシな手を返します。
1. 同点は入力順で先の手を選びます。
1. 有効な候補が無ければ `nullopt` を返します。

## 参照評価器（RuleBasedBadMoveEvaluator）

学習不要で決定的な参照実装です。目的は棋力ではなく、I/F を実戦経路へ接続できることを示し、テストの fixture として使い、後から学習Evaluatorへ交換できることです。

次の3つの特徴を合法手ごとに観測します。`observe` は合成前の値を返します。

| 特徴                 | 内容                              | 正規化                            |
| ------------------ | ------------------------------- | ------------------------------ |
| `material_loss`    | 着手後、相手の次の合法な取りで失う自駒の最大価値        | `full_loss_value`（既定 10）で割る    |
| `hanging_increase` | 相手から取られ得る自駒の価値総量の増加分            | `full_loss_value` で割る          |
| `king_exposure`    | 自玉の3x3の範囲で、守備駒の減少数と相手が利く升の増加数の和 | `full_exposure_count`（既定 8）で割る |

- badness は正規化した3値の最大を `[0, 1]` に丸めた値です。
- 駒の目安価値は歩 1、香・桂 3、銀・金・成駒 5、角 8、飛・馬 10、龍 12、玉 0 です。
- 正規化の上限値と駒の価値は仮の値で、[Issue #198](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/198) の学習評価で置き換えます。
- confidence は 1、risk と collapse は `nullopt` です。
- 犠牲の正当性は断定しません。

### 仕様の選択と理由

- **合成は最大値**: 3特徴は重なります（動かした駒を取られる手は、駒損と取られ得る量の両方に出ます）。重み付き和は二重に数え、根拠のない重みも必要になるため退けました。駒損だけを badness にして他を参考値にする案は、本文の「最低限入れる候補」が判定に効かないため退けました。
- **利きは擬似合法手で数える**: 着手前の局面は手番を差し替えて調べます。王手中は玉を取る手が現れて合法手生成が扱えないため、盤上の駒の擬似合法手を使います。ピンされた駒の利きも数え、相手自身の駒がある升は数えません。
- **改善は相殺しない**: 守備駒が減っても利きが減れば帳消し、とはしません。危険を見落とさない側を選びます。
- **取った駒と取り返しを差し引かない**: `material_loss` は、着手で取った駒の価値や、取られた後の取り返しを引きません。互角の交換や犠牲の攻めも駒損として数えます。駒の交換値を読み切る案は、参照実装が静的評価へ育つため退けました。交換の良し悪しは、学習評価（[Issue #198](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/198)）と探索の risk で扱います。
- **強制勝ちの例外と勝ち筋の優先は helper に入れない**: 本文の実装着手仕様 v2 にありますが、この評価I/Fは勝ちの情報を持ちません。[Issue #200](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/200) の選択段で扱います。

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

## 未接続の接続口

| 接続口                                                                  | 接続先                                                                            |
| -------------------------------------------------------------------- | ------------------------------------------------------------------------------ |
| `BadMoveEvaluator` の実戦経路、`select_safe_move` の呼び出し、履歴付き局面と予算・取消・trace | [#200](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/200)（Full Engine） |
| `risk` を埋める RiskSearch の正規化 adapter                                  | [#200](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/200)              |
| 学習評価器と `collapse` の予測                                                | [#198](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/198)              |
| badness / risk / collapse の融合                                        | [#199](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/199)              |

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
- 玉の露出（守備駒が離れる手、利きへ近づく手、先後反転で同じ値）を確かめる。
- 利きが開いて別の駒が取られ得る手と、王手中の局面の観測を確かめる。
- 初期局面で評価件数と順序が入力と一致し、駒損が 0 になる。
- 正規化の上限値に 0 以下や非有限値を指定すると拒否する。
- 犠牲の攻めを駒損として数え、参照評価器で全手が危険でも least-bad を返す。

## 関連

- [悪手ラベル生成器 v1](../../training/BAD_MOVE_LABEL_GENERATOR_V1.md)
- [着手選択器（Move Selector）v1](../../training/MOVE_SELECTOR_V1.md)
- [RiskSearchStrategy v1](../../training/RISK_SEARCH_STRATEGY_V1.md)
