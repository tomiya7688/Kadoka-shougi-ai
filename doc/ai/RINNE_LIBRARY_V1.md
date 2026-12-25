# 図書委員のリンネ Library v1

- 目的: 図書委員のリンネ（#406）の永続Libraryと、その周辺の純粋関数（版付きentry、品質審査、exact retrieval、revision履歴、snapshot identity、Active Research Scheduler、自己確認防止）の方式を定めます。
- 状態: 部分実装（v1、テスト付き、CMake に登録済み）。探索連携・post-game研究・評価器再学習・near retrieval・Dashboard は未実装です（#406）。
- 最終確認日: 2026-12-25
- 関連文書: [AIリーグ Rating Store v1](LEAGUE_RATING_STORE_V1.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)

## 要約

リンネは探索で得た資料（局面、top-K候補、PV、境界、信頼度、版）を版付きで収蔵し、品質審査を通ったものだけを棚へ入れます。矛盾する資料は上書き削除せず revision 履歴に残します。本文書は、この中で探索や学習に依存しない部分（型、審査、保存、検索、調査順位、自己確認防止の判定）を定めます。

## 目的

リンネは「探索して、書いて、残して、次はそこから始める」公式AIです（#406）。本v1では次の3点を実装対象にします。

1. 1局面の探索結果を、版と由来を付けた `LibraryEntry` として保存できること。
2. 品質審査と矛盾処理により、低品質な資料で蔵書が埋まらないこと。
3. 保存した蔵書を読み直すと同じ内容・同じ snapshot identity になること。

## 対象範囲と対象外

| 区分 | 内容 | 状態 |
| --- | --- | --- |
| 対象（実装済み） | `LibraryEntry` の型と検査、top-K候補、`QualityJudge`、`LibraryStore`（put・find_exact・revision・snapshot_id・save/load） | 実装済み（#406） |
| 対象（実装済み） | `unexplored_moves`（Library frontier の候補手。自分側の合法手のみ） | 実装済み（#406） |
| 対象（実装済み） | Active Research Scheduler の優先度式・順位付け、Raw/Library/Full の差 | 実装済み（#406） |
| 対象（実装済み） | 自己確認防止の判定（由来の分離、学習候補の採用・除外、held-out 分割） | 実装済み（#406） |
| 対象外（依存先未達） | SearchKnowledgeExtractor（探索結果から `LibraryEntry` を作る処理） | 未実装。探索 Engine の出力契約が本文書の対象外（#406 依存） |
| 対象外（依存先未達） | 応手側の Library frontier（相手の返し手を求める処理） | 未実装。局面への着手適用が必要（#406 依存） |
| 対象外（依存先未達） | Post-game 深い再探索、Offline Librarian の実行 | 未実装。対局・探索 runner が未着（#406 依存） |
| 対象外（依存先未達） | 評価器の再学習と LibraryDatasetBuilder の実行、Dataset Registry への接続 | 未実装。学習の実行は行わない（#406 依存） |
| 対象外（依存先未達） | LibraryGain・SearchGain の実測（Rating の測定） | 未実装。対局 runner が未着（#406 依存） |
| 対象外 | near retrieval（近似局面の検索）、Dashboard、百万件規模の性能試験 | 未実装（#406 v0 実装順 13・14、Issue 未分割） |
| 対象外 | 忘却・Archive の比較実験 | #392 と組み合わせる研究（#406） |

## 依存先（main に無いもの）

本v1は次の既存部品に依存しません。

- `tools/rinne_library` は標準ライブラリだけに依存します。局面キー（canonical PositionKey）は呼び出し側が作ります。
- 探索 Engine、Registry、Dataset Registry、対局 runner は呼び出しません。
- 次の依存先は main に実装がないため、本v1では扱いません。
  - 局面の着手適用と正規化（canonical PositionKey、対称局面）: 未確定です。`position_key` は呼び出し側が与える不透明な文字列とします。
  - 探索結果の出力契約（候補、PV、境界の形式）: 未確定です。`CandidateEvidence` の形を本文書の案とします。
  - 対局 runner（Raw/Library/Full の Rating 測定）: 未着です。

