# PR 整理（Issue #147）: 開いている PR の分類

- 目的: Issue #147（P1 詳細計画）で、開いている PR を merge-ready・fix-needed・dependency-waiting・duplicate に分類した結果を記録します。
- 状態: 記録（2026-12-25 UTC 時点。PR の現状は GitHub と CI を正とする）
- 最終確認日: 2026-12-25

## 要約

- 対象: Issue #147（[P1][詳細計画] 将棋AIの積み上げPRを依存順にレビュー）。2026-12-25 UTC 時点で `state=open` の PR は **365 件**（前回記録の 2026-12-24 時点は 57 件）。全件を本書の一覧に載せた。
- 分類の結果: merge-ready **1 件** / fix-needed **363 件** / dependency-waiting **0 件** / duplicate **1 件**。
- fix-needed が多い理由: 最新 CI に失敗・キャンセル・実行中のいずれかが含まれる、または main と競合する PR が大半。実行中の件数は取得時点のもので、完了後に分類し直す。
- base は全件が `main`。別の作業ブランチを base にした積み上げ PR は無い。本文「依存するPR」欄に open な PR 番号が書かれたものは無い。
- 同じ Issue 番号を別ブランチが実装している組（ブランチ名の Issue 番号で照合）が複数ある。fix-needed の組は CI 結果を見て片方を残す判断が必要。#634 と #640（Issue #72）は一方を残す判断が必要。
- 本書は分類と根拠の記録のみ。PR へのコメント・マージ・承認・クローズは行わない。

## 分類の基準

| 分類                 | 判定条件（上から順に適用）                                            |
| ------------------ | -------------------------------------------------------- |
| fix-needed         | mergeable が false（main と競合）、または最新 CI に失敗・キャンセル・実行中が含まれる。CI が skipped のみの PR も含む。 |
| dependency-waiting | 本文「依存するPR」欄に、open な PR 番号が書かれている。                     |
| duplicate          | 最新 CI が通り競合が無いが、同じ Issue 番号を別ブランチが実装している。                    |
| merge-ready        | 最新 CI が全件成功または skipped で、競合が無い。差分が Issue の範囲内であることを確認した後に限る。 |

- CI は、同じ check 名の最新の実行結果だけを見る（check 名ごとに最も新しい run）。
- 「差分が Issue の範囲内」は未確認。merge-ready の PR は、マージ前に別途ファイル単位で照合する。
- Issue 番号は head ブランチ名の `issue-N` から取った。件名や本文の照合は行っていない。
- 依存欄の Issue 参照（#番号が Issue のもの）は、Issue の open/closed を確認していない。

## 集計の内訳（取得時点）

- 失敗（failure）が多い check: `metadata` 116 件、`build-test` 82 件。ログの中身は未調査。
- キャンセル（cancelled）: `Sanitizers (g++)` 56 件、`Sanitizers (clang++)` 37 件、`build-test` 1 件。
- 実行中（in progress）: 多くの PR で `build`・`build-test`・`metadata`・`CodeQL C++解析`・`Sanitizers` が実行中。取得直後の run が多く、結果が出た後に分類し直す。

## 仕様不足（#147）

- 依存順の処理（Issue 本文の例 #136 → #137 → … → #145）: 現在の open 一覧に該当 PR が無い（閉じたか統合済みと推定）。依存順の再検証は、対象 PR が再び open になるまで実施できない。
- 完了条件の「当初の 20 件」: 起票時の 20 件の PR 番号が本文に列挙されていないため、対応を照合できない。本書は現在の open 365 件のうち 2026-12-25 時点の全件を対象とした。
- 依存欄に Issue が書かれた PR の依存先 Issue の状態は未確認。
- merge-ready の範囲確認（ファイル単位の照合）は、対象が 1 件のみのため別作業として残す。

## 一覧（365 件）

分類と根拠は、GitHub REST API から取得した PR の差分行数・mergeable・最新 CI 結果を基にしている（取得時点: 2026-12-25 UTC）。

