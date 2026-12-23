# かたいやつ用 防御性能ベンチマーク・Champion 昇格 Profile v1

- 目的: 「かたいやつ」が勝率だけを上げて通常AI化していないかを測る Profile、固定ベンチマーク局面の形式、Champion 昇格判定を定めます。
- 状態: 一部実装済み（純粋部分のみ。テスト付き、CTest に登録済み）。学習本体・Core・対局評価に依存する指標は未実装です。
- 最終確認日: 2026-12-23
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連: [公式モデル昇格ゲート](../../specifications/CHAMPION_GATE.md)、実装 [katai_defense_profile.py](../../../tools/defense_metrics/katai_defense_profile.py)、Issue #201（親 #15、採用条件の基準は #200）

> **この文書は日本語正本（canonical document）です。**

## 要約

昇格は勝率だけで決めません。候補が公式（Champion）より重大悪手・壊滅的悪手を増やしていないこと、得点率と生存手数が公式以上であること、引き分け（千日手）率が上限内であることを全て満たした時だけ `promote` にします。対局数が下限に届かなければ `needs_more_games`、それ以外は `keep_champion` です。

防御指標の基本4種（重大悪手率・壊滅的悪手率・生存手数・引き分け率）は既存の [defense_metrics.py](../../../tools/defense_metrics/defense_metrics.py) の集計を再利用します。同じ集計を二重に書きません。判定に使う閾値は `DefenseProfile` にまとめ、文書（dict）との相互変換を持ちます。

## 背景と範囲

- 解決する問題: 勝率だけを上げた候補が、重大な悪手を増やしたまま公式を置き換えること。
- 対象（本 v1）: Profile の形式、基本指標の判定、Champion 昇格判定（純粋関数）、回帰レポート、固定ベンチマーク局面の文書形式の検査。
- 対象外（依存先の実装後に扱う）: 対局の実行、局面ごとの評価値の算出、学習済み評価器による見逃し率の算出、Elo の入力、推論時間の計測。

## 指標

| 指標                        | 意味                                  | v1 の状態                                               |
| ------------------------- | ----------------------------------- | ---------------------------------------------------- |
| major_blunder_rate        | 悪化量が `major_cp` 以上の手の割合             | 実装済み（defense_metrics を再利用）                           |
| catastrophic_rate         | 悪化量が `catastrophic_cp` 以上の手を含む対局の割合 | 実装済み（defense_metrics を再利用）                           |
| survival_length           | 負けた対局の平均手数                          | 実装済み（defense_metrics を再利用）。負けが無い時は計測できない扱い           |
| draw_rate                 | 引き分けの割合（千日手を含む）                     | 実装済み（defense_metrics を再利用）                           |
| score_rate                | 勝ち1・引き分け0.5・負け0の得点率                 | 実装済み（新規の純粋計算）                                        |
| false_negative_rate       | 危険手を安全と誤判定した割合                      | 未実装（依存: #198 学習 BadMoveEvaluator と悪手教師データ、#15 評価I/F） |
| eval_collapse_frequency   | 評価値が崩壊した局面の頻度                       | 未実装（依存: 対局評価の評価値列。#200 採用条件の基盤）                      |
| king_safety_collapse_rate | 玉の安全度が崩れた割合                         | 未実装（依存: Core の玉の安全度の算出）                              |
| material_blunder_rate     | 駒損を伴う悪手の割合                          | 未実装（依存: Core の駒得・駒損の算出）                              |
| forced_loss_entry_rate    | 必敗局面へ入った割合                          | 未実装（依存: Core の詰み・必敗の判定）                              |
| over_defense_rate         | 勝機がある局面で過剰に受けた割合                    | 未実装（依存: 対局評価の勝機変換の記録）                                |
| worst_case_quantile       | 局面別結果の下位分位                          | 未実装（依存: 対局評価の局面別の結果）                                 |
| elo                       | リーグ評価の rating                       | 未実装（依存: リーグ評価の rating 入力）                            |
| inference_time_memory     | 推論時間とメモリ                            | 未実装（依存: 推論計測の基盤）                                     |

未実装の指標は判定に含めません。回帰レポートには未実装として依存先つきで並べます。

## Profile（閾値）

`DefenseProfile` の既定値と根拠は次のとおりです。

