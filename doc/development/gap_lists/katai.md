# 欠落リスト: katai

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 確認日: 2026-12-18

- 基準: origin/main（`git fetch -q origin` 後）。Issue は `gh api repos/tomiya7688/Kadoka-shougi-ai/issues/<番号>` で確認。

- 注記: 下の「実装」は `git grep origin/main` で確認したもの。設計書の対応は `doc/ai_catalog/ISSUES_202-74.md` の記載（2026-12-17 確認）とも照合した。
- 2026-12-18 更新（#200）: 第1段を実装。RiskSearch（最悪・CVaR）、Score Fusion（汎用 WeightedFusion）、least-bad、USI 統合、決定性検査を接続。設計は [KATAI_FULL_ENGINE_V1](../../ai/KATAI_FULL_ENGINE_V1.md)。未了は下表の「未実装」と「依存」の行。2026-12-18 追記（#200・#201）: 辞書順選択（#379）、強制勝ち、seed の USI と manifest 保存、AI Package、participant 登録と league 対局カード、防御 Profile と gate を実装。2026-12-18 追記（#201・第5段）: benchmark の種類の追加、対局記録（千日手率・生存手数）と汎用 gate への接続を実装。形式と残件は本リストの 6 節と doc/ai/KATAI_FULL_ENGINE_V1.md の 5・6 節。BadMoveEvaluator（#15）は未実装のため、unsafe_loss（仮の値 #200）で代用。

## 1. #200 完了条件ごとの照合

| 項目                       | Issue                                                                            | 設計書                                                                                  | 実装                                                                              | 状態       |
| ------------------------ | -------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------ | ------------------------------------------------------------------------------- | -------- |
| 1局通して対局可能                | #200                                                                             | 未作成                                                                                  | 未実装。Katai 向けの Engine 構成は無い                                                      | 未実装      |
| #15 evaluator接続          | #15（BadMoveEvaluator I/F）、#198（学習Evaluator）                                      | #15 本文に概念API。doc/training/BAD_MOVE_LABEL_GENERATOR_V1.md は教師候補の生成で、Evaluator の設計ではない | 未実装（`BadMoveEvaluator` の grep は該当なし）                                            | 未実装      |
| RiskSearchStrategy接続     | #15 は部品として「実装済み」と記載。Katai 接続は #200                                               | doc/training/RISK_SEARCH_STRATEGY_V1.md（BadMoveEvaluator 接続は対象外と明記）                  | tools/risk_search/include/kadoka/risk_search/risk_search_strategy.hpp（部品のみ）     | 部品あり・接続未 |
| Score Fusion接続           | #199（Katai 用 Badness/Risk/Collapse 統合）。汎用は #73                                   | doc/training/SCORE_FUSION_V1.md（汎用 I/F と加重平均。賢者組込は対象外）                               | tools/score_fusion/（汎用のみ）。Katai 用 fusion は無い                                    | 部品あり・接続未 |
| least-bad fallback       | #15（safety / least-bad helper の完了条件）、#379（全候補危険時に接続）、#300（unsafe 時の fallback 戻し） | 設計書は未作成（#15・#379 の catalog 記載）                                                       | 未実装。tools/move_selector の FallbackSelector は「手を返さない時の代替」で、least-bad 選択ではない      | 未実装      |
| USI統合                    | #200、#498（実装接続の設計レビュー）                                                           | doc/specifications/KADOKA_USI_ENGINE.md（合法手のみを返す USI エンジン）                           | engine/src/usi.cpp、tools/usi_engine/main.cpp（合法手返却のみ。Katai 未接続）                 | 未実装      |
| AI Package化              | #200                                                                             | 未作成。基盤は doc/specifications/AI_PACKAGE\_\*.md                                         | 未実装                                                                             | 未実装      |
| league participant化      | #200、#498                                                                        | 未作成。名簿は doc/development/FIRST_LEAGUE_ROSTER.md（名前のみ）                                 | tools/kadoka_best/include/kadoka/best/participant_registry.hpp は基盤のみ。Katai 登録なし | 未実装      |
| deterministic smoke test | #200                                                                             | 未作成                                                                                  | 未実装（Katai 向けの smoke・fixture は無い）                                                | 未実装      |
| doc                      | #200                                                                             | 未作成                                                                                  | —                                                                               | 未作成      |

- 実装ビルドキュー: doc/development/AI_BUILD_QUEUE.md で順 1・担当「未割当」・状態「未着手」。

## 2. 設計にあるが未実装（Issue 番号つき）

| Issue | 内容                                                                                | 設計書                                                | 実装                                                                        |
| ----- | --------------------------------------------------------------------------------- | -------------------------------------------------- | ------------------------------------------------------------------------- |
| #15   | BadMoveEvaluator 共通 I/F（badness / risk / collapse / confidence、[0,1] 固定、合法手ごとに1件） | #15 本文                                             | 未実装                                                                       |
| #15   | safety / least-bad selection helper、全候補 unsafe 時の least-bad                       | #15 本文（catalog 記載）                                 | 未実装                                                                       |
| #198  | 学習 BadMoveEvaluator と悪手教師データ生成                                                    | doc/training/BAD_MOVE_LABEL_GENERATOR_V1.md（生成側）   | 未実装（BadnessHead 等の grep 該当なし）                                             |
| #199  | Katai 用 Badness / Risk / Collapse Score Fusion                                    | 読了（Issue 本文を確認）                                    | 未実装（汎用の tools/score_fusion/ のみ。Katai 用は無い）                                |
| #379  | 辞書順目的関数（LexicographicObjective、loss-risk → win-conversion → opponent-pressure）    | 設計書未作成（関連 doc/training/AUTO_TUNING_STRATEGY_V1.md） | 未実装                                                                       |
| #201  | 防御性能ベンチマークと Champion 昇格 Profile（#200 採用条件の基準）                                     | 読了（Issue 本文を確認）                                    | 未実装（Katai 用 Profile は無い。汎用の tools/defense_metrics/defense_metrics.py は別物） |
| #498  | 全公式AIの接続仕様レビュー（承認欄は未承認）                                                           | #498 本文                                            | 設計レビューのみ。実装なし                                                             |

