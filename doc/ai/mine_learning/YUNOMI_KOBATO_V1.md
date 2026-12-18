# 湯のみコウモリ v1

- 目的: 湯のみコウモリの親ページとして、Issue #57（経路つき候補評価の最小実装）と Issue #58（経路つき学習sampleとexporter）の完了条件を、実装の場所に対応づけます。
- 状態: v1（#57 は最小実装、#58 は既存実装を確認）
- 最終確認日: 2026-12-18
- 関連: [経路つき候補評価 v1](PATH_AWARE_EVALUATOR_V1.md)、[経路履歴 v1](PATH_HISTORY_V1.md)、[Training Sample v1](../../training/TRAINING_SAMPLE_V1.md)、[欠落リスト](../../development/gap_lists/yunomi-bat.md)

## 要約

湯のみコウモリは、同じ盤面でも至った経路（着手列）を特徴として使うAIです。経路履歴（PathHistory）を失わずに学習sampleとして保存し（#58）、現在局面と経路から候補手を順位づける最小の評価器を持ちます（#57）。評価器は学習器の統計を情報源とし、統計が無ければ入力順のまま返す退避を持ちます。

## 目的と範囲

- 到達目標: 経路を使って候補手の評価を行い、経路付きの学習資産を保存します。
- 今回の範囲: 評価器の入出力、情報源の順、空モデルの退避、学習sampleの形式と書き出し、実行口（CLI）。
- 対象外: リーグへの組み込み、USI エンジンへの接続、Dataset Pool への登録（[Dataset Registry v1](../../training/DATASET_REGISTRY_V1.md) の範囲）、採用条件の実測。

## 完了条件と実装場所

### #57 Path-aware candidate evaluator 最小実装

| 完了条件 | 実施 | 実装場所 | テスト |
| --- | --- | --- | --- |
| evaluator | 実施 | `tools/path_evaluator/include/kadoka/path_evaluator/path_evaluator.hpp`（`PathAwareEvaluator::evaluate`） | `path_evaluator_test` |
| path input | 実施 | `PathAwareEvaluator::evaluate` の入力 `PathHistory`（現在局面と保持着手列）。`TrainerModelSource::lookup` が経路つきのkeyを作る | `path_evaluator_test`（経路が違えば `trainer_position` へ退く） |
| fallback | 実施 | `PathAwareEvaluator::evaluate` の情報源の順（`trainer_history`、`trainer_position`、空は `empty` と一様な評価値） | `path_evaluator_test`（空モデル、未学習局面） |
| tests | 実施 | `tests/path_evaluator_test.cpp` | `path_evaluator_test` が全件成功 |

補足: 実装範囲の history feature hook は `PathFeatureSource`、candidate ranking は `evaluate` の降順並べです。評価値の式と仮の係数は [経路つき候補評価 v1](PATH_AWARE_EVALUATOR_V1.md) を参照してください。

### #58 経路付き学習Sample形式とexporter

| 完了条件 | 実施 | 実装場所 | テスト |
| --- | --- | --- | --- |
| sample schema | 既存実装を確認 | `tools/training_sample/include/kadoka/training_sample/training_sample.hpp`（`TrainingSample`、`kSchemaVersion = 1`） | `training_sample_test` |
| exporter | 既存実装を確認 | `training_sample.hpp` の `export_json_lines`（`tools/training_sample/src/training_sample.cpp`） | `training_sample_test`（exporter の項目） |
| round-trip tests | 既存実装を確認 | `tests/training_sample_test.cpp`（`test_round_trip`、`test_path_history_identity`、`test_exporter`、`test_json_lines_stream`） | `training_sample_test` |

補足: Issue 本文の「Dataset Poolへ保存」は、設計上の [Dataset Registry v1](../../training/DATASET_REGISTRY_V1.md) の範囲です。#58 の完了条件（sample schema・exporter・round-trip tests）には含まれないため、この親ページでは対象外としました。

## 未了（Issue 番号つき）

- #57 採用条件の実測（同一条件の未学習評価で、経路寄与・棋力が改善するか）と閾値の定義。
- #57 平滑化の係数（仮の値 1.0）の見直し。
- #57 評価器の USI エンジンへの接続（実際の指し手選択への組み込み）。
- #58 Dataset Pool への登録を完了条件に含めるか。本文と設計書の範囲の食い違いを、Issue 側で決めます。