| PR   | 分類         | 件名                                          | 差分（ファイル / +行 / -行） | 根拠                                          |
| ---- | ---------- | ------------------------------------------- | ------------------ | ------------------------------------------- |
| #945 | fix-needed | #519: 上限 0.65 を仮の値として記録し直す | 5 / +336 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #707 |
| #944 | fix-needed | #517: 登録の仕様不足を記録 | 9 / +618 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #709 |
| #943 | fix-needed | #40: モデル取得の仕様不足を記録 | 7 / +1741 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #633 |
| #942 | fix-needed | #552: 後継特徴・GPI の仕様不足を記録 | 8 / +1230 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #669 |
| #941 | fix-needed | #543: 終局裁定の順序を初期局面と着手直後で統一 | 4 / +387 / -20 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #719 |
| #940 | fix-needed | #70: かたいやつの学習区分 recipe の重複拒否と来歴照合 | 4 / +79 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #639 |
| #939 | fix-needed | #61: AI Package の権限 manifest の上限検査と設計の確定 | 2 / +44 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #643 |
| #938 | fix-needed | CLAUDE.md に並列の優先度・マージ担当・Issue 完了判定を追加 | 1 / +54 / -1 | main と競合（mergeable=false）; 有効な CI が無い（skipped のみ） |
| #937 | fix-needed | 試験の生成物 official_generation_runner_work/ を .gitignore に追加 | 1 / +1 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata |
| #936 | fix-needed | #444 誰も知らないせかい（既存実装の取り込みと仕様不足の整理） | 15 / +4282 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #935 | fix-needed | #42 train/validation/test 分割器（取り込み、分割の被覆検査の追加） | 12 / +1402 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #934 | fix-needed | #101 ユーザーモデルの通し検査（不正手の継続検査を追加） | 2 / +18 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #933 | fix-needed | #475 pure_flat_monte_carlo（既存実装の確認と仕様不足の整理） | 1 / +9 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #932 | fix-needed | #504 一人ぼっちのキツネ（既存実装の取り込みと仕様不足の整理） | 16 / +2846 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #931 | fix-needed | #415 トレンド・マシン（既存実装の取り込み、空候補の試験、設計書の完了条件） | 7 / +1564 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #930 | fix-needed | #551 JEPA型潜在表現予測（線形コアの確認と仕様不足の整理） | 15 / +2045 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #929 | fix-needed | #46 木統計（出所別統計の設計書の仕様不足整理。実装は main と cont2 にあり） | 7 / +394 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #684 |
| #928 | fix-needed | #11 Parser 境界（既存実装の確認と設計書の対応表） | 2 / +170 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #927 | fix-needed | #109 学習データフォルダ再帰 Import（既存実装の確認と設計書の参照追記） | 2 / +5 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #926 | fix-needed | #45 Tuned Tree の探索戦略境界（strategy I/F、UCT 参照実装、PUCT の prior 受け口、部分実装） | 10 / +1740 / -0 | main と競合（mergeable=false）; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #671 |
| #925 | fix-needed | #104 リリース前 E2E（実行器の回帰テストと仕様不足の整理） | 3 / +101 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #924 | fix-needed | #214 ゲーム横断 AI 移植ベンチマーク（共通 manifest・結果 schema・review 記録フローの部分実装） | 6 / +1208 / -13 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #923 | fix-needed | #73 賢者メリースライム: Score Fusion（ScoreFusion I/F と WeightedFusion の部分実装） | 4 / +215 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #922 | fix-needed | #147 開いている PR の分類記録（部分実装、2026-12-24 時点の 57 件） | 2 / +108 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #921 | fix-needed | #53 blame assignment（既存実装の確認と仕様不足の整理） | 7 / +392 / -176 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #673 |
| #920 | fix-needed | #152 配布成果物の署名と Artifact Attestation（部分実装） | 4 / +235 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #919 | fix-needed | #151 P0 の Python 証明書・pip・certifi の更新と検査（部分実装） | 5 / +235 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #918 | fix-needed | #194 詰み教師データと専用 Dataset Recipe（部分実装） | 6 / +1056 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #917 | fix-needed | #149 滞留 PR の整理（判定の部分実装と実測） | 4 / +478 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #916 | fix-needed | #204 評価関数と学習型 AI（Hybrid 評価器、Adaptive Search の policy、部分実装） | 10 / +2157 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #915 | fix-needed | #200 かたいやつ Full Engine 統合（設定・選択・対局核などの部分実装） | 22 / +2344 / -24 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #914 | fix-needed | #191 王手限定 AND/OR 詰み証明探索（経過時間の記録と設計書、部分実装） | 7 / +774 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #913 | fix-needed | #197 願いの大樹（設計書の部分実装、仕様不足の整理） | 12 / +1558 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #912 | fix-needed | #169 サブエージェント実装委譲の仕組みの追跡（設計書と検査スクリプトの部分実装） | 5 / +511 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #911 | fix-needed | #198 学習 BadMoveEvaluator（教師レコード・損失・評価指標などの部分実装） | 7 / +1174 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #910 | fix-needed | #562 RatingStore の固定対局ログ再構築と破損検出（試験の部分実装） | 3 / +244 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #614 |
| #909 | fix-needed | #193 寄せ専用評価と着手選択（I/F・点数式・選択関数の部分実装） | 6 / +667 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #908 | fix-needed | #190 つめるやつ設計（証明状態の判定型と合成関数、設計書の部分実装） | 7 / +703 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #907 | fix-needed | #192 必至・詰めろの定義と参照実装（定義と判定ラベルの部分実装） | 7 / +776 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #906 | fix-needed | #199 かたいやつ用 Score Fusion（ScoreFusion と CatastropheFirstRanker、部分実装） | 5 / +433 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #905 | fix-needed | #196 つめるやつ 独立プレイヤー統合（打切り判定と合法 fallback、部分実装） | 7 / +659 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #904 | fix-needed | #211 学習ファミリを共通 Trainer 契約として整理（契約と検査、部分実装） | 17 / +3182 / -24 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #903 | fix-needed | #207 Random Family（R3 Top-K と設定検査、部分実装） | 10 / +2383 / -10 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #902 | fix-needed | #206 評価関数型 AI（評価器・探索信頼度・時間管理の部分実装） | 15 / +1448 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #901 | fix-needed | #202 番犬ヌーヌー（領域分割 1・3 と設計書、部分実装） | 9 / +963 / -26 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #900 | fix-needed | #563 教師候補手の異尺度集約と欠損監査（build_teacher_consensus、部分実装） | 6 / +904 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ）; 同じ Issue の別ブランチ（重複候補）: #649 |
| #899 | fix-needed | #224 ReBeL 型 belief-state search の基盤（Public Belief、部分実装） | 7 / +525 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #898 | fix-needed | #209 AI Technique Manifest v1（検査器・例・schema、部分実装） | 10 / +1123 / -8 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #897 | fix-needed | #208 共通 AI 契約 GameAdapter / Strategy / Trainer（契約ヘッダーと試験、部分実装） | 6 / +777 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #896 | fix-needed | #213 Meta-selector / Confidence Router / Compute Orchestrator の共通化（DecisionContext・Budget・Router、部分実装） | 7 / +1465 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #895 | fix-needed | #201 かたいやつ 防御性能 Profile・Champion 昇格判定（判定の純粋計算、部分実装） | 5 / +776 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #894 | fix-needed | #222 Sampled MuZero / Action Proposal（提案・部分サンプリング・改善の純粋計算、部分実装） | 7 / +947 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #893 | fix-needed | #220 PSRO / Population exploitability 型（解析層、部分実装） | 7 / +1467 / -5 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #892 | fix-needed | #219 Student of Games 型の実験（部品と試験、部分実装） | 6 / +665 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #891 | fix-needed | #223 Monte-Carlo Graph Search（探索器と合成 DAG の部分実装） | 9 / +1720 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #890 | fix-needed | #225 DeepNash / Regularized Nash Dynamics 型の非搾取的 Policy（核と搾取量の記録、部分実装） | 7 / +1119 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #889 | fix-needed | #228 Go-Explore 型 archive（PositionArchive と RelabelSource 変換層、部分実装） | 10 / +1358 / -7 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #888 | fix-needed | #226 DreamerV3 型 World Model（Tetris の想像ロールアウト部品、部分実装） | 14 / +1723 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #887 | fix-needed | #239 Nash averaging による Population 評価（評価の中核、部分実装） | 7 / +704 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #886 | fix-needed | #236 MAP-Elites 型 Quality-Diversity archive（archive 本体と版付き snapshot、部分実装） | 11 / +1497 / -5 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #885 | fix-needed | #235 Population Based Training（逐次スケジューラ、部分実装） | 7 / +730 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #884 | fix-needed | #234 League の役割と Main 昇格（役割表・成績表・PFSP、部分実装） | 6 / +1211 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #883 | fix-needed | #227 LUGL 型の実験（非 incremental 学習器の基準実装、部分実装） | 6 / +827 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #882 | fix-needed | #231 Neural Fictitious Self-Play 系の baseline（表形式の中核、部分実装） | 6 / +1223 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #881 | fix-needed | #229 CFR / CFR+ / DCFR の Strategy family（ゲーム木と解法器の純粋部分、部分実装） | 6 / +1289 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #880 | fix-needed | #237 AutoCFR / Algorithm Discovery（探索空間の 5 項目と held-out 採否、部分実装） | 6 / +1343 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #879 | fix-needed | #240 Quality-Diversity / PSRO 系の得点行列ニッチ（循環検出・Nash 支持集合ニッチ・殿堂登録規則） | 7 / +1254 / -5 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #878 | fix-needed | #230 Deep CFR / Neural Regret Approximation（regret matching・reservoir・MLP 近似器の部品、部分実装） | 9 / +642 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #877 | fix-needed | #232 Gumbel 探索（根ノードの Gumbel 探索の純粋計算と駆動部、部分実装） | 6 / +915 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #876 | fix-needed | #233 Expert Iteration（探索 soft target・生徒の prior 化・循環の provenance の純粋部分） | 9 / +886 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #875 | fix-needed | #238 Joint Experience / JBR 型の共有対局データ（3 方式の選択と統計の純粋部分） | 6 / +972 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #874 | fix-needed | #249 進化探索による Full Engine 構成の最適化（探索部品と適応度の純粋部分） | 7 / +1052 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #873 | fix-needed | #246 Return-conditioned 学習の前段（return-to-go と条件つき行動表） | 6 / +1296 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #872 | fix-needed | #244 NNUE 型の軽量評価（特徴アキュムレータと整数 2 層評価） | 7 / +1016 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #871 | fix-needed | #242 学習型の計算量方策（learned compute の純粋部分と勝率判定） | 9 / +1503 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #870 | fix-needed | #243 相手モデルと搾取ルーター（OpponentModel・ExploitRouter・maxmin/搾取の純粋関数） | 8 / +1303 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #869 | fix-needed | #245 行動履歴つき Transformer / 系列モデルの基盤（history model の純粋部分） | 5 / +379 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #868 | fix-needed | #250 Novelty Search による探索元の保存（仕様整理と既存実装の取り込み） | 7 / +1079 / -5 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #867 | fix-needed | #248 長履歴向けの効率的な系列ミキサー（比較の Python 純粋部分） | 5 / +970 / -23 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #866 | fix-needed | #247 軌跡生成 Transformer（Sequence Planning の仕様整理） | 3 / +140 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #865 | fix-needed | #241 Policy Distillation（教師分布と蒸留損失の Python 純粋部分） | 5 / +526 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #864 | fix-needed | #251 Model Soup（uniform・greedy 重み平均の純粋部分） | 7 / +936 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #863 | fix-needed | #253 Model Merging / Task Arithmetic（統合の純粋部分と仕様整理） | 6 / +925 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #862 | fix-needed | #254 探索順序の学習（move ordering の Python 純粋部分） | 4 / +863 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #861 | fix-needed | #252 Weight Averaging（EMA・SWA の純粋部分と比較） | 9 / +956 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #860 | fix-needed | #258 Cross-game Representation Transfer（概念転移の純粋部分と仕様整理） | 9 / +1241 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #859 | fix-needed | #256 Anytime Policy + Value（段階実行と期限の純粋部分） | 6 / +1487 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #858 | fix-needed | #257 Self-Consistency / Multi-sample Deliberation（純粋部分と仕様整理） | 6 / +747 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #857 | fix-needed | #261 Confidence Calibration（校正と conformal の純粋部分） | 6 / +1031 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #856 | fix-needed | #260 Return Distribution（分布の純粋部分と仕様整理） | 7 / +638 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #855 | fix-needed | #255 深く読む枝と削る枝の学習（方策の核と延長・削減の純粋規則） | 10 / +1672 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #854 | fix-needed | #259 Successor Features / GPI（依存なしの核と仕様整理） | 5 / +743 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #853 | fix-needed | #264 反事実候補の分離保存と不確かさ必須（保存形式と純粋部分） | 6 / +470 / -5 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #852 | fix-needed | #265 因果的特徴介入（純粋部分と仕様整理） | 6 / +695 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #851 | fix-needed | #267 対称性 / Equivariance（盤対称変換の純粋部分と仕様整理） | 6 / +2071 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #850 | fix-needed | #262 Diversity-Regularized Ensemble（多様性指標と正則化の純粋部分） | 11 / +1145 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #849 | fix-needed | #266 GNN のグラフ表現モデル family（edge_adjacency と仕様整理） | 4 / +283 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #848 | fix-needed | #269 エピソード記憶 / Case-based Reasoning（純粋部分と仕様整理） | 7 / +1041 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #847 | fix-needed | #271 過去 sample の忘却指標による優先 replay（純粋部分と仕様整理） | 7 / +901 / -4 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #846 | fix-needed | #270 継続学習の保持評価（retention の純粋部分と仕様整理） | 4 / +947 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #845 | fix-needed | #268 Retrieval-Augmented Game AI（外部 Memory の純粋部分と仕様整理） | 6 / +919 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #844 | fix-needed | #263 Adaptive Dataset Curriculum（source 配分の純粋部分と仕様整理） | 4 / +578 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #843 | fix-needed | #273 hypernetwork による条件つき adapter（部品と仕様整理） | 6 / +1527 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #842 | fix-needed | #331 危ない筋肉 World Model（部品と仕様整理） | 12 / +5395 / -34 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #841 | fix-needed | #272 メタ学習による少数 episode の適応（fast adaptation の純粋部分と仕様整理） | 6 / +788 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #840 | fix-needed | #274 Latent Plan / Option Learning（option 方策の純粋部分と仕様整理） | 6 / +560 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #839 | fix-needed | #277 マスク付き系列の事前学習（マスク処理の純粋部分と仕様整理） | 6 / +923 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #838 | fix-needed | #278 多人数対局の credit assignment（純粋計算と仕様整理） | 6 / +696 / -23 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #837 | fix-needed | #276 Representation pretraining（自己予測の純粋な損失と仕様整理） | 6 / +750 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #836 | fix-needed | #275 Unsupervised Skill Discovery（純粋部分と仕様整理） | 5 / +684 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #835 | fix-needed | #281 Automated Ablation / Scientific AI Loop（純粋部分と仕様整理） | 6 / +1102 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #834 | fix-needed | #279 Privileged Teacher / Deployable Student（純粋部分と仕様整理） | 6 / +769 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #833 | fix-needed | #280 悪手の損失を要因に分解する（純粋部分と仕様整理） | 7 / +1070 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #832 | fix-needed | #332 Worker–Explainer–Critic（WEC 設計書と既存部品） | 7 / +2387 / -12 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #831 | fix-needed | #284 Uncertainty-aware Counterfactual Search（予算配分と淘汰規則の部分実装） | 6 / +435 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #830 | fix-needed | #285 Information Gain Search（純粋部分と仕様整理） | 6 / +560 / -74 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #829 | fix-needed | #283 Game Concept Ontology（辞書と検査の部分実装） | 6 / +1096 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #828 | fix-needed | #286 Dual-control Opponent Probing（純粋部分と仕様整理） | 9 / +1461 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #827 | fix-needed | #282 Failure-driven AI Generation（純粋部分と仕様整理） | 6 / +835 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #826 | fix-needed | #288 Failure-driven AI Generation（純粋部分と仕様整理） | 6 / +634 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #825 | fix-needed | #287 Robust MDP / Distribution Shift（純粋部分と仕様整理） | 11 / +1436 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #824 | fix-needed | #290 異種教師の合議（振り分けの純粋部分） | 6 / +655 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #823 | fix-needed | #302 Preset / Technique 分離（全手法カタログの部分実装） | 8 / +512 / -10 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #822 | fix-needed | #291 パレート最適による AI 選択（純粋部分と用途別プロファイル） | 10 / +814 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #821 | fix-needed | #327 新幹線トビウオ（部分実装と仕様不足の整理） | 8 / +2170 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #820 | fix-needed | #337 たつまき公式AI（仕様不足の整理を含む部分） | 24 / +4276 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #819 | fix-needed | #292 別ゲーム教師からの抽象 head 蒸留（部分実装） | 11 / +1550 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #818 | fix-needed | #297 崩壊と罰の出来事の共通イベント（純粋部分） | 6 / +1274 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #817 | fix-needed | #293 Research Registry / Evidence Graph の部分実装 | 6 / +1432 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #816 | fix-needed | #335 純粋な技能判定・推論の設計書（部分実装） | 14 / +3771 / -35 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #815 | fix-needed | #298 counterfactual punishability 教師の純粋部分（部分実装） | 6 / +1151 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #814 | fix-needed | #300 不確かさ追加探索・棄権の規則（部分実装） | 9 / +1744 / -41 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #813 | fix-needed | #299 Over-Defense / Passivity Regression の検出（部分実装） | 9 / +1374 / -75 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #812 | fix-needed | #301 まだない世界の設計入口と部分実装（world_model_planning・official_ai_manifest・learning_setting） | 15 / +1863 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #811 | fix-needed | #338 地下鉄言霊線の部分実装（Territory・Track Graph・Engine・Registry） | 19 / +2733 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #810 | fix-needed | #304 砂漠のおてんば姫の探索契約（部分実装） | 6 / +681 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #809 | fix-needed | #307 トラップネズミの相手モデルと縮約推定（部分実装） | 9 / +1968 / -41 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #808 | fix-needed | #330 愉快なヒーローの規則信念層（部分実装） | 10 / +1642 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #807 | fix-needed | #328 ゲーム発見AI群の Cross-Game 研究基盤の部分実装 | 14 / +1789 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #806 | fix-needed | #323 League GUI / Ranking Dashboard の部分実装（League 本体は未接続） | 10 / +2333 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #805 | fix-needed | #345 リーグデータベースゴー（公式AI）の部分実装 | 9 / +2936 / -20 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #804 | fix-needed | #354 Median-Band Random AI の中央帯選択と試験（部分実装） | 8 / +2025 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #803 | fix-needed | #340 隣の席の秋沢愛菜の箱の状態と評価（部分実装） | 8 / +1152 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #802 | fix-needed | #333 司法裁判所の部品と試験（部分実装） | 6 / +2267 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #801 | fix-needed | #339 炭素呼吸の守備構造モデルと試験（部分実装） | 8 / +2106 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #800 | fix-needed | #341 夕焼けガニの所属度・状態・専門 Engine（部分実装） | 16 / +2790 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #799 | fix-needed | #343 特急レモン号の辞書式選択と計算量の記録（部分実装） | 7 / +1751 / -20 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #798 | fix-needed | #344 ゆっくりこっくりカタツムリの長手数ゲーム部品（部分実装） | 8 / +2546 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #797 | fix-needed | #353 猫の手（一様サンプリング）の部品と試験（部分実装） | 7 / +2376 / -18 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #796 | fix-needed | #350 最後の生娘の部品と試験（部分実装） | 12 / +3217 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #795 | fix-needed | #346 リーグデータベースインデックスの索引・Registry・試験（部分実装） | 8 / +2427 / -25 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #794 | fix-needed | #342 フンコロガシの純粋スコアリングとラベル（部分実装） | 9 / +1568 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #793 | fix-needed | #349 空中庭園ロールランドの仕様不足節と取り込み分の確認（部分実装） | 10 / +2972 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #792 | fix-needed | #352 Random Family の部品と単体試験（部分実装） | 9 / +2176 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #791 | fix-needed | #347 今年は不作だなあ（稲庭戦法）の純粋評価層（部分実装） | 6 / +2081 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #790 | fix-needed | #357 鳴の成りの波 PromotionWave の入力（部分実装） | 4 / +253 / -37 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #789 | fix-needed | #348 ハイパーアルコールの仕様不足節と取り込み分の確認（部分実装） | 6 / +1832 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #788 | fix-needed | #351 リーグデータベースマイナーの仕様不足節と取り込み分の実装（部分実装） | 7 / +1758 / -17 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #787 | fix-needed | #394 ボウケンシャ A の資源経済部品と仕様不足節（部分実装） | 9 / +2203 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #786 | fix-needed | #358 ノットマイナスの仕様不足節と取り込み分の確認（部分実装） | 4 / +110 / -5 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #785 | fix-needed | #362 音楽 AI の先後反転試験と仕様不足節（部分実装） | 16 / +3468 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #784 | fix-needed | #360 スタティックマシンの仕様不足節と取り込み分の参照実装（部分実装） | 11 / +1941 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #783 | fix-needed | #356 一揆千日の先後別目的関数・サイクル品質・代償モデルと仕様不足節（部分実装） | 15 / +1604 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #782 | fix-needed | #359 ダイナミックマシンの距離・割引和の純粋関数と仕様不足節（部分実装） | 5 / +517 / -9 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #781 | fix-needed | #395 金属スライムの ROM 試験追加（先後反転・詰み局面）と仕様不足節（部分実装） | 2 / +70 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #780 | fix-needed | #428 学習サイクルの核（段階・契機・採用判定・時間上限・記録）と仕様不足節を追加（部分実装） | 7 / +829 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #779 | fix-needed | #376 逃げるは恥だが役に立つ: 同点候補の試験と仕様不足節（部分実装） | 5 / +79 / -22 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #778 | fix-needed | #390 震度レーダーの設計書仕様不足節と既存枝の取り込み（部分実装） | 16 / +2966 / -11 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #777 | fix-needed | #378 専門 AI 共通基盤の FlowState digest と仕様不足節を追加（部分実装） | 10 / +563 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #776 | fix-needed | #374 未来の後悔 AI の仕様不足節を追加（部分実装） | 2 / +31 / -10 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #775 | fix-needed | #387 運命の案内人の仕様不足節と既存部品を追加（部分実装） | 10 / +2377 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #774 | fix-needed | #384 物理バックエンドの契約と参照実装を追加（部分実装） | 11 / +1404 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #773 | fix-needed | #383 Physics Decision Backend の仕様不足節を追加（部分実装） | 11 / +1840 / -23 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #772 | fix-needed | #379 辞書順目的関数の仕様不足節を追加（部分実装） | 7 / +895 / -9 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #771 | fix-needed | #389 エッグラ銀行の設計書と既存部品を追加（部分実装） | 12 / +2179 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #770 | fix-needed | #388 保険方策の部品と仕様不足節を追加（部分実装） | 12 / +2115 / -11 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #769 | fix-needed | #399 MBConv のモデル部品と設計書を追加（部分実装） | 4 / +415 / -6 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #768 | fix-needed | #380 Safe Conversion の仕様不足節と設計書の整理（部分実装） | 7 / +1420 / -9 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #767 | fix-needed | #392 情報を忘れる観測の設計書と部品を追加（部分実装） | 7 / +1718 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #766 | fix-needed | #375 諸葛亮二世の計画一貫性部品を追加（部分実装） | 6 / +2449 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #765 | fix-needed | #404 盤面の関係グラフと融合の部品を追加（部分実装） | 9 / +1735 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #764 | fix-needed | #402 融合モデルの CNN 出力チャンネル分離と試験修正、設計書を追加（部分実装） | 5 / +646 / -52 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #763 | fix-needed | #476 決定木の分割規則（split_rules）と深さ上限を追加（部分実装） | 19 / +3897 / -3 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #762 | fix-needed | #401 冗長特徴の生成規則（ghost_feature_plan）を追加（部分実装） | 6 / +1081 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #761 | fix-needed | #403 熊のリンの関係辺の仕様不足節を追加（部分実装） | 15 / +2171 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #760 | fix-needed | #433 MCTS 式の初期種と決定的な乱数式の生成を追加（部分実装） | 17 / +3331 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #759 | fix-needed | #406 図書委員のリンネの Library 設計書と永続 Library の試験を追加（部分実装） | 10 / +1714 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #758 | fix-needed | #410 王手されている側の解消手の列挙を追加（部分実装） | 13 / +1183 / -51 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #757 | fix-needed | #441 Go-Explore アーカイブの完全な履歴鍵と容量理由を追加（部分実装） | 9 / +1025 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #756 | fix-needed | #405 ブザービーターの終了評価と設計書を追加（部分実装） | 6 / +1150 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #755 | fix-needed | #416 地底探索の層展開順と TT 根手参照の併合を追加（部分実装） | 6 / +2462 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #754 | fix-needed | #414 現在局面を深く考える推論器の収束規則と予算の切り詰めを追加（部分実装） | 7 / +1549 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #753 | fix-needed | #418 どこか物憂げな少女の戦略仮説と反証の設計書を追加（部分実装） | 19 / +2825 / -2 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #752 | fix-needed | #445 コトダマ沼の型付き述語の検査を追加（部分実装） | 19 / +5147 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #751 | fix-needed | #435 M2CTS の専門家選択規則を純粋関数へ分け、境界の試験を追加（部分実装） | 15 / +5634 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #750 | fix-needed | #486 純粋 CMA-ES の加重組換えと同点規則の試験を追加（部分実装） | 6 / +163 / -12 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #749 | fix-needed | #474 ビーム探索の同点・候補順の試験と既定値の理由を追加（部分実装） | 13 / +2652 / -7 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #748 | fix-needed | #419 異議申立ての判定規則と異議の記録を追加（部分実装） | 6 / +1695 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #747 | fix-needed | #469 きらりの戦局の流れ特徴（利きの増減）を追加（部分実装） | 11 / +2280 / -0 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, metadata; 有効な CI が無い（skipped のみ） |
| #746 | fix-needed | #436 Proof-Number MCTS の統計 backup を証明数の更新と分離（部分実装） | 17 / +1863 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #745 | fix-needed | #440 ファジィ推論の規則構造の検査を追加（部分実装） | 18 / +2291 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #744 | fix-needed | #439 Bonanza Method の教師組の収集と採否規則を追加（部分実装） | 6 / +1315 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #743 | fix-needed | #443 賢者メリースライムの公式AI成果の登録簿の基幹を追加（部分実装） | 24 / +3397 / -0 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, metadata; 有効な CI が無い（skipped のみ） |
| #742 | fix-needed | #470 おばけのヒイラギの同点の提出順の試験と設計書を追加（部分実装） | 8 / +1528 / -0 | CI 失敗: metadata; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test; 有効な CI が無い（skipped のみ） |
| #741 | fix-needed | #483 pure SSS* の上界の記録を追加（部分実装） | 8 / +2983 / -8 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #740 | fix-needed | #467 夜のおばけ なな の設計書を最新の実装状況に合わせて更新（設計のみ） | 9 / +2005 / -0 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, metadata; 有効な CI が無い（skipped のみ） |
| #739 | fix-needed | #98 AI 作成 UI の基本フローに推奨の前処理の案内を追加（部分実装） | 16 / +2306 / -5 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, metadata; 有効な CI が無い（skipped のみ） |
| #738 | fix-needed | #473 名前なし Reference AI 全候補の入出力・既定値・依存先を設計書に追記（設計のみ） | 1 / +232 / -1 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #737 | fix-needed | #482 best-first search の open 集合と評価値比較を分離（部分実装） | 4 / +316 / -61 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), metadata |
| #736 | fix-needed | #479 SVM の線形判別（Pegasos）を追加（部分実装） | 17 / +3094 / -1 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, metadata; 有効な CI が無い（skipped のみ） |
| #735 | fix-needed | #488 Thompson sampling の厳密 Bernoulli 版の勝敗更新を追加（部分実装） | 4 / +104 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (g++), metadata |
| #734 | fix-needed | #477 Random Forest の既存実装を main に取り込み、仕様不足を記録（部分実装） | 5 / +1291 / -1 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++); CI 実行中: CodeQL C++解析, Sanitizers (g++) |
| #733 | fix-needed | #481 Naive Bayes の Reference AI の既存実装を main に取り込む（部分実装） | 8 / +1615 / -0 | CI 失敗: metadata; CI 実行中: Sanitizers (clang++), Sanitizers (g++), build-test |
| #732 | fix-needed | #478 Gradient Boosting の Reference AI の学習率試験を追加（部分実装） | 5 / +1112 / -0 | CI 実行中: Sanitizers (clang++), Sanitizers (g++), metadata |
| #731 | fix-needed | #487 交差エントロピー法の Reference AI を追加（部分実装） | 9 / +2214 / -12 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (g++), metadata |
| #730 | fix-needed | #489 EXP3 の既存実装を main に取り込む（部分実装、コード変更なし） | 12 / +2378 / -6 | CI キャンセル: Sanitizers (g++); CI 実行中: Sanitizers (clang++), build-test, metadata |
| #729 | fix-needed | #485 Tabu Search の時間上限試験と既定値の理由を追加（部分実装） | 4 / +27 / -3 | CI キャンセル: Sanitizers (clang++); CI 実行中: CodeQL C++解析, metadata |
| #728 | fix-needed | #480 pure_knn の依存先の確認結果を設計書に記録（部分実装） | 6 / +1078 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++); CI 実行中: Sanitizers (clang++) |
| #727 | fix-needed | #484 Simulated Annealing の既定値の理由と依存先の所在を明記（部分実装） | 2 / +8 / -8 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (clang++), Sanitizers (g++) |
| #726 | fix-needed | #75 Trainer v1 の採用判定（judge_path_adoption）を追加（部分実装） | 6 / +445 / -1 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #725 | fix-needed | #81 モデルハブのパッケージ詳細画面の既存実装を main に取り込む（部分実装） | 4 / +173 / -10 | CI 失敗: metadata |
| #724 | fix-needed | #503 高速コアの停止時に返す手の規則を明文化し試験を追加（部分実装） | 17 / +6241 / -1 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (g++), metadata |
| #723 | fix-needed | #500 data-generation-only league の生成局記録と候補の絞り込み（部分実装） | 11 / +1767 / -1 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (clang++), Sanitizers (g++) |
| #722 | fix-needed | #102 JSON / JSONL io の wire 互換 fixture に clock 非0値を追加（部分実装） | 5 / +61 / -1 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #721 | fix-needed | #511 番犬ヌーヌーの Territory Dataset Recipe と provenance を追加（部分実装） | 6 / +885 / -3 | CI 失敗: build-test; CI 実行中: CodeQL C++解析, Sanitizers (clang++), metadata |
| #720 | fix-needed | #505 全AI設計の再監査（シーソーと preset 照合）の記録を追加（部分実装） | 4 / +204 / -0 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (clang++) |
| #719 | fix-needed | #543 終局の裁定の順序（詰み・千日手・500手・上限）を追加 | 5 / +386 / -21 | CI 失敗: build-test, metadata; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #941 |
| #718 | fix-needed | #69 学習の実行器の sample 作成と候補記録を追加（部分実装） | 13 / +1135 / -17 | CI 失敗: metadata; CI 実行中: CodeQL C++解析, Sanitizers (clang++), build-test |
| #717 | fix-needed | #510 対局 runner の分岐の揺らぎの規則と検査を追加（部分実装） | 7 / +353 / -15 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (g++) |
| #716 | fix-needed | #513 familiarity の閾値の決め方と判定規則を追加（実測は未実施） | 4 / +601 / -16 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++); CI 実行中: Sanitizers (g++), build-test |
| #715 | fix-needed | #514 番犬ヌーヌーの fallback 理由の区分と理由別集計を追加（部分実装） | 10 / +1429 / -2 | CI 失敗: build, build-test, metadata; CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++); 有効な CI が無い（skipped のみ） |
| #714 | fix-needed | #515 番犬ヌーヌー Package の検査・保存と版の判定を追加（部分実装） | 6 / +475 / -1 | CI 失敗: build-test, metadata |
| #713 | fix-needed | #518 メリースライムへの Expert 接続（予算配分と統合の I/F）を追加（部分実装） | 7 / +1206 / -45 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (g++) |
| #712 | fix-needed | #80 セキュリティプロファイル保存 API の完了条件対応表を追加（部分実装） | 4 / +627 / -43 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (g++) |
| #711 | fix-needed | #97 基本の人間が指せる対局画面（部分実装） | 16 / +2794 / -13 | CI 失敗: build-test, metadata |
| #710 | fix-needed | #64 Model Hub 拒否理由表示（部分実装） | 5 / +389 / -8 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++) |
| #709 | fix-needed | #517 AI プール登録記録の検査（verify_pool_record）を追加（部分実装） | 9 / +785 / -1 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #944 |
| #708 | fix-needed | #516 縄張り専用 benchmark の局面集合（領域ごとの選定と指紋）を追加（部分実装） | 8 / +1571 / -16 | CI 失敗: build-test, metadata |
| #707 | fix-needed | #519 完了条件22の既定値の理由と sweep の seed 割り当てを追加（部分実装） | 5 / +410 / -0 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (clang++), Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #945 |
| #706 | fix-needed | #16 メリースライムエンジンの終局・同点・失敗時の試験を追加する | 16 / +2469 / -4 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #565 |
| #705 | fix-needed | #508 番犬ヌーヌーの同型判定 I/F と残件の決定を追加（部分実装） | 3 / +88 / -3 | CI 失敗: build-test, metadata; CI 実行中: Sanitizers (g++) |
| #704 | fix-needed | #79 OS サンドボックス backend の未実装理由と能力報告の試験を追加する | 5 / +332 / -7 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #703 | fix-needed | #99 学習・評価UIの仮対戦検査と出力設定の導線判定を修正（部分実装） | 8 / +818 / -0 | CI 失敗: build, build-test, metadata; CI キャンセル: Sanitizers (clang++); CI 実行中: Sanitizers (g++) |
| #702 | fix-needed | #56 推論停止方針に inf モードを追加する | 4 / +391 / -17 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++) |
| #701 | fix-needed | #88 プレイヤー観測 JSON パーサの異常系試験と注釈を補う | 4 / +140 / -21 | CI 失敗: build-test, metadata |
| #700 | fix-needed | #86 画面認識入力アダプタの注釈と既定値の Issue 番号を補う | 4 / +450 / -1 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #699 | fix-needed | #105 1.0.0 手動確認手順の各項目に対応 Issue を追加 | 1 / +74 / -39 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++) |
| #698 | fix-needed | #94 Model Hub とセキュリティ文書の用語・責務境界を日本語で整理 | 4 / +71 / -3 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++) |
| #697 | fix-needed | #87 違法手の表示と盤面不変の再操作を1手の適用結果として実装 | 6 / +407 / -5 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #696 | fix-needed | #93 AI文書の見出しを日本語併記へ統一 | 9 / +331 / -33 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #695 | fix-needed | #84 Game-facing Player API v1 の試験と未実装範囲の明記 | 4 / +496 / -18 | CI 失敗: metadata |
| #694 | fix-needed | #85 対局履歴 Record v1 の試験と完了条件の対応を追加 | 2 / +78 / -1 | CI 失敗: build-test, metadata |
| #693 | fix-needed | #38 多エンジン再評価バッチの試験と完了条件の対応を追加 | 2 / +91 / -1 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #692 | fix-needed | #92 学習・Dataset・AI作成ツール文書の見出しを日本語正本へ統一 | 20 / +128 / -156 | CI 失敗: metadata |
| #691 | fix-needed | #78 Model Hub 信頼状態ストアの確認結果を設計書に記録 | 1 / +10 / -1 | CI 失敗: metadata |
| #690 | fix-needed | #8 多エンジン再評価の全失敗時の検査と未対応範囲の明記 | 2 / +43 / -1 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++) |
| #689 | fix-needed | #58 学習サンプル形式の設計書に完了条件の対応と未解決を追加 | 2 / +37 / -2 | CI 失敗: build-test, metadata |
| #688 | fix-needed | #91 開発・Codex 向けドキュメントの境界反映と節番号の修正 | 6 / +83 / -52 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #687 | fix-needed | #90 主要仕様書の日本語正本へのリンク修正 | 8 / +9 / -9 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #686 | fix-needed | #47 Tuned Tree の教師候補 JSON Lines 出力 | 11 / +1462 / -2 | CI 失敗: build-test, metadata |
| #685 | fix-needed | #55 NearBestRandomizer の確認と未実装範囲の明記 | 6 / +223 / -17 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #684 | fix-needed | #46 Tuned Tree の出所別統計の未実装範囲の明記 | 7 / +386 / -3 | CI 失敗: build-test, metadata; 同じ Issue の別ブランチ（重複候補）: #929 |
| #683 | fix-needed | #77 新規AI手法の横展開 Review 記録テンプレート | 5 / +553 / -11 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #682 | fix-needed | #50 Champion Gate の履歴の保存と読込 | 4 / +203 / -8 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++) |
| #681 | fix-needed | #60 手法移植の provenance 記録の検査 MPR108 の追加 | 4 / +469 / -1 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #680 | fix-needed | #49 Dataset Transformer の完了条件対応の設計書 | 5 / +184 / -4 | CI 失敗: metadata |
| #679 | fix-needed | #52 悪手ラベルの判定元の引き継ぎと既定値の理由記載 | 6 / +340 / -7 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++) |
| #678 | fix-needed | #59 Runtime / Core / Adapter 依存境界の設計書化 | 1 / +24 / -2 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #677 | fix-needed | #48 Dataset Recipe Resolver の確認と設計書の更新 | 5 / +131 / -10 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #676 | fix-needed | #10 Model Registry v1 の確認と後続の取り込み | 0 / +0 / -0 | CI 失敗: metadata |
| #675 | fix-needed | #54 Risk Search Strategy の I/F と試験の確認 | 5 / +351 / -3 | CI 失敗: build-test, metadata |
| #674 | fix-needed | #6 共通学習データの試験追加 | 1 / +25 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #673 | fix-needed | #53 n-step collapse の blame assignment 設計と試験の確認 | 3 / +25 / -7 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #921 |
| #672 | fix-needed | #51 自動調整 Strategy 共通 I/F の設計書追記 | 2 / +51 / -5 | CI 失敗: metadata |
| #671 | fix-needed | #45 探索戦略の境界テストと未実装範囲の文書化 | 6 / +377 / -2 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #926 |
| #670 | fix-needed | #553 Issue 553 の続き | 8 / +2309 / -0 | CI 失敗: build, build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #669 | fix-needed | #552 Successor Features TD(0) と重み推定 | 11 / +1888 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++); 同じ Issue の別ブランチ（重複候補）: #942 |
| #668 | fix-needed | #74 Merry Slime 定跡接続 | 18 / +2715 / -6 | CI 失敗: build-test, metadata |
| #667 | fix-needed | #41 前処理 Pipeline v1 | 8 / +1775 / -1 | CI 失敗: build-test, metadata |
| #666 | fix-needed | #14 Training Recipe 完了条件の対応 | 6 / +91 / -1 | CI 失敗: metadata |
| #665 | fix-needed | #9 Training Checkpoint 再開試験 | 4 / +267 / -7 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #664 | fix-needed | #555 Information Gain 除去 ablation | 9 / +1502 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #663 | fix-needed | #24 Package 権限検査 | 6 / +1642 / -1 | CI 失敗: build-test, metadata |
| #662 | fix-needed | #- 並列担当の台帳検査（停止フック） | 5 / +182 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #661 | fix-needed | #43 Trainer 共通 I/F と reference trainer | 9 / +1292 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #660 | fix-needed | #493 純粋候補の Registry と league 登録 | 184 / +2456 / -35142 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #659 | fix-needed | #15 BadMoveEvaluator の試験追加 | 2 / +148 / -2 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #658 | fix-needed | #556 星屑の標本箱: 取消しフラグ | 10 / +2142 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #657 | fix-needed | #44 Move Selector の共通 I/F | 2 / +66 / -1 | CI 失敗: metadata |
| #656 | fix-needed | #548 リーグ対局上限の方針 | 16 / +1150 / -57 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #655 | fix-needed | #210 StrategyEngine・Game Adapter・Manifest の接続 | 41 / +8207 / -19 | CI 失敗: build-test, metadata |
| #654 | fix-needed | #558 風読みメタ学習: 設定検査と task 分割 | 6 / +1961 / -0 | CI 失敗: build-test, metadata |
| #653 | fix-needed | #212 重みの自動調整とリーグ観測の組み立て | 16 / +2225 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #652 | fix-needed | #559 琥珀の森: 量子化と群分割 | 10 / +2803 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #651 | fix-needed | #66 リーグ評価器（対局は利用者側） | 10 / +1537 / -8 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #638 |
| #650 | fix-needed | #557 休眠ライブラリの model_version | 6 / +1503 / -0 | CI 失敗: build-test, metadata |
| #649 | fix-needed | #563 教師合意の文書更新 | 6 / +895 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #900 |
| #648 | fix-needed | #509 定跡の橋渡し（bridge） | 6 / +871 / -11 | CI 失敗: metadata |
| #647 | fix-needed | #512 SFEN 特徴量の定義 | 4 / +1000 / -3 | CI 失敗: build-test, metadata |
| #646 | fix-needed | #71 ミスの収集: 追加試験と閾値の文書 | 4 / +156 / -4 | CI 失敗: build-test, metadata |
| #645 | fix-needed | AI手法カタログと Strategy / Trainer 共通契約を追加する（#205） | 5 / +1324 / -19 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #624 |
| #644 | fix-needed | AI Package Sandboxed Runner の実プロセス検査を追加する（#63） | 3 / +287 / -0 | CI 失敗: build, metadata |
| #643 | fix-needed | AI Package manifest の権限・資源上限の境界テストを追加する（#61） | 2 / +37 / -0 | CI 失敗: metadata; 同じ Issue の別ブランチ（重複候補）: #939 |
| #642 | fix-needed | Script Player transport を追加する（#65） | 5 / +1042 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #641 | fix-needed | パイプライン Manifest と段階の順次実行を追加する（#67） | 8 / +1121 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++) |
| #640 | fix-needed | 防御性能 Metrics v1 の敗率と安全な勝ち切り率を追加する（#72） | 6 / +173 / -19 | CI 失敗: build-test, metadata; 同じ Issue の別ブランチ（重複候補）: #634 |
| #639 | fix-needed | かたいやつ用 Dataset Recipe の来歴照合と区分重複拒否を追加する（#70） | 4 / +73 / -6 | CI 失敗: metadata; 同じ Issue の別ブランチ（重複候補）: #940 |
| #638 | fix-needed | 学習テンプレート Registry の既定値確定と探索器を追加する（#66） | 7 / +987 / -8 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #651 |
| #636 | fix-needed | 経路を考慮する候補手評価の境界を追加する (#57) | 6 / +789 / -0 | CI 失敗: build-test; CI キャンセル: Sanitizers (g++) |
| #635 | merge-ready | 共通メタデータの検査を拡張する (#22) | 3 / +311 / -3 | CI 全件が成功または skipped、競合なし（差分の範囲確認は未実施） |
| #634 | duplicate | 防御性能 Metrics v1 の設計書と仮のしきい値の扱いを追加する (#72) | 5 / +115 / -11 | 同じ Issue の別ブランチ: #640 |
| #633 | fix-needed | Model Download: 配布物の取得・SHA-256照合・再試行・原子的配置を実装する（#40） | 7 / +1672 / -3 | CI キャンセル: Sanitizers (clang++); 同じ Issue の別ブランチ（重複候補）: #943 |
| #632 | fix-needed | AI索引: README の重複表を整理する（#95） | 1 / +2 / -75 | CI キャンセル: Sanitizers (g++) |
| #631 | fix-needed | 攻撃性能 Metrics v1 の集計を追加する（#195） | 6 / +659 / -0 | CI キャンセル: Sanitizers (clang++) |
| #630 | fix-needed | Issue #372 の実装 | 7 / +366 / -2 | CI 失敗: metadata |
| #629 | fix-needed | Issue #371 の実装 | 6 / +879 / -0 | CI 失敗: metadata |
| #628 | fix-needed | 公式AI 実装接続の監査と設計欠落一覧を追加する (#4 (#498) | 2 / +136 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #627 | fix-needed | docs: 過去公式AI実装アーキテクチャを監査し5分類へ� (#382) | 2 / +160 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #626 | fix-needed | Pure / Reference AI の共通契約 v1 を追加 (#317) (#317) | 2 / +139 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (g++) |
| #625 | fix-needed | 履歴つき探索の共有契約を設計書にまとめる (#217) (#217) | 3 / +194 / -23 | CI 失敗: metadata |
| #624 | fix-needed | AI手法カタログと Strategy / Trainer 共通 I/F の設計を追� (#205) | 2 / +361 / -19 | CI 失敗: metadata; 同じ Issue の別ブランチ（重複候補）: #645 |
| #623 | fix-needed | Tabu Searchの千日手判定・時間確認・深さ制限を改め�� (#542) | 6 / +296 / -29 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++) |
| #622 | fix-needed | Pure Thompson: 改訂（#541）の承認欄を未承認に戻す (#541) | 7 / +767 / -60 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #621 | fix-needed | Pure Best-First の深さ・消費量の報告と設定 hash を監査 (#540) | 8 / +242 / -16 | CI 失敗: metadata |
| #620 | fix-needed | 将棋打ちのJS v0 の評価器と増分検査を追加する (#412) (#412) | 5 / +1018 / -0 | CI 失敗: build-test, metadata |
| #619 | fix-needed | リリカルスライムの Board-MobileNet 単体部品と設計書�� (#400) | 6 / +1089 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #618 | fix-needed | feat: ウィードスライム v0 の ConvNeXt 系盤面 trunk と頭� (#398) | 8 / +2334 / -41 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++) |
| #617 | fix-needed | 泉のクリスタルスライムの学習データ混合を追加す� (#397) | 12 / +1383 / -0 | CI 失敗: Sanitizers (clang++), build, build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #616 | fix-needed | Who is your father？: 純粋GAの核と設計書を追加する (#393 (#393) | 6 / +1382 / -0 | CI 失敗: metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #615 | fix-needed | 命絆 v1: 生態系の中核（Genome・EcoVote・誕生と死亡・� (#391) | 6 / +1273 / -0 | CI 失敗: metadata |
| #614 | fix-needed | RatingStoreの固定ログ再構築と破損検出の回帰試験を�� (#562) | 5 / +607 / -138 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++), Sanitizers (g++); 同じ Issue の別ブランチ（重複候補）: #910 |
| #613 | fix-needed | データ生成リーグに高速強豪層の参加者設定・quota�� (#549) | 6 / +734 / -1 | CI 失敗: build-test, metadata |
| #612 | fix-needed | リーグRatingStoreに対局IDの冪等commitと決定的な並列結 (#546) | 5 / +465 / -138 | CI 失敗: build-test, metadata |
| #611 | fix-needed | MatchClock の時間範囲と累積の境界を検証する (#545) (#545) | 5 / +318 / -53 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (clang++) |
| #610 | fix-needed | muzero の Preset 登録を追加（#221、設定値は仮） (#221) | 20 / +2175 / -7 | main と競合（mergeable=false）; 有効な CI が無い（skipped のみ） |
| #609 | fix-needed | Issue #554: MTD(f) 探索の純粋候補 pure_mtdf_search | 9 / +1327 / -0 | CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #608 | fix-needed | Issue #550: 翡翠山の秘水（Mamba/SSM 型 AI）v0 基盤 | 12 / +1861 / -0 | CI 失敗: build-test; CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #607 | fix-needed | Issue #547: Dataset Registry の系譜・漏洩防止・公開判定 | 11 / +1901 / -2 | CI 失敗: build-test; CI キャンセル: Sanitizers (g++) |
| #606 | fix-needed | Issue #544: Runtime の対話の期限・中断契約を統一 | 15 / +838 / -187 | CI キャンセル: Sanitizers (g++) |
| #605 | fix-needed | Issue #326: 迷宮の入口: 負けない範囲で局面複雑性と相手探索負荷を最大化する公式AI | 7 / +2099 / -0 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #604 | fix-needed | Issue #325: 酒酔いアメーバ: 自軍の駒数を増殖させることを重視するMaterial-Count公式AI | 1 / +21 / -14 | CI 失敗: build-test, metadata; CI キャンセル: Sanitizers (g++) |
| #603 | fix-needed | Issue #324: アリの巣: 物理エンジン上の進化するアリ集団で合法手の餌を選ぶSwarm公式AI | 6 / +1471 / -0 | CI 失敗: build-test, metadata |
| #602 | fix-needed | Issue #322: あなたはhejkrfikfですか？: 合法手を順番にYes/No判定して最初に受理した手を指すSequential Accept/Reject公式AI | 9 / +1301 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #601 | fix-needed | Issue #320: Doorsへようこそ: 手作り評価を極力排し巨大Neural Networkの算術だけで勝ちに行く公式AI | 9 / +1474 / -41 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #600 | fix-needed | Issue #319: 不気味な種: 評価関数そのものを自己合成・進化させて勝ちに行くSymbolic Evaluation公式AI | 11 / +1504 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #599 | fix-needed | Issue #318: タダシサノウタ: 合法/違法フィードバックだけから将棋ルールを重みに獲得する公式AI | 6 / +1520 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #598 | fix-needed | Issue #316: 神意ゼミの劣等生 ユナ: Privileged Teacher → Deployable Studentで特権知識を実戦AIへ圧縮するKadoka公式AI | 6 / +1680 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #597 | fix-needed | Issue #315: ヒトモドキ: Transformer / Game Sequence Modelで対局履歴を理解するKadoka公式AI | 7 / +1012 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #596 | fix-needed | Issue #314: ピピ、ガガガ...ポカン: Retrieval-Augmented / Episodic Memoryで経験を検索・再利用するKadoka公式AI | 6 / +1320 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #595 | fix-needed | Issue #313: だから僕は将棋をやめた: Expert Iterationで探索と学習を反復強化するKadoka公式AI | 7 / +1846 / -41 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #594 | fix-needed | Issue #312: エゴギターマシーン: Gumbel AlphaZero系の少量探索効率を極限まで高めるKadoka公式AI | 10 / +2711 / -41 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #593 | fix-needed | Issue #310: トレーニングセンターのライムちゃん: Failure-driven / Adversarial Learningで弱点を潰し続けるKadoka公式AI | 7 / +1447 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #592 | fix-needed | Issue #309: 涙のハートゴーレム: CFR / Deep CFR + Counterfactual Learningで最高クラスを目指すKadoka公式AI | 10 / +1918 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #591 | fix-needed | Issue #308: 真昼のほうき星: Distributional Value + Risk-aware Decisionで最高クラスの実戦強度を目指すKadoka公式AI | 10 / +1957 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #590 | fix-needed | Issue #305: 雪の村の死神ユキムラ: NNUE系高速評価 + 強化Alpha-Betaで強さを追求するKadoka公式AI | 6 / +1218 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #589 | fix-needed | Issue #216: おばけ かどか: 不完全な盤面認識とKadoka Brainで「ここ」と指す超軽量AIを設計・実装する | 15 / +2214 / -37 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #588 | fix-needed | Issue #203: おばけ まる: 不完全な局所推論で指す intentionally weak Obake AI を設計・実装する | 15 / +2282 / -0 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata; 有効な CI が無い（skipped のみ） |
| #586 | fix-needed | UI Analyzer を配布先の画面まで検査する経路を追加する | 15 / +1661 / -39 | CI 実行中: CodeQL C++解析, Sanitizers (clang++), Sanitizers (g++), build, build-test, metadata, ui-analyzer; 有効な CI が無い（skipped のみ） |
| #585 | fix-needed | リリース前 E2E 実行器を CTest に登録する | 3 / +41 / -7 | CI キャンセル: Sanitizers (g++) |
| #583 | fix-needed | ユーザーモデル E2E の煙試験を追加する | 3 / +156 / -9 | CI キャンセル: Sanitizers (clang++) |
| #577 | fix-needed | リーグの収束指標（最善手一致率・top-k重なり）を追加する（#68） | 6 / +756 / -0 | CI 失敗: metadata |
| #569 | fix-needed | #471 公式AIの紹介メタデータと一覧生成（紹介文は一部未作成） | 6 / +448 / -2 | CI キャンセル: Sanitizers (clang++), Sanitizers (g++) |
| #565 | fix-needed | #16 確信度の版付けと停止条件の配線（WIP） | 16 / +1878 / -4 | CI キャンセル: Sanitizers (clang++), build-test; 同じ Issue の別ブランチ（重複候補）: #706 |
| #528 | fix-needed | 大工の血税（#377）の残りの完了条件を実装する | 12 / +2283 / -0 | CI キャンセル: Sanitizers (clang++) |
| #526 | fix-needed | Gaka（#370）の残りの完了条件を実装する | 22 / +2976 / -0 | CI キャンセル: Sanitizers (g++) |