## 3. #200 本文の内容で、完了条件に無いもの（Issue 番号つき）

- 「統合」節の Model Hub metadata、time-control / cancellation、evaluator / risk / fusion 設定の再現性（#200）。完了条件に項目が無い。
- 「randomizer 利用時は seed を manifest へ保存」（#200）。完了条件に項目が無い。
- 設計深化案の「相手ミス検出と勝ちへの変換を独立モジュール化」（#200）。完了条件・担当が無い。
- v3 節の「勝機検証」段（#200 の基本パイプラインには無い）。

## 4. 本文の矛盾・未確定（Issue 番号つき）

1. 処理順の不一致（#200、#379）: #200 の基本パイプラインは「unsafe filtering → safest / least-bad → 任意の normal value tie-break」。#200 v3 は「安全集合 → 勝機検証 → 選択」。#379 は「負けない > 勝つ > 相手に判断を要求」の辞書順。勝ち手をどの段で使うかが3つの節で一致しない。
2. 目的の不一致（#200、#379）: #200 の AI 目的は「防御特化を保ち安全に勝ち切る」だが、原則は「最善手最大化ではなく危険手除外が主目的」。勝ち切る段（win conversion）は #200 の完了条件に無く、#379 にだけある。
3. 採用する Fusion の不一致（#200、#199、#73）: #200 は「Score Fusion 接続」とだけ書く。汎用の SCORE_FUSION_V1 を使うか、Katai 専用（#199）を作るかが未確定。
4. Evaluator の依存順（#200、#15）: #200 の Parent は #15 で、完了条件に「#15 evaluator 接続」がある。#15 は open で BadMoveEvaluator が未実装。どちらを先に完了させるかの記述が無い。
5. seed の保存先（#200、#498）: #200 は「seed を manifest へ保存」。#498 は「SearchResult に未存在の seed / cancel / version を勝手に追加しない」。保存先と実装面の方針が未確定。
6. 承認（#200、#498）: #498 の欠落表は主担当の承認待ち（未承認）。#200 の v3 節も「既存確定仕様と承認手順を優先。内部型・閾値は提案」とあり、閾値は未定。
7. 採用条件の閾値（#200、#201）: #200 の採用条件は「閾値は実測後に定義する」。#201 の Profile が未定義のため、判定基準を決められない。
8. 「doc」完了条件の対象（#200）: 設計書の所在（canonical doc の場所・名前）が本文に無い。doc/README.md にも Katai の Full Engine 設計書は無い。

## 5. 未確認

- 読了（Issue 本文を確認）: #199・#201・#300・#379 の本文を読んだ。いずれも本文に個別設計書の所在は書かれておらず、個別設計書は未確認のまま。
- 読了（コード確認）: #15 の「実装済み」部品（RiskSearch・MoveSelector）の呼び出し経路。Katai 向けの呼び出しは無く、RiskSearch は tools/specialty（fear_state）とテストから、MoveSelector は tools/opening_provider から使われている。
- 学習データの方針（外部棋譜・大量生成・自己対局の配分）は #200 の範囲外。このリストには含めていない。決定事項は `doc/development/USER_DIRECTIVES.md` の D-46〜D-48 を正本とする。

## 6. #201 の残件と決めた形式（2026-12-18）

- 対局記録の形式（決定）: 開始局面（空なら平手）、先手から順の USI の指し手列、先手視点の結果、評価対象が先手だったか（GameRecord）。非合法手は拒否。
- 千日手率（決定）: 終局局面が同一局面の4回目の対局数 / 対局数（shogi::adjudicate_repetition に従う）。未測定は空。
- 生存手数（決定）: 記録した全対局の指し手数の単純平均。未測定は空。
- 勝敗の内訳（決定）: 評価対象の視点で、勝ち・負け・引き分け（MatchTally）。Elo もこの内訳から求める。
- Champion gate への接続（実装）: to_evaluation_summary（対局数・内訳・測定済みの指標）→ make_katai_gate_input（対局数の下限、得点率を主、危険手率と壊滅率は悪化禁止）→ evaluate_champion_gate。rating は呼び出し側が与える。
- benchmark の種類（実装）: 王手が続く・一見安全だが反駁がある・勝勢だが踏み込みに危険を追加（計8局面）。各局面は既存の合法手判定と選択結果で確かめ、テストで検査する。
- 未了（#201）: gate の閾値（最少対局数、最少得点率 0.5、最少測定数）の実測。過剰防御率と千日手率の絶対値の上限（汎用 gate は悪化幅のみ）。
- 未了（#201）: league 側で GameRecord を集めて回す実対局（USI 起動、時間管理は共通部分の依存）。
- 依存: #15 の BadMoveEvaluator（unsafe_loss の仮の値 #200 を置き換える）。OS 固有の sandbox backend（ai_package の拒否の強制）。

## 承認

- 承認日: （未承認）
