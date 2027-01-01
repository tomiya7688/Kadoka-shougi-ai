# AI パッケージ Hybrid 評価と探索観測

- 目的: 手書き評価と学習評価を既存の ScoreFusion で1つの評価値にする境界と、探索の反復結果を既存の ConfidenceScorer へ渡す adapter、診断値の型を定めます。
- 状態: 一部実装（統合境界、ConfidenceScorer adapter、診断の型を実装。学習評価の供給、探索エンジンへの接続、MatchClock との整合は未実装です）
- 最終確認日: 2026-12-24

## 要約

Hybrid 評価は、手書き評価と学習評価を同じ尺度に揃え、既存の `ScoreFusion`（参照実装 `WeightedFusion`）へ渡す純粋な境界です。学習評価が欠損した時は手書き評価だけで統合し、両方欠損の時は統合できないことを返します。

探索観測の adapter は、反復深化の1反復分の観測（深さ、ノード数、経過時間、候補差、不一致量、entropy）を、既存 `ConfidenceScorer` の入力へ写します。確信度と収束は別の概念のため、本文書の確信度は収束判定（[適応探索方針](AI_PACKAGE_ADAPTIVE_SEARCH_POLICY.md)）とは独立に計算します。

## 実装の配置

| ファイル | 役割 |
| --- | --- |
| `ai_package/include/kadoka/ai_package/hybrid_evaluation.hpp` | 統合の型、Hybrid 評価器、探索観測、adapter、診断の型 |
| `ai_package/src/hybrid_evaluation.cpp` | 実装 |
| `tests/ai_package_hybrid_evaluation_test.cpp` | 検査群（統合、欠損時のfallback、重み0、不正値、adapter の写像、不一致と信頼度の向き） |

CMake の target は `ai_package_hybrid_evaluation_test` で、CTest に登録しています。`kadoka_shogi_ai_package` は `kadoka_shogi_score_fusion` と `kadoka_shogi_confidence_scorer` に依存します。

## Hybrid 評価器

`HybridEvaluator` は `ScoreFusion` を参照で受け取り、次の手順で評価を統合します。

1. 手書き評価と学習評価を、同じ尺度 `cp_scale` で割って `FusionInput` にします。欠損は値なしにします。
2. 学習評価の信頼度は `learned_confidence` を使い、手書き評価の信頼度は 1 とします。
3. 統合値に `cp_scale` を掛けて、センチポーンへ戻します。
4. 出どころ（`HybridEvaluationSource`）を決めます。両方あれば `fused`、手書きだけなら `handcrafted_only`、学習だけなら `learned_only`、統合できなければ `none` です。
5. 両方ある時だけ、不一致量 `|手書き - 学習|` を求めます。

| 項目 | 制約 |
| --- | --- |
| `cp_scale` | 正の有限値 |
| `handcrafted_weight` / `learned_weight` | 0以上の有限値 |
| `learned_confidence` | 0以上1以下（`ScoreFusion` が検査） |

- 既定値は持ちません。尺度と重みは実測後に呼び出し側が与えます。
- 有効重み（重み×信頼度）の合計が0なら統合できず、出どころは `none` になります。
- 学習評価の信頼度を0にすると、学習評価の影響は消え、手書き評価と同じ値になります。

## 探索観測の adapter

`SearchIterationObservation` は、反復1回分の観測を保持します。`to_confidence_inputs` は、これを `ConfidenceInputs` へ次のように写します。

| 観測 | 写す先 | 補足 |
| --- | --- | --- |
| `depth` / `nodes` / `time_ms` | `search_depth` / `search_nodes` / `search_time_ms` | そのまま写します |
| `candidate_gap_cp` | `candidate_gap_cp` | そのまま写します |
| `policy_entropy` | `policy_entropy` | 0から1の値を渡します |
| `disagreement_cp` | `engine_disagreement` | `min(1, \|差\| / disagreement_scale_cp)` で0から1にします |

- `disagreement_scale_cp` は既定値を持ちません。実測後に与えます。
- 不一致量は `ConfidenceScorer` 側で `1 - engine_disagreement` として使われるため、不一致が大きい局面ほど信頼度が下がります。
- 出典 rating は含めません。

## 診断の型

`AdaptiveSearchDiagnostics` は、停止モード、停止理由、完了深さ、ノード数、経過時間、最後の信頼度、収束の連続回数、手書き・学習・統合後の評価値、不一致量を保持します。既定は `inf` と `None` です。値を集める処理（探索エンジンの計測）は未実装です。

## 未実装（依存）

- 学習評価の供給（学習済みモデルの評価器）: 学習パイプラインと checkpoint の接続が必要です。本文書の境界は、学習評価が無い場合も動きます。
- 探索エンジンへの接続（反復結果から観測を作る処理、`SearchLimits` と `MatchClock` の整合、診断値の記録）: 探索エンジンの変更が必要です。
- 学習評価が手書き評価のコピーへ退化していないかの指標化: 学習パイプラインの接続後に扱います。
