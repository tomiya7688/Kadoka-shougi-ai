# かたいやつ用 Score Fusion（危険度の統合と重大危険の除外）v1

- 目的: 「かたいやつ」の候補手ごとの badness / risk / collapse / confidence を、1つの危険度の順位へ統合する交換可能な `CandidateFusion` と、その参照実装（加重方式と重大危険優先方式）の仕様を定めます。
- 状態: 純粋部分を実装済み（テスト付き、CMake に登録済み）。局面評価・対局評価・学習に依存する部分は未実装です（後述）。
- 最終確認日: 2026-12-23
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連: [評価の統合（Score Fusion）の共通I/Fと加重平均（v1）](../../training/SCORE_FUSION_V1.md)（ML評価と手書き評価を統合する汎用の部品。本書の方式とは入力の形が異なるため、再利用せず併存させます）

> **この文書は日本語正本（canonical document）です。**

## 要約

かたいやつは、危険な手を除外するAIです。そのため、統合の第一の目的は「負けを避けること」です。本書の `CandidateFusion::rank` は、候補手の列を安全な順に並べた添字の列を返します。

参照実装は2つです。`WeightedCandidateFusion` は観測されている head の重み付き平均で危険度を求めます。`CatastropheFirstFusion` は、重大危険（risk か collapse が閾値以上）の候補を先に除外し、残りを badness の小さい順に並べます。どちらも、欠損した head を「安全」として扱いません。信頼度が低い候補は、悪い側へ寄せて扱います。

## 範囲

- 対象: 入力の形（`CandidateDanger`）、統合のI/F（`CandidateFusion`）、加重方式（`WeightedCandidateFusion`）、重大危険優先方式（`CatastropheFirstFusion`）、欠損の扱い、信頼度の扱い、同点の扱い。
- 未実装（依存: 下記）:
  - 閾値の実測による決定（依存: 対局評価による同一条件の未学習評価）。
  - risk と collapse を実際に出す学習済み head（依存: 学習Evaluator と悪手ラベル）。現状の `RuleBasedBadMoveEvaluator` は risk と collapse を未計算のまま返すため、この統合では欠損として扱われます。
  - 公式モデルの Auto Tuning（依存: 学習基盤と公式モデルの設定）。
  - 専門指標による昇格ゲート（依存: 対局評価と専門指標の定義。後続Issue）。
  - 探索や安全手選択への接続（依存: Core の探索部）。
- 対象外: 攻撃の優先化。非学習型の評価に学習を強制すること。

## 入力

`CandidateDanger` は候補手1つ分の危険評価です。値域はすべて `[0, 1]` で、高いほど危険です。

| フィールド        | 型                  | 意味                            |
| ------------ | ------------------ | ----------------------------- |
| `badness`    | `double`（必須）       | 手そのものの局所的な悪さ。1 が重大悪手。         |
| `risk`       | `optional<double>` | 相手の応手で咎められる危険。未計算は `nullopt`。 |
| `collapse`   | `optional<double>` | 数手先の大崩壊の深刻度。未計算は `nullopt`。   |
| `confidence` | `double`           | 評価全体の信頼度。低いほど悪い側へ寄せて扱います。     |

`BadMoveScore` と値域・意味を揃えています。ただし依存を持たせないため、型は独立に定義しています。

## インターフェース

| 名前                        | 役割                                                                                    |
| ------------------------- | ------------------------------------------------------------------------------------- |
| `CandidateFusion`         | `rank(候補の列)` で、安全な候補から順に並べた入力の添字の列を返す抽象クラスです。`name()` は方式名です。                         |
| `WeightedCandidateFusion` | 参照実装（加重方式）です。`name()` は `candidate_weighted` を返します。重みは `HeadWeights` です。              |
| `CatastropheFirstFusion`  | 参照実装（重大危険優先方式）です。`name()` は `catastrophe_first` を返します。閾値は `CatastropheGateConfig` です。 |

## 加重方式（WeightedCandidateFusion）

1. 観測されている head ごとに、信頼度で悪い側へ寄せます。`adjusted = confidence × value + (1 − confidence) × 1.0` とします。
2. 欠損した head は外します。残りの観測 head の重みで再正規化します。badness は必ず観測されるため、常に統合に入ります。
3. 統合値 `Σ(重み × adjusted) / Σ(重み)` を求めます。小さいほど安全です。
4. 観測 head の重みの合計が 0 の候補は統合できません。その候補は末尾に入力順で並べます。

既定の重みは badness・risk・collapse のいずれも `1.0` です（#199。既存の `FusionInput` の既定重みに合わせた値で、Auto Tuning の対象です）。

## 重大危険優先方式（CatastropheFirstFusion）

候補は次の階層に分けて並べます。階層の番号が小さいほど先に来ます。

