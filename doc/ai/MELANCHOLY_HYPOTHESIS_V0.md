# どこか物憂げな少女 v0

- 目的: Issue #418（どこか物憂げな少女: 戦略仮説を立て自ら反証し続けるHypothesis–Falsification公式AI）の v0 の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v0 の純粋ロジック実装（盤面・探索・Engine との接続は未実装。理由は「未実装の部分」に書きます）
- 最終確認日: 2026-12-26

## 要約

どこか物憂げな少女は、既知のルールの下で局面の説明となる仮説（#418）を複数立て、各仮説の予測と反証条件を先に決め、反証を優先して検査し、生き残った仮説だけを少しずつ信じて手を選ぶ参照AIです。v0 の中核は、盤面に依存しない純粋ロジックとして `tools/melancholy_hypothesis` に置きます。仮説の必須項目、生存数の上限、反証済みの記録、改訂の系譜、反証予算の配分、証拠の相関の減衰、決定の合成、指標の算出を含みます。盤面を使う検査（探索の実験化・反事実の探索）は、Core（#217）の接続後に行います。

## 目的と非目標

- 目的: 自分の仮説を壊しに行く過程を、記録として残しながら手を決めること（#418）。
- 目的: 反証で得た否定的な証拠を、仮説の系譜と指標として残すこと（#418）。
- 非目標: 仮説をたくさん作ること。生成数は上限 K で抑えます（#418）。
- 非目標: 反証なしの仮説を真とすること。「確定」の状態は使わず、十分に支持されても Supported に留めます（#418）。
- 非目標: 仮説（#418）の過程を省いて探索だけで手を選ぶこと（Search Disguise の防止）。

## 完了条件の達成状況

Issue #418 の完了条件（4項目）と、v0 の 14 項目の対応です。

| 完了条件 | 状況 | 根拠（実装・試験） |
|---|---|---|
| 仮説（#418）の生成と予測の記録 | 部分達成 | `Hypothesis` と `validate`（予測・反証条件が必須）、`HypothesisSet::add`（重複・容量の検査）。生成器は未実装（依存: #217） |
| 反証（Falsification first）と Negative evidence の扱い | 達成（純粋ロジック） | `mark_falsified`、反証済みの再提案の拒否（`RefusedFalsified`）、`allocate_falsification_budget`。試験: `test_falsification_budget` ほか |
| Revision と Decision | 達成（純粋ロジック） | `HypothesisSet::revise`（H から H' の系譜）、`synthesize_decision`（`decision_score` による DecisionScore の合成、同点は添字の小さい方）。試験: `test_revision_lineage`、`test_decision_synthesis` |
| Metrics による評価 | 部分達成 | `measure_set`（件数・予測正解率・反証率・負債）。他の指標は未実装（後述） |

## 実装済みの構成

- `hypothesis.hpp` / `hypothesis.cpp`: 仮説（#418）のスキーマ（種類・状態・予測・反証条件・系譜）、`HypothesisSet`（容量・重複・反証済みの拒否・改訂）、反証予算の配分、仮説負債（HypothesisDebt）。
- `evidence.hpp` / `evidence.cpp`: 証拠の独立性グループごとの減衰（EvidenceCorrelationPenalty）と信念の更新。同じ根拠の証拠を数だけ掛けません。
- `decision.hpp` / `decision.cpp`: 候補手の DecisionScore の合成。
- `metrics.hpp` / `metrics.cpp`: `SetMetrics` と `measure_set`。
- 試験: `tests/melancholy_hypothesis_test.cpp`（CTest の `kadoka_melancholy_hypothesis_test`）。

## 指標

`measure_set` が求める値は次のとおりです（件数だけから求める素朴な比率で、厳密な事後確率ではありません）。

- `prediction_accuracy`（HypothesisPredictionAccuracy）: (検査済みの予測 - 外れた予測) / 検査済みの予測。検査済みが0件なら空。
- `falsification_rate`（FalsificationRate）: 反証済みの仮説（#418）数 / 全仮説数。仮説が0件なら空。反証の質（決定的だったか）は含みません。
- `debt`（HypothesisDebt）: 生存仮説（#418）のうち未検査の予測を持つ数。
- 件数: 全仮説（#418）、生存、反証済み、改訂済み、検査済みの予測、外れた予測。

## 既定値

- 生存仮説の容量 K の既定は 16 です。Issue の v0 例は 8 から 32 で、上限は 32 です。仮の値（#418）。実測後に調整します。
- 最有力仮説の反証重み `leader_weight` の既定は 2.0 です。仮の値（#418）。Issue の自動 tuning 対象です。
- 証拠の減衰と決定の重みも仮の値（#418）として、各ヘッダの既定値に従います。

## 未実装の部分

以下は v0 の範囲外とし、依存先を明記します。盤面を使わない部分は実装済みです。

- 仮説（#418）の生成器（特徴量・探索 PV・評価の不一致からの候補生成、類似仮説の cluster）: 未実装（依存: #217）。
- 探索を実験として行うアダプタ（SearchExperiment、反事実の masked 盤面による ablation）: 未実装（依存: #217）。
- 関連度による仮説（#418）の失効（expire）: 未実装（依存: #217。局面情報が必要）。
- 永続的な仮説（#418）の日誌（Hypothesis Journal）と、別局面への転用の条件: 未実装（依存: 保存の仕様が未決。Issue 本文の研究用 preset の扱い）。
- RevisionSuccessRate、HypothesisCalibration、CounterexampleDiscoveryRate、AlternativeSurvival、HypothesisAmnesiaRate、ConfirmationBiasIndex、DecisionGainFromTesting: 未実装（依存: #217 による対局・探索の結果。対局の評価は ablation の条件に従う）。
- ablation ベンチマーク（no hypotheses、support-only、no revision、no journal、Full の比較）: 未実装（依存: #217 と対局の固定条件）。
- League への登録（Registry の登録と family の決定）: 未実装（依存: 参加者登録の Registry。`PARTICIPANT_REGISTRY_V1.md` を参照）。
- GUI（Melancholy Hypothesis Dashboard）: 未実装（依存: #323）。
- 対局中の決定への接続（Core の合法手・終局判定を使う adapter）: 未実装（依存: #217）。
- 学習による仮説（#418）生成（optional）: 未実装（依存: 学習の仕様。v0 では行いません）。

## 試験

- 仮説（#418）の必須項目、重複、反証済みの拒否、容量の上限、改訂の系譜、反証予算の合計、負債、証拠の相関、決定の合成、指標を試験します。
- 試験の実行は CTest の `kadoka_melancholy_hypothesis_test` です。
