# かたいやつ 防御性能 Profile・Champion 昇格判定（v1）

- 目的: 公式AI「かたいやつ」が勝率だけを上げて通常AI化していないかを、防御指標と固定ベンチマーク局面で確かめる Profile・昇格判定・regression report を定めます。
- 状態: 一部実装（Profile 検査・ベンチマーク局面集合の形式・指標算出・昇格判定・regression report・usi_match の結果との接続は実装済み。ラベルを自動で作る処理と固定局面の実行は未接続。「未実装（依存）」の節を参照）
- 最終確認日: 2026-12-28
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連: Issue #201（親 #15、採用条件の基準は #200）、[公式モデル昇格ゲート](../../specifications/CHAMPION_GATE.md)、[防御性能 Metrics](../../../tools/defense_metrics/defense_metrics.py)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」は勝率最大化で通常AI化させないため、昇格を単一の指標で決めません。判定は次の順です。

1. 両者の対局数が Profile の `min_games` 以上か確認します。足りなければ `needs_more_games` です。
2. 安全指標（敗率・重大悪手率・catastrophic 率など）が、公式に対して許容した悪化幅（`max_worsening`）を超えていないか確認します。既定の規則は `max_worsening = 0` です。
3. 過剰防御率・千日手率が上限以下か確認します。
4. 改善指標（敗率の低下・安全勝ち切り率・Elo・生存手数）のどれかが `min_gains` 以上に改善したか確認します。勝率は改善指標に含めません。
5. 2・3 を満たし、4 も満たせば `promote`、それ以外は `keep_champion` です。

「勝率は上がったが重大悪手が増えた」Candidate は、手順 2 で必ず止まります。

## 背景と範囲

- 解決する問題: 勝率だけを見ると、重大悪手や玉の崩壊を増やした候補が公式を置き換えてしまうことを防ぎます。
- 対象: Profile の形式と検査、固定ベンチマーク局面集合の形式と検査（SHA-256 で同一性を確認）、対局記録からの指標算出、Champion/Candidate の判定、regression report です。
- 対象外: 対局の実行、局面の合法手生成、評価値の取得、league の対局結果の永続化です。これらは依存先の Issue で扱います。

## Profile の形式

`kadoka.katai_evaluation_profile` の version 1 です。キーは次のとおりで、余分なキーは拒否します。

| キー                                | 内容                                                                                        |
| --------------------------------- | ----------------------------------------------------------------------------------------- |
| `profile_id` / `benchmark_set_id` | Profile と固定局面集合の識別子（空不可）                                                                  |
| `thresholds`                      | `major_cp`（重大悪手とみなす悪化量の下限）と `catastrophic_cp`。`catastrophic_cp >= major_cp` が必要           |
| `min_games`                       | 判定に必要な対局数の下限（1 以上）                                                                        |
| `safety_rules`                    | `{metric, max_worsening}` の list。`loss_rate`・`major_blunder_rate`・`catastrophic_rate` は必須 |
| `ceilings`                        | `over_defense_rate` と `draw_rate` の上限（0 から 1）                                             |
| `improvement.min_gains`           | 改善の根拠にできる指標（`loss_rate`・`safe_conversion_rate`・`elo`・`survival_length` のみ）と、必要な改善量        |

