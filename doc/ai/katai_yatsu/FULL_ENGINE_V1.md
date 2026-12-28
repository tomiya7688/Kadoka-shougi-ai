# かたいやつ Full Engine v1

- 目的: 公式AI「かたいやつ」の着手決定を、合法手生成・悪手評価・Score Fusion・安全手選択・least-bad fallback の1つのパイプラインとして定めます。
- 状態: 一部実装（テスト付き、CMake に登録済み）。USI・AI Package・league 登録・応手探索の接続は未実装です（後述）。
- 最終確認日: 2026-12-28
- 親ページ: [Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連Issue: #200（本体）、#15（risk を出す評価器）、#201（採用条件の Profile）、#379（勝ち段・崩壊検出）

> **この文書は日本語正本（canonical document）です。**

## 要約

Full Engine は、局面の合法手を生成し、1手ずつ悪手評価器に渡して危険度を求め、閾値未満の安全手の中から最も危険度の低い手を返します。全手が危険なら least-bad の手を返し、投了はしません。評価数の上限と中断判定で時間と計算量を制限します。判断材料が無い時は入力順の先頭の合法手を返します。

## 処理順

```text
Position
  → 合法手生成（0件なら手を返さない）
  → 1件なら唯一応手として返す（評価しない）
  → 予算の範囲で合法手を1手ずつ評価（BadMoveEvaluator, 1手1回）
  → 評価を検証（validate_evaluation）
  → Score Fusion（badness・risk・collapse の重みつき平均 = 統合危険度）
  → 有効手の選択（confidence >= min_confidence のみ）
      → 統合危険度 < unsafe_threshold の中で最小 → kSafe
      → 無ければ最小（least-bad）→ kLeastBad
      → 有効手が無ければ入力順の先頭 → kFallbackFirstLegal
  → 手
```

同点は合法手の生成順で先の手を選びます。乱数は使わないため、同じ局面・同じ設定・同じ評価器なら同じ手を返します。

## 契約

| 項目 | 内容 |
| --- | --- |
| 入力 | 手番側の `Position`（変更しない）、`SearchBudget`（評価数の上限と中断判定） |
| 出力 | `FullEngineDecision`: 手（無ければ空）、`status`、合法手数、評価数、選んだ手の統合危険度、予算切れの有無 |
| 評価の単位 | 合法手1手ずつ `evaluate(position, {手})` を呼ぶ。評価器の返す件数・順序・値域は `validate_evaluation` で検査する |
| 時間・ノード上限 | `max_evaluations` は評価する合法手の上限（呼び出し側が指定し、既定値は持たない）。上限0は評価せず先頭の合法手を返す。`should_stop` は評価の前に毎回呼び、真なら打ち切る |
| 予算切れ | 打ち切った範囲の中で安全手・least-bad を選ぶ。打ち切りを `budget_exhausted` に記録する |
| 唯一応手 | 合法手が1件なら評価せずに返す（`kOnlyMove`） |
| 合法手が無い | 手を返さない（`kNoLegalMove`）。詰みの判定と投了は呼び出し側の責務 |

## 設定と既定値

| 項目 | 既定値 | 根拠 |
| --- | --- | --- |
| `unsafe_threshold` | 0.5 | bad_move の既定を流用。実測未了（#200） |
| `min_confidence` | 0.0 | bad_move の既定を流用。実測未了（#200） |
| `badness_weight` | 1.0 | 等重みの仮置き。実測未了（#200）。0 は不可 |
| `risk_weight` | 1.0 | 仮置き。実測未了（#200） |
| `collapse_weight` | 1.0 | 仮置き。実測未了（#200） |

上の既定値は、#200 の採用条件（同一条件の未学習評価で固有目的が改善すること）を測って決めるまでの仮の値です。Profile の定義は #201 に依存します。

## 実装と試験

- 実装: `tools/full_engine/include/kadoka/full_engine/full_engine.hpp`、`tools/full_engine/src/full_engine.cpp`
- 試験: `tests/full_engine_test.cpp`（CTest 名 `kadoka_full_engine_test`）
- 試験の内容: 設定の検査、安全手選択と同点、全手危険での least-bad、信頼度の下限、risk の統合と重み0、評価数の上限・中断・上限0の fallback、唯一応手、合法手が無い局面、参照評価器での決定性

## 未実装と依存先

| 項目 | 状態 | 依存先 |
| --- | --- | --- |
| risk / collapse を出す評価器（応手ごとの評価からの算出） | 未接続。RiskSearchStrategy（最悪・CVaR）は部品のみ | #15 |
| 勝ち段（証明勝ち・推定攻撃の区別、強制勝ち、崩壊の検出） | 未実装 | #379 が本 Issue を待つ |
| USI 統合・AI Package・league participant・Model Hub metadata | 未実装 | #200 の後続（#498 の設計レビュー） |
| 時間管理（秒単位）・キャンセル | 評価数の上限と中断判定のみ | #200 の後続 |
| 閾値・重みの実測と採用条件 | 未実測 | #201 |
| deterministic smoke fixture（USI 経由の1局） | 未作成（単体の決定性試験のみ） | USI 統合 |
