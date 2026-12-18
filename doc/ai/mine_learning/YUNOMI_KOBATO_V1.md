# 湯のみコウモリ v1

- 目的: 湯のみコウモリの親ページとして、Issue #57（経路つき候補評価）と Issue #58（経路つき学習sampleとexporter）の完了条件を、実装の場所と判定に対応づけます。
- 状態: v1（#57 は USI エンジンに接続し、採用条件を測定。採用条件は未達。#58 は完了）
- 最終確認日: 2026-12-18
- 関連: [経路つき候補評価 v1](PATH_AWARE_EVALUATOR_V1.md)、[経路履歴 v1](PATH_HISTORY_V1.md)、[Training Sample v1](../../training/TRAINING_SAMPLE_V1.md)、[欠落リスト](../../development/gap_lists/yunomi-bat.md)

## 要約

湯のみコウモリは、同じ盤面でも至った経路（着手列）を特徴として使うAIです。経路履歴（PathHistory）を失わずに学習sampleとして保存し（#58）、現在局面と経路から候補手を順位づける評価器を持ちます（#57）。評価器は学習器の統計を情報源とし、統計が無ければ αβ 探索へ退く USI エンジン `kadoka_yunomi_kobato` として動きます。未学習版との対局で採用条件を測り、今回は満たしませんでした。

## 目的と範囲

- 到達目標: 経路を使って候補手の評価を行い、経路付きの学習資産を保存します。
- 今回の範囲: 評価器の入出力、情報源の順、空モデルの退避、USI エンジン、学習sampleの形式・書き出し・対局記録からの生成、採用条件の測定。
- 対象外: リーグへの組み込み。Dataset Pool への保存と共有は #58 の範囲で実装済み（[TrainingSample v1](../../training/TRAINING_SAMPLE_V1.md)）。

## 完了条件と実装場所

### #57 Path-aware candidate evaluator 最小実装

| 完了条件 | 状態 | 実装場所 | テスト・判定 |
| --- | --- | --- | --- |
| evaluator | 実施 | `tools/path_evaluator/include/kadoka/path_evaluator/path_evaluator.hpp`（`PathAwareEvaluator::evaluate`） | `path_evaluator_test` |
| path input | 実施 | `evaluate` の入力 `PathHistory`（現在局面と保持着手列）。`TrainerModelSource::lookup` が経路つきの key を作る | `path_evaluator_test`、`yunomi_kobato_test`（同じ局面でも経路が違えば `trainer_position` へ退く） |
| fallback | 実施 | 情報源の順（`trainer_history`、`trainer_position`、空は `empty` と一様な評価値）。USI では `alpha_beta` へ退く | `path_evaluator_test`、`yunomi_kobato_test`、`yunomi_kobato_protocol_test` |
| tests | 実施 | `tests/path_evaluator_test.cpp`、`tests/yunomi_kobato_test.cpp`、`tests/yunomi_kobato_protocol_test.py` | 3 件とも成功 |
| 実行できる AI（USI 接続） | 実施 | `tools/yunomi_kobato/main.cpp`（`kadoka_yunomi_kobato`）。`SampleFile`・`Depth`・`MultiPV` を受ける | `yunomi_kobato_protocol_test`。対局は `usi_match` で実施 |
| 採用条件（未学習評価との比較） | 測定済み・未達（依存: 学習器 [#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428)） | 測定の方法と結果は [経路つき候補評価 v1](PATH_AWARE_EVALUATOR_V1.md) | 棋力は保留（12 勝 12 敗 76 分、区間 [0.4038, 0.5962]、事前登録の閾値 0.55）。経路寄与は 1.3%（事前登録の閾値が無いため判定しない） |

補足: 平滑化の係数 1.0 は仮の値です（#57）。順位は係数に依存しないため、実測で決めるのは評価値を他の評価と混ぜる時です（[経路つき候補評価 v1](PATH_AWARE_EVALUATOR_V1.md)）。

### #58 経路付き学習Sample形式とexporter

| 完了条件 | 状態 | 実装場所 | テスト |
| --- | --- | --- | --- |
| sample schema | 既存実装を確認 | `tools/training_sample/include/kadoka/training_sample/training_sample.hpp`（`TrainingSample`、`kSchemaVersion = 1`） | `training_sample_test` |
| exporter | 既存実装を確認 | `training_sample.hpp` の `export_json_lines`（`tools/training_sample/src/training_sample.cpp`） | `training_sample_test` |
| round-trip tests | 既存実装を確認 | `tests/training_sample_test.cpp`（`test_round_trip`、`test_path_history_identity`、`test_exporter`、`test_json_lines_stream`） | `training_sample_test` |

補足: 対局記録から sample を作る `kadoka_yunomi_sample_builder`（`tools/yunomi_kobato/sample_builder.cpp`）を追加し、学習データの生成に使いました（15,490 件）。Dataset Pool（保存・検証つき読込・共有）は `kadoka_shogi_dataset_pool` として実装し、テスト `dataset_pool_test` で確かめました（#58）。

## 依存として残すもの

- 学習器（[#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428)）: リーグの対戦から各AIを学習させる仕組みです。今回の学習は、既存の TrainerV1 の統計を、自己対局の学習sampleから作るだけです。採用条件の達成には、この学習器が必要です。

## 残件

- #57 採用条件: 未達（依存: 学習器 #428）。学習データを増やし、学習器（#428）で学習させてから測り直します。
- #57 閾値: 棋力 0.55 は既存の事前登録の値です。経路寄与は事前登録の閾値が無いため、判定していません（#57）。
