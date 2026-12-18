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

## 4. 実装後の状態（Issue #310、2026-12-18）

判定は、完了条件 1 件ごとに、コードとテストと実測の有無で付けました。「一部」は、接続点や I/F は作ったが、実体（学習・実対局の規模・Registry）が残るものです。

| 完了条件 | 状態 | 理由と根拠 |
| --- | --- | --- |
| 公式AI manifest | 一部 | manifest の実体と検査は達成。Registry への登録は未達（#16） |
| failure schema / taxonomy | 達成 | `schema.py` のテスト済み |
| root-cause analysis | 一部 | 規則の候補は実装済み。採掘の記録は浅い探索と深い探索の不一致だけを使う |
| hard-negative mining | 一部 | 規則は実装済み。採掘は浅い探索と深い探索の不一致の局面に限る |
| adversarial position generation | 達成 | Core adapter に接続（合法手の近傍、左右反転、探索による採点）。先後反転と駒数の変化は未実装 |
| focused retraining loop | 一部 | `learn.py` で PyTorch により評価項目 6 重みを学習し、再テスト・League・採否・版管理を 2 周期実行した。失敗の再発率は 1.00 から 0.67 に下がったが、held-out の変種は +0.010 で効果は確認できていない |
| regression suite / Hall of Fame | 一部 | 回帰の集合は測定に接続（regression split）。定期の全体ベンチマークは未実行 |
| held-out generalization gate | 一部 | 5 集合の値を学習の前後で測り、held-out の変種（親単位、192 件）も作成した。昇格の実例は無い（判定は reject） |
| catastrophic forgetting監視 | 一部 | old_regression を学習の前後で測った（0.361 から 0.423）。周期ごとの全体ベンチマークは未実行 |
| exploiter generation | 一部 | exploiter を学習し、見つけた局面を次の周期へ足す。exploiter と候補の対局は未実施 |
| automatic curriculum | 一部 | 5 区分のバッチを比率で引き、周期の終わりに成功率で調整する（2 周期で動作）。難易度の上げ下げが起きる長い周期は未実行 |
| AI Pool / League A/B | 一部 | usi_match による実対局と、同一計算量の A/B は接続済み。1 組 20 局で実測（候補 2 勝 8 敗 10 分、判定保留）。200 局（ab_min_games）は未達 |
| Training Center artifact共有I/F | 達成 | `exchange.py` の I/F とテスト。測定の出力を成果物に変換する接続は未実装 |
| checkpoint/versioning | 一部 | 採用した版を `CheckpointLedger` に記録する（版・設定の識別子・変更）。重みの保存ファイルは spec 文字列のみ |
| 賢者メリースライムExpert/feedback I/F | 達成 | `exchange.py` の I/F とテスト（正本は #16。#443 との対応は未確定） |
| 汎用Failure-driven Presetとの分離 | 一部 | manifest の検査と、#302 の接続点まで。汎用 Preset（#302）は未実装 |

詳細と測定値は [設計書](../../ai/LIME_CHAN_V1.md) の「実接続」「未接続の部分」「実測」を参照します。

