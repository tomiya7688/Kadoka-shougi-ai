# Path-aware 候補手評価 v1

- 目的: 現在局面と経路履歴（PathHistory）を入力に、候補手の評価値を返す最小の評価器境界と、学習モデルが無い時の退避を定めます。
- 状態: v1 実装中（評価器の境界・経路特徴量・線形モデル・fallback を実装。学習による係数の更新と採用条件の実測は後続単位）
- 最終確認日: 2026-12-25
- 関連: Issue #57、[経路履歴 v1](PATH_HISTORY_V1.md)、[Training Sample v1](../../training/TRAINING_SAMPLE_V1.md)

## 要約

湯のみコウモリは、同じ局面でもそこへ至った経路で評価を変えるAIです。この文書は、経路を入力に取る評価器の I/F、経路から特徴量を取り出す hook、係数が無い時（空モデル）の退避、候補手の順位付けを定めます。

実装は `tools/path_aware_evaluator`（CMake: `kadoka_shogi_path_aware_evaluator`）にあり、経路履歴は `ai_package` の `PathHistory` をそのまま使います。

## 評価器の I/F

- `CandidateEvaluator::evaluate(history, candidates_usi)` は候補手ごとの `CandidateScore`（手・評価値・モデル由来か）を入力と同じ順序で返します。
- `rank_candidates(evaluator, history, candidates_usi)` は評価値の降順へ安定ソートします。同点は入力順を保ちます。
- 評価値は順位付けにだけ使います。確率や勝率の意味は持ちません。

## 経路入力と特徴量

`extract_path_features(history, move)` は経路履歴から候補手ごとの特徴量を取り出します（history feature hook）。

| 特徴量 | 意味 |
| --- | --- |
| `repeat_count` | 保持着手列の中で候補手が指された回数 |
| `is_last_move` | 候補手が直前の着手と同じか |

同じ現在局面でも経路が違えば特徴量が変わるため、局面のみへの退化を防ぎます。

## モデルと fallback

- 係数 `LinearWeights`（bias・repeat_weight・last_move_weight）が有る時、評価値は `bias + repeat_weight * repeat_count + last_move_weight * is_last_move` です。係数は全て有限値であることを検査します。
- 係数が無い時（空モデル）は、全候補に 0.0・`from_model = false` を返します。順位は入力順のままです。局面・経路に依らず決定的に動きます。

## 検証規則

- 空の候補手、空の着手での特徴量要求、非有限の係数は `std::invalid_argument` で拒否します。
- 候補手の評価値と順位は同じ入力に対して毎回同じ結果になります。

## 確認

`path_aware_evaluator_test` は、空モデルの中立値と入力順、経路特徴量（出現回数・直前着手・空経路）、同一現在局面で経路だけ違う場合の評価値の差、線形モデルの降順と同点の順、不正入力の拒否を確認します。

## 既定値と退けた案

- 既定値: 係数が無い時は全候補 0.0・`from_model = false`、同点は入力順を保ちます（#57）。
- 退けた案: 係数を既定で非零にする案は、学習が無い段階で経路に依らない順位を生むため退けました。確率や勝率として扱う案も、順位付けの用途に合わないため退けました。

## 未実装（依存先）

- 学習による係数の推定（学習基盤に依存）: 未実装（依存: 番号未確認）。現時点の係数は呼び出し側が与えます。
- 採用条件の閾値と比較の実測（対局評価に依存）: 未実装（依存: 番号未確認）。閾値は実測後に定めます。
- 経験・学習による係数の更新は v1 の範囲外です。

## 未確定

- 採用条件（同一条件の未学習評価で経路寄与・棋力が改善すること）の閾値と比較条件は、実測後に定めます。
