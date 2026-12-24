# PR 整理（Issue #147）: 開いている PR の分類

- 目的: Issue #147（P1 詳細計画）で、開いているPRを merge-ready・fix-needed・dependency-waiting・duplicate に分類した結果を記録します。
- 状態: 記録（2026-12-24 時点。PRの現状は GitHub と CI を正とする）
- 最終確認日: 2026-12-24

## 要約

- 対象: Issue #147（[P1][詳細計画] 将棋AIの積み上げPRを依存順にレビュー）。2026-12-24 時点で、`state=open` の PR は **57 件**（Issue 本文の起票時 20 件から増えている）。
- 分類の結果: merge-ready **0 件** / fix-needed **57 件** / dependency-waiting **0 件** / duplicate **0 件**。
- merge-ready が 0 件の理由: 全 57 件の最新 CI に、失敗・キャンセル・実行中・競合のいずれかが含まれるため。
- base は全 57 件が `main` で、別の作業ブランチを base にした積み上げ PR は無い。「依存先が未マージ」と本文に書かれた PR も無い（#636 は依存先 PathHistory v1 が main に入っている）。
- 同じ Issue 番号を持つ PR の重複は、ブランチ名と件名からは見つからなかった。
- 本書は分類と根拠の記録のみ。PR へのコメント・マージ・承認・クローズは行わない。

## 分類の基準

| 分類                 | 判定条件（上から順に適用）                                            |
| ------------------ | -------------------------------------------------------- |
| fix-needed         | mergeable が false（main と競合）、または最新 CI に失敗・キャンセル・実行中が含まれる。 |
| merge-ready        | 最新 CI が全件成功し、競合が無い。差分が Issue の範囲内であることを確認した後に限る。         |
| dependency-waiting | 本文「依存」欄に、未マージの PR または Issue が書かれている。                     |
| duplicate          | 同じ Issue 番号を別ブランチが実装している、または内容が同一である。                    |

- CI は、同じ check 名の最新の実行結果だけを見る（再実行で置き換わった古い結果は使わない）。
- 「差分が Issue の範囲内」は、PR 本文の「担当 / 編集範囲」欄とブランチ名の Issue 番号で確認する。全 PR のファイル単位の照合は未実施のため、merge-ready の判定時に別途行う。
- 失敗した check 名のうち `metadata` と `build-test` が多い。ログの中身は未調査で、原因の切り分けは次の作業とする。

## 未解決点

- 「CI 全件成功」の PR が 0 件のため、マージ候補の実数は今回の判定では出ていない。キャンセルのみの PR（CI キャンセル、ng=0）は、再実行後に merge-ready 候補になる。
- 依存順の処理は、Issue 本文の積み上げ例（#136 → #137 → … → #145）が現在の open 一覧に無いため、この一覧では実施できない。
- 単独の PR 統合と依存の再検証は、本書の判定を基に別の作業として行う。

## 失敗の共通原因

