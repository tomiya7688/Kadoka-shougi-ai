# Counterfactual Move Evaluation v1

- 状態: v1 仕様（純粋部分のみ実装。評価計算と学習本体への接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [Issue #264](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/264)、[Training Sample v1](TRAINING_SAMPLE_V1.md)、[Confidence Scorer v1](../ai/CONFIDENCE_SCORER_V1.md)

## 要約

局面で実際に指した手だけでなく、同じ局面で指さなかった候補手にも推定の評価を付けて、学習材料にできるようにします。指さなかった候補の評価は、信頼度と不確かさを必ず持ち、観測した値とは別の項目として扱います。

## 目的と範囲

棋譜には実際に指された手しか残りません。指さなかった候補の価値を推定して記録すると、別の手の良し悪しを学習の材料に使えます。ただし、その値は推定器が出したものであり、真の結果ではありません。そのため、この仕様は次の3つを分けて扱います。

- 観測: 実際に指した手（`observed_action`）と、その手の評価
- 反事実: 指さなかった候補手（`unplayed_candidates`）の推定評価
- 事後の実績: 対局後の結果（`hindsight_result`）。推定値の代わりには使わない

対象は次の純粋な処理です。

- 評価の検査（不正な値の拒否）
- 指さなかった候補の重み付き集計
- 信頼度と不確かさの条件を満たす候補の学習材料への変換

次は対象外です。

- 候補手の評価の計算（探索・reanalysis・model ensemble の実行）。依存: 学習基盤。探索量（`search_budget`）は計算結果を受け取る値として扱います。
- 学習本体への接続と、学習材料の保存形式（JSON Lines など）。依存: 学習基盤 / Core。
- 対局中の着手選択への利用。

## API

`tools/counterfactual/include/kadoka/counterfactual/counterfactual_eval.hpp` が次を提供します。

- `CandidateEvaluation`: 1つの候補手の推定評価。`candidate_action`、`estimated_return`（-1 以上 1 以下）、`uncertainty`（0 以上 1 以下、省略不可）、`estimator`、`confidence`（0 以上 1 以下）、`search_budget`（1 以上）、`hindsight_result`（任意。1、0、-1）を持ちます。
- `CounterfactualRecord`: 1局面の記録。`position_sfen`、`observed_action`、`unplayed_candidates` を分けて持ちます。
- `validate_evaluation` / `validate_record`: 検査して、不正なら `std::invalid_argument` を投げます。
- `counterfactual_weight(evaluation)`: 重み `confidence / (1 + uncertainty)` を返します。
- `aggregate_unplayed_value(record)`: 指さなかった候補だけを重み付き平均で集計し、`UnplayedValue`（件数・重みの合計・重み付き平均・値の有無）を返します。
- `to_training_targets(record, TargetConfig)`: 採用条件を満たす指さなかった候補を `CounterfactualTarget` にし、満たさないものを `rejected` に数えます。

## 重みと集計の規則

1. 重みは `w = confidence / (1 + uncertainty)` です。信頼度が高いほど大きく、不確かさが大きいほど小さくなります。信頼度 0 の候補の重みは 0 です。
2. 集計は指さなかった候補だけを対象にします。実際に指した手の値は含めません。
3. 重みの合計が正なら、`Σ w·estimated_return / Σ w` を重み付き平均とします。合計が 0 なら値なし（`has_value` が偽）とします。
4. 指さなかった候補が無い場合も値なしです。

退けた案: 重みを `confidence` だけにする案。不確かさが大きい推定でも重みが残るため、採りません。不確かさを重みに入れることで、推定の幅が大きい候補の影響が下がります。

## 学習材料への変換の規則

採用条件（`TargetConfig`）は次の3つを、すべて満たす候補だけ採用します。

- 信頼度が `min_confidence` 以上、かつ 0 より大きい
- 不確かさが `max_uncertainty` 以下
- 探索量が `min_search_budget` 以上

採用した候補は `CounterfactualTarget` になります。

- `target_return` は推定の結果そのものです。`hindsight_result` は使いません。
- `uncertainty` と `weight` を保持します。学習側は、この値を損失の重みに使えます。
- `source` は常に `counterfactual` です。観測の sample と区別します。
- 実際に指した手は変換しません。

既定値 `min_confidence = 0.5`、`max_uncertainty = 0.5`、`min_search_budget = 1` は、Issue #264 の本文に数値の指定がないため、この仕様で決めた値です。信頼度と不確かさは 0 から 1 の尺度で、中央の値を境界にしました。探索量は 1 以上であれば有効とし、桁は評価計算を実装する時に見直します。いずれも学習基盤で検証してから調整します。

## 不確かさの必須化

- `uncertainty` は `std::optional` で持ち、省略された評価は `validate_evaluation` で拒否します。
- 不確かさが無い反事実値は、集計にも学習材料への変換にも使いません。
- 推定の結果、信頼度、不確かさは有限の値だけを受け付けます。NaN と無限大は拒否します。

## 検査

次の場合は `std::invalid_argument` を投げます。

- 局面の SFEN、候補手、推定器の識別子が空である。
- 推定の結果が有限でない、または -1 以上 1 以下でない。
- 不確かさが省略されている、有限でない、または 0 以上 1 以下でない。
- 信頼度が有限でない、または 0 以上 1 以下でない。
- 探索量が 0 である。
- 事後結果があり、1、0、-1 のいずれでもない。
- 指さなかった候補が実際に指した手と同じである。
- 指さなかった候補同士で同じ手が重複している。
- 採用条件の値が範囲外、または有限でない。

## テスト

`kadoka_counterfactual_test` は、重みの式、指さなかった候補だけの重み付き平均、候補が無い場合と重みが 0 の場合の値なし、事後結果が集計と教師の値に影響しないこと、不正な評価・重複・範囲外の採用条件の拒否、採用条件の境界値（ちょうどの値は採用）と捨てた件数、実際に指した手が教師に入らないことを確認します。

## 未対応

- 候補手の評価の計算（探索・reanalysis・model ensemble）は未実装です。依存: 学習基盤。
- 評価記録の保存形式と、学習本体への接続は未実装です。依存: 学習基盤 / Core。
- 採用条件の既定値の検証は、学習基盤での実験の後に行います（#264）。
