# リーグデータベースマイナー v1

- 状態: 一部実装（Issue #351）。依存先が未実装の項目は「未実装」の表に依存先つきで書きます
- 最終確認日: 2026-12-25
- 関連: [AI 実装 Issue 一覧（#351 の完了条件）](../ai_catalog/ISSUES_356-302.md)、[AIリーグ対局 Scheduler v1](LEAGUE_MATCH_SCHEDULER_V1.md)

## 目的と適用範囲

リーグ内の全 eligible 棋譜から作った凍結表を読み、現在局面でリーグ内の出現回数が最も少ない合法手を機械的に選ぶ公式探索AIです。役割は Rating ではなく Coverage Expansion（未踏の合法手の発見）です。勝率や評価値は選択に使いません。

適用するのは、凍結表を使った手の選択と、その表の作成・更新の口までです。リーグ棋譜の取得、Registry 登録、リーグ対局ハーネス、分析の分類は後続の作業です（後段の「未実装」を参照）。

## 公開 I/F

実装は `tools/league_database_minor` にあり、ライブラリ `kadoka_shogi_league_database_minor` として提供します。名前空間は `kadoka::shogi::league_database_minor` です。

| 名前                              | 役割                                                                                                        |
| ------------------------------- | --------------------------------------------------------------------------------------------------------- |
| `LeagueDatabaseSnapshotBuilder` | 棋譜を1局ずつ Core の合法手で再生し、`add_game` で取り込み、`freeze` で凍結する                                                     |
| `LeagueDatabaseSnapshot`        | 凍結済みの出現表。作成後は変更しない。`snapshot_id` と `checksum` を持つ                                                         |
| `select_least_played_move`      | 候補から出現回数が最少の手を決定的に選ぶ                                                                                      |
| `run_league_database_minor`     | 局面と履歴から、千日手・SAFE の guard を経て選択し、探索結果と停止理由を返す                                                              |
| `LeagueDatabaseMinorEngine`     | 上記を Engine として包む。`MinorVariant::Official` は `league_database_minor`、`Safe` は `league_database_minor_safe` |

Engine は `shared_ptr<const LeagueDatabaseSnapshot>` を借りて読むだけです。対局開始時に凍結した表を使い続けます。

## 選択規則

### exact 局面

局面キー（盤面・持ち駒・手番。手数は含めない）がリーグの記録を持つ場合、全合法手について `count(move)` を数えます。合法手は出現 0 の手も候補に含みます。

```
selected_move = argmin count(move)
```

### 未知局面の backoff

局面キーの記録が無い場合、次の階層を順に見て、最初に記録がある文脈を使います。

1. Fine: 手番と盤面（持ち駒を除く）
2. Mid: 手番と持ち駒
3. Coarse: 手番と手数の帯（ply / 32）
4. GlobalPattern: リーグ全体の move-pattern

各階層では move-pattern の出現回数が最少の手を選びます。文脈の記録があるかどうかは、`context_known` が判定します。

帯幅 32 手（#351）は、既存の類似実装に帯幅の値が無いため定めました。一般的な対局の手数（100 手前後）を 3〜4 区間に分ける幅です。実測で変更する場合は、この文書と Engine の `info` を同時に直します。

### move-pattern

move-pattern は局面に依らない形で手を表します。

- 打つ手: `D:駒種:打つ先の段`
- 動かす手: `M:駒種:相対筋:相対段:成り`（相対筋と相対段は `to - from`）

### 同点規則

主基準の出現回数が同じ候補は、次の順で決めます。Pwin や評価値は使いません。

1. 遷移先の局面の到達回数が少ない手（下流の希少性）
2. move-pattern のリーグ全体の回数が少ない手
3. USI 文字列の昇順

合法手は `canonical_legal_moves` で USI 昇順に並べてから扱うため、同じ表・同じ局面なら同じ手になります。

### 発見タグ

選んだ手の出現回数が 0 のとき、次のタグを付けます。

| タグ                      | 条件                              |
| ----------------------- | ------------------------------- |
| `FIRST_LEAGUE_MOVE`     | リーグ全体で一度も指されていない手               |
| `FIRST_EXACT_EDGE`      | 局面は既知だが、この手の出現が 0               |
| `FIRST_CONTEXT_PATTERN` | backoff した文脈で move-pattern が未出現 |

## 千日手と SAFE

- 千日手: 指した後の局面が連続王手の反則になり、自分が負ける手（Core の `adjudicate_repetition`）は候補から外します。全候補が外れる場合は外しません。
- `MinorVariant::Safe`: 相手の1手で自分が合法手を失う（詰む）手を候補から外します。全て外れる場合は全合法手から選び、`safe_fallback` を立てます。この判定は1手先だけで、深い forced loss は扱いません（#351）。
- 公式 `Official` は、この SAFE の guard を使いません。

## 停止理由と info

`run_league_database_minor` の停止理由は次のいずれかです。

- `terminal`: 根が終端。指さない
- `no_legal_moves`: 合法手が無い
- `cancel`: 中断旗が立っている
- `time_limit`: `limits.time_limit` を超えた
- `decided`: 選択が完了した

中断・時間切れでも、canonical 順の先頭の合法手を返します。`node_limit` と `depth_limit` は使いません。`info` には階層、出現回数、0 回の手の数、tag、候補数、snapshot_id、safe_fallback を書きます。

## 凍結 snapshot と自己取り込み

- `snapshot_id` は `g<game 数>-<checksum の16進>` です。同じ棋譜列を同じ順で取り込めば、同じ id と checksum になります。
- checksum は FNV-1a 64bit で、開始局面と指し手列を取り込んだ順に更新します。
- 途中の手が合法手でない棋譜は `std::invalid_argument` で拒否し、表を変更しません。
- 自分の棋譜も `add_game` で取り込めば、次の snapshot で未踏の edge が消費されます（coverage consumption）。自動で取り込む運用は未実装です。

## 検証

`league_database_minor_test`（`tests/league_database_minor_test.cpp`）が次を確認します。

- 0 回の合法手が argmin として選ばれ、`FIRST_LEAGUE_MOVE` の tag が付く
- 同じ表・局面・設定で同じ手と同じ info が返る。選んだ手は合法
- 不正な手を含む棋譜は拒否され、表は変わらない
- 未知局面が Fine → Mid の順に backoff する。後手番の未知局面は GlobalPattern まで backoff する
- 自分の棋譜を取り込むと、同じ edge の出現が増えて次の選択で消費される
- snapshot_id と checksum が取り込み順で決まる
- 合法手が無い局面、終端の局面で不正な手を返さない
- 中断と時間切れで合法手を返す
- Engine 名と、null の snapshot の拒否
- SAFE が合法手を返す
- 候補が空のとき例外を投げる

## 未実装（依存先つき）

| 項目                                               | 状態             | 依存先                                         |
| ------------------------------------------------ | -------------- | ------------------------------------------- |
| FULL_LEAGUE_SNAPSHOT（リーグ DB から eligible 棋譜を取る経路） | 未実装            | リーグ棋譜の保存経路（#16）                             |
| INDEX schema の共有                                 | 未実装            | INDEX #346                                  |
| 競技個体 Registry への登録                               | 未実装            | 競技個体 Registry（PARTICIPANT_REGISTRY_V1）と #16 |
| リーグ対局ハーネスでの対局                                    | 未実装            | #16 リーグ対局、Core の対局評価                        |
| coverage-aware scheduling                        | 未実装            | #16 Scheduler、#323                          |
| 自己棋譜の自動取り込み（self-influence の運用）                  | 未実装            | 凍結 snapshot の更新運用（#16）                      |
| reanalysis による分類（GOLDEN_MINOR など）                | 未実装            | 強い汎用エンジンでの再評価（#16）                          |
| RandomAvoid との比較ベンチ                              | 未実装            | RandomAvoid（#207）と対局評価                      |
| GO / INDEX / MINOR の比較ベンチ                        | 未実装            | GO #345、INDEX #346、対局評価                     |
| Pure / Reference の登録                             | 未実装            | 対局評価                                        |
| #323 の Coverage dashboard                        | 未実装            | #323                                        |
| SAFE の深い forced loss 判定                          | 未実装            | Core の詰み判定（1手先の判定のみ実装。#351）                 |
| 発見タグ FIRST_DESCENDANT_BRANCH                      | 未実装            | 条件が未定義（仕様不足。#351）                          |
| 帯幅 32 手の妥当性                                      | 未確定の値として既定値を採用 | 対局評価での実測（#351）                              |

## 仕様不足（#351）

Issue 本文に次の具体値・定義が無いため、推測で決めずに未確定として残します。

- `eligible` 棋譜の条件（対局の種類、終局の種類、参加個体の範囲）: 未定義です。現状は呼び出し側が渡した棋譜をそのまま取り込みます。定義は #16 の保存経路で決めます。
- 発見タグ `FIRST_DESCENDANT_BRANCH`: Issue に名前だけあり、条件がありません。未実装です。
- `ExplorationPressure` の `alpha`: 値が無いため、この v1 では計算しません。分析用の後続作業とします。
- coverage-aware scheduling の重み（CoverageGain・Novelty・OpponentDiversity・RareStatePotential）: 値と計算式が無いため、未実装です（#16・#323）。
- reanalysis の分類（GOLDEN_MINOR など）の閾値: 実測後に定義するとあるため、未定義です（#428 の採用条件に従う）。
- SAFE の forced loss の深さ: Issue は「not_immediate_forced_loss」とだけ書くため、1手先の判定を採用しました。深い判定は未実装です。
- 未知局面の「fine structural context」の具体的な特徴: 手番と盤面（持ち駒を除く）として定めました。Issue に特徴の一覧が無いためです。
- 帯幅 32 手: 既定値です（前述の「未知局面の backoff」を参照）。

## 判断記録

- 出現 0 の合法手を候補に含めます。出現 0 を `argmin` の対象にすることが、この AI の目的だからです（#351）。
- 強さで同点を崩しません。公式 MINOR の純粋性を保つためです（#351）。
- 未知局面は、盤面 → 持ち駒 → 手数の帯 → 全体 pattern の順に粗くします。
