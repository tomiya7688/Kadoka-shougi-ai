# 図書委員のリンネ Library v1

- 目的: 図書委員のリンネ（#406）の永続Libraryと、その周辺の純粋関数（版付きentry、品質審査、exact retrieval、revision履歴、snapshot identity、Active Research Scheduler、自己確認防止）の方式を定めます。
- 状態: 実装済み（v1、テスト付き、CMake に登録済み）。Engine/Registry、GUI（#323）、Merry Slime（#16）への接続と、near retrieval、棋力の実測は未実施です（#406）。
- 最終確認日: 2026-12-28
- 関連文書: [AIリーグ Rating Store v1](LEAGUE_RATING_STORE_V1.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)

## 要約

リンネは探索で得た資料（局面、top-K候補、PV、境界、信頼度、版）を版付きで収蔵し、品質審査を通ったものだけを棚へ入れます。矛盾する資料は上書き削除せず revision 履歴に残します。本文書は、型・審査・保存・検索・調査順位・自己確認防止と、Core（#217）と αβ 探索への接続（探索証拠の抽出、蔵書を使う着手、対局後研究、評価器の再学習、Raw/Library/Full の対局比較、Dashboard の指標、Pure/Reference 登録）を定めます。

## 目的

リンネは「探索して、書いて、残して、次はそこから始める」公式AIです（#406）。本v1では次の3点を実装対象にします。

1. 1局面の探索結果を、版と由来を付けた `LibraryEntry` として保存できること。
2. 品質審査と矛盾処理により、低品質な資料で蔵書が埋まらないこと。
3. 保存した蔵書を読み直すと同じ内容・同じ snapshot identity になること。

## 対象範囲と対象外

| 区分 | 内容 | 状態 |
| --- | --- | --- |
| 対象 | `LibraryEntry`、top-K候補、`QualityJudge`、`LibraryStore`（put・find_exact・revision・snapshot_id・save/load） | 実装済み（#406） |
| 対象 | Library frontier の候補手、Active Research Scheduler、自己確認防止の判定 | 実装済み（#406） |
| 対象 | SearchKnowledgeExtractor、exact retrieval の warm-start と着手 | 実装済み（#406） |
| 対象 | Post-game 再探索、LibraryDatasetBuilder、評価器の再学習 | 実装済み（#406） |
| 対象 | LibraryGain・SearchGain の対局比較、Dashboard の指標、Pure/Reference 登録 | 実装済み（#406） |
| 未接続 | Engine/Registry への参加者登録、Dataset Registry への登録、Dashboard の画面（#323）、Merry Slime の Expert（#16） | 接続部分のみ未接続（#406 依存） |
| 対象外 | near retrieval、pattern retrieval、百万件規模の性能試験、Offline Librarian の常駐実行、応手側の frontier | 未実装（#406 v0 実装順 13・14） |
| 対象外 | 忘却・Archive の比較実験 | #392 と組み合わせる研究（#406） |

## 依存

- 蔵書の本体（`kadoka_shogi_rinne_library`）は標準ライブラリだけに依存します（#406）。
- 接続側（`kadoka_shogi_rinne_ai`）は Core（#217）、αβ 探索、reference trainer を再利用します。

## 案の比較と選択

| 論点 | 退けた案 | 選んだ案と理由 |
| --- | --- | --- |
| 局面キー | SFEN そのまま（手数が違うだけで別資料になる）、全履歴の hash（ほぼ一致しない） | 手数を除く SFEN と同一局面の出現回数（最大3）。千日手に関わる履歴だけを分けます（#406） |
| 候補の抽出 | αβの最善手だけを保存（2位以下が残らない） | 合法手ごとに子局面を探索し top-K を残します。PV は現行の探索が返さないため、その手だけです（#406） |
| 古い資料の利用 | 一致すれば常に即着手 | Full は深さ・評価器・探索設定が足りる時だけ直接使い、他は候補順にだけ使います。Library は「minimal search」の定義に従い合法なら使います（#406） |
| 再学習の対象 | 新しい学習器を作る | reference trainer の線形モデル（駒数差20特徴）を再利用し、held-out で現行より損失が小さい時だけ採用します（#406） |
| Rating | Rating Store への書き込み | Raw を0とする得点率からの Elo 差です。測定だけで蔵書もリーグも変えません（#406） |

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

## 探索証拠と着手

- `extract_evidence` は合法手ごとに深さ `depth - 1` の αβ 探索を行い、評価点を `tanh(点 / 600)` で -1 から 1 へ写します。600 は #406 の暫定値です。
- 信頼度は、深さ1の最善手と一致すれば0.9、しなければ0.5です（#406 暫定値）。詰ませる手が最善なら証明済み（信頼度1）です。
- 取消された時は、順位が不完全なため資料を作りません。停止理由は `completed`・`terminal`・`cancelled` です。
- `decide_with_library` の使い方は Raw（評価器のみ、深さ1）、Library（一致した合法手、無ければ深さ1）、Full（上の表の条件で直接利用または探索）です。

## 対局後研究と再学習

- `research_game` は各局面を深さ1で下調べし、ResearchPriority の上位だけを深く探索します。要素は、不確かさ（1位と2位の差が小さいほど大）、重要度（敗者の手番は1、他は0.5）、新しさ（未収蔵は1）、再利用（序盤ほど大）、不一致（静的評価との差）、計算量（候補数）です。下限0.1などの値は #406 の暫定値です。
- `build_library_dataset` は局面の値と、候補手後の局面の値（候補順位）を教師にします。自己確認防止の規則を適用するため、現行評価器が作った未証明の資料は現行評価器の学習に使いません。
- `retrain_evaluator` の学習率0.05と50 epoch は #406 の暫定値です。

## Raw / Library / Full

- `benchmark_library_gain` は開始局面を先後入れ替え、Library 対 Raw と Full 対 Library を指します。上限手数は引き分けです。
- 得点率は `[0.5/n, 1-0.5/n]` に丸めて Elo 差にし、`LibraryGain`・`SearchGain` を求めます。
- 本文書は測定の入口を定めるもので、棋力の実測値はまだありません（#406）。

## Dashboard と Pure/Reference

- `collect_dashboard` と `dashboard_json` は件数（棚別・Archive・矛盾）、保存バイト数、直近1日の新規、探索ノード数、経過時間の分布、一致率、省いたノード数、再利用の上位、LibraryGain、評価器の世代、調査待ち件数を返します。near の一致率は `null` です。
- `pure_library_entries` は #406 の6件の機械名を登録します。画面と Registry への接続は未接続です。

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

接続側は `tests/rinne_ai_test.cpp`（CTest 名 `kadoka_rinne_ai_test`）で、抽出・取消・詰み、蔵書の使い分け、対局後研究、再学習の改善、対局比較、Dashboard を確かめます。

実行は `taskset -c 0 nice -n 19 ctest -R kadoka_rinne` で行います。

## 未解決事項

- 接続部分（Engine/Registry、Dataset Registry、#323、#16）。
- near retrieval、応手側の frontier、Offline Librarian の常駐実行、百万件規模の性能試験。
- storage・compute・revalidation の予算（#406）。
- 数値閾値（重み、0.5、0.8、0.05、20、10%、600、0.9、下限0.1）の実測による見直しと、LibraryGain の実測（#406、#428）。
