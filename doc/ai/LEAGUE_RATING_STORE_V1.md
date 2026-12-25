# AIリーグRating Store v1

- 目的: `RatingStore` が参加者の初期Ratingを登録し、確定済みの1局結果からRatingと不確実性を更新する方式を定めます。
- 状態: 実装済み（v1、テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-25

## 目的

`RatingStore` は `ParticipantRegistry` に登録済みの参加者を初期Ratingへ登録し、確定済みの1局結果から両者のRatingと不確実性を更新します。対局の実行、結果の収集、Scheduler、対局結果Storeは担当しません。呼び出し側は確定した先手・後手と勝敗を `record_result()` に渡します。

## 更新方式

v1は1局ずつ更新するGlicko-1形式を使います。初期値はRating 1500、RD（不確実性）350です。対局結果は先手勝ち・引分け・後手勝ちをそれぞれ 1 / 0.5 / 0 として扱い、両参加者の更新は対局前snapshotから同時に計算します。対局後のRDは最低30に制限します。初期値同士の対局で先手が勝った場合、先手の更新値はRating約1662.212、RD約290.231です。

各局を独立した更新期間として扱います。未対局期間によるRD増加、Rating期間の一括更新、順位表示はv1の対象外です。rating履歴には元の勝敗と更新後のRating/RDを残します。

## 保存形式

保存形式はUTF-8 tab区切りテキスト `kadoka.rating_store.v1` です。ヘッダーはLFで終わり、各レコードはLFまたはCRLFで終わる必要があります。空行と末尾改行のない行は拒否します。`P` 行はParticipantIdを1件ずつ記録し、`G` 行は連番、先手・後手ID、結果、更新後の両者Rating/RDを記録します。ID順と結果の追加順で出力し、数値はlocaleに依存しないround-trip表記です。

`deserialize_rating_store()` は参加者一覧から初期状態を作り、全ゲーム結果を順に再生してRatingを再計算します。入力本文と復元後の履歴はメモリに保持し、解析時にゲーム行の一覧を別途蓄積しません。未知ID、自己対局、不正結果、連番の飛び、相対誤差 `1e-12` を超える保存済み更新値を拒否します。保存形式や保存内容が不正な場合は `std::runtime_error` を送出します。小さな丸め差を許容するため、異なる標準数学ライブラリ間でも復元できます。

## C++ API

`tools/ai_league/include/kadoka/league/rating_store.hpp` が `RatingStore`、`RatingSnapshot`、`RatingHistoryEntry` とserialize / deserialize APIを提供します。各対局結果は追記型の履歴として保存され、Rating変更前の履歴は上書きしません。

## 静的監査（#546）

対象は `record_result()`、`RatingHistoryEntry`、保存形式 `kadoka.rating_store.v1`、上位のScheduler（`match_id`）です。ビルドと再現実験は行っていません。以下は既存コードと文書の読み取りによる結果です。

| No | 監査項目 | 現状 | 判定 |
|---|---|---|---|
| A1 | 対局ID | `record_result(black, white, result)` に対局IDがありません。`G` 行は連番 `sequence` のみを持ちます。 | 不足 |
| A2 | 重複 | 同一結果を2回渡すと、両者のRatingが2回更新されます。重複防止は呼び出し側に依存しています。 | 不足 |
| A3 | 上位ID | Schedulerの `match_id` は1回のschedule内で一意ですが、別のschedule呼び出しで再利用されます。単独では全体の一意キーになりません。 | 不足 |
| A4 | 順序 | Glicko-1の単局更新は適用順に依存します。並列完了の到着順をそのまま適用すると、同じ結果集合でも最終Ratingが変わります。 | 不足 |
| A5 | 未決着 | `record_result()` は未決着・中断の対局を区別しません。対局の確定状態を持ちません。 | 不足 |
| A6 | 条件識別 | `participants_` はParticipantIdだけで管理します。Schedulerの持つ持ち時間設定hash（`black_time_control_config_hash` など）は履歴に残りません。 | 不足 |
| A7 | 競合 | 同じ対局IDで異なる結果が来た場合の拒否規則がありません。 | 不足 |
| A8 | 既存の保証 | 未知ID・自己対局・不正結果は拒否します。`deserialize_rating_store()` は連番の飛びと保存値の不一致を拒否します。ParticipantIdは小文字SHA-256識別子です。 | 充足 |

## 冪等commitの設計提案（#546）

状態: 一部実装（#546）。対局キー、`result_hash`、`RatingCommitLedger` の判定（accepted / duplicate / conflict）を実装しました。`RatingStore` のAPI・Rating計算・保存形式 `kadoka.rating_store.v1` は変更していません。残りは未実装です（依存: #546 の上位仕様。Schedulerの `match_id` の有効範囲をまたぐ一意化の方式が未確定です）。

### 実装範囲（#546）

