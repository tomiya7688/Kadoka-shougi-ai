# 欠落リスト: negai

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-28

- 更新: 2026-12-28 に2節の実装順だけを更新した。1節と3節以降は 2026-12-18 時点の記録。現状は [願いの大樹 v1](../../ai/tree/NEGAI_NO_TAIJU_V1.md) を参照する

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 基準: origin/main（`git fetch -q origin` 後）、Issue は REST で取得（2026-12-18 時点）

- 対象: #197 本文の「完了条件」と、子・関連 Issue（#12, #14, #217, #428, #498）

- 注意: 実行テストの結果は未確認。状態は「ファイルの存在と目録（doc/ai_catalog 含む）」からの判定

## 1. 完了条件

| 項目                                               | Issue       | 設計書                                                                   | 実装                                                                                             | 状態                         |
| ------------------------------------------------ | ----------- | --------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------- | -------------------------- |
| PureTreeModel の既存v1形式を壊さない                       | #12（closed） | doc/ai/tree/PURE_TREE_V1.md                                           | tools/pure_tree/include/kadoka/tree/pure_tree.hpp, src/pure_tree.cpp, tests/pure_tree_test.cpp | 部分（実装あり。「壊さない」ことを示す確認は未確認） |
| 空の TreeTrainingBaseModel から再現可能な自己対局学習           | #197, #428  | 未作成（TREE_TRAINING_BASE_V1.md なし）                                      | 未実装                                                                                            | 未実装                        |
| source別統計を保持したまま、異なる Recipe で同じ木を評価              | #197, #14   | 未作成（TREE_SOURCE_STATS_V1.md なし）                                       | Recipe 側のみ: tools/training_recipe（#14 完了）。木の source 別統計: なし                                    | 未実装                        |
| UCT baseline と Tuned strategy を同条件比較             | #197        | doc/training/TREE_SEARCH_STRATEGY_V1.md                               | tools/tree_strategy（UctStrategy, PuctStrategy）。同条件比較の実行・テスト: なし                                | 部分                         |
| autotune が Candidate を生成し評価ゲートで promote/reject   | #197        | doc/training/AUTO_TUNING_STRATEGY_V1.md                               | tools/auto_tuning（Random/Grid）。評価ゲート tools/kadoka_best/champion_gate.hpp は未接続                  | 部分（ゲート未接続）                 |
| 配布物から使用 Dataset・Recipe・探索設定・optimizer・評価結果を追跡    | #197, #14   | doc/training/TRAINING_RECIPE_V1.md, doc/ai/KADOKA_BEST_MANIFEST_V1.md | Recipe/manifest の型はあり。願いの大樹 package（metadata.json 等）: なし                                       | 未実装                        |
| Kadoka best ai と Dataset Pool を共有しても各 Recipe は独立 | #197, #14   | doc/training/DATASET_REGISTRY_V1.md                                   | 未実装（Recipe 独立性の検証: なし。tools/dataset_registry は共有基盤のみ）                                          | 読了（Issue 本文を確認）            |

## 2. 本文の実装順（チェックボックス）の状況

| 項目                                      | Issue      | 設計書                        | 実装                                  | 状態   |
| --------------------------------------- | ---------- | -------------------------- | ----------------------------------- | ---- |
| TreeTrainingBaseModel の責務/API 文書化       | #197       | doc/ai/tree/NEGAI_NO_TAIJU_V1.md | tools/tree_training | 実装済み |
| source別統計形式 v1                          | #197       | doc/ai/tree/NEGAI_NO_TAIJU_V1.md | weighted_view と source_stats.dat | 実装済み |
| PureTreeModel → training base の更新器      | #197       | doc/ai/tree/TREE_TRAINING_BASE_V1.md | apply_training_games, ingest | 実装済み |
| UCT reference search                    | #197       | TREE_SEARCH_STRATEGY_V1.md | UctStrategy                         | 実装済み |
| TunedTreeModel strategy interface       | #197       | TREE_SEARCH_STRATEGY_V1.md | TreeSearchStrategy                  | 実装済み |
| PUCT extension                          | #197       | TREE_SEARCH_STRATEGY_V1.md | PuctStrategy（prior hook あり）         | 実装済み |
| search log → Dataset Registry 連携        | #197, #428 | doc/ai/tree/NEGAI_NO_TAIJU_V1.md | export_search_logs | 実装済み |
| Candidate package 生成                    | #197       | doc/ai/tree/NEGAI_NO_TAIJU_V1.md | write_package | 実装済み |
| autotune optimizer interface + baseline | #197       | AUTO_TUNING_STRATEGY_V1.md | tools/auto_tuning                   | 実装済み |
| Champion/Candidate evaluator            | #197       | doc/ai/tree/NEGAI_NO_TAIJU_V1.md | evaluate_candidate | 実装済み（閾値は仮 #197） |
| 願いの大樹 metadata/package                  | #197       | doc/ai/tree/NEGAI_NO_TAIJU_V1.md | tools/tree_autotune | 実装済み |
| Model Hub 登録                            | #197       | doc/ai/tree/NEGAI_NO_TAIJU_V1.md | register_package（Model Registry） | 実装済み |

