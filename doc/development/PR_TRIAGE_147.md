# PR 整理（Issue #147）: 開いている PR の分類

- 目的: Issue #147（P1 詳細計画）で、開いているPRを merge-ready・fix-needed・dependency-waiting・duplicate に分類した結果を記録します。
- 状態: 記録（2026-12-24 時点。PRの現状は GitHub と CI を正とする）
- 最終確認日: 2026-12-28（起票時の 20 件と main の CI を確認。57 件の分類の CI 結果は 2026-12-24 時点）

## 要約

- 起票時の 20 件（2026-12-28 確認）: 全件が統合済みです。詳細は「起票時の 20 件の処理結果」を参照してください。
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

## 起票時の 20 件の処理結果

完了条件の「当初の20件」は、Issue の起票時刻（2026-10-21T14:13:18Z）に open だった PR と定めます。GitHub API の `created_at` と `closed_at` で抽出すると、ちょうど 20 件です。現在 open の PR から 20 件を選び直す案は、起票時の対象と一致しないため退けました。

- 判断: 20 件すべて **統合済み**（クローズのみ・要修正・依存待ちは 0 件）。根拠は、全件の `merged_at` があり、マージコミットが `origin/main`（`db50c94`）の祖先であることです。
- base: 20 件とも最終の base は `main` です。#137〜#141 と #143〜#145 には base 変更の記録があります。
- コンフリクト: 全件がマージ済みのため、残っていません。
- 依存順: PR 本文の「依存するPR」欄などでは #136 → #137 → #138 / #139、#139 → #140 → #141 → #144 → #145、#142 → #143 です。マージ日時はすべて親が先です。
- 表の時刻は 2026 年の UTC です。「依存元」は #137〜#145 の PR 本文などで確認した値です。— は依存元が無いことの証明ではなく、記録を確認していない PR を含みます。「レビュー / 行」はレビュー件数と行コメント件数です。CI は最終 head の check 名ごとの結果で、skipped と neutral は失敗に数えません。
- 未確認: レビュースレッドの解決状態は、GraphQL がこの環境で使えないため確認していません。

| PR   | マージ日時       | 依存元        | ファイル / +行 / -行   | レビュー / 行 | CI と残り                             |
| ---- | ----------- | ---------- | ---------------- | -------- | ---------------------------------- |
| #122 | 10-22 09:52 | —          | 4 / +193 / -0    | 1 / 1    | metadata の最新実行がマージ後に失敗（直前の実行は成功）   |
| #127 | 11-07 03:47 | —          | 8 / +1526 / -346 | 2 / 12   | 失敗なし。枝にマージ後の未統合コミット `d1f8251`（#14） |
| #129 | 10-23 09:34 | —          | 4 / +42 / -0     | 1 / 2    | metadata の最新実行がマージ後に失敗（直前の実行は成功）   |
| #130 | 10-24 10:10 | —          | 2 / +88 / -0     | 1 / 2    | 全件成功                               |
| #131 | 10-24 10:14 | —          | 3 / +83 / -0     | 1 / 1    | 全件成功                               |
| #132 | 10-24 10:19 | —          | 2 / +125 / -0    | 1 / 3    | 全件成功。枝にマージ後の未統合コミット `2d83ce0`（#59） |
| #133 | 10-25 14:07 | —          | 8 / +857 / -7    | 1 / 0    | 全件成功                               |
| #134 | 11-07 21:07 | —          | 5 / +1636 / -0   | 8 / 15   | 失敗なし                               |
| #135 | 10-24 10:05 | —          | 2 / +80 / -0     | 0 / 0    | 全件成功                               |
| #136 | 10-27 10:33 | —          | 5 / +1428 / -0   | 2 / 1    | 失敗なし                               |
| #137 | 10-27 22:48 | #136       | 5 / +622 / -2    | 1 / 0    | 失敗なし                               |
| #138 | 12-04 05:20 | #137       | 5 / +419 / -0    | 2 / 1    | 失敗なし                               |
| #139 | 10-28 03:11 | #137       | 5 / +709 / -0    | 1 / 0    | 失敗なし                               |
| #140 | 10-28 09:21 | #139       | 5 / +378 / -0    | 1 / 0    | 失敗なし                               |
| #141 | 10-28 10:00 | #140       | 5 / +467 / -0    | 1 / 0    | 失敗なし                               |
| #142 | 10-24 10:51 | —          | 5 / +595 / -0    | 0 / 0    | 全件成功                               |
| #143 | 10-25 05:16 | #142       | 5 / +522 / -0    | 0 / 0    | 全件成功                               |
| #144 | 10-28 21:58 | #141       | 6 / +631 / -0    | 1 / 0    | 失敗なし                               |
| #145 | 11-05 10:44 | #141, #144 | 8 / +1057 / -1   | 0 / 0    | CodeRabbit がキャンセル。他は失敗なし           |
| #146 | 10-26 09:52 | —          | 8 / +1070 / -0   | 1 / 1    | 全件成功                               |

