# 継続学習の保持評価 v1

- 目的: 世代更新や新しい dataset の追加で、古い戦略を忘れていないかを測り、候補手法を同じ基準で比べます。
- 状態: 一部実装済み（保持の評価・合否・比較表・balanced replay の配分・混入率の調整規則・蒸留の KL と正則化の罰則の純粋関数）。学習器への組み込み（replay の実混入、蒸留、正則化、アダプタ）は未実装です。
- 最終確認日: 2026-12-23
- 関連: 親 [Issue #270](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/270)（親 #205）、[CHECKPOINT_MANAGER_V1](../training/CHECKPOINT_MANAGER_V1.md)、[DATASET_REGISTRY_V1](../training/DATASET_REGISTRY_V1.md)、[TRAINER_V1](../training/TRAINER_V1.md)、[LEAGUE_RATING_STORE_V1](LEAGUE_RATING_STORE_V1.md)

> 要約: 世代ごとに「現在の強さ（current）」「古い世代との対局（old_generation）」「稀な戦型（rare_style）」「特化ベンチマーク（specialist）」の得点率を記録します。最新世代で、各測定が前の世代の最高得点からどれだけ下がったか（忘却量）を求め、上限を超えたら不合格とします。候補手法は同じ記録形式で比べられます。replay の混入率は、忘却量の結果から 1 段階ずつ調整します。

この文書の日本語版が正本です。実装は `tools/continual_retention/continual_retention.py`、検査は `tests/continual_retention_test.py` です。

## 候補と実装状態

| 候補 | 内容 | 状態 |
| ---- | ---- | ---- |
| replay | 過去の対局・局面を新しい学習に混ぜる | 評価と混入率の調整は実装済み。学習データへの実混入は未実装（依存: [DATASET_REGISTRY_V1](../training/DATASET_REGISTRY_V1.md) の供給経路） |
| balanced replay | 混ぜる塊（古い世代、稀な戦型、Hall of Fame の難所）ごとに等しい配分を与える | 配分の計算は実装済み。学習データへの実混入は未実装（依存: 同上） |
| distillation | 前世代の方策を教師として出力を合わせる | KL の純粋関数は実装済み（`distillation_kl`）。学習器への組み込みは未実装（依存: [CHECKPOINT_MANAGER_V1](../training/CHECKPOINT_MANAGER_V1.md) の世代 checkpoint の保存・読込） |
| regularization | 重要なパラメータの変化を損失で抑える | 罰則の純粋関数は実装済み（`regularization_penalty`）。重要度の推定と学習器への組み込みは未実装（依存: [TRAINER_V1](../training/TRAINER_V1.md) の損失関数とパラメータ構造） |
| parameter isolation / adapters | 世代ごとに差分だけを持つ | 未実装（依存: 同上のパラメータ構造） |
| Hall of Fame rehearsal | 殿堂の難所局面を再学習に混ぜる | 未実装（依存: Hall of Fame の局面の保存と再評価。現時点で実装は無い） |

候補名と状態は `CANDIDATE_STATUS` に定めます。

## 測定の定義

1 件の測定は、種類（kind）・名前・勝ち・引き分け・負けの数で表します。種類は `current`、`old_generation`、`rare_style`、`specialist` の 4 つです。

- 得点率 = （勝ち + 引き分け × 0.5）÷ 対局数。対局数が 0 の測定は受け付けません。
- 忘却量 = max(0, 前の世代での最高得点率 − 最新の得点率)。前の世代で一度も測られていない項目は忘却量を数えません。
- 報告には、測定ごとの忘却量、種類ごとの平均忘却量、全体の最大忘却量、current の得点率の平均を含みます。

`retention_report(history)` が報告を作ります。history は世代番号の昇順の list です。

## 合否と比較

`passes_retention_gate(report, max_forgetting, min_current_score)` は、次のどれかに当てはまると不合格にします。

1. current の測定が無い、または current の得点率が下限未満。
2. どれかの測定の忘却量が上限を超える。

理由は文の list で返します。`compare_candidates(histories, max_forgetting, min_current_score)` は候補ごとに報告と合否を作り、合格を先に、平均忘却量の小さい順、current の強い順に並べます。

## 混入率の配分と調整

- `balanced_replay_shares(bucket_sizes, total_share)` は、行数が 1 以上の塊に total_share を等しく割り当てます。空の塊は 0 です。行単位の重みは配分 ÷ 行数です。
- `adjust_replay_share(current_share, forgetting, max_forgetting, step, lower, upper)` は、直近の最大忘却量で混入率を 1 段階だけ動かします。
  - 忘却量が上限を超えたら step だけ増やします。
  - 忘却量が上限の半分未満なら step だけ減らします。新しい学習を妨げないためです。
  - その間は据え置きます。この不感帯により、上限付近で値が振動しません。
  - 結果は lower と upper の範囲に収めます。

既定の step は 0.05、混入率の範囲は 0 以上 0.5 以下です。

## 損失の純粋関数

- `distillation_kl(teacher_probs, student_probs)`: 教師から生徒への KL ダイバージェンス（nat）を返します。生徒が 0 で教師が正の項があれば無限大です。
- `regularization_penalty(params, anchor, importance, strength)`: strength × Σ importance × (params − anchor)² を返します。重要度は 0 以上を要求します。

## 仕様不足（飛ばした項目）

- Hall of Fame rehearsal: 殿堂の難所局面の保存形式と選び方が未定のため、実装しません。
- 温度付き蒸留の温度と重み、重要度（Fisher 情報量など）の推定方法は未定のため、含めません。
- アダプタ: パラメータ構造の仕様（差分の保存単位）が未定のため、含めません。

## 未実装（依存先）

- 学習データへの実際の混入（依存: 学習データの供給経路）。
- 世代ごとの対局の実行と、old_generation・rare_style・specialist の対局記録の自動生成（依存: 対局の実行基盤と [LEAGUE_RATING_STORE_V1](LEAGUE_RATING_STORE_V1.md)）。
- 蒸留・正則化・アダプタの学習器への組み込み（依存: 上の表）。
- 候補ごとの比較結果を継続的に保存する仕組み（依存: 世代 checkpoint）。

## 検証

- `python3 -I tests/continual_retention_test.py` で、忘却量・合否・比較の並び・配分・調整規則・KL と罰則の手計算・不正入力を検査します。
- 期待値は対局記録から手計算で書いています。