## 3. 設計にあるが未実装（Issue 番号つき）

本文の「実装境界」で挙げられた文書・ディレクトリは origin/main に存在しません。

- 文書（未作成・#197）: doc/ai/tree/TREE_TRAINING_BASE_V1.md, TUNED_TREE_V1.md, NEGAI_NO_TAIJU_V1.md, TREE_SOURCE_STATS_V1.md, TREE_AUTOTUNE_V1.md。存在するのは PURE_TREE_V1.md と ALPHA_BETA_SEARCH_V1.md のみ。
- ディレクトリ（未作成・#197）: engines/tree_ai/{pure,tuned}, tools/tree_training, tools/tree_autotune, tools/tree_evaluate。
- 配布 package の中身（#197）: tree.dat, source_stats.dat, search_config.json, tuning_state.json, training_recipe.json, evaluation.json, policy/value の任意補助。実体はなし。
- 学習ループ（#197 の Auto Training 図、#428）: 終局ごと・N局ごとの学習契機、学習前後の同一条件比較、悪化更新の棄却、データセット/チェックポイントの結果への記録は未実装（#428 の完了条件 5 項目すべて未実装）。
- 探索の履歴対応（#197 の共通基盤として #217 を参照）: history-aware SearchRequest の仕様書と legacy adapter はあり。Runtime→Engine の履歴受け渡し、USI の moves 列からの履歴保持、探索からの千日手・連続王手接続は未実装（#217 の未チェック項目）。
- 「出力される木の探索ログ」: 探索ログ（root visit distribution・value・confidence）の出力仕様は本文にあり、読了（Issue 本文を確認）。設計書・実装は見つからず、未実装（#197）。
- 「予算切れ時のログ出力」「resign threshold」「expansion threshold」など本文のチューニング対象の多くは、読了（Issue 本文を確認）。設計書・実装は見つからず、未実装（#197）。

## 4. 本文の矛盾・未確定（Issue 番号つき）

01. **データ源の種類が不一致**: #197 は self / league / external / human_kifu / imported_model の 5 種を挙げる。#14 の TRAINING_RECIPE_V1.md の source_weights は self / external / league / human の 4 キーで、imported_model が無い。human と human_kifu の名称も不一致（#197, #14）。
02. **source weights の置き場所が二重**: #197 は「SearchConfig の source weights により view を作る」とし、#14 は Recipe の source_weights に持たせる。どちらが正本かが未確定（#197, #14）。
03. **昇格の評価指標が未確定**: 完了条件は「Elo/Glicko差 + 信頼区間」。一方、本文の「#428 対応」節は「閾値は実測後に定義」「評価指標候補」と書き、採用条件の数値がない。最低基準の値は未確定（#197, #428）。
04. **分類の不一致**: doc/ai_catalog の分類は「強さ」。本文は「『強いAI』ではなくデータ生成器」と明記。公式 AI として何を強さの対象にするかが未確定（#197）。
05. **Kadoka best ai との境界**: 「集約先になれる」と「リーグ全体への一律逆流はしない」は両立するが、どの条件で Kadoka best ai の生成データを取り込むかの規則が未確定（#197, #14）。
06. **木の内容と探索設定の変更順序**: 「世代ごとに学習フェーズと探索設定チューニングフェーズを分ける」とあるが、フェーズの切り替え条件・周期が未確定（#197）。
07. **「確定仕様」と「提案」の区別**: 本文末尾の「設計深化案」「実装着手仕様 v2」「実装詳細 v3」は未確定の提案と明記されている（既存確定仕様と承認手順を優先）。どの項目が確定かを本文から一意に判断できない（#197, #498）。
08. **依存の順序**: 本文は #217（履歴つき探索）を共通基盤として参照するが、#217 は未完了。探索ログの千日手判定をどこまで依存させるかが未確定（#197, #217）。
09. **公式 Recipe の固定**: 本文は「公式 Recipe は #14 の manifest で固定」とし、一方で「学習データの選択・混合比率は AI ごとに変える」（会話の方針）。両者の関係（公式 Recipe は固定、AI 別 Recipe は別）が本文に明記されていない（#197, #14）。
10. **自己対局・リーグ由来データの学習への入り口**: 本文の学習ループは #428 の学習契機に依存するが、#428 は未実装で、どの契機（終局ごと/N局ごと/リアルタイム）を #197 の初版で使うかが未確定（#197, #428）。
11. **#498 との関係**: #498 は全公式 AI の実装接続仕様・設計欠落レビュー。#197 の「既存基盤への接続」節（#498）と役割が重なる。#498 の結論が出るまで本文の接続方針は確定しない（#197, #498）。

## 5. 確認範囲

- #197 本文、子・関連 Issue（#12 closed、#14/#217/#428/#498 open）の本文は REST で確認。
- 設計・実装の存在は origin/main の git ls-tree / git grep と doc/ai_catalog の記載で確認。テストの実行は未確認。
- doc/ai_catalog は確認日 2026-12-17 の記録で、本ファイルの判定と異なる箇所がある場合は origin/main の実ファイルを正とする。

## 承認

- 承認日: （未承認）
