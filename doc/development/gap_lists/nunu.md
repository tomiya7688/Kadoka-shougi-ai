# 欠落リスト: nunu

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: Issue #202「番犬ヌーヌー: 特定定跡・局面領域へ特化するOpening Territory AIを設計する」

- 確認: `git fetch -q origin` 後の origin/main、`gh api` の REST（issue 本文・コメント・一覧）

- 確認日: 2026-12-18

- 注意: 本ファイルは調査結果のみ。Issue・設計書・コードは変更していない。

## 要約

- 更新（2026-12-18, #202）: 設計書 [BANKEN_NUNU_V1](../../ai/banken_nunu/BANKEN_NUNU_V1.md) を作成し、未解決事項 U-1〜U-7 を決定しました。純粋ロジックを `kadoka_banken_nunu`（`tools/banken_nunu/`、テスト `kadoka_banken_nunu_test`）として実装しました。

- 実装済み（純粋ロジック）: OpeningTerritory の検査、一致種別、ROUTE / IN / NEAR / OUT の遷移（hold_plies で切り替え）、熟知度（DistanceCoverageScorer）、手の出所の決定（decide）、anchor-start の開始と揺らぎ、逸脱の bucket、provenance の検査と分割、評価局面の流入の検出、比較条件の検査、専門性の判定、指標の集計、学習の頻度と出所の割合（LearningSettings。D-57）。

- 依存（残す部分）: 履歴付き局面・合法手・終局判定（#217、open）。将棋 adapter と、学習→対局→再学習の循環（対局の生成）は #217 に依存します。リーグ対局の時間切れ判定、駒損と玉の安全度のコマンド（共通部分。Issue 番号は未確認）。

- 実装済み（学習）: 学習器 `tools/banken_nunu/learner.py`（共通学習基盤 `tools/learning_core` の train を使用）。N 局ごとの判定、データの元 4 種（league_all・self_only・league_random_subset・auto）、auto は検証の損失が最小の候補を選ぶ。テスト `tests/banken_nunu/learner_test.py`（9件）。高速化は学習器で有効化（cuDNN benchmark・TF32・flush denormal・推論モードの評価）。学習基盤に無い高速化（固定メモリと非同期転送、torch.compile、CPU の明示的な SIMD）は依存: 学習基盤（#428）。

- 未実装（依存の解消後に作る部分）: 将棋 adapter（#217）、#74 OpeningProvider を RouteBook へ包む adapter（将棋 adapter に依存）、縄張り専用 benchmark の実行と BankenNunu パッケージの Model Registry 登録（将棋 adapter と対局に依存）。

- 未実装（依存なし）: なし（後続 Issue の発行は依頼により保留。分割案は設計書 §13）。

- 完了条件 11 項目（+ 後続 Issue 分割 1 項目）は、いずれも未実装・未作成です。

- 設計書 `doc/ai/banken_nunu/` は origin/main に存在しません。

- 実装は `OpeningTerritory` / `TerritoryTracker` / `BankenNunu` を含め見つかりません。既存の関連部品は `tools/opening_provider`（OpeningProvider）のみです。

- 子 Issue は本文に番号がなく、#202 を参照する番犬固有の子 Issue も確認できませんでした（未確認）。

## 1. 完了条件の表