- 実装済み: `GameKey`、`compute_result_hash()`（`compute_config_hash` の正規化mapで `black` / `match_id` / `pool_key` / `result` / `white` をSHA-256化）、`RatingCommitLedger::commit()`。
- `commit()` は入力（空・制御文字を含む `pool_key` / `match_id` / `attempt_id`、不正なParticipantId、自己対局、不正結果）を `std::invalid_argument` で拒否し、状態を変えません。
- 未登録の対局キーは `accepted` として登録します。登録済みで `result_hash` が同じなら `duplicate`、異なるなら `conflict` として状態を変えません。`attempt_id` は最初の登録を保持し、同一性には含めません。
- 呼び出し側は `accepted` の時だけ `RatingStore::record_result()` を1回呼びます。ledgerとRatingStoreは原子的ではないため、`record_result()` が例外を送出した場合は呼び出し側が補償します。
- 未実装（依存: #546）: `pool_key` の形式と正規化、Rating poolごとの分離（`(pool_key, ParticipantId)`）、正規の適用順と保留、未決着の除外一覧、ledgerの永続化と `kadoka.rating_store.v2` 形式、v1からv2への移行、クラッシュ再送と並列完了の順序テスト。
- 現在のledgerはプロセス内のみ有効です。永続化していないため、再起動後の重複吸収はできません。

### 対局キー

- 対局キーは `(pool_key, match_id)` とします。`pool_key` は対局条件（ルール、持ち時間設定hash、Rating pool名）を正規化した文字列です。`pool_key` の形式は未決定です（依存: 上位の条件定義。#546）。
- `attempt_id` は再試行の識別子として記録しますが、対局の同一性には含めません。
- `result_hash` は `match_id`、先手ID、後手ID、結果、`pool_key` を固定順の正規化バイト列にした値のSHA-256とします。ParticipantIdと同じ小文字SHA-256表記を使います。

### commitの規則

1. 対局キーが未登録なら、結果を確定してRatingを更新し、履歴に追加します。
2. 対局キーが登録済みで `result_hash` が同じなら、更新せず重複として扱います。クラッシュ後の再送と再試行はこの経路で吸収します。
3. 対局キーが登録済みで `result_hash` が異なるなら、競合として拒否し、Ratingと履歴を変更しません。先に確定した結果を優先します。
4. 同じ参加者同士でも `match_id` が異なれば別の対局として扱います。

退けた案: `attempt_id` を含めて再試行ごとに別対局として扱う案は、同じ対局が二重に加算されるため退けました。

### 順序の決定規則

- 確定済みの対局を `(pool_key, match_id)` の昇順に並べたものを正規の適用順とします。`match_id` は8桁以上のゼロ埋めのため、文字列順と番号順が一致します。
- 並列完了で到着が前後しても、次に適用すべき `match_id` が揃うまで未適用の結果を保留します。最終のsnapshotは正規の適用順で再計算した値と一致させます。
- `sequence` は適用順に振る連番であり、到着順ではありません。

### 未決着の除外

- 中断・タイムアウトなど未決着の対局はRatingに加算せず、除外一覧に別記録します。
- 除外した対局を再実行する場合は、新しい `attempt_id` で同じ `match_id` を確定します。再実行の要否は上位層の決定です（依存: 対局結果Storeの状態定義）。

### 条件識別

- Ratingは `(pool_key, ParticipantId)` ごとに持ちます。異なる条件のRatingは混ぜません。
- 同じParticipantIdでも `pool_key` が異なれば別のsnapshotになります。

### v1互換移行

- v1文書はそのまま読み込めるものとします。v1の各 `G` 行には対局IDがないため、`legacy-<sequence>` の合成IDと `pool_key = legacy` を割り当てて扱います。
- v2の保存形式は `kadoka.rating_store.v2` とし、対局キー、`attempt_id`、`result_hash`、除外一覧を持ちます。v1からv2へ移行した文書は、v1と同じ数値を再計算できる必要があります。
- 保存形式の版は既存の読み込み処理と衝突しないように分けます。

### テスト計画

実装済み（`tests/kadoka_rating_store_test.cpp`）:

- 同一結果の再送は `duplicate` となり、呼び出し側がRatingを二重更新しないこと
- 同じ対局キーで異なる結果（色の入替えを含む）を送った場合の競合拒否と状態の不変
- `match_id` と `pool_key` が異なる場合の分離
- 空・制御文字を含むキー、空の `attempt_id`、自己対局の拒否と状態の不変
- `result_hash` の決定性と、結果・`pool_key` への依存

未実装（依存: #546）:

- クラッシュ後の同一結果の再送（永続化したledgerでの吸収）
- 結果の到着順を入れ替えた場合の最終Ratingの一致
- 並列完了で `match_id` に欠番がある場合の保留と解放
- 未決着の対局が加算されないこと
- `pool_key` が異なる場合のRating pool分離
- v1文書の読み込みとv2への移行後の数値一致