閾値・下限・上限の具体値は Profile に書きます。本文では決めません（[#200](../../../doc/ai_catalog/ISSUES_202-74.md) の「閾値は実測後に定義する」に従います）。

## 指標

評価対象は usi_match のエンジン `a` です。開始局面の手（`opening_moves`）は数えません。評価値は指した側から見た cp です。

| 指標                                         | 向き      | 算出                                                                  |
| ------------------------------------------ | ------- | ------------------------------------------------------------------- |
| `loss_rate`                                | 小さいほど良い | 負けた局数 / 局数                                                          |
| `major_blunder_rate` / `catastrophic_rate` | 小さいほど良い | `defense_metrics` と同じ定義（手単位 / 対局単位）                                 |
| `catastrophic_false_negative_rate`         | 小さいほど良い | catastrophic の手のうち `predicted_badness < 0.5` の割合（ラベル必須）             |
| `eval_collapse_rate`                       | 小さいほど良い | 評価が `-catastrophic_cp` より上から以下へ落ちた局の割合（相手の手による下落も含む）                |
| `disadvantage_collapse_rate`               | 参考のみ    | 劣勢（`-catastrophic_cp` より上で `-major_cp` 以下）の手がある局のうち、その 1 手で崩壊した局の割合 |
| `king_safety_collapse_rate`                | 小さいほど良い | 玉の安全度の低下が閾値以上の手を含む局の割合                                              |
| `material_blunder_rate`                    | 小さいほど良い | 駒損が閾値以上の手の割合                                                        |
| `forced_loss_entry_rate`                   | 小さいほど良い | `forced_loss` の手を含む局の割合（ラベル必須）                                      |
| `over_defense_rate`                        | 上限で判定   | `over_defense` の手の割合（ラベル必須）                                         |
| `draw_rate`                                | 上限で判定   | 引き分け局数 / 局数（千日手と手数上限を含む）                                            |
| `safe_conversion_rate`                     | 大きいほど良い | 指す前の評価が `catastrophic_cp` 以上の手がある局（分母）のうち勝った割合                      |
| `survival_length`                          | 大きいほど良い | 負けた局の平均手数                                                           |
| `elo`                                      | 大きいほど良い | 相手に対する Elo 差。league の rating を指定した場合はその値                            |
| `eval_lower_quantile_cp`                   | 参考のみ    | 局ごとの最低評価値の下位 10%（nearest-rank）                                      |
| `inference_ms_mean` / `inference_ms_p95`   | 参考のみ    | `move_times` の `elapsed_ms`                                         |
| `win_rate`                                 | 参考のみ    | 勝ち数 / 局数（昇格の根拠にしない）                                                 |

安全指標や上限指標が指標 dict に無い場合は、判定時に `ValueError` で拒否します。ラベルが一部の手にしか無い場合も拒否します。欠けた値を 0 として扱いません。
改善指標が `None`（負けが無い時の `survival_length`、勝機が無い時の `safe_conversion_rate`）の場合は、改善に数えません。メモリ使用量は usi_match が記録しないため、指標に含めません。

## league の結果との接続

`tools/katai_profile/katai_league.py` は、相手（層）ごとのフォルダを読みます。

- `games.jsonl`: usi_match の出力です。
- `analysis.jsonl`: `analysis_record.py` の出力（`eval_before_cp`・`eval_after_cp`・`material_loss`・`king_safety_drop_cp`）です。任意で `predicted_badness`（0 から 1）・`forced_loss`・`over_defense` を追記できます。

```bash
python3 tools/katai_profile/katai_league.py --profile profile.json --benchmark bench.json \
  --champion 相手名=公式の結果フォルダ --candidate 相手名=候補の結果フォルダ \
  --material-loss-threshold 5 --king-safety-drop-threshold-cp 300
```

上の閾値は書き方の例で、運用値ではありません。`--champion` と `--candidate` は相手の数だけ繰り返します。終了コードは `promote` が 0、`keep_champion` が 1、`needs_more_games` と入力の不備が 2 です。

総合判定は、全ての相手層が安全規則と上限を満たし、どれかの層で改善指標が `min_gains` 以上の場合だけ `promote` です。`min_games` は層ごとに確認します。

## 固定ベンチマーク局面集合

`kadoka.katai_benchmark_set` の version 1 です。局面は `id`（重複不可）・`category`・`sfen` を持ちます。次の 6 カテゴリを必ず含みます。

- `king_check_sequence`: 王手が続く局面
- `defensive_single_move`: 受けの一手
- `material_gain_king_danger`: 駒得だが玉が危険な局面
- `tactical_refutation`: 一見安全だが tactical refutation がある局面
- `all_candidates_bad`: 全候補が悪い局面
- `winning_but_risky`: 勝勢だが踏み込みにリスクがある局面

局面集合の SHA-256（正規化した JSON の値）を regression report に書きます。同じ局面集合で再実行したことを、この値で確かめます。

## regression report

`regression_report` は Champion と Candidate の指標、判定項目ごとの差・限界・合否、最終判定を Markdown の表にします。判定は `judge_candidate` と同じ関数を使うため、表と判定が食い違いません。

## 決めた値と根拠

- `major_cp = 300`、`catastrophic_cp = 1000`: 既存の [防御性能 Metrics](../../../tools/defense_metrics/defense_metrics.py) の既定値と同じ基準で数えるためです。評価の崩壊と勝機の判定も `catastrophic_cp` を使い、別の閾値を増やしません。
- `predicted_badness` の安全判定 0.5: `BadMoveEvaluator` の `unsafe_threshold` の既定値と合わせます。
- `max_worsening = 0`（敗率・重大悪手率・catastrophic 率）: 「負けないことを最優先」と「catastrophic rate が Champion より悪化しない」に従います。敗率を必須の安全規則にし、勝ちが増えても敗率が増える候補を止めます。
- 層別は「全層が安全、どれかの層で改善」: 全層を合算する案は、特定の相手への悪化が隠れるため退けました。全層で改善を必須にする案は、すでに全勝の層があると昇格できないため退けました。
- Elo 差は `p = (得点 + 0.5) / (局数 + 1)` から求めます。全勝・全敗でも有限にするためです。C++ の league rating を直接読む案は、保存形式への依存が増えるため退け、値の指定（`--champion-rating` と `--candidate-rating`）にしました。
- 駒損と玉の安全度の閾値: 単位が外部コマンドに依存するため、既定値を持たず必ず指定します。
- 信頼区間（先後ペア・層別 CI）: #498 の提案です。信頼水準が未定のため v1 では点推定で判定します。
- 上限・`min_games`・`min_gains` の具体値: Issue と #200 が実測後の定義と述べているため、本文では決めません。テストの値は検査用です。

## 未実装（依存）

- `predicted_badness` の自動出力と `forced_loss`・`over_defense` の自動ラベル: #15 の評価器と #200 の Full Engine の接続が必要です。形式は上のとおりで、手で追記しても判定できます。
- 固定局面の実行と合法性の検査: #200 の Full Engine と USI 接続が必要です。
- 運用の閾値（上限・下限・改善量）: 実測後に決めます。

## 検証

- `python3 -I tests/katai_profile_test.py`: Profile と局面集合の検査、昇格判定、レポートを確かめます。
- `python3 -I tests/katai_league_test.py`: usi_match 形式からの指標算出、層別の判定、CLI の終了コードを確かめます。