| 項目                                             | Issue               | 設計書                                                                          | 実装                                                                                                   | 状態                                  |
| ---------------------------------------------- | ------------------- | ---------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------- | ----------------------------------- |
| `OpeningTerritory` の意味と I/F を確定                | #202                | 本文の定義のみ。`doc/ai/banken_nunu/` なし                                             | なし（`OpeningTerritory` の参照なし）                                                                         | 読了（Issue 本文を確認）・未実装                 |
| ROUTE / IN / NEAR / OUT の状態遷移を定義               | #202                | 本文は 4 状態。2026-12-16 コメントは CORE / FRINGE / OUTSIDE の 3 ゾーン（後述の矛盾を参照）          | なし                                                                                                   | 読了（Issue 本文を確認）・未実装                 |
| 相手の定跡逸脱時の継続 / fallback 境界を定義                   | #202                | 本文に familiarity 方針（high / medium / low）あり。境界の閾値は未定                           | なし                                                                                                   | 読了（Issue 本文を確認）・未実装（未確定）            |
| anchor-start 学習方式を定義                           | #202                | 本文に方式の記述あり（anchor snapshot からの self-play）。データ生成器の設計書なし                       | なし                                                                                                   | 読了（Issue 本文を確認）・未実装                 |
| deviation mining を Dataset Recipe へ含める         | #202                | 本文とコメント（adversarial boundary training）に記述あり。Recipe の設計書なし                    | なし（`deviation` の該当なし。`tools/training_recipe` に番犬の記述なし）                                               | 読了（Issue 本文を確認）・未実装                 |
| provenance schema を定義                          | #202, #323（コメントで接続） | 本文に tag 一覧あり。schema の設計書なし                                                   | なし                                                                                                   | 読了（Issue 本文を確認）・未実装                 |
| specialist / familiarity / fallback を交換可能にする   | #202                | 本文に BankenNunuPackage 構成案あり。I/F 設計書なし                                        | なし                                                                                                   | 読了（Issue 本文を確認）・未実装                 |
| #74 OpeningProvider との責務境界・再利用方法を文書化           | #202, #74           | `doc/training/OPENING_PROVIDER_V1.md` は OpeningProvider の I/F のみ。番犬との境界の記述なし | `tools/opening_provider`（`OpeningProvider` / `InMemoryOpeningProvider` / `choose_with_opening`）は実装済み | 読了（Issue 本文を確認）・境界文書は未作成            |
| 通常学習 / OpeningProvider-only baseline との比較方法を定義 | #202                | 本文の評価指標一覧あり。閾値は「実測後に定義」と記載                                                   | なし                                                                                                   | 読了（Issue 本文を確認）・未実装（未確定）            |
| 将棋以外へ転用可能なゲーム非依存境界を維持                          | #202                | 本文の抽象概念（route / anchor / territory / deviation / familiarity）あり              | 番犬固有の境界コードなし                                                                                         | 読了（Issue 本文を確認）・未実装                 |
| `doc/ai/banken_nunu/` に日本語正本を作成                | #202                | [BANKEN_NUNU_V1](../../ai/banken_nunu/BANKEN_NUNU_V1.md)（2026-12-18 作成）      | —                                                                                                    | 読了（Issue 本文を確認）・未作成                 |
| 後続実装 Issue へ分割                                 | #202                | 本文の「実装分割候補」9 項目（番号なし）                                                        | —                                                                                                    | 読了（Issue 本文を確認）・未分割（子 Issue 番号は未確認） |

## 2. 設計にあるが未実装（Issue 番号つき）

| 設計要素                                                                                                    | 根拠                   | 関連 Issue                        | 実装                               |
| ------------------------------------------------------------------------------------------------------- | -------------------- | ------------------------------- | -------------------------------- |
| 評価指標一式（in / near / out 勝率、canonical 完走率、逸脱応答、fallback 使用率、coverage、branch diversity、unseen 系、推論時間・メモリ）  | #202 本文              | #202、#323（League GUI 表示のコメント）   | 未実装。#323 は open（読了（Issue 本文を確認）） |
| Territory frontier benchmark（anchor から距離を離した局面集合で specialist 優位の消失点を測る）                                 | #202 コメント 2026-12-15 | #202、#323                       | 未実装                              |
| Specialist Supremacy gate（`SpecialistEloDelta(zone) > 0`、CORE は十分な margin）                              | #202 コメント 2026-12-16 | #202（方針は #341 等にも適用と記載）         | 未実装                              |
| Territory collapse detection（定跡通りに進んで内部で負ける場合を最重要 failure として保存）                                        | #202 コメント 2026-12-16 | #202                            | 未実装                              |
| Opponent deviation mining / adversarial boundary training（逸脱 bucket を canonical / counter / weird で分ける） | #202 本文・コメント         | #202                            | 未実装                              |
| Familiarity scorer（position / feature 距離、既知局面 visit、学習データ coverage による決定的スコア）                           | #202 本文              | #202                            | 未実装                              |
| Territory 専用 Dataset Recipe / provenance タグ（territory_id、anchor_id、route_id、deviation_ply 等）            | #202 本文              | #202、#197（共有 Dataset Pool との関係） | 未実装。#197 は open                  |
| 実装仕様 v2 の履歴付き局面・合法手・終局判定                                                                                | #202 本文（実装着手仕様 v2）   | #217（open）                      | 未実装。依存先 #217 が open              |
| 番犬の別個体化（BankenNunuPackage / Model Registry 登録、machine id `kadoka.shogi.banken_nunu`）                    | #202 本文              | #202                            | 未実装。`tools/model_registry` は汎用のみ |
| 公式リーグ接続（世代ごとの territory provenance、Rating 内訳表示）                                                         | #202 コメント 2026-12-15 | #323、#428（リーグ学習）                | 未実装。#428 は open                  |

