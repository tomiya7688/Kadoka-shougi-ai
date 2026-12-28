# AIリーグRating Store v1

- 目的: `RatingStore` が参加者の初期Ratingを登録し、確定済みの1局結果からRatingと不確実性を更新する方式を定めます。
- 状態: 実装済み（対局ID・attempt ID・確定結果hashによる冪等commit、決定的順序、Pool条件の識別、未決着の除外。テスト付き、CMake に登録済み。#546）。上位層からの接続は未実施です（後述の「上位層との接続（#546）」）
- 最終確認日: 2026-12-28

## 目的

`RatingStore` は `ParticipantRegistry` に登録済みの参加者を初期Ratingへ登録し、確定済みの1局結果から両者のRatingと不確実性を更新します。対局の実行、結果の収集、Scheduler、対局結果Storeは担当しません。呼び出し側は対局ID・attempt ID・Pool ID・先手・後手と確定した勝敗を `GameOutcome` にまとめ、1件なら `record_result()`、並列に完了した結果の集合なら `record_results()` に渡します（#546）。

## 更新方式

v1は1局ずつ更新するGlicko-1形式を使います。初期値はRating 1500、RD（不確実性）350です。対局結果は先手勝ち・引分け・後手勝ちをそれぞれ 1 / 0.5 / 0 として扱い、両参加者の更新は対局前snapshotから同時に計算します。対局後のRDは最低30に制限します。初期値同士の対局で先手が勝った場合、先手の更新値はRating約1662.212、RD約290.231です。

各局を独立した更新期間として扱います。未対局期間によるRD増加、Rating期間の一括更新、順位表示はv1の対象外です。rating履歴には元の勝敗と更新後のRating/RDを残します。

## 保存形式

保存形式はUTF-8 tab区切りテキスト `kadoka.rating_store.v2` です（#546）。ヘッダーはLFで終わり、各レコードはLFまたはCRLFで終わる必要があります。空行と末尾改行のない行は拒否します。先頭の `C` 行はPool IDを1回だけ記録します。`P` 行はParticipantIdを1件ずつ記録し、`G` 行は連番、対局ID、attempt ID、先手・後手ID、結果、更新後の両者Rating/RDを記録します。ID順と結果の追加順で出力し、数値はlocaleに依存しないround-trip表記です。

v1（`kadoka.rating_store.v1`、`C` 行と対局ID・attempt IDの列なし）も読み込めます。v1の各行には対局IDが無いため、連番から `legacy-v1-<連番>` の移行用対局IDと、attempt ID `legacy-v1` を付けて再生します。Pool IDは呼び出し側が指定でき、省略時は条件不明を示す `legacy-v1-unknown-pool` です。読み込んだ後は常にv2で書き出します。v1の既存行は対局IDを持たないため、移行後も過去の二重記録は検出できません。

`deserialize_rating_store()` は参加者一覧から初期状態を作り、全ゲーム結果を順に再生してRatingを再計算します。入力本文と復元後の履歴はメモリに保持し、解析時にゲーム行の一覧を別途蓄積しません。未知ID、自己対局、不正結果、連番の飛び、相対誤差 `1e-12` を超える保存済み更新値を拒否します。保存形式や保存内容が不正な場合は `std::runtime_error` を送出します。小さな丸め差を許容するため、異なる標準数学ライブラリ間でも復元できます。

## C++ API

`tools/ai_league/include/kadoka/league/rating_store.hpp` が `RatingStore`、`RatingSnapshot`、`RatingHistoryEntry`、`GameOutcome`、`CommitStatus`、`RatingPoolConditions`、`rating_pool_id()` とserialize / deserialize APIを提供します。`confirmed_result.hpp` はランタイムの対局結果を変換する `confirmed_result()` を提供します。各対局結果は追記型の履歴として保存され、Rating変更前の履歴は上書きしません。

v2で `record_result(black, white, result)` を廃止し、`record_result(const GameOutcome&)` に一本化し、`RatingStore` の構築にPool IDを必須にしました（#546）。外部の呼び出し元は無く、対局IDの無い更新経路を残さないためです。

## 対局IDによる冪等commitと決定的順序（#546）

### 目的

上位層の重複防止に頼らず、同じ対局の結果が何度届いても1回だけ反映されるようにします。また、並列に完了した結果の到着順によってRatingが変わらないようにします。Glicko更新は1局ずつ適用すると順序に依存するため、適用順の規則を決めます。

### 対局ID

`match_id`、`attempt_id`、`pool_id` は1〜128文字のASCIIの英数字と `._:-` だけから成ります。空、空白、タブ、改行、128文字超、非ASCIIは拒否します。

### 確定結果hash

確定結果hashは `compute_config_hash` を使い、`match_id`、`attempt_id`、`pool_id`、先手ID、後手ID、結果名から計算します（`sha256:` 接頭辞付きの小文字hex）。同じ対局IDで内容が1つでも違えば、別の結果として扱います。

### 同一性とattempt ID

