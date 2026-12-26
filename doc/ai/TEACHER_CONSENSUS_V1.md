# 教師候補手の異尺度集約と欠損監査 v1

- 目的: 複数の教師（評価器）の候補手評価を、尺度（cp・mate・WDL）を混ぜずに教師内順位・尺度別regret・合意度へ変換する仕様を定めます。
- 状態: 一部実装（コア集約と試験は実装済み。既存relabelingとの比較は未実装）
- 最終確認日: 2026-12-26
- 関連: [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md)、[悪手ラベル生成器 v1](../training/BAD_MOVE_LABEL_GENERATOR_V1.md)、Issue #563

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

教師候補手の集約は、教師ごとの評価値を生平均せず、次の3つだけで比較します。

- 教師内順位: 教師ごとに候補手を並べた順位です。同点は同順位にします。
- 尺度別regret: 教師内の最良値との差です。尺度の単位（cp・mate の写し値・WDL）のまま記録し、尺度を跨いで足しません。
- 合意度: 失敗していない教師のうち、1位集合に最も多く入った候補手を合意候補とし、その教師数の割合です。

評価欠損（候補の値が無い）と教師の失敗（評価全体が無い）は区別し、どちらも0で埋めません。失敗した教師は合意度の分母に入れません。教師の並び順は結果の意味を変えません。

## 入力と出力

- 入力: `ConsensusInput`（`candidate_count`、`teachers`）。各教師は `TeacherColumn`（`teacher_id`、`scale`、`failed`、候補手の添字順の `values`）です。`values` の `nullopt` は評価欠損を表します。
- 出力: `ConsensusReport`（教師ごとの `TeacherResult`、`consensus_candidate`、`evaluated_teachers`、`failed_teachers`、`agreeing_teachers`、`agreement`）です。
- 尺度（`ScaleKind`）は `cp`（センチポーン、大きいほど良い）、`mate`（手番側の大きいほど良い値に写したもの）、`wdl`（0以上1以下、大きいほど良い）の3種です。
- 関数: `build_teacher_consensus(const ConsensusInput&)` は入力を変更せず、`invalid_argument` で不正入力を拒否します。

## 検証規則

- 候補手数は1以上、教師は1件以上、教師IDは空でなく入力内で一意です。
- 各教師の `values` の長さは候補手数と一致し、値は有限であること。`wdl` は0以上1以下であること。
- 失敗教師（`failed`）は、全候補が欠損であること。値を1つでも持つと拒否します。

## 完了条件の状況

| 完了条件 | 状況 | 根拠 |
| --- | --- | --- |
| cp・詰み・WDLを生平均せず、教師内順位と尺度別regretを記録する | 実装済み | `tests/teacher_consensus_test.cpp` の cp・mate の試験 |
| 評価欠損と失敗を区別し、合意度を計算する | 実装済み | 欠損・失敗の試験、合意と同数の試験 |
| 詰み評価・同点・欠損・教師順序入替の fixture | 実装済み | 同試験ファイルの各 `test_*` 関数 |
| 既存 relabeling との比較（固定 seed） | 未実装（依存: 比較に使う再評価データの生成。Issue番号は未確認） | 既存の [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md) は教師ごとの行を保持するだけで、集約は行わない |
| 既存API・ルールとの互換性の確認 | 実装済み | 追加は独立した静的ライブラリと試験のみ。既存ファイルのAPIは変更しない |
| 性能改善の実測 | 未実装（依存: 既存relabelingとの比較） | 実測対象が未確定のため判断しない |

## 既存機能との関係

既存の Multi-engine Relabeling v1 は、各AI結果を独立した行として保持し、集約しません。本仕様の集約は、その行を入力にした後段の分析として使います。既存機能と重複する集約は追加していません。

## 未決事項

- 固定 seed の比較で用いる教師データと、比較の判定基準は未決です（依存: 再評価データの生成）。
- mate の写し方（手番側の大きいほど良い値への変換）は呼び出し側が決めます。
