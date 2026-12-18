# 欠落リスト: yunomi-bat

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: Issue #57（Path-aware candidate evaluator 最小実装）、Issue #58（経路付き学習Sample形式とexporter）

- 基準: origin/main（`git fetch -q origin` 後）。GitHub は REST（`gh api repos/tomiya7688/Kadoka-shougi-ai/issues/<番号>`）で取得。

- 注意: 実行テストは未実施。テストの有無は `tests/` の存在と関数名の grep で確認した。

## 1. 完了条件の表

| 項目                              | Issue | 設計書                                                                  | 実装                                                                                                                         | 状態                                                |
| ------------------------------- | ----- | -------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------- |
| evaluator（候補手評価の I/F）           | #57   `doc/ai/mine_learning/PATH_AWARE_EVALUATOR_V1.md`（2026-12-18 作成）| `tools/path_evaluator/`（`PathAwareEvaluator`）                                                                                       | 読了（Issue 本文を確認）／実装済み（#57 最小実装）                              |
| path input（現局面＋PathHistory の入力） | #57   | `doc/ai/mine_learning/PATH_HISTORY_V1.md`（履歴の保存と復元のみ）                | `ai_package/include/kadoka/ai_package/path_history.hpp` の `PathHistory` は存在。評価器への入力経路は無し                                   | 読了（Issue 本文を確認）／未実装（履歴部品のみ）                       |
| fallback（空モデル時の退避）              | #57   | 未作成                                                                  | 未実装                                                                                                                        | 読了（Issue 本文を確認）／実装済み（#57 最小実装）                              |
| tests（#57 用）                    | #57   | `PATH_HISTORY_V1` の「確認」節は履歴の試験のみ                                     | `tests/path_history_test.cpp` は履歴のみ。評価器のテストは無し                                                                             | 読了（Issue 本文を確認）／実装済み（#57 最小実装）                              |
| sample schema                   | #58   | `doc/training/TRAINING_SAMPLE_V1.md`（schema 節）                       | `tools/training_sample/include/kadoka/training_sample/training_sample.hpp`（`TrainingSample`、`kSchemaVersion = 1`）          | 読了（Issue 本文を確認）／実装済み（上の実装列のパス）。実行結果は未確認（実行テスト未実施） |
| exporter                        | #58   | `doc/training/TRAINING_SAMPLE_V1.md`（書き出し節）                          | `training_sample.hpp` の `export_json_lines`、`tools/training_sample/src/training_sample.cpp`                                | 読了（Issue 本文を確認）／実装済み（上の実装列のパス）。実行結果は未確認（実行テスト未実施） |
| round-trip tests                | #58   | `doc/training/TRAINING_SAMPLE_V1.md`（検証規則）                           | `tests/training_sample_test.cpp` の `test_round_trip`、`test_path_history_identity`、`test_exporter`、`test_json_lines_stream` | 読了（Issue 本文を確認）／実装済み（上の実装列のパス）。実行結果は未確認（実行テスト未実施） |

補足:

- #57 の完了条件は 4 項目すべて未実装。
- #58 の完了条件は 3 項目すべてに実装と試験の痕跡がある。ただし `doc/ai_catalog/ISSUES_73-6.md` の #58 は `[x]` で、Issue は open のまま（矛盾は 3 の節を参照）。

## 2. 設計にあるが未実装（Issue 番号つき）

- #57: evaluator I/F、history feature hook、empty-model fallback、candidate ranking。
  - 本文の実装範囲にはあるが、設計書（`PATH_HISTORY_V1.md`）に評価器の記述が無く、コードも無い。設計未作成のまま実装に入ると I/F が決まらない。
  - 参照: `doc/ai_catalog/ISSUES_73-6.md` の #57 節も「評価器は無し」と記録。
- #58: Dataset Pool への保存（本文「Dataset Poolへ保存できる」）。
  - 本文は保存先として Dataset Pool を挙げるが、`TRAINING_SAMPLE_V1.md` は「Dataset Pool の登録・分割」を対象外（`DATASET_REGISTRY_V1` の範囲）としている。本文と旧設計の範囲が食い違っていた（#58）。設計を本文に合わせ、Dataset Pool の保存・共有を実装した。
