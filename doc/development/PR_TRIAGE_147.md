# PR 整理（Issue #147）: 開いている PR の分類

- 目的: Issue #147（P1 詳細計画）で、開いている PR を merge-ready・fix-needed・dependency-waiting・duplicate に分類した結果を記録します。
- 状態: 記録（2026-12-26 UTC 時点。PR の現状は GitHub と CI を正とします）
- 最終確認日: 2026-12-26

## 要約

- 対象: Issue #147 の完了条件（開いている PR の全件）。2026-12-26 UTC に `state=open` の PR を取得したところ **365 件**で、前回記録（2026-12-24、57 件）から増えています。Issue 本文の起票時 20 件を含め、全件を分類しました。
- 分類の結果: merge-ready **0 件** / fix-needed **365 件** / dependency-waiting **0 件** / duplicate **0 件**（判定順は下の基準に従う。重複候補は注記欄に記載）。
- merge-ready が 0 件の理由: 全 365 件に、最新 CI の失敗（metadata 330 件、build-test 256 件 など）・キャンセル（Sanitizers 系など）・実行中のいずれかがあるため。競合（mergeable=false）は 3 件。
- base: 全件が `main` で、別の作業ブランチを base にした積み上げ PR はありません。PR 本文の「依存するPR」欄に未マージの PR を挙げたものはなく（欄なし 301 件、なし 64 件）、本文中の依存表記で開いている PR 番号を指すものも 0 件です。
- 重複候補: 同じ Issue 番号を別ブランチが扱う組が 16 組（32 件）ありました。タイトルとブランチ名からの機械的な検出で、内容の同一性は未確認です。
- main の最新 commit（db50c94）の CI は、build・CodeQL C++解析・Sanitizers (clang++, g++)・build-test が成功です。
- 本書は分類と根拠の記録のみです。PR へのコメント・マージ・承認・クローズは行いません。

## 分類の基準

| 分類                 | 判定条件（上から順に適用）                                            |
| ------------------ | -------------------------------------------------------- |
| fix-needed         | mergeable が false（main と競合）、または最新 CI に失敗・キャンセル・実行中が含まれる。 |
| merge-ready        | 最新 CI が全件成功し、競合が無い。差分が Issue の範囲内であることを確認した後に限る。         |
| dependency-waiting | PR 本文「依存するPR」欄に、未マージの PR または Issue が書かれている。              |
| duplicate          | 同じ Issue 番号を別ブランチが実装している、または内容が同一である。                    |

- CI は、同じ check 名の最新の実行結果だけを見る（再実行で置き換わった古い結果は使わない）。skipped は成功扱い。
- 注記欄の「重複候補」は、判定順で fix-needed に入った PR にも付けて、後続の整理に残す。
- 「差分が Issue の範囲内」は、PR 本文の「担当 / 編集範囲」欄とブランチ名の Issue 番号で確認する。全 PR のファイル単位の照合は未実施。

## 未解決点

- merge-ready の候補は 0 件のため、差分の Issue 範囲の確認は未実施。CI の再実行で結果が変わった PR は、本書の再取得で判定し直す。
- 重複候補 16 組（32 件）の内容比較は未実施。どちらを残すか、片方を閉じるかは、内容の比較後に判断する。
- metadata と build-test の失敗原因は未調査。原因の切り分けは別作業とする。
- 依存順の処理は、Issue 本文の積み上げ例（#136 → #137 → … → #145）が現在の open 一覧に無いため、この判定では実施できない。
- PR の統合・クローズ・依存の再検証は本書の範囲外。実施は主担当が決め、別の作業として行う。

## 一覧（365 件）

分類と根拠は、GitHub API（読み取りのみ）から取得した PR の base・ブランチ・差分行数・最新 CI 結果を基にしています（取得時点: 2026-12-26 UTC）。