## Issue #147 の項目ごとの判定（2026-12-28）

| 項目                              | 判定               | 根拠または残り                                                                            |
| ------------------------------- | ---------------- | ---------------------------------------------------------------------------------- |
| 20 件を分類する                       | 達成               | 上の表（全件統合済み）                                                                        |
| base/head・依存・差分・CI・レビュー・競合を確認する | 達成（解決状態を除く）      | 上の表と注記                                                                             |
| main 向けを先に処理し、依存 PR は親の後に再検証する  | 達成               | 親が先にマージされ、最終 head に失敗したビルド・テストの check は無い                                          |
| 満たす PR はマージし、不採用は理由を付けて閉じる      | 20 件は達成          | その後に増えた open PR は残り                                                                |
| 重複実装・古い head・不要な依存ブランチを整理する     | 残り               | 20 件の head 枝はすべて残存。枝の削除は利用者の確認が必要。#127 と #132 の枝は未統合コミットがあるため削除しない                 |
| マージ後に main の CI と主要テストを確認する     | 達成（`db50c94` 時点） | build、build-test、Sanitizers（g++・clang++）、CodeQL と、push の 3 ワークフローが成功。各マージ直後の結果は未確認 |
| 既存 PR を優先し、残件と理由を Issue に記録する   | 残り               | 2026-12-28 の open PR は 366 件。本書への記録まで行い、Issue への投稿は未実施                             |

- 完了条件のうち「20 件の判断と根拠の記録」は達成です。「マージ可能なものを放置しない」と「PR 滞留の解消」は、open PR が 366 件あるため未達です。
- 接続先: 全体の進捗は #149 に集約します。未統合コミットは #14（`d1f8251`）と #59（`2d83ce0`）で扱います。
- main の CI が成功していることは確認しましたが、滞留が解消したことは意味しません。

## 未解決点

- 「CI 全件成功」の PR が 0 件のため、マージ候補の実数は今回の判定では出ていない。キャンセルのみの PR（CI キャンセル、ng=0）は、再実行後に merge-ready 候補になる。
- Issue 本文の積み上げ例（#136 → … → #145）は、統合済みであることを「起票時の 20 件の処理結果」で照合した。
- 単独の PR 統合と依存の再検証は、本書の判定を基に別の作業として行う。

## 仕様不足（#147）

- 件数: Issue 本文は起票時 20 件、本書は 2026-12-24 時点で 57 件。2026-12-25 に GitHub API（`pulls?state=open`）で数えると 333 件あり、本書の分類は 57 件のみ。残りの分類は未実施で、件数の正は GitHub 側とする。
- 分類の時点: 一覧の CI 結果は 2026-12-24 時点の値で、2026-12-25 に再確認していない。
- 依存欄の書式: 「依存」欄の記載形式が決まっていないため、依存表記の機械的な判定は行っていない。
- 差分範囲: 「担当 / 編集範囲」欄との照合は未実施（分類基準の注記のとおり）。
- 積み上げ例: Issue 本文の #136 → #137 → … → #145 は、起票時の 20 件に含まれ、全件が統合済みである。
- 件名: 件名は GitHub の title をそのまま記録し、表示上の省略はしない。#627 など 9 件の title には U+FFFD（壊れた文字）が GitHub 側の値として含まれるため、そのまま残す。
- 範囲外: PR へのコメント・マージ・クローズ・Issue の完了判定は、本書の範囲に含めない。完了条件のうち「統合・クローズ・要修正・依存待ち の判断と根拠」は、本書の分類で判断根拠を示した範囲に限る。