- 両 Issue 共通: 採用条件の評価指標（#57: 経路寄与・棋力、#58: 経路再現性・下流効果）と閾値は「実測後に定義」とあり、設計書に閾値も比較条件も無い。

## 3. 本文の矛盾や未確定（Issue 番号つき）

- #58: 本文の「Dataset Poolへ保存」は実装済み（`kadoka_shogi_dataset_pool`、テスト `dataset_pool_test`）。旧設計の対象外記載は削除した。
- #58: Issue は open。カタログ（`doc/ai_catalog/ISSUES_73-6.md`、確認日 2026-12-17）は完了条件を `[x]` にしている。Issue 側の完了判定と、カタログの `[x]` の基準が揃っていない。
- #57: 実装範囲に「history feature hook」「candidate ranking」があるが、完了条件は「evaluator / path input / fallback / tests」で、hook と ranking が完了条件に無い。ranking の出力形式（スコア順か並び順か）も未定。
- #57・#58: 採用条件の「既存本文の優先順位・制約を維持する」は、どの本文・どの制約を指すか特定できない。判定基準として使えない。
- #57・#58: 採用条件の閾値は「実測後に定義」とあり、未確定。非目標（#57「局面のみへの退化」、#58「経路欠落」）を測る指標も閾値が無い。
- #57・#58: 関連 Issue として #17 が挙がっている。#17 は本文を読了（Issue 本文を確認）。`doc/ai_catalog/` に `#17` の記載は見つからず、カタログ見出しは未確認。
- #58: 実装範囲に「model/version」があり、完了条件には無い。設計書（`model_id`・`model_version` 必須）と実装には含まれており、矛盾ではないが完了条件の書き方が不足。

## 4. 次の作業（参考）

- #57 は、先に `doc/ai/mine_learning/` に評価器 I/F の設計書を作る（担当: 設計）。その後に実装へ進む。
- #58: Dataset Pool 保存は完了条件に含めて実装した（#58）。Issue 本文は変更していない。
- `AI_BUILD_QUEUE.md` の湯のみコウモリ行（順 2、担当 未割当、状態 未着手）と、`ISSUES_73-6.md` の #58 `[x]` は、この結果に合わせて更新が必要。

## 5. 実装後の更新（2026-12-18）

- #57: 完了条件 4 項目（evaluator・path input・fallback・tests）を実装した。場所は [経路つき候補評価 v1](../../ai/mine_learning/PATH_AWARE_EVALUATOR_V1.md) と [湯のみコウモリ v1](../../ai/mine_learning/YUNOMI_KOBATO_V1.md) の対応表を参照。
- #57 USI 接続: `kadoka_yunomi_kobato`（`tools/yunomi_kobato/`）で、学習済みモデルがあれば経路つきの手、無ければ αβ 探索で指す。`usi_match` で対局できる。
- #57 採用条件: 未学習版との 100 局（`usi_match`）で測定。棋力は保留（12 勝 12 敗 76 分、95% 区間 [0.4038, 0.5962]）、経路の統計が使えた局面は 1.3%。棋力は事前登録の 0.55 で保留。経路寄与は事前登録の閾値が無いため判定しない。採用条件は未達（依存: 学習器 #428）。
- #57 の残件: 学習器（#428）による学習と、学習データの量を増やした測り直し。平滑化の係数 1.0 は仮の値（#57）。
- #58: 完了条件 3 項目は既存実装を確認し、`training_sample_test` が成功することを確かめた。対局記録から sample を作る `kadoka_yunomi_sample_builder` を追加した。Dataset Pool への保存・検証つき読込・共有は `kadoka_shogi_dataset_pool` として実装した（#58、[TrainingSample v1](../../training/TRAINING_SAMPLE_V1.md)）。
- 依存: 学習器（#428）。共通部分（リーグ対局の時間切れ、駒損と玉の安全度のコマンド）には依存しない。

## 承認

- 承認日: （未承認）