重複判定のキーは `match_id` だけです。1つの対局はratingに1回だけ反映します。`attempt_id` は結果を確定した実行を区別し、確定結果hashに含めます。そのため、別の実行が同じ対局の結果を送ると、勝敗が同じでも競合として拒否します。

| 案 | 内容 | 判断 |
|---|---|---|
| A | `match_id` をキー、`attempt_id` はhashに含める | 採用。二重反映せず、二重実行を検出できます |
| B | `(match_id, attempt_id)` をキー | 不採用。再試行のたびに同じ対局が加算されます |
| C | `attempt_id` を判定に使わない | 不採用。二重実行が再送として隠れます |

呼び出し側は、同じ実行の再送では同じ `attempt_id` を使ってください。`match_id` は保存の全期間で一意にする必要があります。Schedulerの `match-00000001` 形式は1回のschedule内だけで一意なので、実行を区別する接頭辞を付けてから渡します。

### Poolの条件識別

1つの `RatingStore` は1つのPoolだけを扱います。`rating_pool_id()` は、規則ID、持時間方式の設定hash、計算資源の設定hash、開始局面集合の設定hashの4項目から `compute_config_hash` でPool IDを計算します。空の項目は拒否します。`GameOutcome::pool_id` がStoreと違う結果は拒否します。参加者ごとの持時間はParticipantIdに含まれるため、Poolの持時間方式は対局条件全体の方針を指します。

| 案 | 内容 | 判断 |
|---|---|---|
| A | 1 Store = 1 Pool、条件が違えば別Store | 採用。更新式と参照APIを変えず、条件が混ざりません |
| B | 1 Store内にPoolごとのratingを持つ | 不採用。APIと保存形式が複雑になり、現時点の利用側がありません |

### 単件commit（`record_result`）

1. 対局ID・参加者ID・結果を検査します（不正なら `std::invalid_argument`）。
1. 対局IDが未登録なら、Glicko更新して履歴と対局ID索引に追加し、`applied` を返します。
1. 対局IDが登録済みで確定結果hashが同じなら、何も変えずに `duplicate` を返します（再送の冪等処理）。
1. 対局IDが登録済みで確定結果hashが違えば、競合として `std::invalid_argument` を送出し、状態を変えません。

### 一括commit（`record_results`）

並列に完了した結果の集合を受け取り、次の規則で決定的に適用します。

1. 対局IDの昇順（バイト列の比較）で安定ソートします。到着順は結果に影響しません。
1. 現在の状態を複製し、ソート順に単件commitを適用します。
1. 1件でも不正または競合があれば、複製を捨てて `std::invalid_argument` を送出します（部分適用はしません）。全件が成功したときだけ状態を差し替え、新規に適用された件数を返します。

同じ一覧を再投入しても新規適用は0件です。途中まで保存された後に再投入すると、未保存分だけが適用されます（クラッシュ後の再送）。

### 未決着の扱い

`GameOutcome` は確定結果だけを受け取ります。呼び出し側は `confirmed_result()` でランタイムの結果を変換します。ReplayRequired と Unresolved は `nullopt` になり、commitしません。指し直しの対局は新しい `match_id` か、確定するまで未commitの同じ `match_id` を使います。RatingStore は先手勝ち・引分け・後手勝ちの3種類以外を拒否します。

### 保存時の検査

保存文書の中で同じ対局IDが2回現れた場合は、内容が同じでも `std::runtime_error` で拒否します。保存文書は1対局につき1行である必要があります。

### 試験

`tests/kadoka_rating_store_test.cpp` で次を検証します。

- 同じ対局IDの同一結果は二重適用されないこと（履歴・対局数・Ratingが変わらない）。
- 同じ対局IDで結果や先後手が違う場合に拒否され、状態が変わらないこと。
- 別のattempt IDや別のPoolの結果が拒否されること。
- Pool IDが条件から決定的に決まり、保存と復元で保たれること。
- ReplayRequired と Unresolved が除外されること。
- 並列結果の4件を、24通りの到着順で一括commitしても同じ状態になること。
- 保存後に同じ一覧を再投入しても0件適用で、保存内容が変わらないこと（クラッシュ後の再送）。
- 一部だけ保存された後に一覧を再投入すると、未保存分だけが適用されること。
- 1件でも競合する一覧は全体を拒否し、有効な分も残さないこと。
- v1文書を読み込み、移行用IDで再生でき、Ratingが一致すること。

## 上位層との接続（#546）

### 上位層の既存保証の調査（静的監査）

リポジトリ内で `record_result` と `record_results` を呼ぶ上位層はありません。Scheduler（`match_scheduler.hpp`）は `match_id` を1回のschedule内でだけ一意にし、attempt IDを持ちません。ChampionGateとrelabelerは、このヘッダーの型だけを使います。そのため、重複防止を担う既存の保証はありません。再現実験は行っていません。

### 未接続の項目

次の接続は、上位層の実装に依存するため、この版では行いません。

- 確定記録から `GameOutcome` を作り、RatingStoreを再構築する経路（#562）。
- リーグの実対局で、実行を区別する `match_id` の接頭辞と `attempt_id` を発行し、Pool条件を指定する経路（#517）。
