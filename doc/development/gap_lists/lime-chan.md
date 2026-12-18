# 欠落リスト: トレーニングセンターのライムちゃん（#310）

- 目的: Issue #310 の完了条件と設計にあって未実装の項目を、完了条件ごとに一覧にします。
- 最終確認日: 2026-12-18
- 状態: 未承認（承認欄は空。主担当が Issue 本文と設計を確認して日付を書く）
- 対象: Issue #310（親 #205、関連 #16 #302）。参照: #217（履歴付き局面）、#498（実装接続仕様）、#428（League 学習）、#443（賢者メリースライム）
- 基準: origin/main の commit 7bfdc14。Issue 本文は `gh api repos/tomiya7688/Kadoka-shougi-ai/issues/310 --jq .body` で全文を読んだ。
- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の 14 番。手順 3 の欠落リスト。

## 1. 完了条件の表（実装前の状態）

| 完了条件 | 設計の根拠 | 実装前の状態 |
| --- | --- | --- |
| 公式AI manifest | 「ライムちゃん自身のBase AI」 | 未実装 |
| failure schema / taxonomy | 「Failure taxonomy」「Dataset schema」 | 未実装（`doc/training/BAD_MOVE_LABEL_GENERATOR_V1.md` に #310 の利用者としての記載のみ） |
| root-cause analysis | 「Failure Analyzer」「Failure Cluster / Root Cause」 | 未実装 |
| hard-negative mining | 「Hard-negative Mining」 | 未実装 |
| adversarial position generation | 「Adversarial Generator」 | 未実装 |
| focused retraining loop | 「中核ループ」「自動Scientific Loop」 | 未実装 |
| regression suite / Hall of Fame | 「Catastrophic Forgetting防止」 | 未実装 |
| held-out generalization gate | 「Generalization Gate」 | 未実装 |
| catastrophic forgetting監視 | 「Catastrophic Forgetting防止」 | 未実装 |
| exploiter generation | 「Exploiter generation」 | 未実装 |
| automatic curriculum | 「Curriculum」 | 未実装 |
| AI Pool / League A/B | 「自動Scientific Loop」「評価」 | 未実装（League 対局の実行経路は未接続。`tools/league_learning/adoption_gate.py` が採用判定の既存部品） |
| Training Center artifact共有I/F | 「トレーニングセンター機能」 | 未実装 |
| checkpoint/versioning | 「ライムちゃん自身のBase AI」（変更履歴・ablation） | 未実装 |
| 賢者メリースライムExpert/feedback I/F | 「賢者メリースライムとの関係」（#16 へ接続） | 未実装 |
| 汎用Failure-driven Presetとの分離 | 「二層構造」（#302） | 未実装（#302 の Preset 実装も未着手） |

## 2. 未確認の項目

- 「実装着手仕様 v2」「実装詳細 v3（#498 #500）」の初期値・内部型は「提案、実装前に承認・既存コード照合を行う」と書かれている。承認者は未確定のため、値は仮値として Issue 番号を付けて置く。
- #16 と #443 のどちらを賢者メリースライムの Expert I/F の正本とするかが未確定（`doc/development/gap_lists/yuki.md` にも同じ指摘あり）。本実装は #16 の記述に従う。
- Core adapter（合法手生成・探索を C++ の `kadoka::shogi::Engine` から呼ぶ層）は、Python 側から使える合法手生成が無いため、注入する関数として扱う。実際の接続は未確認。
- Registry（#16 の participant registry）と固定条件の League 対局の実行経路は、本 Issue の範囲で接続しない。

## 3. 設計にあるが未実装（Issue 番号つき）

- 公式 AI manifest の実体（#310）
- 失敗記録の保存と検査（#310）
- 根本原因の候補（#310）、`earliest detectable mistake`（#310）
- hard-negative の優先度（#310）
- 合法手による近傍・対称変換・探索による敗率最大化（#310）
- exploiter の生成仕様（#310）
- curriculum の比率調整（#310）
- regression suite、Hall of Fame、忘却監視（#310）
- generalization gate（5 集合）と same-compute A/B の判定（#310）
- focused retraining loop の 1 周期（#310）
- Training Center artifact の I/F と消費側の選択（#310）
- checkpoint の版管理と ablation の記録（#310）
- 賢者メリースライム Expert の要求と応答 I/F（#310、#16）
- 汎用 Preset（#302）との分離の検査（#310、#302）