## 一覧（57 件）

分類と根拠は、GitHub API から取得した PR のブランチ・差分行数・最新 CI 結果を基にしている（取得時点: 2026-12-24）。

| PR   | 分類         | 件名                                                                                        | 差分（ファイル / +行 / -行） | 根拠                                          |
| ---- | ---------- | ----------------------------------------------------------------------------------------- | ------------------ | ------------------------------------------- |
| #636 | fix-needed | 経路を考慮する候補手評価の境界を追加する (#57)                                                                | 6 / +789 / -0      | CI 実行中（6 件）。結果確認後に判断                        |
| #635 | fix-needed | 共通メタデータの検査を拡張する (#22)                                                                     | 3 / +311 / -3      | CI 実行中（4 件）。結果確認後に判断                        |
| #634 | fix-needed | 防御性能 Metrics v1 の設計書と仮のしきい値の扱いを追加する (#72)                                                 | 5 / +115 / -11     | CI 実行中（3 件）。結果確認後に判断                        |
| #633 | fix-needed | Model Download: 配布物の取得・SHA-256照合・再試行・原子的配置を実装する（#40）                                      | 7 / +1672 / -3     | CI がキャンセル（1 件）。再実行後に判断                      |
| #632 | fix-needed | AI索引: README の重複表を整理する（#95）                                                               | 1 / +2 / -75       | CI がキャンセル（1 件）。再実行後に判断                      |
| #631 | fix-needed | 攻撃性能 Metrics v1 の集計を追加する（#195）                                                            | 6 / +659 / -0      | CI がキャンセル（1 件）。再実行後に判断                      |
| #630 | fix-needed | Issue #372 の実装                                                                            | 7 / +366 / -2      | CI 失敗: build-test/metadata（success 5）       |
| #629 | fix-needed | Issue #371 の実装                                                                            | 6 / +879 / -0      | CI 失敗: build-test/metadata（success 5）       |
| #628 | fix-needed | 公式AI 実装接続の監査と設計欠落一覧を追加する (#4 (#498)                                                       | 2 / +136 / -0      | CI 失敗: build-test/metadata（success 4）       |
| #627 | fix-needed | docs: 過去公式AI実装アーキテクチャを監査し5分類へ� (#382)                                                     | 2 / +160 / -0      | CI 失敗: build-test/metadata（success 5）       |
| #626 | fix-needed | Pure / Reference AI の共通契約 v1 を追加 (#317) (#317)                                            | 2 / +139 / -0      | CI 失敗: build-test/metadata（success 5）       |
| #625 | fix-needed | 履歴つき探索の共有契約を設計書にまとめる (#217) (#217)                                                        | 3 / +194 / -23     | CI 失敗: metadata（success 6）                  |
| #624 | fix-needed | AI手法カタログと Strategy / Trainer 共通 I/F の設計を追� (#205)                                         | 2 / +361 / -19     | CI 失敗: metadata（success 6）                  |
| #623 | fix-needed | Tabu Searchの千日手判定・時間確認・深さ制限を改め�� (#542)                                                   | 6 / +301 / -34     | CI 失敗: build-test/metadata（success 4）       |
| #622 | fix-needed | Pure Thompson: 改訂（#541）の承認欄を未承認に戻す (#541)                                                 | 7 / +767 / -60     | CI 失敗: build-test/metadata（success 3）       |
| #621 | fix-needed | Pure Best-First の深さ・消費量の報告と設定 hash を監査 (#540)                                             | 8 / +242 / -16     | CI 失敗: metadata（success 6）                  |
| #620 | fix-needed | 将棋打ちのJS v0 の評価器と増分検査を追加する (#412) (#412)                                                   | 5 / +1018 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #619 | fix-needed | リリカルスライムの Board-MobileNet 単体部品と設計書�� (#400)                                               | 6 / +1089 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #618 | fix-needed | feat: ウィードスライム v0 の ConvNeXt 系盤面 trunk と頭� (#398)                                         | 8 / +2334 / -41    | CI 失敗: build-test/metadata（success 4）       |
| #617 | fix-needed | 泉のクリスタルスライムの学習データ混合を追加す� (#397)                                                           | 12 / +1383 / -0    | CI 失敗: Sanitizers（success 2）                |
| #616 | fix-needed | Who is your father？: 純粋GAの核と設計書を追加する (#393 (#393)                                         | 6 / +1382 / -0     | CI 失敗: metadata（success 4）                  |
| #615 | fix-needed | 命絆 v1: 生態系の中核（Genome・EcoVote・誕生と死亡・� (#391)                                               | 6 / +1273 / -0     | CI 失敗: metadata（success 6）                  |
| #614 | fix-needed | RatingStoreの固定ログ再構築と破損検出の回帰試験を�� (#562)                                                   | 5 / +607 / -138    | CI 失敗: build-test/metadata（success 3）       |
| #613 | fix-needed | データ生成リーグに高速強豪層の参加者設定・quota�� (#549)                                                       | 6 / +734 / -1      | CI 失敗: build-test/metadata（success 5）       |
| #612 | fix-needed | リーグRatingStoreに対局IDの冪等commitと決定的な並列結 (#546)                                               | 5 / +465 / -138    | CI 失敗: build-test/metadata（success 5）       |
| #611 | fix-needed | MatchClock の時間範囲と累積の境界を検証する (#545) (#545)                                                 | 5 / +318 / -53     | CI 失敗: build-test/metadata（success 4）       |
| #610 | fix-needed | muzero の Preset 登録を追加（#221、設定値は仮） (#221)                                                  | 20 / +2175 / -7    | main と競合（mergeable=false）。CI は未実行           |
| #609 | fix-needed | Issue #554: MTD(f) 探索の純粋候補 pure_mtdf_search                                               | 9 / +1327 / -0     | CI がキャンセル（2 件）。再実行後に判断                      |
| #608 | fix-needed | Issue #550: 翡翠山の秘水（Mamba/SSM 型 AI）v0 基盤                                                   | 12 / +1861 / -0    | CI 失敗: build-test（success 4）                |
| #607 | fix-needed | Issue #547: Dataset Registry の系譜・漏洩防止・公開判定                                                | 11 / +1901 / -2    | CI 失敗: build-test（success 5）                |
| #606 | fix-needed | Issue #544: Runtime の対話の期限・中断契約を統一                                                        | 15 / +838 / -187   | CI がキャンセル（1 件）。再実行後に判断                      |
| #605 | fix-needed | Issue #326: 迷宮の入口: 負けない範囲で局面複雑性と相手探索負荷を最大化する公式AI                                          | 7 / +2099 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #604 | fix-needed | Issue #325: 酒酔いアメーバ: 自軍の駒数を増殖させることを重視するMaterial-Count公式AI                                 | 1 / +21 / -14      | CI 失敗: build-test/metadata（success 4）       |
| #603 | fix-needed | Issue #324: アリの巣: 物理エンジン上の進化するアリ集団で合法手の餌を選ぶSwarm公式AI                                      | 6 / +1471 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #602 | fix-needed | Issue #322: あなたはhejkrfikfですか？: 合法手を順番にYes/No判定して最初に受理した手を指すSequential Accept/Reject公式AI   | 9 / +1300 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #601 | fix-needed | Issue #320: Doorsへようこそ: 手作り評価を極力排し巨大Neural Networkの算術だけで勝ちに行く公式AI                         | 9 / +1433 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #600 | fix-needed | Issue #319: 不気味な種: 評価関数そのものを自己合成・進化させて勝ちに行くSymbolic Evaluation公式AI                        | 11 / +1504 / -0    | CI 失敗: build-test/metadata（success 4）       |
| #599 | fix-needed | Issue #318: タダシサノウタ: 合法/違法フィードバックだけから将棋ルールを重みに獲得する公式AI                                    | 6 / +1520 / -0     | CI 失敗: build/build-test/metadata（success 4） |
| #598 | fix-needed | Issue #316: 神意ゼミの劣等生 ユナ: Privileged Teacher → Deployable Studentで特権知識を実戦AIへ圧縮するKadoka公式AI | 6 / +1680 / -0     | CI 失敗: build-test/metadata（success 3）       |
| #597 | fix-needed | Issue #315: ヒトモドキ: Transformer / Game Sequence Modelで対局履歴を理解するKadoka公式AI                  | 7 / +1012 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #596 | fix-needed | Issue #314: ピピ、ガガガ...ポカン: Retrieval-Augmented / Episodic Memoryで経験を検索・再利用するKadoka公式AI     | 6 / +1320 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #595 | fix-needed | Issue #313: だから僕は将棋をやめた: Expert Iterationで探索と学習を反復強化するKadoka公式AI                          | 7 / +1805 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #594 | fix-needed | Issue #312: エゴギターマシーン: Gumbel AlphaZero系の少量探索効率を極限まで高めるKadoka公式AI                         | 10 / +2670 / -0    | CI 失敗: build-test/metadata（success 5）       |
| #593 | fix-needed | Issue #310: トレーニングセンターのライムちゃん: Failure-driven / Adversarial Learningで弱点を潰し続けるKadoka公式AI   | 7 / +1447 / -0     | CI 失敗: build-test/metadata（success 4）       |
| #592 | fix-needed | Issue #309: 涙のハートゴーレム: CFR / Deep CFR + Counterfactual Learningで最高クラスを目指すKadoka公式AI       | 10 / +1920 / -0    | CI 失敗: build-test/metadata（success 4）       |
| #591 | fix-needed | Issue #308: 真昼のほうき星: Distributional Value + Risk-aware Decisionで最高クラスの実戦強度を目指すKadoka公式AI  | 10 / +1956 / -0    | CI 失敗: build-test/metadata（success 4）       |
| #590 | fix-needed | Issue #305: 雪の村の死神ユキムラ: NNUE系高速評価 + 強化Alpha-Betaで強さを追求するKadoka公式AI                        | 6 / +1218 / -0     | CI 失敗: build-test/metadata（success 5）       |
| #589 | fix-needed | Issue #216: おばけ かどか: 不完全な盤面認識とKadoka Brainで「ここ」と指す超軽量AIを設計・実装する                           | 15 / +2201 / -2    | CI 失敗: build-test/metadata（success 5）       |
| #588 | fix-needed | Issue #203: おばけ まる: 不完全な局所推論で指す intentionally weak Obake AI を設計・実装する                      | 15 / +2282 / -0    | CI 失敗: build-test/metadata（success 5）       |
| #586 | fix-needed | UI Analyzer を配布先の画面まで検査する経路を追加する                                                          | 15 / +1657 / -39   | CI 失敗: build/build-test（success 4）          |
| #585 | fix-needed | リリース前 E2E 実行器を CTest に登録する                                                                | 3 / +41 / -7       | CI がキャンセル（1 件）。再実行後に判断                      |
| #583 | fix-needed | ユーザーモデル E2E の煙試験を追加する                                                                     | 3 / +156 / -9      | CI がキャンセル（1 件）。再実行後に判断                      |
| #577 | fix-needed | リーグの収束指標（最善手一致率・top-k重なり）を追加する（#68）                                                       | 6 / +756 / -0      | CI 失敗: metadata（success 6）                  |
| #569 | fix-needed | #471 公式AIの紹介メタデータと一覧生成（紹介文は一部未作成）                                                         | 6 / +448 / -2      | CI がキャンセル（2 件）。再実行後に判断                      |
| #565 | fix-needed | #16 確信度の版付けと停止条件の配線（WIP）                                                                  | 16 / +1878 / -4    | CI がキャンセル（2 件）。再実行後に判断                      |
| #528 | fix-needed | 大工の血税（#377）の残りの完了条件を実装する                                                                  | 12 / +2283 / -0    | CI がキャンセル（1 件）。再実行後に判断                      |
| #526 | fix-needed | Gaka（#370）の残りの完了条件を実装する                                                                   | 22 / +2976 / -0    | CI がキャンセル（1 件）。再実行後に判断                      |