## 3. 本文の矛盾・未確定（Issue 番号つき）

01. **状態の分類（#202）**: 本文は ROUTE / IN / NEAR / OUT の 4 状態。2026-12-16 コメントは CORE / FRINGE / OUTSIDE の 3 ゾーンで、どちらを正本とするか未定。
02. **逸脱後の扱い（#202、本文内）**: 「定跡へ無理やり戻る原則禁止」「定跡へ盤面を強制的に戻す目的関数は非対象」と、実装仕様 v2 の「強制定跡と合法性を分離」、設計深化案の「相手の逸脱に対する復帰手」が並存する。復帰手を設計に含めるかが未確定。
03. **OUT_OF_TERRITORY の処理（#202、本文内）**: 基本思想は「fallback」、実装仕様 v2 は「離脱時は通常探索」。通常探索と fallback I/F の関係が未確定。
04. **用語（#202 本文とコメント）**: 本文は `familiarity`、2026-12-16 コメントは `TerritoryConfidence`。同じ概念か、別々の量かが未確定。
05. **昇格条件（#202）**: 本文は「勝率だけでは不十分、評価指標は候補」「閾値は実測後」。2026-12-16 コメントは `SpecialistEloDelta > 0` を最低条件とする。昇格ゲートの最終形は未確定。
06. **評価指標の位置づけ（#202 本文）**: 本文に「ユーザー確定仕様ではない」と明記。採用条件は #428 の判定と合わせて未確定。
07. **後続 Issue（#202）**: 完了条件は「後続実装 Issue へ分割」だが、本文の分割候補 9 項目に Issue 番号がない。番犬固有の子 Issue は確認できず、未確認。
08. **関連 Issue（#202 本文）**: Related の #34・#37 は closed。#16・#98・#197・#74 は open。Related の意味（依存か参考か）は本文に記載なし。
09. **依存（#202 実装仕様 v2）**: 履歴付き局面の基盤 #217 が open のため、着手順が未確定。
10. **#323 の状態**: 読了（Issue 本文を確認）。#323 は open で、Parent は #205。コメントで接続先として参照されている。

## 4. 未確認

- 読了（Issue 本文を確認）: #323 は open（Parent #205）。League GUI の表示・比較・Promotion の完了条件を確認。
- `tools/opening_provider` が「ゲーム非依存」かどうか: 読了（ヘッダ `tools/opening_provider/include/kadoka/opening/opening_provider.hpp` を確認）。`shogi::Move` と shogi の `MoveSelector` に依存するため、ゲーム非依存ではない。
- 読了（Issue 一覧）: 番犬固有の子 Issue は、タイトル検索（番犬・ヌーヌー・Territory・縄張り・定跡）で #202 以外に見つからず。本文に #202 を含む Issue も確認済み。
- 状態遷移・逸脱境界の詳細を `tools/` の既存実装が満たすか: 未確認（理由: `tools/specialty` 等の既存ファイルの内容は未読。番犬の名前では参照されていない）。

## 承認

- 承認日: （未承認）