- 対象: #630（claude/ai-issue-372-w26-1797998756）、#629（claude/ai-issue-371-w26-1797998756）、#628（claude/ai-issue-498-w22-1797996376）の3件。取得時点: 2026-12-24（head SHA は 8b094a0、6a100f4、d75a663 で始まる）。
- 取得方法: `gh api .../commits/<head sha>/check-runs` の output.summary は失敗 check では空だった。原因は `gh api .../actions/jobs/<job id>/logs` の末尾エラー行（行数を絞って読んだ）で確定した。
- 原因 1（metadata）: PR 本文の「自己レビュー」の4項目のうち、未チェック（`- [ ]`）が残っている。`tools/pr_metadata_check.py` が「自己レビューの4項目を確認して [x] にしてください」を出し、exit 1 になる。3件とも、チェック済みが3件でも1件未チェックなら失敗する（#630: 未チェック1・チェック済み3、#629: 同 1・3、#628: 未チェック2・チェック済み2）。対応は、PR 本文の4項目を確認して [x] にすること（PR 本文の編集は本書の作業では行わない）。
- 原因 2（build-test）: `mdformat --check` が失敗し、「is not formatted」で終了する。対象は、3件が共通で変更している `doc/README.md` と、各 PR の設計書（#630: `doc/ai/FLOW_METER_V1.md`、`doc/ai_catalog/ISSUES_428-357.md`、#629: `doc/ai/FORESHADOW_V1.md`、#628: `doc/ai/OFFICIAL_AI_CONNECTION_AUDIT_V1.md`）。ビルド・C++ の検査ではなく、Markdown の整形検査で止まっている。対応は、該当ファイルに mdformat を適用すること。
- 補足: #628 の「Sanitizers (clang++)」は cancelled で、失敗の原因には含めない（再実行の対象）。CodeRabbit と Sourcery は skipped（OSS の手動レビュー設定と無料枠の上限）で、CI の失敗原因ではない。
- 結論: 3件の build-test と metadata の失敗は、コードではなく文書（PR 本文のチェック欄と Markdown の整形）が原因。依存順の確認は、この2点を直した後に行う。

## 一覧（57 件）

分類と根拠は、GitHub API から取得した PR のブランチ・差分行数・最新 CI 結果を基にしている（取得時点: 2026-12-24）。

