# 防御性能 Metrics v1

- 目的: 勝率以外に、大きな悪手の割合・破滅的な悪手を含む対局の割合・負けた対局の生存手数・引き分け率で防御性能を測る指標と、その集計レポートを定めます。
- 状態: 実装済み（v1）。4 指標と補助指標 2 つの計算・集計レポート・指標の差分を求める口・テストは完成しています。対局データの生成と、差分から改善を判定する規則は未実装です（後述の「未実装（依存）」）。
- 最終確認日: 2026-12-25
- 関連: [defense_metrics.py](../../tools/defense_metrics/defense_metrics.py)、[defense_metrics_test.py](../../tests/defense_metrics_test.py)、[リーグ多様性メトリクス](LEAGUE_DIVERSITY_METRICS.md)、[ISSUES_73-6 の #72 項](../ai_catalog/ISSUES_73-6.md)

> **この文書は日本語正本（canonical document）です。** 指標の定義については、この日本語版を正として扱います。

## 要約

`tools/defense_metrics/defense_metrics.py` は、対局記録の list から 4 つの防御性能指標（`major_blunder_rate`・`catastrophic_rate`・`survival_length`・`draw_rate`）と、補助指標の `loss_rate`（敗率）・`safe_win_rate`（安全な勝ち切り率）、`n_games` を計算します。`aggregate_report` は同じ結果を Markdown の表にします。`compare_defense_metrics` は、基準と比べる対象の 2 つの結果から指標ごとの差分（比べる対象 − 基準）を返します。改善の判定はしません。標準ライブラリだけを使い、対局の実行や評価値の計算には依存しません。

指標は勝率と別の観点です。勝率が同じでも、大きく評価を落とす手が多い AI は防御性能が低いと読めます。ただし、本書の閾値は実測前の既定値であり、採用や昇格の判定には使いません。

## 目的

Issue #72 の目的は「勝率以外の防御性能を評価できる metrics を実装すること」です。実装範囲は「major blunder rate、catastrophic rate、survival length、draw rate のうち最低 3 つ」で、本書は 4 つすべてを定めます。

## 入力

入力は対局記録 1 件を表す dict の list です。

| フィールド        | 型                             | 意味                                     |
| ------------ | ----------------------------- | -------------------------------------- |
| `result`     | `"win"` / `"loss"` / `"draw"` | 評価対象 AI から見た勝敗                         |
| `plies`      | 0 以上の整数（bool は不可）             | 対局の手数（半手数。両者の着手をそれぞれ 1 手と数える）          |
| `eval_drops` | 整数の list                      | 各手の評価値の悪化量（cp）。指した側から見て、指す前後の評価値が下がった量 |

- `eval_drops` の負の値（評価が上がった手）は 0 に丸めます。
- 入力が不正な場合は `ValueError` を送出します。bool は整数として扱いません。
- 悪化量の評価値の単位は cp（センチポーン）です。

## 指標の定義

| 指標                   | 定義                                        | 0 件・該当なしの扱い                 |
| -------------------- | ----------------------------------------- | --------------------------- |
| `major_blunder_rate` | 全対局の全手のうち、悪化量が `major_cp` 以上の手の割合         | 手が 0 件なら 0.0                |
| `catastrophic_rate`  | 悪化量が `catastrophic_cp` 以上の手を 1 手でも含む対局の割合 | 対局が 0 件なら 0.0               |
| `survival_length`    | 負けた対局の `plies` の平均（手数）                    | 負けが 0 件なら `None`（レポートでは「-」） |
| `draw_rate`          | 引き分けた対局の割合                                | 対局が 0 件なら 0.0               |
| `loss_rate`（補助）   | 負けた対局の割合（敗率）                              | 対局が 0 件なら 0.0               |
| `safe_win_rate`（補助） | 勝った対局のうち、悪化量が `major_cp` 以上の手を含まないものの割合 | 勝ちが 0 件なら `None`（レポートでは「-」） |

`n_games` は入力の対局数です。

## しきい値と既定値

| 引数                | 既定値  | 根拠                                                                                                                             |
| ----------------- | ---- | ------------------------------------------------------------------------------------------------------------------------------ |
| `major_cp`        | 300  | 既存の「評価の急落」の閾値（[BAD_MOVE_LABEL_GENERATOR_V1](../training/BAD_MOVE_LABEL_GENERATOR_V1.md) の `eval_drop_threshold_cp`）と同じ値に揃えました。 |
| `catastrophic_cp` | 1000 | 仮の値（#72）。`major_cp` の約 3.3 倍ですが、既存文書に破滅的な評価値の実測値が無いため、この値は採用判定に使わず、同一条件の対局で実測してから見直します。                                                  |

- 両方とも 0 以上の整数です。負の値は `ValueError` になります（全手が悪手と数えられてしまうため）。
- `safe_win_rate` は `major_cp` を使います。勝ちが 0 件のときの `None` は、割合を 0.0 と書くと「安全に勝ち切れなかった」と誤読されるため選びました（退けた案: 0.0）。
- 0 は許可します。その場合、悪化量が 0 以上のすべての手が数えられます。
- 閾値を変えた時の結果は、引数で指定して比べます。既定値を文書やコードで書き換えることはしません。

## 集計レポート

`aggregate_report(games, major_cp, catastrophic_cp)` は次の形の Markdown を返します。

- 見出し「## 防御性能 Metrics v1」
- 対局数と閾値の行
- `n_games`・4 指標と補助指標 2 つを並べた表（割合は小数 4 桁、`survival_length` は小数 1 桁）

レポートは 1 つの対局記録の list から作ります。複数の AI を並べる比較の表は v1 の範囲外です。

## 検証

`tests/defense_metrics_test.py`（標準ライブラリの unittest、9 件）で次を確かめます。

- 空入力では全指標が既定値になること。
- 対局 3 件の手計算の期待値（major 2/9、catastrophic 1/3、survival 40.0、draw 1/3）と一致すること。
- 補助指標の敗率と安全な勝ち切り率が手計算と一致し、勝ちが 0 件のとき `safe_win_rate` が `None` になること。
- しきい値を変えた時の結果（major_cp=1000 で 1/9、catastrophic_cp=300 で 2/3）。
- 負の悪化量が 0 に丸められること、手が 0 件の対局を扱えること。
- 不正な入力と負・非整数のしきい値で `ValueError` になること。0 のしきい値は許可されること。
- 集計レポートに 4 指標と補助指標の名前が含まれること。
- 比較の差分が手計算と一致し、片方が None の指標が None になること。不正な入力で `ValueError` になること。

### 比較の口（compare_defense_metrics）

- 入力: 基準の `defense_metrics` の戻り値（`baseline`）と、比べる対象の戻り値（`candidate`）。
- 出力: `COMPARED_KEYS`（`major_blunder_rate`・`catastrophic_rate`・`survival_length`・`draw_rate`・`loss_rate`・`safe_win_rate`）ごとの差分（`candidate − baseline`、float）。
- どちらかが None の指標は差分も None です。`n_games` は比べません。
- 符号の意味（敗率は下がるほど良い等）と、改善の判定は呼び出し側または後続の設計で決めます。この関数は判定をしません。

実行は `python3 -I tests/defense_metrics_test.py` です。CMake の ctest `defense_metrics_test` にも登録しています。

## Issue #72 の完了条件との対応

| 完了条件             | 状態       | 実装・テスト                                        |
| ---------------- | -------- | --------------------------------------------- |
| 3+ metrics       | 完了（4 指標＋補助 2 指標） | `defense_metrics`、テストは `test_known_values`・`test_loss_and_safe_win_rate` など |
| aggregate report | 完了       | `aggregate_report`                            |
| tests            | 完了（9 件）  | `tests/defense_metrics_test.py`               |

## 未実装（依存）

依存先の Issue 番号は本文に書かれていないため、関連 Issue の #15 を依存先として書きます。対局データを出す仕組みの Issue 番号は未確定です。

- 対局記録の生成（対局ごとの `result`・`plies`、手ごとの `eval_drops` の出力）: 未実装（依存: #15 の対局データ出力、番号は未確定。解析記録は [ANALYSIS_RECORD_V1](../training/ANALYSIS_RECORD_V1.md) を参照）。
- 同一条件の未学習評価との比較による改善判定（採用条件）: 差分を求める口（`compare_defense_metrics`）は実装済みです。判定規則（どの指標をどの向きに、どの幅で比べて「改善」とするか）は未実装です（依存: #15 の対局データと、実測に基づく閾値の確定。閾値は仮の値を置かず、実測後に定義します。#72）。
- 安全な勝ち切り率の実データでの値: 関数は実装済み（`safe_win_rate`）。実際の対局記録での値の算出は未実装（依存: #15 の対局データ）。
- `catastrophic_cp` の実測に基づく確定: 未実装（依存: #15 の対局データ）。