## 仕様不足（推測で進めない点）

次の点は #406 に記述が無く、本v1では決めていません。決まるまで実装対象外とします。

- 近似局面（near retrieval）の同値判定の定義。対称・手番・持ち駒の扱いが未定です（#406）。
- Storage budget、ResearchComputeBudget、RevalidationBudget の単位と上限（#406）。
- Dashboard の各指標の算出式（#406）。
- LibraryGain の測定条件（同一条件・未学習評価の範囲）。CLAUDE.md の採用条件に従い、数値閾値は実測後に定めます（#406、#428）。
- 自己確認防止の「alternate search configs」と「disagreement sampling」の具体的な手順（#406）。

## 版と identity

- `kSchemaVersion` は `LibraryEntry` の schema の版です。版が違う資料は収蔵も読込も拒否します（#406）。
- 同じ局面でも `feature_schema` か `ruleset` が違えば別の資料として扱います。`find_exact` は3つの組が完全一致する資料だけを返します（#406）。
- `snapshot_id` は蔵書の保存内容から求める FNV-1a 64bit の16進数です。同じ内容なら同じ値になります。Libraryが変わったら同一 participant とは扱いません（#406 participant identity）。

## 候補と品質審査

### top-K 候補

- 候補は評価値の降順に並べ、上位 `kDefaultTopK`（5）件だけを保存します。初期値5は #406 の暫定値です。実測後に見直します。
- `best_move` と `value` は先頭候補から導出し、保存時に検査します（#406）。
- 「なぜ2位を捨てたか」を後の学習に使えるよう、top-K 以外の候補は保存しません。その判断は将来の探索連携で決めます（#406 仕様不足）。

### QualityScore

QualityScore は次の式で求めます（#406 の式を実装）。

```
QualityScore = 0.30 * Confidence + 0.20 * SearchStrength + 0.15 * Novelty
             + 0.15 * DecisionImportance + 0.20 * ReusePotential
             - 0.20 * ContradictionRisk - 0.10 * StorageCost
```

- 重みは #406 の暫定値です。実測で見直します（#406）。
- `SearchStrength` は探索深さを `kReferenceDepth`（20）で正規化して求めます。20 も暫定値です（#406）。
- 収蔵する下限は `accept_threshold` = 0.5、Shelf Strong の下限は `strong_threshold` = 0.8 です。どちらも #406 の暫定値です。

### 棚

| 棚 | 条件 |
| --- | --- |
| Verified | 証明済み（`proven`）かつ閾値以上 |
| Strong | 閾値以上かつ `strong_threshold` 以上 |
| Working Notes | 閾値以上で上記以外 |
| 収蔵しない | 閾値未満 |

Archive は収蔵棚ではありません。置き換えられた旧資料は `KnowledgeRevision` に残します（#406「削除よりarchiveを優先」）。

## 矛盾と revision

- 同じ局面・同じ版の資料が既にあり、同じ手で評価差が `kValueTolerance`（0.05）以下なら重複として扱います（#406 暫定値）。
- 評価差が大きい、または手が違う場合は矛盾とみなします。
- 新資料が深い時だけ旧資料を `KnowledgeRevision` へ移し、新資料で置き換えます（resolution = `replaced_by_deeper`）。新資料が浅い時は収蔵せず記録だけ残します（resolution = `kept_existing_deeper`）。
- 旧資料は削除しません。`KnowledgeRevision` は追加順に保持します（#406）。
- 矛盾の危険は `kContradictionRisk`（0.5）、新しさは `kNoveltyOfContradiction`（0.5）とします。どちらも #406 の暫定値です。
- 「一括上書き」の防止は、1回の `put` で1局面の1資料だけを置き換える規則で行います（#406 Catastrophic Revision）。