| PR   | 分類         | 件名                                   | 差分（ファイル / +行 / -行）   | 根拠（最新 CI）                                                                                    | 注記         |
| ---- | ---------- | ------------------------------------ | -------------------- | -------------------------------------------------------------------------------------------- | ---------- |
| #526 | fix-needed | Gaka（#370）の残りの完了条件を実装する              | 22 / +2976 / -0      | キャンセル: Sanitizers (g++)                                                                      |            |
| #528 | fix-needed | 大工の血税（#377）の残りの完了条件を実装する             | 12 / +2283 / -0      | キャンセル: Sanitizers (clang++)                                                                  |            |
| #565 | fix-needed | #16 確信度の版付けと停止条件の配線（WIP）             | 16 / +1878 / -4      | キャンセル: build-test, Sanitizers (clang++)                                                      | 重複候補: #706 |
| #569 | fix-needed | #471 公式AIの紹介メタデータと一覧生成（紹介文は一部未作成）    | 6 / +448 / -2        | キャンセル: Sanitizers (g++), Sanitizers (clang++)                                                |            |
| #577 | fix-needed | リーグの収束指標（最善手一致率・top-k重なり）を追加する（#68…  | 6 / +756 / -0        | 失敗: metadata                                                                                 |            |
| #583 | fix-needed | ユーザーモデル E2E の煙試験を追加する                | 3 / +156 / -9        | キャンセル: Sanitizers (clang++)                                                                  |            |
| #585 | fix-needed | リリース前 E2E 実行器を CTest に登録する           | 3 / +41 / -7         | キャンセル: Sanitizers (g++)                                                                      |            |
| #586 | fix-needed | UI Analyzer を配布先の画面まで検査する経路を追加する     | 15 / +1661 / -39     | 実行中: Sanitizers (g++), CodeQL C++解析, build-test, Sanitizers (clang++), metadata, ui-analyzer |            |
| #588 | fix-needed | Issue #203: おばけ まる: 不完全な局所推論で指す in…  | 15 / +2282 / -0      | 実行中: metadata, Sanitizers (clang++), Sanitizers (g++), build-test, CodeQL C++解析              |            |
| #589 | fix-needed | Issue #216: おばけ かどか: 不完全な盤面認識とKado…  | 15 / +2214 / -37     | 実行中: CodeQL C++解析, build-test, Sanitizers (g++), Sanitizers (clang++), metadata              |            |
| #590 | fix-needed | Issue #305: 雪の村の死神ユキムラ: NNUE系高速評価 …  | 6 / +1218 / -0       | 失敗: metadata; 実行中: Sanitizers (g++), CodeQL C++解析, Sanitizers (clang++)                      |            |
| #591 | fix-needed | Issue #308: 真昼のほうき星: Distributiona…  | 10 / +1957 / -0      | 実行中: build-test, Sanitizers (clang++), CodeQL C++解析, metadata, Sanitizers (g++)              |            |
| #592 | fix-needed | Issue #309: 涙のハートゴーレム: CFR / Deep …  | 10 / +1918 / -0      | 実行中: Sanitizers (clang++), Sanitizers (g++), build-test, CodeQL C++解析, metadata              |            |
| #593 | fix-needed | Issue #310: トレーニングセンターのライムちゃん: Fai…  | 7 / +1447 / -0       | 失敗: metadata; 実行中: build-test, Sanitizers (g++)                                              |            |
| #594 | fix-needed | Issue #312: エゴギターマシーン: Gumbel Alph…  | 10 / +2711 / -41     | 実行中: Sanitizers (clang++), Sanitizers (g++), CodeQL C++解析, metadata                          |            |
| #595 | fix-needed | Issue #313: だから僕は将棋をやめた: Expert It…  | 7 / +1846 / -41      | 失敗: metadata; 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build-test          |            |
| #596 | fix-needed | Issue #314: ピピ、ガガガ...ポカン: Retrieva…  | 6 / +1320 / -0       | 実行中: build-test, Sanitizers (g++), CodeQL C++解析, metadata                                    |            |
| #597 | fix-needed | Issue #315: ヒトモドキ: Transformer / G…  | 7 / +1012 / -0       | 失敗: build-test; 実行中: CodeQL C++解析, Sanitizers (g++), metadata                                |            |
| #598 | fix-needed | Issue #316: 神意ゼミの劣等生 ユナ: Privilege…  | 6 / +1680 / -0       | 失敗: metadata; 実行中: build-test, Sanitizers (g++), Sanitizers (clang++), CodeQL C++解析          |            |
| #599 | fix-needed | Issue #318: タダシサノウタ: 合法/違法フィードバックだ…  | 6 / +1520 / -0       | 失敗: build; 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build-test, metadata   |            |
| #600 | fix-needed | Issue #319: 不気味な種: 評価関数そのものを自己合成・進…  | 11 / +1504 / -0      | 実行中: build, Sanitizers (clang++), Sanitizers (g++), CodeQL C++解析, build-test, metadata       |            |
| #601 | fix-needed | Issue #320: Doorsへようこそ: 手作り評価を極力排し…  | 9 / +1474 / -41      | 実行中: Sanitizers (clang++), Sanitizers (g++), CodeQL C++解析, metadata                          |            |
| #602 | fix-needed | Issue #322: あなたはhejkrfikfですか？: 合法手…  | 9 / +1301 / -0       | 実行中: CodeQL C++解析, build-test, Sanitizers (g++), Sanitizers (clang++), metadata              |            |
| #603 | fix-needed | Issue #324: アリの巣: 物理エンジン上の進化するアリ集団…  | 6 / +1471 / -0       | 失敗: metadata, build-test                                                                     |            |
| #604 | fix-needed | Issue #325: 酒酔いアメーバ: 自軍の駒数を増殖させること…  | 1 / +21 / -14        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #605 | fix-needed | Issue #326: 迷宮の入口: 負けない範囲で局面複雑性と相手…  | 7 / +2099 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #606 | fix-needed | Issue #544: Runtime の対話の期限・中断契約を統一   | 15 / +838 / -187     | キャンセル: Sanitizers (g++)                                                                      |            |
| #607 | fix-needed | Issue #547: Dataset Registry の系譜・漏…  | 11 / +1901 / -2      | 失敗: build-test; キャンセル: Sanitizers (g++)                                                      |            |
| #608 | fix-needed | Issue #550: 翡翠山の秘水（Mamba/SSM 型 AI）…  | 12 / +1861 / -0      | 失敗: build-test; キャンセル: Sanitizers (clang++), Sanitizers (g++)                                |            |
| #609 | fix-needed | Issue #554: MTD(f) 探索の純粋候補 pure_mt…  | 9 / +1327 / -0       | キャンセル: Sanitizers (g++), Sanitizers (clang++)                                                |            |
| #610 | fix-needed | muzero の Preset 登録を追加（#221、設定値は仮） …  | 20 / +2175 / -7      | main と競合（mergeable=false）                                                                    |            |
| #611 | fix-needed | MatchClock の時間範囲と累積の境界を検証する (#545)…  | 5 / +318 / -53       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #612 | fix-needed | リーグRatingStoreに対局IDの冪等commitと決定的な並…  | 5 / +465 / -138      | 失敗: build-test, metadata                                                                     |            |
| #613 | fix-needed | データ生成リーグに高速強豪層の参加者設定・quota�� (#549…  | 6 / +734 / -1        | 失敗: build-test, metadata                                                                     |            |
| #614 | fix-needed | RatingStoreの固定ログ再構築と破損検出の回帰試験を�� (…  | 5 / +607 / -138      | 失敗: metadata, build-test; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      | 重複候補: #910 |
| #615 | fix-needed | 命絆 v1: 生態系の中核（Genome・EcoVote・誕生と死亡…  | 6 / +1273 / -0       | 失敗: metadata                                                                                 |            |
| #616 | fix-needed | Who is your father？: 純粋GAの核と設計書を追加…  | 6 / +1382 / -0       | 失敗: metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                                  |            |
| #617 | fix-needed | 泉のクリスタルスライムの学習データ混合を追加す� (#397)      | 12 / +1383 / -0      | 失敗: build, Sanitizers (clang++), build-test, metadata; キャンセル: Sanitizers (g++)               |            |
| #618 | fix-needed | feat: ウィードスライム v0 の ConvNeXt 系盤面 t…  | 8 / +2334 / -41      | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++)                                        |            |
| #619 | fix-needed | リリカルスライムの Board-MobileNet 単体部品と設計書…  | 6 / +1089 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #620 | fix-needed | 将棋打ちのJS v0 の評価器と増分検査を追加する (#412) (…  | 5 / +1018 / -0       | 失敗: build-test, metadata                                                                     |            |
| #621 | fix-needed | Pure Best-First の深さ・消費量の報告と設定 hash…  | 8 / +242 / -16       | 失敗: metadata                                                                                 |            |
| #622 | fix-needed | Pure Thompson: 改訂（#541）の承認欄を未承認に戻す…  | 7 / +767 / -60       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #623 | fix-needed | Tabu Searchの千日手判定・時間確認・深さ制限を改め�� (…  | 6 / +296 / -29       | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #624 | fix-needed | AI手法カタログと Strategy / Trainer 共通 I/…  | 2 / +361 / -19       | 失敗: metadata                                                                                 | 重複候補: #645 |
| #625 | fix-needed | 履歴つき探索の共有契約を設計書にまとめる (#217) (#217)   | 3 / +194 / -23       | 失敗: metadata                                                                                 |            |
| #626 | fix-needed | Pure / Reference AI の共通契約 v1 を追加 (…  | 2 / +139 / -0        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #627 | fix-needed | docs: 過去公式AI実装アーキテクチャを監査し5分類へ� (#3…  | 2 / +160 / -0        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #628 | fix-needed | 公式AI 実装接続の監査と設計欠落一覧を追加する (#4 (#498…  | 2 / +136 / -0        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #629 | fix-needed | Issue #371 の実装                       | 6 / +879 / -0        | 失敗: metadata                                                                                 |            |
| #630 | fix-needed | Issue #372 の実装                       | 7 / +366 / -2        | 失敗: metadata                                                                                 |            |
| #631 | fix-needed | 攻撃性能 Metrics v1 の集計を追加する（#195）       | 6 / +659 / -0        | キャンセル: Sanitizers (clang++)                                                                  |            |
| #632 | fix-needed | AI索引: README の重複表を整理する（#95）          | 1 / +2 / -75         | キャンセル: Sanitizers (g++)                                                                      |            |
| #633 | fix-needed | Model Download: 配布物の取得・SHA-256照合・再…  | 7 / +1672 / -3       | キャンセル: Sanitizers (clang++)                                                                  | 重複候補: #943 |
| #634 | fix-needed | 防御性能 Metrics v1 の設計書と仮のしきい値の扱いを追加す…  | 5 / +115 / -11       | 実行中: build-test, Sanitizers (clang++), CodeQL C++解析, Sanitizers (g++), build, metadata       | 重複候補: #640 |
| #635 | fix-needed | 共通メタデータの検査を拡張する (#22)                | 4 / +359 / -4        | 実行中: metadata, Sanitizers (g++), Sanitizers (clang++), build, CodeQL C++解析, build-test       |            |
| #636 | fix-needed | 経路を考慮する候補手評価の境界を追加する (#57)           | 6 / +789 / -0        | 失敗: build-test; キャンセル: Sanitizers (g++)                                                      |            |
| #638 | fix-needed | 学習テンプレート Registry の既定値確定と探索器を追加する（…  | 7 / +987 / -8        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            | 重複候補: #651 |
| #639 | fix-needed | かたいやつ用 Dataset Recipe の来歴照合と区分重複拒否…  | 4 / +73 / -6         | 失敗: metadata                                                                                 | 重複候補: #940 |
| #640 | fix-needed | 防御性能 Metrics v1 の敗率と安全な勝ち切り率を追加する（…  | 6 / +173 / -19       | 失敗: build-test, metadata                                                                     | 重複候補: #634 |
| #641 | fix-needed | パイプライン Manifest と段階の順次実行を追加する（#67）   | 8 / +1121 / -0       | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #642 | fix-needed | Script Player transport を追加する（#65）   | 5 / +1042 / -0       | 失敗: metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                                  |            |
| #643 | fix-needed | AI Package manifest の権限・資源上限の境界テスト…  | 2 / +37 / -0         | 失敗: metadata                                                                                 | 重複候補: #939 |
| #644 | fix-needed | AI Package Sandboxed Runner の実プロセス…  | 3 / +287 / -0        | 失敗: build, metadata                                                                          |            |
| #645 | fix-needed | AI手法カタログと Strategy / Trainer 共通契約を…  | 5 / +1324 / -19      | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            | 重複候補: #624 |
| #646 | fix-needed | #71 ミスの収集: 追加試験と閾値の文書                | 4 / +156 / -4        | 失敗: build-test, metadata                                                                     |            |
| #647 | fix-needed | #512 SFEN 特徴量の定義                     | 4 / +1000 / -3       | 失敗: metadata, build-test                                                                     |            |
| #648 | fix-needed | #509 定跡の橋渡し（bridge）                  | 6 / +871 / -11       | 失敗: metadata                                                                                 |            |
| #649 | fix-needed | #563 教師合意の文書更新                       | 6 / +895 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      | 重複候補: #900 |
| #650 | fix-needed | #557 休眠ライブラリの model_version          | 6 / +1503 / -0       | 失敗: metadata, build-test                                                                     |            |
| #651 | fix-needed | #66 リーグ評価器（対局は利用者側）                  | 10 / +1537 / -8      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            | 重複候補: #638 |
| #652 | fix-needed | #559 琥珀の森: 量子化と群分割                   | 10 / +2803 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #653 | fix-needed | #212 重みの自動調整とリーグ観測の組み立て              | 16 / +2225 / -0      | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #654 | fix-needed | #558 風読みメタ学習: 設定検査と task 分割          | 6 / +1961 / -0       | 失敗: build-test, metadata                                                                     |            |
| #655 | fix-needed | #210 StrategyEngine・Game Adapter・M…  | 41 / +8207 / -19     | 失敗: metadata, build-test                                                                     |            |
| #656 | fix-needed | #548 リーグ対局上限の方針                      | 16 / +1150 / -57     | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #657 | fix-needed | #44 Move Selector の共通 I/F            | 2 / +66 / -1         | 失敗: metadata                                                                                 |            |
| #658 | fix-needed | #556 星屑の標本箱: 取消しフラグ                  | 10 / +2142 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #659 | fix-needed | #15 BadMoveEvaluator の試験追加           | 2 / +148 / -2        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #660 | fix-needed | #493 純粋候補の Registry と league 登録      | 184 / +2456 / -35142 | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #661 | fix-needed | #43 Trainer 共通 I/F と reference tra…  | 9 / +1292 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #662 | fix-needed | #- 並列担当の台帳検査（停止フック）                  | 5 / +182 / -0        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #663 | fix-needed | #24 Package 権限検査                     | 6 / +1642 / -1       | 失敗: build-test, metadata                                                                     |            |
| #664 | fix-needed | #555 Information Gain 除去 ablation    | 9 / +1502 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #665 | fix-needed | #9 Training Checkpoint 再開試験          | 4 / +267 / -7        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #666 | fix-needed | #14 Training Recipe 完了条件の対応          | 6 / +91 / -1         | 失敗: metadata                                                                                 |            |
| #667 | fix-needed | #41 前処理 Pipeline v1                  | 8 / +1775 / -1       | 失敗: build-test, metadata                                                                     |            |
| #668 | fix-needed | #74 Merry Slime 定跡接続                 | 18 / +2715 / -6      | 失敗: metadata, build-test                                                                     |            |
| #669 | fix-needed | #552 Successor Features TD(0) と重み推…  | 11 / +1888 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        | 重複候補: #942 |
| #670 | fix-needed | #553 Issue 553 の続き                   | 8 / +2309 / -0       | 失敗: build-test, build, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)               |            |
| #671 | fix-needed | #45 探索戦略の境界テストと未実装範囲の文書化             | 6 / +377 / -2        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            | 重複候補: #926 |
| #672 | fix-needed | #51 自動調整 Strategy 共通 I/F の設計書追記      | 2 / +51 / -5         | 失敗: metadata                                                                                 |            |
| #673 | fix-needed | #53 n-step collapse の blame assign…  | 3 / +25 / -7         | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            | 重複候補: #921 |
| #674 | fix-needed | #6 共通学習データの試験追加                      | 1 / +25 / -0         | 失敗: metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                                  |            |
| #675 | fix-needed | #54 Risk Search Strategy の I/F と試験…  | 5 / +351 / -3        | 失敗: metadata, build-test                                                                     |            |
| #676 | fix-needed | #10 Model Registry v1 の確認と後続の取り込み    | 0 / +0 / -0          | 失敗: metadata                                                                                 |            |
| #677 | fix-needed | #48 Dataset Recipe Resolver の確認と設計…  | 5 / +131 / -10       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #678 | fix-needed | #59 Runtime / Core / Adapter 依存境界の…  | 1 / +24 / -2         | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #679 | fix-needed | #52 悪手ラベルの判定元の引き継ぎと既定値の理由記載          | 6 / +340 / -7        | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #680 | fix-needed | #49 Dataset Transformer の完了条件対応の設計…  | 5 / +184 / -4        | 失敗: metadata                                                                                 |            |
| #681 | fix-needed | #60 手法移植の provenance 記録の検査 MPR108 …  | 4 / +469 / -1        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #682 | fix-needed | #50 Champion Gate の履歴の保存と読込          | 4 / +203 / -8        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #683 | fix-needed | #77 新規AI手法の横展開 Review 記録テンプレート       | 5 / +553 / -11       | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #684 | fix-needed | #46 Tuned Tree の出所別統計の未実装範囲の明記       | 7 / +386 / -3        | 失敗: build-test, metadata                                                                     | 重複候補: #929 |
| #685 | fix-needed | #55 NearBestRandomizer の確認と未実装範囲の明…  | 6 / +223 / -17       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #686 | fix-needed | #47 Tuned Tree の教師候補 JSON Lines 出力   | 11 / +1462 / -2      | 失敗: build-test, metadata                                                                     |            |
| #687 | fix-needed | #90 主要仕様書の日本語正本へのリンク修正               | 8 / +9 / -9          | 失敗: metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                                  |            |
| #688 | fix-needed | #91 開発・Codex 向けドキュメントの境界反映と節番号の修正    | 6 / +83 / -52        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #689 | fix-needed | #58 学習サンプル形式の設計書に完了条件の対応と未解決を追加      | 2 / +37 / -2         | 失敗: metadata, build-test                                                                     |            |
| #690 | fix-needed | #8 多エンジン再評価の全失敗時の検査と未対応範囲の明記         | 2 / +43 / -1         | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #691 | fix-needed | #78 Model Hub 信頼状態ストアの確認結果を設計書に記録    | 1 / +10 / -1         | 失敗: metadata                                                                                 |            |
| #692 | fix-needed | #92 学習・Dataset・AI作成ツール文書の見出しを日本語正本…  | 20 / +128 / -156     | 失敗: metadata                                                                                 |            |
| #693 | fix-needed | #38 多エンジン再評価バッチの試験と完了条件の対応を追加        | 2 / +91 / -1         | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #694 | fix-needed | #85 対局履歴 Record v1 の試験と完了条件の対応を追加    | 2 / +78 / -1         | 失敗: build-test, metadata                                                                     |            |
| #695 | fix-needed | #84 Game-facing Player API v1 の試験と…  | 4 / +496 / -18       | 失敗: metadata                                                                                 |            |
| #696 | fix-needed | #93 AI文書の見出しを日本語併記へ統一                | 9 / +331 / -33       | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #697 | fix-needed | #87 違法手の表示と盤面不変の再操作を1手の適用結果として実装     | 6 / +407 / -5        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #698 | fix-needed | #94 Model Hub とセキュリティ文書の用語・責務境界を日本…  | 4 / +71 / -3         | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #699 | fix-needed | #105 1.0.0 手動確認手順の各項目に対応 Issue を追加   | 1 / +74 / -39        | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #700 | fix-needed | #86 画面認識入力アダプタの注釈と既定値の Issue 番号を補う   | 4 / +450 / -1        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #701 | fix-needed | #88 プレイヤー観測 JSON パーサの異常系試験と注釈を補う     | 4 / +140 / -21       | 失敗: build-test, metadata                                                                     |            |
| #702 | fix-needed | #56 推論停止方針に inf モードを追加する             | 4 / +391 / -17       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #703 | fix-needed | #99 学習・評価UIの仮対戦検査と出力設定の導線判定を修正（部分実…  | 8 / +818 / -0        | 失敗: build-test, build, metadata; キャンセル: Sanitizers (clang++)                                 |            |
| #704 | fix-needed | #79 OS サンドボックス backend の未実装理由と能力報告…  | 5 / +332 / -7        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #705 | fix-needed | #508 番犬ヌーヌーの同型判定 I/F と残件の決定を追加（部分実…  | 3 / +88 / -3         | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #706 | fix-needed | #16 メリースライムエンジンの終局・同点・失敗時の試験を追加する    | 16 / +2469 / -4      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            | 重複候補: #565 |
| #707 | fix-needed | #519 完了条件22の既定値の理由と sweep の seed 割…  | 5 / +410 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            | 重複候補: #945 |
| #708 | fix-needed | #516 縄張り専用 benchmark の局面集合（領域ごとの選定…  | 8 / +1571 / -16      | 失敗: metadata, build-test                                                                     |            |
| #709 | fix-needed | #517 AI プール登録記録の検査（verify_pool_rec…  | 9 / +785 / -1        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            | 重複候補: #944 |
| #710 | fix-needed | #64 Model Hub 拒否理由表示（部分実装）           | 5 / +389 / -8        | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #711 | fix-needed | #97 基本の人間が指せる対局画面（部分実装）              | 16 / +2794 / -13     | 失敗: build-test, metadata                                                                     |            |
| #712 | fix-needed | #80 セキュリティプロファイル保存 API の完了条件対応表を追加…  | 4 / +627 / -43       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #713 | fix-needed | #518 メリースライムへの Expert 接続（予算配分と統合の …  | 7 / +1206 / -45      | 失敗: build-test, metadata                                                                     |            |
| #714 | fix-needed | #515 番犬ヌーヌー Package の検査・保存と版の判定を追加…  | 6 / +475 / -1        | 失敗: build-test, metadata                                                                     |            |
| #715 | fix-needed | #514 番犬ヌーヌーの fallback 理由の区分と理由別集計を…  | 10 / +1429 / -2      | 失敗: build, build-test, metadata                                                              |            |
| #716 | fix-needed | #513 familiarity の閾値の決め方と判定規則を追加（実…  | 4 / +601 / -16       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #717 | fix-needed | #510 対局 runner の分岐の揺らぎの規則と検査を追加（部分…  | 7 / +353 / -15       | 失敗: build-test, metadata                                                                     |            |
| #718 | fix-needed | #69 学習の実行器の sample 作成と候補記録を追加（部分実装…  | 13 / +1135 / -17     | 失敗: build-test, metadata                                                                     |            |
| #719 | fix-needed | #543 終局の裁定の順序（詰み・千日手・500手・上限）を追加     | 5 / +386 / -21       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      | 重複候補: #941 |
| #720 | fix-needed | #505 全AI設計の再監査（シーソーと preset 照合）の記録…  | 4 / +204 / -0        | 失敗: build-test, metadata                                                                     |            |
| #721 | fix-needed | #511 番犬ヌーヌーの Territory Dataset Rec…  | 6 / +885 / -3        | 失敗: build-test, metadata                                                                     |            |
| #722 | fix-needed | #102 JSON / JSONL io の wire 互換 fix…  | 5 / +61 / -1         | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #723 | fix-needed | #500 data-generation-only league の…  | 11 / +1767 / -1      | 失敗: build-test, metadata                                                                     |            |
| #724 | fix-needed | #503 高速コアの停止時に返す手の規則を明文化し試験を追加（部分実…  | 17 / +6241 / -1      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #725 | fix-needed | #81 モデルハブのパッケージ詳細画面の既存実装を main に取り…  | 4 / +173 / -10       | 失敗: metadata                                                                                 |            |
| #726 | fix-needed | #75 Trainer v1 の採用判定（judge_path_ad…  | 6 / +445 / -1        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #727 | fix-needed | #484 Simulated Annealing の既定値の理由と依…  | 2 / +8 / -8          | 失敗: build-test, metadata                                                                     |            |
| #728 | fix-needed | #480 pure_knn の依存先の確認結果を設計書に記録（部分実…  | 6 / +1078 / -0       | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #729 | fix-needed | #485 Tabu Search の時間上限試験と既定値の理由を追加…  | 4 / +27 / -3         | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #730 | fix-needed | #489 EXP3 の既存実装を main に取り込む（部分実装、コ…  | 12 / +2378 / -6      | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #731 | fix-needed | #487 交差エントロピー法の Reference AI を追加（部…  | 9 / +2214 / -12      | 失敗: build-test, metadata                                                                     |            |
| #732 | fix-needed | #478 Gradient Boosting の Reference…  | 5 / +1112 / -0       | 失敗: metadata                                                                                 |            |
| #733 | fix-needed | #481 Naive Bayes の Reference AI の既…  | 8 / +1615 / -0       | 失敗: metadata                                                                                 |            |
| #734 | fix-needed | #477 Random Forest の既存実装を main に取り…  | 5 / +1291 / -1       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #735 | fix-needed | #488 Thompson sampling の厳密 Bernoul…  | 4 / +104 / -0        | 失敗: metadata                                                                                 |            |
| #736 | fix-needed | #479 SVM の線形判別（Pegasos）を追加（部分実装）     | 17 / +3094 / -1      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #737 | fix-needed | #482 best-first search の open 集合と評…  | 4 / +316 / -61       | 失敗: build-test, metadata                                                                     |            |
| #738 | fix-needed | #473 名前なし Reference AI 全候補の入出力・既定値…  | 1 / +232 / -1        | 失敗: build-test, metadata                                                                     |            |
| #739 | fix-needed | #98 AI 作成 UI の基本フローに推奨の前処理の案内を追加（部…  | 16 / +2306 / -5      | 失敗: build, build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)               |            |
| #740 | fix-needed | #467 夜のおばけ なな の設計書を最新の実装状況に合わせて更新（…  | 9 / +2005 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #741 | fix-needed | #483 pure SSS\* の上界の記録を追加（部分実装）      | 8 / +2983 / -8       | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #742 | fix-needed | #470 おばけのヒイラギの同点の提出順の試験と設計書を追加（部分実…  | 8 / +1528 / -0       | 失敗: build-test, metadata                                                                     |            |
| #743 | fix-needed | #443 賢者メリースライムの公式AI成果の登録簿の基幹を追加（部分…  | 24 / +3397 / -0      | 失敗: build-test, metadata                                                                     |            |
| #744 | fix-needed | #439 Bonanza Method の教師組の収集と採否規則を追…  | 6 / +1315 / -0       | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #745 | fix-needed | #440 ファジィ推論の規則構造の検査を追加（部分実装）         | 18 / +2291 / -0      | 失敗: build-test, metadata                                                                     |            |
| #746 | fix-needed | #436 Proof-Number MCTS の統計 backup …  | 17 / +1863 / -0      | 失敗: build-test, metadata                                                                     |            |
| #747 | fix-needed | #469 きらりの戦局の流れ特徴（利きの増減）を追加（部分実装）     | 11 / +2280 / -0      | 失敗: build-test, metadata                                                                     |            |
| #748 | fix-needed | #419 異議申立ての判定規則と異議の記録を追加（部分実装）       | 6 / +1695 / -0       | 失敗: build-test, metadata                                                                     |            |
| #749 | fix-needed | #474 ビーム探索の同点・候補順の試験と既定値の理由を追加（部分実…  | 13 / +2652 / -7      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #750 | fix-needed | #486 純粋 CMA-ES の加重組換えと同点規則の試験を追加（部…  | 6 / +163 / -12       | 失敗: metadata, Sanitizers (clang++); キャンセル: Sanitizers (g++)                                  |            |
| #751 | fix-needed | #435 M2CTS の専門家選択規則を純粋関数へ分け、境界の試験を…  | 15 / +5634 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #752 | fix-needed | #445 コトダマ沼の型付き述語の検査を追加（部分実装）         | 19 / +5147 / -0      | 失敗: metadata, build-test                                                                     |            |
| #753 | fix-needed | #418 どこか物憂げな少女の戦略仮説と反証の設計書を追加（部分実装…  | 19 / +2825 / -2      | 失敗: build-test, metadata                                                                     |            |
| #754 | fix-needed | #414 現在局面を深く考える推論器の収束規則と予算の切り詰めを追加…  | 7 / +1549 / -0       | 失敗: build-test, metadata                                                                     |            |
| #755 | fix-needed | #416 地底探索の層展開順と TT 根手参照の併合を追加（部分実装…  | 6 / +2462 / -1       | 失敗: build-test, metadata                                                                     |            |
| #756 | fix-needed | #405 ブザービーターの終了評価と設計書を追加（部分実装）       | 6 / +1150 / -0       | 失敗: build-test, metadata                                                                     |            |
| #757 | fix-needed | #441 Go-Explore アーカイブの完全な履歴鍵と容量理由を…  | 9 / +1025 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #758 | fix-needed | #410 王手されている側の解消手の列挙を追加（部分実装）        | 13 / +1183 / -51     | 失敗: build-test, metadata                                                                     |            |
| #759 | fix-needed | #406 図書委員のリンネの Library 設計書と永続 Libr…  | 10 / +1714 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #760 | fix-needed | #433 MCTS 式の初期種と決定的な乱数式の生成を追加（部分実装…  | 17 / +3331 / -1      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #761 | fix-needed | #403 熊のリンの関係辺の仕様不足節を追加（部分実装）         | 15 / +2171 / -0      | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #762 | fix-needed | #401 冗長特徴の生成規則（ghost_feature_plan）…  | 6 / +1081 / -0       | 失敗: metadata                                                                                 |            |
| #763 | fix-needed | #476 決定木の分割規則（split_rules）と深さ上限を追加…  | 19 / +3897 / -3      | 失敗: metadata, build-test; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #764 | fix-needed | #402 融合モデルの CNN 出力チャンネル分離と試験修正、設計書…  | 5 / +646 / -52       | 失敗: metadata                                                                                 |            |
| #765 | fix-needed | #404 盤面の関係グラフと融合の部品を追加（部分実装）         | 9 / +1735 / -0       | 失敗: build-test, metadata                                                                     |            |
| #766 | fix-needed | #375 諸葛亮二世の計画一貫性部品を追加（部分実装）          | 6 / +2449 / -0       | 失敗: build-test, metadata                                                                     |            |
| #767 | fix-needed | #392 情報を忘れる観測の設計書と部品を追加（部分実装）        | 7 / +1718 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #768 | fix-needed | #380 Safe Conversion の仕様不足節と設計書の整理…  | 7 / +1420 / -9       | 失敗: build-test, metadata                                                                     |            |
| #769 | fix-needed | #399 MBConv のモデル部品と設計書を追加（部分実装）      | 4 / +415 / -6        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #770 | fix-needed | #388 保険方策の部品と仕様不足節を追加（部分実装）          | 12 / +2115 / -11     | 失敗: build-test, metadata                                                                     |            |
| #771 | fix-needed | #389 エッグラ銀行の設計書と既存部品を追加（部分実装）        | 12 / +2179 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #772 | fix-needed | #379 辞書順目的関数の仕様不足節を追加（部分実装）          | 7 / +895 / -9        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #773 | fix-needed | #383 Physics Decision Backend の仕様不…  | 11 / +1840 / -23     | 失敗: metadata, build-test                                                                     |            |
| #774 | fix-needed | #384 物理バックエンドの契約と参照実装を追加（部分実装）       | 11 / +1404 / -0      | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++)                                        |            |
| #775 | fix-needed | #387 運命の案内人の仕様不足節と既存部品を追加（部分実装）      | 10 / +2377 / -0      | 失敗: metadata, build-test                                                                     |            |
| #776 | fix-needed | #374 未来の後悔 AI の仕様不足節を追加（部分実装）        | 2 / +31 / -10        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #777 | fix-needed | #378 専門 AI 共通基盤の FlowState digest …  | 10 / +563 / -1       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #778 | fix-needed | #390 震度レーダーの設計書仕様不足節と既存枝の取り込み（部分実装…  | 16 / +2966 / -11     | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #779 | fix-needed | #376 逃げるは恥だが役に立つ: 同点候補の試験と仕様不足節（部分…  | 5 / +79 / -22        | 失敗: metadata                                                                                 |            |
| #780 | fix-needed | #428 学習サイクルの核（段階・契機・採用判定・時間上限・記録）と…  | 7 / +829 / -0        | 失敗: build-test, metadata                                                                     |            |
| #781 | fix-needed | #395 金属スライムの ROM 試験追加（先後反転・詰み局面）と仕…  | 2 / +70 / -2         | 失敗: metadata                                                                                 |            |
| #782 | fix-needed | #359 ダイナミックマシンの距離・割引和の純粋関数と仕様不足節（部…  | 5 / +517 / -9        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #783 | fix-needed | #356 一揆千日の先後別目的関数・サイクル品質・代償モデルと仕様不…  | 15 / +1604 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #784 | fix-needed | #360 スタティックマシンの仕様不足節と取り込み分の参照実装（部分…  | 11 / +1941 / -1      | 失敗: build-test, metadata                                                                     |            |
| #785 | fix-needed | #362 音楽 AI の先後反転試験と仕様不足節（部分実装）       | 16 / +3468 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #786 | fix-needed | #358 ノットマイナスの仕様不足節と取り込み分の確認（部分実装）    | 4 / +110 / -5        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #787 | fix-needed | #394 ボウケンシャ A の資源経済部品と仕様不足節（部分実装）    | 9 / +2203 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++)                                        |            |
| #788 | fix-needed | #351 リーグデータベースマイナーの仕様不足節と取り込み分の実装（…  | 7 / +1758 / -17      | 失敗: metadata, build-test                                                                     |            |
| #789 | fix-needed | #348 ハイパーアルコールの仕様不足節と取り込み分の確認（部分実装…  | 6 / +1832 / -0       | 失敗: build-test, metadata                                                                     |            |
| #790 | fix-needed | #357 鳴の成りの波 PromotionWave の入力（部分実装…  | 4 / +253 / -37       | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #791 | fix-needed | #347 今年は不作だなあ（稲庭戦法）の純粋評価層（部分実装）      | 6 / +2081 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #792 | fix-needed | #352 Random Family の部品と単体試験（部分実装）    | 9 / +2176 / -0       | 失敗: build-test, metadata                                                                     |            |
| #793 | fix-needed | #349 空中庭園ロールランドの仕様不足節と取り込み分の確認（部分実…  | 10 / +2972 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #794 | fix-needed | #342 フンコロガシの純粋スコアリングとラベル（部分実装）       | 9 / +1568 / -0       | 失敗: build-test, metadata                                                                     |            |
| #795 | fix-needed | #346 リーグデータベースインデックスの索引・Registry・試…  | 8 / +2427 / -25      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #796 | fix-needed | #350 最後の生娘の部品と試験（部分実装）               | 12 / +3217 / -0      | 失敗: build-test, metadata                                                                     |            |
| #797 | fix-needed | #353 猫の手（一様サンプリング）の部品と試験（部分実装）       | 7 / +2376 / -18      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #798 | fix-needed | #344 ゆっくりこっくりカタツムリの長手数ゲーム部品（部分実装）    | 8 / +2546 / -0       | 失敗: build-test, metadata                                                                     |            |
| #799 | fix-needed | #343 特急レモン号の辞書式選択と計算量の記録（部分実装）       | 7 / +1751 / -20      | 失敗: metadata, build-test                                                                     |            |
| #800 | fix-needed | #341 夕焼けガニの所属度・状態・専門 Engine（部分実装）    | 16 / +2790 / -0      | 失敗: build-test, metadata                                                                     |            |
| #801 | fix-needed | #339 炭素呼吸の守備構造モデルと試験（部分実装）           | 8 / +2106 / -0       | 失敗: build-test, metadata                                                                     |            |
| #802 | fix-needed | #333 司法裁判所の部品と試験（部分実装）               | 6 / +2267 / -0       | 失敗: build-test, metadata                                                                     |            |
| #803 | fix-needed | #340 隣の席の秋沢愛菜の箱の状態と評価（部分実装）          | 8 / +1152 / -0       | 失敗: build-test, metadata                                                                     |            |
| #804 | fix-needed | #354 Median-Band Random AI の中央帯選択と…  | 8 / +2025 / -0       | 失敗: metadata, build-test                                                                     |            |
| #805 | fix-needed | #345 リーグデータベースゴー（公式AI）の部分実装          | 9 / +2936 / -20      | 失敗: build-test, metadata                                                                     |            |
| #806 | fix-needed | #323 League GUI / Ranking Dashboar…  | 10 / +2333 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #807 | fix-needed | #328 ゲーム発見AI群の Cross-Game 研究基盤の部分実…  | 14 / +1789 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #808 | fix-needed | #330 愉快なヒーローの規則信念層（部分実装）             | 10 / +1642 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #809 | fix-needed | #307 トラップネズミの相手モデルと縮約推定（部分実装）        | 9 / +1968 / -41      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #810 | fix-needed | #304 砂漠のおてんば姫の探索契約（部分実装）             | 6 / +681 / -0        | 失敗: build-test, metadata                                                                     |            |
| #811 | fix-needed | #338 地下鉄言霊線の部分実装（Territory・Track G…  | 19 / +2733 / -0      | 失敗: build-test, metadata                                                                     |            |
| #812 | fix-needed | #301 まだない世界の設計入口と部分実装（world_model\_… | 15 / +1863 / -0      | 失敗: metadata, build-test                                                                     |            |
| #813 | fix-needed | #299 Over-Defense / Passivity Regr…  | 9 / +1374 / -75      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #814 | fix-needed | #300 不確かさ追加探索・棄権の規則（部分実装）            | 9 / +1744 / -41      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #815 | fix-needed | #298 counterfactual punishability …  | 6 / +1151 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #816 | fix-needed | #335 純粋な技能判定・推論の設計書（部分実装）            | 14 / +3771 / -35     | 失敗: build-test, metadata                                                                     |            |
| #817 | fix-needed | #293 Research Registry / Evidence …  | 6 / +1432 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++)                                        |            |
| #818 | fix-needed | #297 崩壊と罰の出来事の共通イベント（純粋部分）           | 6 / +1274 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #819 | fix-needed | #292 別ゲーム教師からの抽象 head 蒸留（部分実装）       | 11 / +1550 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #820 | fix-needed | #337 たつまき公式AI（仕様不足の整理を含む部分）          | 24 / +4276 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #821 | fix-needed | #327 新幹線トビウオ（部分実装と仕様不足の整理）           | 8 / +2170 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #822 | fix-needed | #291 パレート最適による AI 選択（純粋部分と用途別プロファイ…  | 10 / +814 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++)                                        |            |
| #823 | fix-needed | #302 Preset / Technique 分離（全手法カタログ…  | 8 / +512 / -10       | 失敗: build, metadata, build-test; キャンセル: Sanitizers (g++), Sanitizers (clang++)               |            |
| #824 | fix-needed | #290 異種教師の合議（振り分けの純粋部分）              | 6 / +655 / -0        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #825 | fix-needed | #287 Robust MDP / Distribution Shi…  | 11 / +1436 / -0      | 失敗: build-test, metadata                                                                     |            |
| #826 | fix-needed | #288 Failure-driven AI Generation（…  | 6 / +634 / -0        | 失敗: build-test, metadata                                                                     |            |
| #827 | fix-needed | #282 Failure-driven AI Generation（…  | 6 / +835 / -0        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #828 | fix-needed | #286 Dual-control Opponent Probing…  | 9 / +1461 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #829 | fix-needed | #283 Game Concept Ontology（辞書と検査の部…  | 6 / +1096 / -0       | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #830 | fix-needed | #285 Information Gain Search（純粋部分と…  | 6 / +560 / -74       | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #831 | fix-needed | #284 Uncertainty-aware Counterfact…  | 6 / +435 / -0        | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    |            |
| #832 | fix-needed | #332 Worker–Explainer–Critic（WEC 設…  | 7 / +2387 / -12      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #833 | fix-needed | #280 悪手の損失を要因に分解する（純粋部分と仕様整理）        | 7 / +1070 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #834 | fix-needed | #279 Privileged Teacher / Deployab…  | 6 / +769 / -1        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #835 | fix-needed | #281 Automated Ablation / Scientif…  | 6 / +1102 / -1       | 失敗: build-test, metadata                                                                     |            |
| #836 | fix-needed | #275 Unsupervised Skill Discovery（…  | 5 / +684 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #837 | fix-needed | #276 Representation pretraining（自己…  | 6 / +750 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #838 | fix-needed | #278 多人数対局の credit assignment（純粋計算…  | 6 / +696 / -23       | 失敗: metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                                  |            |
| #839 | fix-needed | #277 マスク付き系列の事前学習（マスク処理の純粋部分と仕様整理）   | 6 / +923 / -0        | 失敗: metadata                                                                                 |            |
| #840 | fix-needed | #274 Latent Plan / Option Learning…  | 6 / +560 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #841 | fix-needed | #272 メタ学習による少数 episode の適応（fast ad…  | 6 / +788 / -0        | 失敗: build-test, metadata                                                                     |            |
| #842 | fix-needed | #331 危ない筋肉 World Model（部品と仕様整理）      | 12 / +5395 / -34     | 失敗: metadata, build-test                                                                     |            |
| #843 | fix-needed | #273 hypernetwork による条件つき adapter（…  | 6 / +1527 / -0       | 失敗: build-test, metadata                                                                     |            |
| #844 | fix-needed | #263 Adaptive Dataset Curriculum（s…  | 4 / +578 / -0        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #845 | fix-needed | #268 Retrieval-Augmented Game AI（外…  | 6 / +919 / -0        | 失敗: build-test, metadata                                                                     |            |
| #846 | fix-needed | #270 継続学習の保持評価（retention の純粋部分と仕様整…  | 4 / +947 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #847 | fix-needed | #271 過去 sample の忘却指標による優先 replay（純…  | 7 / +901 / -4        | 失敗: metadata, build-test                                                                     |            |
| #848 | fix-needed | #269 エピソード記憶 / Case-based Reasonin…  | 7 / +1041 / -6       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #849 | fix-needed | #266 GNN のグラフ表現モデル family（edge_adj…  | 4 / +283 / -3        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #850 | fix-needed | #262 Diversity-Regularized Ensembl…  | 11 / +1145 / -2      | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #851 | fix-needed | #267 対称性 / Equivariance（盤対称変換の純粋部分…  | 6 / +2071 / -0       | 失敗: build-test, metadata                                                                     |            |
| #852 | fix-needed | #265 因果的特徴介入（純粋部分と仕様整理）              | 6 / +695 / -0        | 失敗: metadata, build-test                                                                     |            |
| #853 | fix-needed | #264 反事実候補の分離保存と不確かさ必須（保存形式と純粋部分）    | 6 / +470 / -5        | 失敗: metadata                                                                                 |            |
| #854 | fix-needed | #259 Successor Features / GPI（依存なし…  | 5 / +743 / -0        | 失敗: build-test, metadata                                                                     |            |
| #855 | fix-needed | #255 深く読む枝と削る枝の学習（方策の核と延長・削減の純粋規則）   | 10 / +1672 / -0      | 失敗: metadata, build-test                                                                     |            |
| #856 | fix-needed | #260 Return Distribution（分布の純粋部分と仕…  | 7 / +638 / -6        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #857 | fix-needed | #261 Confidence Calibration（校正と co…  | 6 / +1031 / -2       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #858 | fix-needed | #257 Self-Consistency / Multi-samp…  | 6 / +747 / -0        | 失敗: build-test, metadata                                                                     |            |
| #859 | fix-needed | #256 Anytime Policy + Value（段階実行と期…  | 6 / +1487 / -0       | 失敗: build-test, metadata                                                                     |            |
| #860 | fix-needed | #258 Cross-game Representation Tra…  | 9 / +1241 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #861 | fix-needed | #252 Weight Averaging（EMA・SWA の純粋部…  | 9 / +956 / -0        | 失敗: metadata, build-test                                                                     |            |
| #862 | fix-needed | #254 探索順序の学習（move ordering の Pytho…  | 4 / +863 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #863 | fix-needed | #253 Model Merging / Task Arithmet…  | 6 / +925 / -0        | 失敗: build-test, metadata                                                                     |            |
| #864 | fix-needed | #251 Model Soup（uniform・greedy 重み平…  | 7 / +936 / -2        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #865 | fix-needed | #241 Policy Distillation（教師分布と蒸留損失…  | 5 / +526 / -6        | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #866 | fix-needed | #247 軌跡生成 Transformer（Sequence Pla…  | 3 / +140 / -1        | 失敗: build-test, metadata                                                                     |            |
| #867 | fix-needed | #248 長履歴向けの効率的な系列ミキサー（比較の Python 純…  | 5 / +970 / -23       | 失敗: metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                                  |            |
| #868 | fix-needed | #250 Novelty Search による探索元の保存（仕様整理…  | 7 / +1079 / -5       | 失敗: build-test, metadata                                                                     |            |
| #869 | fix-needed | #245 行動履歴つき Transformer / 系列モデルの基盤…  | 5 / +379 / -6        | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++)                                        |            |
| #870 | fix-needed | #243 相手モデルと搾取ルーター（OpponentModel・Ex…  | 8 / +1303 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #871 | fix-needed | #242 学習型の計算量方策（learned compute の純粋…  | 9 / +1503 / -0       | 失敗: build-test, metadata                                                                     |            |
| #872 | fix-needed | #244 NNUE 型の軽量評価（特徴アキュムレータと整数 2 層評…  | 7 / +1016 / -3       | 失敗: build-test, metadata                                                                     |            |
| #873 | fix-needed | #246 Return-conditioned 学習の前段（retu…  | 6 / +1296 / -1       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #874 | fix-needed | #249 進化探索による Full Engine 構成の最適化（探索…  | 7 / +1052 / -4       | 失敗: build-test, metadata                                                                     |            |
| #875 | fix-needed | #238 Joint Experience / JBR 型の共有対局…  | 6 / +972 / -4        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #876 | fix-needed | #233 Expert Iteration（探索 soft targ…  | 9 / +886 / -2        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #877 | fix-needed | #232 Gumbel 探索（根ノードの Gumbel 探索の純粋計…  | 6 / +915 / -2        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #878 | fix-needed | #230 Deep CFR / Neural Regret Appr…  | 9 / +642 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #879 | fix-needed | #240 Quality-Diversity / PSRO 系の得点…  | 7 / +1254 / -5       | 失敗: metadata, build-test                                                                     |            |
| #880 | fix-needed | #237 AutoCFR / Algorithm Discovery…  | 6 / +1343 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      |            |
| #881 | fix-needed | #229 CFR / CFR+ / DCFR の Strategy …  | 6 / +1289 / -0       | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #882 | fix-needed | #231 Neural Fictitious Self-Play 系…  | 6 / +1223 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #883 | fix-needed | #227 LUGL 型の実験（非 incremental 学習器の基…  | 6 / +827 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #884 | fix-needed | #234 League の役割と Main 昇格（役割表・成績表・P…  | 6 / +1211 / -0       | 失敗: build-test, metadata                                                                     |            |
| #885 | fix-needed | #235 Population Based Training（逐次ス…  | 7 / +730 / -3        | 失敗: build-test, metadata                                                                     |            |
| #886 | fix-needed | #236 MAP-Elites 型 Quality-Diversit…  | 11 / +1497 / -5      | 失敗: metadata, build-test                                                                     |            |
| #887 | fix-needed | #239 Nash averaging による Population…  | 7 / +704 / -4        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #888 | fix-needed | #226 DreamerV3 型 World Model（Tetri…  | 14 / +1723 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #889 | fix-needed | #228 Go-Explore 型 archive（Position…  | 10 / +1358 / -7      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #890 | fix-needed | #225 DeepNash / Regularized Nash D…  | 7 / +1119 / -4       | 失敗: metadata, build-test                                                                     |            |
| #891 | fix-needed | #223 Monte-Carlo Graph Search（探索器と…  | 9 / +1720 / -4       | 失敗: build-test, metadata                                                                     |            |
| #892 | fix-needed | #219 Student of Games 型の実験（部品と試験、部…  | 6 / +665 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #893 | fix-needed | #220 PSRO / Population exploitabil…  | 7 / +1467 / -5       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #894 | fix-needed | #222 Sampled MuZero / Action Propo…  | 7 / +947 / -6        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #895 | fix-needed | #201 かたいやつ 防御性能 Profile・Champion 昇…  | 5 / +776 / -1        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #896 | fix-needed | #213 Meta-selector / Confidence Ro…  | 7 / +1465 / -2       | 失敗: build-test, metadata                                                                     |            |
| #897 | fix-needed | #208 共通 AI 契約 GameAdapter / Strate…  | 6 / +777 / -4        | 失敗: metadata                                                                                 |            |
| #898 | fix-needed | #209 AI Technique Manifest v1（検査器・…  | 10 / +1123 / -8      | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #899 | fix-needed | #224 ReBeL 型 belief-state search の…  | 7 / +525 / -2        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #900 | fix-needed | #563 教師候補手の異尺度集約と欠損監査（build_teache…  | 6 / +904 / -0        | 失敗: build-test, metadata                                                                     | 重複候補: #649 |
| #901 | fix-needed | #202 番犬ヌーヌー（領域分割 1・3 と設計書、部分実装）      | 9 / +963 / -26       | 失敗: build-test, metadata                                                                     |            |
| #902 | fix-needed | #206 評価関数型 AI（評価器・探索信頼度・時間管理の部分実装）   | 15 / +1448 / -0      | 失敗: build-test, metadata                                                                     |            |
| #903 | fix-needed | #207 Random Family（R3 Top-K と設定検査、…  | 10 / +2383 / -10     | 失敗: build-test, metadata                                                                     |            |
| #904 | fix-needed | #211 学習ファミリを共通 Trainer 契約として整理（契約と…  | 17 / +3182 / -24     | 失敗: build-test, metadata                                                                     |            |
| #905 | fix-needed | #196 つめるやつ 独立プレイヤー統合（打切り判定と合法 fall…  | 7 / +659 / -0        | 失敗: build-test, metadata                                                                     |            |
| #906 | fix-needed | #199 かたいやつ用 Score Fusion（ScoreFusi…  | 5 / +433 / -6        | 失敗: metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                                  |            |
| #907 | fix-needed | #192 必至・詰めろの定義と参照実装（定義と判定ラベルの部分実装）   | 7 / +776 / -2        | 失敗: build-test, metadata                                                                     |            |
| #908 | fix-needed | #190 つめるやつ設計（証明状態の判定型と合成関数、設計書の部分実…  | 7 / +703 / -0        | 失敗: build-test, metadata                                                                     |            |
| #909 | fix-needed | #193 寄せ専用評価と着手選択（I/F・点数式・選択関数の部分実装…  | 6 / +667 / -0        | 失敗: build-test, metadata                                                                     |            |
| #910 | fix-needed | #562 RatingStore の固定対局ログ再構築と破損検出（試…  | 3 / +244 / -0        | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        | 重複候補: #614 |
| #911 | fix-needed | #198 学習 BadMoveEvaluator（教師レコード・損失…  | 7 / +1174 / -0       | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #912 | fix-needed | #169 サブエージェント実装委譲の仕組みの追跡（設計書と検査スクリ…  | 5 / +511 / -0        | 失敗: metadata                                                                                 |            |
| #913 | fix-needed | #197 願いの大樹（設計書の部分実装、仕様不足の整理）         | 12 / +1558 / -1      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #914 | fix-needed | #191 王手限定 AND/OR 詰み証明探索（経過時間の記録と設計…  | 7 / +774 / -1        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #915 | fix-needed | #200 かたいやつ Full Engine 統合（設定・選択・対局…  | 22 / +2344 / -24     | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #916 | fix-needed | #204 評価関数と学習型 AI（Hybrid 評価器、Adapti…  | 10 / +2157 / -2      | 失敗: metadata, build-test                                                                     |            |
| #917 | fix-needed | #149 滞留 PR の整理（判定の部分実装と実測）           | 4 / +478 / -0        | 失敗: metadata                                                                                 |            |
| #918 | fix-needed | #194 詰み教師データと専用 Dataset Recipe（部分実…  | 6 / +1056 / -0       | 失敗: build-test, metadata                                                                     |            |
| #919 | fix-needed | #151 P0 の Python 証明書・pip・certifi の…  | 5 / +235 / -1        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++), Sanitizers (clang++)                      |            |
| #920 | fix-needed | #152 配布成果物の署名と Artifact Attestatio…  | 4 / +235 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #921 | fix-needed | #53 blame assignment（既存実装の確認と仕様不足の…  | 7 / +392 / -176      | 失敗: metadata, build-test                                                                     | 重複候補: #673 |
| #922 | fix-needed | #147 開いている PR の分類記録（部分実装、2026-12-2…  | 2 / +108 / -0        | 失敗: metadata, build-test                                                                     |            |
| #923 | fix-needed | #73 賢者メリースライム: Score Fusion（ScoreF…  | 4 / +215 / -4        | 失敗: build-test, metadata                                                                     |            |
| #924 | fix-needed | #214 ゲーム横断 AI 移植ベンチマーク（共通 manifest…  | 6 / +1208 / -13      | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #925 | fix-needed | #104 リリース前 E2E（実行器の回帰テストと仕様不足の整理）    | 3 / +101 / -1        | 失敗: metadata                                                                                 |            |
| #926 | fix-needed | #45 Tuned Tree の探索戦略境界（strategy I/…  | 10 / +1740 / -0      | main と競合（mergeable=false）                                                                    | 重複候補: #671 |
| #927 | fix-needed | #109 学習データフォルダ再帰 Import（既存実装の確認と設計…  | 2 / +5 / -3          | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #928 | fix-needed | #11 Parser 境界（既存実装の確認と設計書の対応表）       | 2 / +170 / -0        | 失敗: metadata, build-test; キャンセル: Sanitizers (g++)                                            |            |
| #929 | fix-needed | #46 木統計（出所別統計の設計書の仕様不足整理。実装は main …  | 7 / +394 / -3        | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            | 重複候補: #684 |
| #930 | fix-needed | #551 JEPA型潜在表現予測（線形コアの確認と仕様不足の整理）    | 15 / +2045 / -1      | 失敗: build-test, metadata; キャンセル: Sanitizers (g++)                                            |            |
| #931 | fix-needed | #415 トレンド・マシン（既存実装の取り込み、空候補の試験、設計書…  | 7 / +1564 / -1       | 失敗: build-test, metadata                                                                     |            |
| #932 | fix-needed | #504 一人ぼっちのキツネ（既存実装の取り込みと仕様不足の整理）    | 16 / +2846 / -0      | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #933 | fix-needed | #475 pure_flat_monte_carlo（既存実装の確認…  | 1 / +9 / -0          | 失敗: metadata                                                                                 |            |
| #934 | fix-needed | #101 ユーザーモデルの通し検査（不正手の継続検査を追加）       | 2 / +18 / -0         | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++)                                        |            |
| #935 | fix-needed | #42 train/validation/test 分割器（取り込み…  | 12 / +1402 / -3      | 失敗: build-test, metadata                                                                     |            |
| #936 | fix-needed | #444 誰も知らないせかい（既存実装の取り込みと仕様不足の整理）    | 15 / +4282 / -0      | 失敗: build-test, metadata                                                                     |            |
| #937 | fix-needed | 試験の生成物 official_generation_runner\_… | 1 / +1 / -0          | 失敗: metadata; キャンセル: Sanitizers (g++)                                                        |            |
| #938 | fix-needed | CLAUDE.md に並列の優先度・マージ担当・Issue 完了判定…  | 2 / +99 / -1         | main と競合（mergeable=false）                                                                    |            |
| #939 | fix-needed | #61: AI Package の権限 manifest の上限検査…  | 2 / +44 / -0         | 失敗: metadata; キャンセル: Sanitizers (clang++)                                                    | 重複候補: #643 |
| #940 | fix-needed | #70: かたいやつの学習区分 recipe の重複拒否と来歴照合    | 4 / +79 / -6         | 失敗: metadata                                                                                 | 重複候補: #639 |
| #941 | fix-needed | #543: 終局裁定の順序を初期局面と着手直後で統一           | 4 / +397 / -55       | 実行中: Sanitizers (g++), Sanitizers (clang++), CodeQL C++解析, build, build-test, metadata       | 重複候補: #719 |
| #942 | fix-needed | #552: 後継特徴・GPI の仕様不足を記録              | 8 / +1230 / -0       | 実行中: Sanitizers (g++), Sanitizers (clang++), CodeQL C++解析, build-test, build, metadata       | 重複候補: #669 |
| #943 | fix-needed | #40: モデル取得の仕様不足を記録                   | 7 / +1741 / -3       | 実行中: Sanitizers (g++), CodeQL C++解析, Sanitizers (clang++), build, build-test, metadata       | 重複候補: #633 |
| #944 | fix-needed | #517: 登録の仕様不足を記録                     | 9 / +619 / -2        | 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build-test, metadata, build       | 重複候補: #709 |
| #945 | fix-needed | #519: 上限 0.65 を仮の値として記録し直す           | 5 / +336 / -0        | 失敗: build-test, metadata; キャンセル: Sanitizers (clang++), Sanitizers (g++)                      | 重複候補: #707 |