| PR   | 分類         | 件名                                          | 差分（ファイル / +行 / -行） | 根拠                                          |
| ---- | ---------- | ------------------------------------------- | ------------------ | ------------------------------------------- |
| #636 | fix-needed | 経路を考慮する候補手評価の境界を追加する (#57)                  | 6 / +789 / -0      | CI 実行中（6 件）。結果確認後に判断                        |
| #635 | fix-needed | 共通メタデータの検査を拡張する (#22)                       | 3 / +311 / -3      | CI 実行中（4 件）。結果確認後に判断                        |
| #634 | fix-needed | 防御性能 Metrics v1 の設計書と仮のしきい値の扱いを追加する (#72)   | 5 / +115 / -11     | CI 実行中（3 件）。結果確認後に判断                        |
| #633 | fix-needed | Model Download: 配布物の取得・SHA-256照合・再試行・原子的配置… | 7 / +1672 / -3     | CI がキャンセル（1 件）。再実行後に判断                      |
| #632 | fix-needed | AI索引: README の重複表を整理する（#95）                 | 1 / +2 / -75       | CI がキャンセル（1 件）。再実行後に判断                      |
| #631 | fix-needed | 攻撃性能 Metrics v1 の集計を追加する（#195）              | 6 / +659 / -0      | CI がキャンセル（1 件）。再実行後に判断                      |
| #630 | fix-needed | Issue #372 の実装                              | 7 / +366 / -2      | CI 失敗: build-test/metadata（success 5）       |
| #629 | fix-needed | Issue #371 の実装                              | 6 / +879 / -0      | CI 失敗: build-test/metadata（success 5）       |
| #628 | fix-needed | 公式AI 実装接続の監査と設計欠落一覧を追加する (#4 (#498)         | 2 / +136 / -0      | CI 失敗: build-test/metadata（success 4）       |
| #627 | fix-needed | docs: 過去公式AI実装アーキテクチャを監査し5分類へ� (#382)       | 2 / +160 / -0      | CI 失敗: build-test/metadata（success 5）       |
| #626 | fix-needed | Pure / Reference AI の共通契約 v1 を追加 (#317) (#… | 2 / +139 / -0      | CI 失敗: build-test/metadata（success 5）       |
| #625 | fix-needed | 履歴つき探索の共有契約を設計書にまとめる (#217) (#217)          | 3 / +194 / -23     | CI 失敗: metadata（success 6）                  |
| #624 | fix-needed | AI手法カタログと Strategy / Trainer 共通 I/F の設計を追�… | 2 / +361 / -19     | CI 失敗: metadata（success 6）                  |
| #623 | fix-needed | Tabu Searchの千日手判定・時間確認・深さ制限を改め�� (#542)     | 6 / +301 / -34     | CI 失敗: build-test/metadata（success 4）       |
| #622 | fix-needed | Pure Thompson: 改訂（#541）の承認欄を未承認に戻す (#541)   | 7 / +767 / -60     | CI 失敗: build-test/metadata（success 3）       |
| #621 | fix-needed | Pure Best-First の深さ・消費量の報告と設定 hash を監査 (#5… | 8 / +242 / -16     | CI 失敗: metadata（success 6）                  |
| #620 | fix-needed | 将棋打ちのJS v0 の評価器と増分検査を追加する (#412) (#412)     | 5 / +1018 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #619 | fix-needed | リリカルスライムの Board-MobileNet 単体部品と設計書�� (#400… | 6 / +1089 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #618 | fix-needed | feat: ウィードスライム v0 の ConvNeXt 系盤面 trunk と頭�… | 8 / +2334 / -41    | CI 失敗: build-test/metadata（success 4）       |
| #617 | fix-needed | 泉のクリスタルスライムの学習データ混合を追加す� (#397)             | 12 / +1383 / -0    | CI 失敗: Sanitizers（success 2）                |
| #616 | fix-needed | Who is your father？: 純粋GAの核と設計書を追加する (#393… | 6 / +1382 / -0     | CI 失敗: metadata（success 4）                  |
| #615 | fix-needed | 命絆 v1: 生態系の中核（Genome・EcoVote・誕生と死亡・� (#391… | 6 / +1273 / -0     | CI 失敗: metadata（success 6）                  |
| #614 | fix-needed | RatingStoreの固定ログ再構築と破損検出の回帰試験を�� (#562)     | 5 / +607 / -138    | CI 失敗: build-test/metadata（success 3）       |
| #613 | fix-needed | データ生成リーグに高速強豪層の参加者設定・quota�� (#549)         | 6 / +734 / -1      | CI 失敗: build-test/metadata（success 5）       |
| #612 | fix-needed | リーグRatingStoreに対局IDの冪等commitと決定的な並列結 (#546… | 5 / +465 / -138    | CI 失敗: build-test/metadata（success 5）       |
| #611 | fix-needed | MatchClock の時間範囲と累積の境界を検証する (#545) (#545)   | 5 / +318 / -53     | CI 失敗: build-test/metadata（success 4）       |
| #610 | fix-needed | muzero の Preset 登録を追加（#221、設定値は仮） (#221)    | 20 / +2175 / -7    | main と競合（mergeable=false）。CI は未実行           |
| #609 | fix-needed | Issue #554: MTD(f) 探索の純粋候補 pure_mtdf_searc… | 9 / +1327 / -0     | CI がキャンセル（2 件）。再実行後に判断                      |
| #608 | fix-needed | Issue #550: 翡翠山の秘水（Mamba/SSM 型 AI）v0 基盤     | 12 / +1861 / -0    | CI 失敗: build-test（success 4）                |
| #607 | fix-needed | Issue #547: Dataset Registry の系譜・漏洩防止・公開判定  | 11 / +1901 / -2    | CI 失敗: build-test（success 5）                |
| #606 | fix-needed | Issue #544: Runtime の対話の期限・中断契約を統一          | 15 / +838 / -187   | CI がキャンセル（1 件）。再実行後に判断                      |
| #605 | fix-needed | Issue #326: 迷宮の入口: 負けない範囲で局面複雑性と相手探索負荷を最大化… | 7 / +2099 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #604 | fix-needed | Issue #325: 酒酔いアメーバ: 自軍の駒数を増殖させることを重視するMat… | 1 / +21 / -14      | CI 失敗: build-test/metadata（success 4）       |
| #603 | fix-needed | Issue #324: アリの巣: 物理エンジン上の進化するアリ集団で合法手の餌を選… | 6 / +1471 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #602 | fix-needed | Issue #322: あなたはhejkrfikfですか？: 合法手を順番にYes/… | 9 / +1300 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #601 | fix-needed | Issue #320: Doorsへようこそ: 手作り評価を極力排し巨大Neural… | 9 / +1433 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #600 | fix-needed | Issue #319: 不気味な種: 評価関数そのものを自己合成・進化させて勝ちに行… | 11 / +1504 / -0    | CI 失敗: build-test/metadata（success 4）       |
| #599 | fix-needed | Issue #318: タダシサノウタ: 合法/違法フィードバックだけから将棋ルール… | 6 / +1520 / -0     | CI 失敗: build/build-test/metadata（success 4） |
| #598 | fix-needed | Issue #316: 神意ゼミの劣等生 ユナ: Privileged Teache… | 6 / +1680 / -0     | CI 失敗: build-test/metadata（success 3）       |
| #597 | fix-needed | Issue #315: ヒトモドキ: Transformer / Game Sequ… | 7 / +1012 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #596 | fix-needed | Issue #314: ピピ、ガガガ...ポカン: Retrieval-Augmen… | 6 / +1320 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #595 | fix-needed | Issue #313: だから僕は将棋をやめた: Expert Iterationで… | 7 / +1805 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #594 | fix-needed | Issue #312: エゴギターマシーン: Gumbel AlphaZero系の少… | 10 / +2670 / -0    | CI 失敗: build-test/metadata（success 5）       |
| #593 | fix-needed | Issue #310: トレーニングセンターのライムちゃん: Failure-dri… | 7 / +1447 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #592 | fix-needed | Issue #309: 涙のハートゴーレム: CFR / Deep CFR + Co… | 10 / +1920 / -0    | CI 失敗: build-test/metadata（success 4）       |
| #591 | fix-needed | Issue #308: 真昼のほうき星: Distributional Value … | 10 / +1956 / -0    | CI 失敗: build-test/metadata（success 4）       |
| #590 | fix-needed | Issue #305: 雪の村の死神ユキムラ: NNUE系高速評価 + 強化Alph… | 6 / +1218 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #589 | fix-needed | Issue #216: おばけ かどか: 不完全な盤面認識とKadoka Brain… | 15 / +2201 / -2    | CI 失敗: build-test/metadata（success 5）       |
| #588 | fix-needed | Issue #203: おばけ まる: 不完全な局所推論で指す intentiona… | 15 / +2282 / -0    | CI 失敗: build-test/metadata（success 5）       |
| #586 | fix-needed | UI Analyzer を配布先の画面まで検査する経路を追加する            | 15 / +1657 / -39   | CI 失敗: build/build-test（success 4）          |
| #585 | fix-needed | リリース前 E2E 実行器を CTest に登録する                  | 3 / +41 / -7       | CI がキャンセル（1 件）。再実行後に判断                      |
| #583 | fix-needed | ユーザーモデル E2E の煙試験を追加する                       | 3 / +156 / -9      | CI がキャンセル（1 件）。再実行後に判断                      |
| #577 | fix-needed | リーグの収束指標（最善手一致率・top-k重なり）を追加する（#68）         | 6 / +756 / -0      | CI 失敗: metadata（success 6）                  |
| #569 | fix-needed | #471 公式AIの紹介メタデータと一覧生成（紹介文は一部未作成）           | 6 / +448 / -2      | CI がキャンセル（2 件）。再実行後に判断                      |
| #565 | fix-needed | #16 確信度の版付けと停止条件の配線（WIP）                    | 16 / +1878 / -4    | CI がキャンセル（2 件）。再実行後に判断                      |
| #528 | fix-needed | 大工の血税（#377）の残りの完了条件を実装する                    | 12 / +2283 / -0    | CI がキャンセル（1 件）。再実行後に判断                      |
| #526 | fix-needed | Gaka（#370）の残りの完了条件を実装する                     | 22 / +2976 / -0    | CI がキャンセル（1 件）。再実行後に判断                      |
