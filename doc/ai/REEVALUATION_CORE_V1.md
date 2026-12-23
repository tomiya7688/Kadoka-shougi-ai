# 不確実性・Active Learning・再評価の共通部品 v1

- 目的: 再評価の依頼・結果・一致判定・優先度・ゲーム別の信頼度変換を、ゲームに依らない部品として定めます。
- 状態: v1 仕様。Core 非依存の部分は実装とテスト済み。Core 接続、学習の実行、Dataset 保存への接続は未実装（後述）。
- 最終確認日: 2026-12-23

## 要約

`tools/reevaluation`（CMake: `kadoka_reevaluation`）は、将棋・テトリス・麻雀に共通する再評価の契約と、不確実性の式、優先度の差し替え境界、ゲーム別の信頼度変換を提供します。Core、Runtime、学習器には依存しません。信頼度の集約は既存の [Confidence Scorer v1](CONFIDENCE_SCORER_V1.md)、対象の抽選は [再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md)、将棋の複数エンジン実行は [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md) が担当します。

## 共通契約

`ReevaluationRequest` は1件の元サンプルを、2件以上の評価者へ依頼します。

| フィールド | 内容 |
| ---------- | ---- |
| game | ゲーム識別子（shogi、tetris、mahjong など）。必須 |
| dataset_id / dataset_revision / sample_id | 元サンプルの識別子。必須 |
| state_key | ゲームごとの局面表現（不透明な文字列）。必須 |
| observed_action / observed_value | 元サンプルの着手と評価値。任意。上書きしない |
| evaluator_ids | 評価者ID。2件以上、互いに異なること |

`ReevaluationResult` は request の識別子と観測ラベルを複写し、評価者ごとの `ReevaluationEvaluation` を持ちます。`make_result` は次を拒否します。

- request に無い評価者、同じ評価者の重複
- completed で action も value も無いもの、または error を持つもの
- failed で理由の無いもの

## 一致判定

`judge_agreement(result, value_tolerance)` は完了した評価だけを比べます。

1. 完了が2件未満なら `undetermined`。
2. 完了した最善手が2件以上なら、全てが同じかを比べ、不一致度（`action_disagreement`）を出します。
3. 完了した評価値が2件以上なら、最大と最小の差（`value_range`）が `value_tolerance` 以下かを比べます。
4. 比較できる項目が無ければ `undetermined`。全項目が許容内なら `agreed`、それ以外は `disagreed`。
5. `matches_observed_action` は、完了手が全て元の着手と一致すれば true、一つでも違えば false、比べられなければ nullopt です。

## 不確実性の式

すべて `tools/reevaluation/src/uncertainty.cpp` の純粋関数です。不正な入力は `std::invalid_argument` で拒否します。

| 関数 | 式 | 値域 | 用途 |
| ---- | -- | ---- | ---- |
| `normalized_entropy(p)` | H(p) / ln K（K は選択肢数、K ≥ 2） | [0, 1] | 方策の不確実性（uncertainty sampling） |
| `action_disagreement(actions)` | 1 − 最多手の件数 / 件数 | [0, 1) | 評価者間・標本世界間の最善手の割れ方（ensemble disagreement） |
| `value_disagreement(values, s)` | σ / (σ + s)、σ は母標準偏差、s は基準幅 | [0, 1) | 評価値の散らばり |
| `margin_uncertainty(gap, s)` | s / (gap + s) | (0, 1] | 最善と次点の差が小さいほど大きい（hard-example mining の材料） |
| `source_reliability_weight(rd, ref)` | ref / (ref + rd) | (0, 1] | 出典の不確実性が大きいほど小さい重み（source-rating weighting） |

基準幅 s は呼び出し側が与えます。v1 では固定の既定値を定めません。

## 優先度

