# どこか物憂げな少女 v0 設計

- 目的: 既知のルールの下で、局面・戦略・相手意図についての仮説を立て、予測・反証・改訂を繰り返して着手を決める仕組みの v0 の範囲と状態を定める。
- 状態: v0 の一部実装（Issue #418）。仮説のスキーマ、証拠台帳、反証計画、信念の相関減衰、決定合成、矛盾地図、同一性指標、一局内のジャーナル、ablation の FalsificationGain 集計は実装済み。探索アダプタ、仮説の候補生成、リーグ登録、GUI、永続保存は未実装。
- 最終確認日: 2026-12-25
- 関連文書: Issue #418（完了条件）、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)

## 要約

どこか物憂げな少女は、仮説を「信じる」前に「壊しに行く」AIです。仮説は種類付きの構造（Hypothesis）で表し、必ず1つ以上の予測を持ちます。最有力の仮説ほど反証の予算を多く受け、反証された仮説は棄却ではなく条件を狭めた後継へ改訂します。最終手は最有力仮説の手だけでなく、支持・頑健性・反証済み前提・未解決リスクを合算した DecisionScore で決めます。

## 範囲

- 対象: `tools/melancholy_hypothesis`（ライブラリ `kadoka_shogi_melancholy_hypothesis`、試験 `kadoka_melancholy_hypothesis_test`）、`tests/melancholy_hypothesis_test.cpp`。
- 盤面・探索・Engine には依存しません（純粋ロジック）。
- 既存の Core（#217）や Registry への接続は後続単位です。

## 構成

| ファイル | 責務 |
| --- | --- |
| `hypothesis.hpp` | 仮説のスキーマ（種類・状態・予測・系譜）、容量と重複排除、改訂 |
| `evidence.hpp` | 証拠台帳、信念の更新、同一経路の証拠の相関減衰 |
| `falsification.hpp` | 反証予算の配分、反証価値、仮説の負債 |
| `contradiction.hpp` | 仮説間の矛盾地図と競合仮説の多様性検査 |
| `decision.hpp` | DecisionScore と期限内の決定合成 |
| `journal.hpp` | 一局内のジャーナル（棄却の理由と反例を残す） |
| `metrics.hpp` | 同一性指標（予測精度・反証率・改訂カバー率）と FalsificationGain |

## v0 完了条件の状態（Issue #418）

| # | 項目 | 状態 | 根拠・残件 |
| --- | --- | --- | --- |
| 1 | typed Hypothesis schema | 済 | `hypothesis.hpp` |
| 2 | Hypothesis Generator | 部分 | 容量 K と重複排除は済（`HypothesisSet`）。候補源（静的特徴・探索 PV など）からの生成は未実装。候補の特徴量の定義が #418 に無いため仕様不足（#418） |
| 3 | Prediction requirement | 済 | 予測が0件の仮説は `ValidationError::NoPrediction` で拒否 |
| 4 | Evidence Ledger | 済 | `evidence.hpp` |
| 5 | Falsification Planner | 済 | `falsification.hpp` |
| 6 | search experiment adapter | 未着手 | Core（#217）は main にあるが、探索結果を SearchExperiment に写す契約が #418 に無く、Engine/Registry 契約への接続は未実装（仕様不足（#418）） |
| 7 | competing hypothesis set | 済 | `contradiction.hpp` の多様性検査 |
| 8 | confidence update・相関減衰 | 済 | `evidence.hpp` |
| 9 | revision lineage | 済 | `HypothesisSet::revise`（親子の系譜） |
| 10 | deadline decision synthesis | 済 | `decision.hpp`（未検査の仮説が残っても期限内に堅実な手を選ぶ） |
| 11 | Hypothesis Journal | 部分 | 一局内のジャーナルは済。研究 preset での永続保存形式は未実装（仕様不足（#418）） |
| 12 | ablation benchmark | 部分 | FalsificationGain（Full − SupportOnly）の集計は済（`falsification_gain`）。7構成の対局実行は #13 の登録に依存し未実装 |
| 13 | League registration | 未着手 | 競技個体 Registry v1 への登録は未実装（依存） |
| 14 | GUI | 未着手 | #323 の仕様に依存（未実装） |

## 同一性指標

- `prediction_accuracy`: 検査済み予測のうち支持された割合。検査済みが0件なら未定義。
- `falsification_rate`: 検査済み予測を持つ仮説のうち反証された割合。対象が0件なら未定義。
- `revision_coverage_rate`: 反証または改訂で終了した仮説のうち後継が作られた割合。対象が0件なら未定義。
- `falsification_gain`: ablation の Full と SupportOnly の得点差。どちらかが欠ける、未測定、または重複する場合は未定義。

分母が0の指標は0や1に丸めません。閾値は実測後に定義します（#418）。

## 未解決事項

- 仮説の候補源（静的特徴の定義と閾値）は #418 に具体的な仕様が無いため、仕様不足（#418）です。推測の値は入れていません。
- 探索アダプタの入出力（SearchExperiment の結果と証拠への写像）は #418 の仕様不足です。
- 永続保存の形式（研究 preset の保存先と形式）は仕様不足（#418）です。
- ablation の得点の単位と採用判定の閾値は、実対局の結果が得られた後に定義します（#418）。