| 項目                             | 既定値  | 根拠                                                                        |
| ------------------------------ | ---- | ------------------------------------------------------------------------- |
| `min_games`                    | 100  | Issue #201 で対局数の下限を決める必要があるため、対局数の下限は1以上とし、桁を100に置く。最終値は実測後に決める（#201）     |
| `min_score_rate`               | 0.5  | 既存の [公式モデル昇格ゲート](../../specifications/CHAMPION_GATE.md) の既定 0.5 と同じ（#201） |
| `max_draw_rate`                | 0.5  | 得点率と同じ桁の上限。千日手で勝ちを逃す候補を止める（#201）                                          |
| `max_major_blunder_regression` | 0.0  | Issue #201 の「Champion より悪化させない」を直接の条件にする（#201）                            |
| `max_catastrophic_regression`  | 0.0  | Issue #201 の「Champion より悪化させない」を直接の条件にする（#201）                            |
| `major_cp`                     | 300  | 既存 defense_metrics の既定と同じ                                                 |
| `catastrophic_cp`              | 1000 | 既存 defense_metrics の既定と同じ                                                 |

閾値は実測後に見直せます。見直す時は、この表の根拠を更新します。

## 昇格判定

判定は次の順に行い、決定は `promote`、`keep_champion`、`needs_more_games` のいずれかです。

1. 公式と候補の対局数が `min_games` 以上か確認します。足りなければ `needs_more_games` です。
2. 次の全項目が合格なら `promote`、1つでも不合格なら `keep_champion` です。
   - 候補の得点率が `min_score_rate` 以上（`score_rate`）。
   - 候補の平均生存手数が公式以上（`survival_length`）。計測できない時は不合格です。
   - 候補の重大悪手率が公式 + `max_major_blunder_regression` 以下（`major_blunder_rate`）。
   - 候補の壊滅的悪手率が公式 + `max_catastrophic_regression` 以下（`catastrophic_rate`）。
   - 候補の引き分け率が `max_draw_rate` 以下（`draw_rate`）。

「勝率は上がったが重大悪手が増えた」候補は、2の `major_blunder_rate` で不合格になります。

## 固定ベンチマーク局面の形式

文書は形式名 `kadoka.katai_defense_benchmark`、版 1、`positions` の3項目を持ちます。各局面は `id`（1〜64文字、制御文字なし、重複なし）、`category`、`sfen`（空でない文字列、制御文字なし）を持ちます。`category` は次の7種です。

- `normal`（通常の対局）
- `check_sequence`（王手が続く局面）
- `defensive_move`（受けの一手）
- `material_gain_king_danger`（駒得だが玉が危険な局面）
- `tactical_refutation`（一見安全だが戦術的な反論がある局面）
- `all_candidates_bad`（全候補が悪い局面）
- `winning_but_risky`（勝勢だが踏み込みにリスクがある局面）

`sfen` の文法の検査は Core の役目です。v1 は形式と空でないことだけを見ます（依存: Core の SFEN 解析）。局面の内容は、この形式の文書として固定して保存します。

## 回帰レポート

`build_regression_report` は、決定、判定項目の表（合否・実測値・条件・理由）、未実装の指標の一覧を Markdown で返します。レポートは league 評価と併せて使えるように、判定の入力（対局記録）だけから作ります。

## インターフェース

- `DefenseProfile`、`profile_to_dict`、`profile_from_dict`: Profile の形式と相互変換。未知のキーと版違いを拒否します。
- `summarize_games`: 対局記録から指標と得点率を集計します。
- `evaluate_promotion(champion_games, candidate_games, profile)`: 決定と判定項目を返します。純粋関数で、副作用はありません。
- `build_regression_report`: 判定結果を Markdown にします。
- `validate_benchmark_set`: 固定ベンチマーク局面の文書を検査します。

## 失敗時

- 対局記録や Profile が不正な時: `ValueError` を送出します。決定は作りません。
- 生存手数が計測できない時: 安全側に倒して `survival_length` を不合格にします。

## 検証

- テスト: `tests/katai_defense_profile_test.py`（CTest の `katai_defense_profile_test` で実行します）。
- 正常系: 昇格、重大悪手の悪化による据え置き、対局数不足、得点率不足、生存手数が計測できない場合、引き分け率超過、Profile の往復、回帰レポート、ベンチマーク局面の受け入れ。
- 異常系: Profile の範囲外の値、未知のキー、ベンチマーク局面の id 重複・未知の分類・制御文字・空の sfen・空の一覧・形式違い。

## 残件（依存先）

- 学習 BadMoveEvaluator による見逃し率（#198、#15）。
- 局面ごとの評価値と崩壊頻度、玉の安全度、駒損、必敗（Core と対局評価）。
- 過剰防御率（対局評価の勝機変換の記録）。
- Elo と推論計測（リーグ評価、推論計測の基盤）。
- ベンチマーク局面の実データと、閾値の実測による見直し（#201）。