`ReevaluationPriorityCalculator::priority(signals)` は、`uncertainty`（0〜1）、任意の `disagreement`（0〜1）、任意の `source_weight`（0〜1）から、0〜1の優先度を返す差し替え境界です。

v1 の既定実装 `WeightedPriorityCalculator` は次の式です。

```text
base   = (w_u * uncertainty + w_d * disagreement) / (w_u + w_d)   （disagreement が無い項は分母と分子から除く）
priority = base * source_weight   （source_weight が無ければ1）
```

重みは有限・非負で、両方0は不可です。`disagreement` が無いときに平均が薄まらないよう、利用可能な項だけで平均します。抽選そのものは Priority Sampler が担当し、本部品の優先度は Sampler の入力として使えます。

## ゲーム別の信頼度変換

各ゲームの観測値を、共通の `ConfidenceInputs`（Confidence Scorer v1）へ変換します。根拠が無い項目は空のままにし、scorer が根拠の有無を判定します。

| ゲーム | 観測値 | 変換 |
| ------ | ------ | ---- |
| 将棋（`shogi::SearchObservation`） | 探索量、最善と次点の評価値（cp）、方策確率、複数エンジンの最善手 | 評価値差は cp のまま。方策確率（2件以上）は正規化エントロピー。最善手（2件以上）は不一致度。次点が最善を上回る入力は拒否 |
| テトリス（`tetris::PlacementObservation`） | 配置候補の得点見込み、同じ配置の繰り返し推定値、基準点数 | 上位2件の得点差を、基準点数を 100 cp 相当として換算。推定値の散らばりを不一致度 |
| 麻雀（`mahjong::DecisionObservation`） | 打牌の方策確率、期待点、標本世界ごとの最善打牌、基準点数 | 方策の正規化エントロピー。期待点の上位2件差を 100 cp 相当へ換算。標本世界の最善打牌の割れ方を不一致度 |

テトリスは勝敗ではなく得点で評価を比べるため、基準点数で cp 相当に換算します。麻雀は非公開情報を持つため、不一致度は牌山の標本ごとの最善打牌で表します。基準点数はゲームの設定から呼び出し側が与えます。

## 既存部品との関係

- 信頼度の集約: 変換結果は `DefaultConfidenceScorer` へ渡します。出典 rating は保持しますが、信頼度へは加算しません。
- 対象の抽選: `PrioritySamplingCandidate` の `ConfidenceResult` は、本部品の変換結果から作れます。
- 将棋の複数エンジン実行: 既存の `evaluate_relabel_sample` と `RelabelRecord` を使います。本部品の request から `RelabelSource` へ写す変換は未実装です（後述）。

## 未接続（前提待ち）

| 項目 | 待っている前提 | 現状 |
| ---- | -------------- | ---- |
| Core の Position・探索結果から `shogi::SearchObservation` を作る変換 | Core 接続の adapter（#212 の後続） | 観測値の構造体と変換だけ定義 |
| `ReevaluationRequest` から既存 `RelabelSource` への写像と実行 | 将棋の state_key の SFEN 規約の確定 | 未実装 |
| 学習の実行（hard-example を使う学習ループ、ensemble の学習） | 学習キュー（1件ずつの順次実行）。この担当では実行しない | 未実装 |
| テトリスの七種袋、麻雀の牌山標本化 | 各ゲームの hidden information の標本化器 | 観測値の入口だけ定義 |
| replay と relabel の結合（Dataset への書き戻し） | Dataset 保存の revision 規約 | 未実装。元ラベルは上書きしない契約だけ定義 |
| 各ゲームの基準点数・基準幅の既定値 | 各ゲームの設定の決定 | 呼び出し側が与える。既定値なし |

## 完了確認

`kadoka_reevaluation_test` は、不確実性の golden 値と境界、不正入力の拒否、依頼と結果の契約違反、一致判定の各分岐、優先度の重み付けと出典重み、将棋・テトリス・麻雀の変換、共通 scorer での集約を検査します。