| 階層  | 条件                                                     | 並び順                             |
| --- | ------------------------------------------------------ | ------------------------------- |
| 0   | risk と collapse の両方が観測され、どちらも閾値未満で、confidence が最小信頼度以上 | 補正 badness の小さい順                |
| 1   | 重大危険ではないが、risk か collapse が欠損している（安全扱いしない）             | 補正 badness の小さい順                |
| 2   | 重大危険ではないが、confidence が最小信頼度未満                          | 補正 badness の小さい順                |
| 3   | 観測された risk か collapse が閾値以上（重大危険）                      | 重大度（risk と collapse の大きい方）の小さい順 |

補正 badness は `confidence × badness + (1 − confidence) × 1.0` です。同じ階層の中で値が同じ候補は、入力の添字が小さい方を先にします。

## 欠損の扱い（missing optional head）

- 欠損（`nullopt`）は、0 でも安全でもありません。
- 加重方式では、欠損した head を外して観測 head の重みで再正規化します。
- 重大危険優先方式では、gate に使う risk と collapse が欠損した候補を階層1へ回します。階層0（安全）には入りません。
- badness は必須です。欠けた場合は入力の検証で拒否します。

## 信頼度の扱い（confidence-aware）

- 信頼度 `1.0` は値をそのまま使います。信頼度 `0.0` は値を最悪の `1.0` とみなします。低い信頼度で「安全」と誤認しないためです。
- 重大危険優先方式では、最小信頼度 `min_confidence`（#199。既定 `0.0`。既存の `SafetySelectionConfig` の既定に合わせた値）未満の候補を階層2へ回します。既定の `0.0` では降格は起きません。

## 閾値（#199 で採用した値）

| 名前               | 既定値   | 根拠                                                                        |
| ---------------- | ----- | ------------------------------------------------------------------------- |
| `risk_gate`      | `0.5` | #199。既存の `SafetySelectionConfig::unsafe_threshold`（0.5）と同じ桁に合わせた。実測後に決める。 |
| `collapse_gate`  | `0.5` | #199。同上。                                                                  |
| `min_confidence` | `0.0` | #199。既存の `SafetySelectionConfig::min_confidence`（0.0）と同じ既定値。              |
| 各 head の重み       | `1.0` | #199。既存の `FusionInput` の既定重みに合わせた。Auto Tuning の対象です。                      |

これらの値は、同一条件の未学習評価で実測して決めます。勝率だけで変更しません。

## 同点の扱い（deterministic tie handling）

- 同じ入力なら、何度呼んでも同じ順位を返します。乱数や状態は使いません。
- 階層と主キーが同じ候補は、入力の添字が小さい方を先にします。
- 順位は全候補を1回ずつ含みます。

## 検証の方法

- 入力: 値域外・NaN・無限大の評価値、範囲外の信頼度、負の重み、範囲外の閾値は `invalid_argument` で拒否します。
- 検査: `kadoka_candidate_fusion_test`（CTest 登録）で、次を確かめます。
  - 加重平均、欠損の再正規化、欠損を0扱いしないこと。
  - 信頼度が悪い側へ寄ること。
  - 重み合計が0の候補が末尾へ回ること。
  - 重大危険が安全な候補より後ろへ回り、重大度の小さい順に並ぶこと。
  - gate の head が欠損した候補が安全な候補より後ろへ回ること。
  - 低信頼度の候補が閾値で後ろへ回ること。
  - 順位が順列で、同点が入力順になること。
  - 不正な入力と設定が拒否されること。

## 仕様不足（#199）

#199 の本文には、次の未実装部分の依存先 Issue 番号が書かれていません。そのため本書では実装せず、依存先の番号は未特定のままにしています。番号が決まったら、この節に追記します。

- 閾値（`risk_gate`・`collapse_gate`・`min_confidence`・各 head の重み）の実測による決定。依存先: 同一条件の未学習評価（Issue 番号未特定）。
- risk と collapse を実際に出す学習済み head。依存先: 学習Evaluator と悪手ラベル（Issue 番号未特定）。
- 公式モデルの Auto Tuning。依存先: 学習基盤と公式モデルの設定（Issue 番号未特定）。
- 専門指標による昇格ゲート。#199 の本文では「後続Issue」とあり、Issue 番号は未特定。
- 探索や安全手選択への接続。依存先: Core の探索部（Issue 番号未特定）。

## 実装の場所

- 実装: `tools/score_fusion/include/kadoka/score_fusion/candidate_fusion.hpp`、`tools/score_fusion/src/candidate_fusion.cpp`。
- テスト: `tests/candidate_fusion_test.cpp`。
- CMake: ライブラリ `kadoka_shogi_score_fusion` に追加し、テスト `kadoka_candidate_fusion_test` を登録しています。