## 保存形式

- 1行1 entry の UTF-8 テキストです。ヘッダ行、`E` 行（収蔵中の資料を識別子の順）、`V` 行（revision を追加順）の順に書きます（#406）。
- `save` は `path.tmp` へ書いてから名前を変えます。途中で止まっても既存の保存先は壊れません。
- `load` は各資料を検査し、棚を審査し直します。閾値未満の資料、同じ識別子の重複、版違いは `runtime_error` で拒否します。
- 区切り文字（タブ・改行）を含む文字列は保存前に拒否します。

## 自己確認防止

#406 の「自分と同意する資料ばかり集めない」に対応する判定を `plan_training_samples` で行います。

| 判定 | 規則 | 理由の名前 |
| --- | --- | --- |
| 除外 | 自己探索資料で、評価器が学習する評価器と同じかつ未証明 | `self_confirmation` |
| held-out | `held_out_bucket` が `held_out_percent`（10）未満 | `held_out` |
| 学習（証明済み） | `proven`（終局などの確定証拠） | `proven` |
| 学習（別評価器） | 自己探索資料で、生成した評価器が学習する評価器と違う | `other_evaluator` |
| 学習（外部） | 外部棋譜またはリーグ由来 | `external_or_league` |

- `held_out_percent` の初期値10は #406 の暫定値です。実測後に見直します。
- 由来ごとの件数（自己探索資料と外部・リーグ資料）を `SafeguardPlan` に分けて数えます。自身の探索資料と外部資料は別索引として扱います（#406）。
- 学習の実行と評価器の再学習は行いません。本判定は学習候補の採用・除外だけを決めます。

## Active Research Scheduler

- 優先度は `uncertainty * importance * novelty * expected_reuse * disagreement / expected_compute` です（#406 の式を実装）。
- 順位は優先度の降順で、同じ時は局面キーの昇順です。
- `expected_compute` は有限で0より大きい値のみ受け付けます。単位は呼び出し側が統一します（#406）。
- 候補の要素（uncertainty など）を求める処理は未実装です。仕様不足のため、呼び出し側が与えます（#406）。

## Raw / Library / Full

- `LibraryGain = Rating(Library) - Rating(Raw)`、`SearchGain = Rating(Full) - Rating(Library)` を求めます（#406）。
- Rating の測定は対局 runner の出力を必要とします。本v1の関数は、同じ時点・同じ対局条件で測った値を受け取るだけです（#406 依存）。

## 試験

試験は `tests/rinne_library_test.cpp` で、CTest 名 `kadoka_rinne_library_test` として登録しています。次の観点を確かめます（#406）。

- 版違い・区切り文字・候補の不整合・数値範囲外の拒否。
- top-K の切り詰め、順位の振り直し、`best_move` と `value` の導出。
- 品質審査の棚の決まり方と閾値境界。
- exact retrieval（3つの組の完全一致）。
- 重複の扱い、矛盾時の revision 記録、浅い新資料の記録のみ化。
- 保存と読込の往復で同じ内容・同じ snapshot identity になること、破損した保存の拒否。
- Active Research Scheduler の式、同点時の並び順、limit 0。
- 自己確認防止の除外・held-out・由来別件数。
- Raw/Library/Full の差の符号と非有限値の拒否。

実行は `taskset -c 0 nice -n 19 ctest -R kadoka_rinne_library_test` で行います。

## 未解決事項

- 探索連携（SearchKnowledgeExtractor）と探索出力契約の決定。
- 応手側の Library frontier。
- post-game 再探索、評価器再学習、LibraryGain の実測（対局 runner 着手後）。
- near retrieval の同値判定、storage・compute・revalidation の予算、Dashboard の指標（仕様不足。#406）。
- 数値閾値（重み、0.5、0.8、0.05、20、10%）の実測による見直し（#406）。
