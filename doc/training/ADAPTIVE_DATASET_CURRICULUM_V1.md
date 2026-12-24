# 適応的データ配分（Adaptive Dataset Curriculum）v1

- 目的: 次の学習 batch の source 配分を、固定比率ではなく検証の弱さ・リーグの対戦・不確実性・忘却の信号から決めます。
- 状態: 部分実装（v1）。信号の測定と学習ループへの接続は未実装です（後述）。
- 最終確認日: 2026-12-24

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

学習 batch の source 配分は、次の 3 つを足して作ります。

- 最低 coverage: 全 source へ必ず配る割合。一時的な弱点で他の source を 0 にしないための下限です。
- 無作為監査: 信号に依らず全 source へ一様に配る割合。弱点への過適応を見張るための標本です。
- 適応分: 残りを、信号から求めた需要の比で配ります。1 source の上限（適応分の総量の一定割合）を超えないように配ります。

実装は `tools/learning_core/source_curriculum.py` の `compute_source_distribution` です。標準ライブラリだけで動き、学習器（numpy・torch）には依存しません。

## source 候補

| 識別子                          | 内容                                                            |
| ---------------------------- | ------------------------------------------------------------- |
| `self_play`                  | 自分の AI 同士の対局                                                  |
| `other_vs_other`             | 他の AI 同士の対局                                                   |
| `old_generation`             | 古い世代の AI の対局                                                  |
| `random_or_blunder_avoiding` | 乱択または悪手回避の対局                                                  |
| `hard_position`              | 難しい局面                                                         |
| `rare_archive`               | まれにしか現れない棋譜の保管分                                               |
| `external_data`              | 外部棋譜（正解としては使いません。[教師データの出所](TRAINING_DATA_SOURCES_V1.md) を参照） |
| `relabeled_data`             | 再評価で付け直したデータ                                                  |

データが無い source は、信号の辞書に含めないことで配分から外します。外部データや再評価データが無い期間は、その source を含めません。

## 入力信号

各 source に、次の 4 つを 0 以上 1 以下の正規化済みの値として与えます。正規化は呼び出し側で行います。

| 信号                    | 意味                     |
| --------------------- | ---------------------- |
| `validation_weakness` | 検証データでの誤り率など。大きいほど弱い   |
| `league_matchup`      | リーグの対戦で負けた割合           |
| `uncertainty`         | 予測の不確実性。大きいほど学習の余地が大きい |
| `forgetting`          | 前回より落ちた検証成績の割合         |

## 配分の式

件数を n、最低 coverage を c、監査割合を a、適応分の上限比を r とします。

- 需要: need_s = (w1·弱さ + w2·対戦 + w3·不確実性 + w4·忘却) / (w1 + w2 + w3 + w4)
- 適応分の総量: pool = 1 − n·c − a
- 上限: cap = pool·r
- 配分: share_s = c + a/n + adaptive_s。adaptive_s は pool を need_s の比で配り、cap を超えた分は cap で止めて残りを他へ回した値です。need の合計が 0 なら一様に配ります。

配分の合計は 1 になります。n·c + a > 1 や n·r < 1 の設定は、割合の合計 1 を作れないためエラーにします。

## batch の件数への割り振り

`allocate_batch_counts` は、配分（割合）を 1 batch の整数件数へ最大剰余法で割り振ります。小数部が大きい source から 1 件ずつ足し、同じ小数部のときは ALL_SOURCES の順で決めます。件数の合計は batch_size と必ず一致します。小さい batch では最低 coverage の件数が 0 になりえますが、その下限保証は batch 仕様が決まるまで未実装です（依存: 学習 batch 仕様。Issue #263）。

## 既定値と根拠

| 値                    | 既定値    | 根拠                                                 |
| -------------------- | ------ | -------------------------------------------------- |
| `min_coverage`       | 0.02   | 8 source で合計 0.16。全 source が学習に入る最小の割合として置いた初期値です。 |
| `audit_share`        | 0.10   | 一割を無作為監査に充てる初期値です。過適応の検出用の標本を残します。                 |
| `max_adaptive_ratio` | 0.25   | 8 source で 1 source の適応分は pool の 25% 以下です。         |
| 信号の重み                | 各 0.25 | 4 信号のどれを優先する根拠が無いための等配分です。                         |

既定値は初期値です。学習結果を蓄積して調整します（調整の根拠は未実装。依存: 学習結果の記録）。

## 未実装（依存）

- 4 信号の測定: 検証の弱さは評価の検証結果（依存: [学習器の共通I/F](REFERENCE_TRAINER_V1.md)）、リーグ対戦はリーグ対局の記録（依存: [League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)）、不確実性と忘却は学習中の検証指標（依存: 学習ループの出力）から得ます。これらの測定はまだ無く、本モジュールは信号を受け取るだけです。
- 学習ループへの接続: `tools/learning_core/trainer.py` や `dataset_stream.py` の batch 作成に、配分を渡す処理はまだありません（依存: 上記の信号）。
- 既定値の調整: 学習結果の蓄積が必要です（依存: 学習結果の記録）。
- 再評価候補の抽選（[再評価 Priority Sampler](../ai/RELABEL_PRIORITY_SAMPLER_V1.md)）の無作為監査は、再評価候補の抽選内の機能です。本ページの監査（source 配分の監査）とは別です。

## テスト

`tests/learning_core/source_curriculum_test.py` で次を検査します。

- 配分の合計が 1 になり、全 source が含まれること。
- 信号が全て 0 のとき、配分が一様になること。
- 弱い source の配分が、強い source より大きくなること。
- 最低 coverage と無作為監査の分を、信号が 0 の source も必ず受け取ること。
- 1 source の適応分が上限を超えないこと。
- 件数への割り振りで、件数の合計が batch_size と一致し、最低 coverage の件数が下限を満たすこと。
- 未知の source、空の入力、範囲外の信号、合計が 1 を作れない設定を拒否すること。
