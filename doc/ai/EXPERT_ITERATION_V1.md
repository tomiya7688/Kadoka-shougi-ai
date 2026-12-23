# Expert Iteration v1（教師探索と生徒の循環学習）

- 状態: v1 仕様（純粋部分は実装済み。Core局面への接続と学習の実行は未接続、Issue #233）
- 最終確認日: 2026-12-23

## 目的と使い方

Search（教師）の訪問分布を soft target として Fast Policy（生徒）へ蒸留し、改善した生徒で次の教師探索を導く循環を制御します。Anthony, Tian, Barber（NeurIPS 2017）の Expert Iteration に沿います。

このモジュールは標準ライブラリのみに依存し、次の3つを純粋関数・純粋な制御として提供します。

- 教師探索の観測を局面単位に集計し、温度付きの soft target へ変換する（`build_teacher_targets`）
- 生徒の対数値と教師分布から交差エントロピーと勾配を求める（`distill_policy_loss`、`summarize_distillation`）
- 停止条件と停滞判定に従い、教師収集・蒸留・評価を循環させる（`decide_next_action`、`record_round`、`run_expert_iteration`）

## 集計と蒸留の仕様

- 同一 `position_key` の観測は指し手ごとに訪問数を合算する。観測の `confidence` を訪問数へ掛けて重み付けし、`confidence` が `min_confidence` 未満の観測は除く。
- 生の訪問数合計が `min_total_visits` 未満の局面は教師にしない。
- 確率は `(信頼度つき訪問数)^(1/temperature)` を正規化したものです。温度を下げるほど最善手へ集中します。
- 交差エントロピー `L = -Σ t_i log p_i`、生徒の logits に対する勾配は `p_i Σt - t_i` です（Σt=1 なら `p_i - t_i`）。softmax は最大値を引いて計算し、大きな logits でも溢れません。
- 最善手一致率は、生徒と教師の最善手（先頭優先）が一致したかを、重み付きで平均します。

## 循環の制御

`CycleConfig` は次を持ちます。

| 項目 | 意味 |
| --- | --- |
| `max_rounds` | 最大循環数（1以上） |
| `min_new_targets` | 1循環で必要な最低の新規教師局面数 |
| `min_agreement_gain` | 最良一致率からの必要な改善量 |
| `patience` | 連続停滞の許容数（1以上） |
| `agreement_goal` | この一致率以上で停止 |

停止の優先順位は「最大循環数、目標一致率、停滞の忍耐値」の順です。1循環の新規教師局面数が `min_new_targets` 未満、または一致率が最良値から `min_agreement_gain` 以上改善しない循環は停滞として数えます。最良値は常に大きい方へ更新します。

## 未接続の口（依存する部分）

| 口 | 役割 | 待っている前提 |
| --- | --- | --- |
| `TeacherDataSource::collect` | 現在の生徒を guide として Search を走らせ、観測を返す | Core局面への Search 接続（Full/Search の教師実行口） |
| `StudentTrainer::train_and_evaluate` | soft target で生徒を蒸留学習し、一致率を返す | 学習の実行基盤（Raw/Integrated の学習と checkpoint） |

どちらも `run_expert_iteration` へ注入して使います。注入先の実装が無くても、テストは試験用の実装で循環全体を検証します。

## 関連

- [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md): 観測の信頼度の算出元
- [再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md): 教師局面の再評価の優先順位
- 実装: `tools/expert_iteration/`、試験: `tests/expert_iteration_test.cpp`
