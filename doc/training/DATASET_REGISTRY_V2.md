# Dataset Registry v2 設計提案

- 目的: 大規模リーグ向けに、Datasetの内容同一性・複数親の系譜・評価データ漏洩の防止・並列登録の安全性を定めます。v1 の実装を監査し、v2 の設計案と未解決事項を示します。
- 状態: 提案（未実装）。v1（[DATASET_REGISTRY_V1](DATASET_REGISTRY_V1.md)）は現行のまま変更しません。
- 最終確認日: 2026-12-25
- 関連: [DATASET_REGISTRY_V1](DATASET_REGISTRY_V1.md)、[教師データの出所と過学習の防止 v1](TRAINING_DATA_SOURCES_V1.md)、[League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)、[Dataset Splitter v1](DATASET_SPLITTER_V1.md)、[派生Dataset変換器（Transformer）契約](../specifications/DATASET_TRANSFORMER.md)
- 関連 Issue: #547（本提案の起点）。関連として #511（Territory の provenance 運用）、#194 と #198（教師データ）を確認しました。統合の要否は未決定です。

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

v1 は、Dataset のメタデータを ID で登録し、単一親の系譜と用途（role）を保存します。対局データ本体は扱いません。静的監査の結果、次の4点が大規模リーグでは不足します。

- 同じ内容が別 ID で二重に登録されても拒否できません。
- 親が1つだけで、複数の Dataset を合成した系譜を表せません。
- training・validation・benchmark の間で、同じ対局や派生元が混ざるかを検査しません。
- 同じ ID への同時登録と、電源断の途中状態に対する保証がありません。

v2 は、内容を manifest と shard の SHA-256 で固定し、ゲーム単位・シリーズ単位の ID で漏洩を検査します。親は複数の DAG として持ちます。登録は staging での完成、fsync、commit marker の順に行い、書き込み者はロックで排他します。v1 の記録は読めるように残し、新規登録だけを v2 形式で書きます。

## 監査結果（v1 の現状）

監査対象は `doc/training/DATASET_REGISTRY_V1.md`、`tools/dataset_registry/include/kadoka/dataset/dataset_registry.hpp`、`tools/dataset_registry/src/dataset_registry.cpp`、`tests/dataset_registry_test.cpp` です。ビルドと再現実験は行っていません。以下は静的な読み取りの結果です。

| 観点 | v1 の現状（根拠） | 問題 |
| --- | --- | --- |
| 内容の同一性 | `add` は `dataset_id` の重複だけを見る（`dataset_registry.cpp` の `add`）。内容の hash はない。 | 同じ対局群を別 ID で2回登録しても拒否されません。 |
| 系譜 | `parent_dataset_id` は1つの文字列（`DatasetMetadata`）。 | 複数 Dataset の合成を表せません。 |
| 対局・shard の識別 | レコードはメタデータだけです。対局 ID・シリーズ ID・shard の hash はありません。 | 対局単位の重複・漏洩を照合できません。 |
| 漏洩検査 | `role` は1値です。`list_by_role` は絞り込みだけを行います。 | training と benchmark の間で同じ対局が使われても検出しません。派生元が評価用である場合も検出しません。 |
| source の量 | source 別の上限を持ちません。 | 1つの source が大半を占めても検出しません。 |
| 同時登録 | 一時ファイルは `<dataset_id>.tmp` で固定です。`add` は開始時にこのファイルを削除します。 | 同じ ID への並行 `add` が同じ一時ファイルを共有します。一方の削除が他方の書き込み中のファイルを消すこともあります。`rename` は既存の公開先を置き換える可能性があります。結果として、両方が `true` を返しうる、内容が混ざる、片方が失敗する、のいずれかが起きえます。 |
| 親子の競合 | `add` は親を `get` で確認した後に `rename` します。`remove` は子を `list` で確認した後に削除します。 | 確認と公開・削除の間に、親の削除や子の追加が入ると孤児が残りえます。 |
| 永続化 | `ofstream` を閉じて `rename` するだけで、`fsync` はありません（v1 の文書でも対象外と明記）。 | 電源断後に空や途中のファイルが残りえます。`list` は1件の破損で全体が失敗するため、Registry 全体が読めなくなります。 |
| テスト | 重複 ID、用途の分離、親の保護、孤児の拒否、再読込、残った一時ファイル、破損レコードを検査します（`dataset_registry_test.cpp`）。 | 同じ内容の別 ID、派生による漏洩、同時登録、電源断の模擬は検査していません。 |

## 目標と非目標

### 目標

1. 同じ内容（manifest の hash が同じ）の Dataset を、別 ID では登録できないようにします。
2. 複数の親を持つ系譜を、循環なし（親は子より先に存在する）の DAG として表します。
3. training・validation・benchmark・league_eval の間で、対局 ID（game_id）とシリーズ ID（series_id）が重ならないことを登録時に検査します。派生元の評価用データが学習用の子に入ることも拒否します。
4. source 別の上限を登録時に検査します。
5. 登録を、同じ ID への並行登録に対して1件だけ成功するようにします。電源断の模擬で、途中状態が読み手に見えず、再起動後に回収できるようにします。
6. v1 の記録を書き換えずに読めるようにします。

### 非目標

- 対局の中身（棋譜の本文・局面）の保存や変換は扱いません。変換は [派生Dataset変換器（Transformer）契約](../specifications/DATASET_TRANSFORMER.md) が扱います。
- 実ファイルのライセンス内容や出典の真偽を Registry が検証することはしません（v1 と同じ）。
- ネットワーク共有（NFS・SMB）上の同時書き込みは対象外とします。単一マシンのローカルファイルシステムを前提とします。
- 分散した複数マシンでの合意（分散ロック・レプリケーション）は対象外とします。

## 提案

### 1. Content manifest（内容の固定）

Dataset ごとに `manifest` を1つ持ちます。manifest は次を含みます。

- shard の一覧。各 shard は相対パス、バイト数、SHA-256 を持ちます。
- 各 shard に含む対局の一覧。対局ごとに `game_id` と `series_id` を持ちます。
- 生成条件の hash（v1 の `search_config_hash`・`training_config_hash` を含みます）。

`content_hash` は manifest を正規化した UTF-8 の SHA-256 です。正規化は、キーの順序を固定し、空白を含まない形式にします。`content_hash` が既存の Dataset と一致する場合は、登録を拒否します。拒否の理由には既存の `dataset_id` を含めます。

manifest は公開後に変更しません。内容を変えるときは、新しい Dataset を派生として登録します。

### 2. ID の層

| ID | 単位 | 生成元 | 用途 |
| --- | --- | --- | --- |
| `dataset_id` | Dataset | 登録者が付ける（v1 と同じ規則） | 登録と参照 |
| `content_hash` | Dataset の内容 | manifest から計算 | 同一内容の検出 |
| `series_id` | 同じ対戦組の連続対局 | 対局記録の出力時に付与（既存の league の対局 ID から導く案。[LEAGUE_DATASET_EXPORT_V1](LEAGUE_DATASET_EXPORT_V1.md) の形式との整合は未確認です） | 漏洩検査の単位 |
| `game_id` | 1局 | 対局記録（既存の対局 ID） | 重複検査の単位 |

`series_id` を置くのは、同じ対戦の連続局が training と benchmark に分かれて入ると、評価が過大になるためです。

### 3. 複数親の DAG

- `parent_dataset_ids` は重複のない整列済みの集合にします。空の集合は根（生成元）を表します。
- `generation` は `1 + max(親の generation)` です。根は 0 です。
- 親は登録済みでなければなりません。親は子より先に存在するため、循環はできません。
- v1 の `parent_dataset_id` は、親が1つの場合の `parent_dataset_ids` と同じ意味です。読み込み時に変換します。
- 親を削除できるのは、子がないときだけです（v1 と同じ）。

### 4. 漏洩の検査

登録時に次を検査し、違反があれば登録を拒否します。

1. 同じ `game_id` または `series_id` が、異なる role の Dataset に存在しないこと（role 間の重複）。
2. 新しい Dataset の全祖先（推移閉包）に、benchmark または league_eval の Dataset が含まれる場合は、その Dataset の role が training でないこと（評価データからの派生が学習に入る経路を拒否）。
3. 同じ role の中での重複は許します（同じ対局が複数の学習 Dataset に入ることは、用途に応じて判断するため）。

検査の対象は、登録する Dataset の `game_id` と `series_id` の集合です。既存の全 Dataset の集合は、登録時に読み込んで照合します（規模が大きくなった場合の索引化は未解決事項です）。

### 5. Source 別の上限

- `source_type` と source の ID ごとに、Dataset 全体に占める割合の上限を設定します。
- 上限は設定ファイルで与え、Registry は読み取るだけにします。
- 上限を超える登録は拒否します。上限の値は今回の提案では決めません。

上限の初期値: 仮の値（#547）。根拠（対局数の分布・学習効果）は未調査です。

### 6. Transactional publish（原子的な公開）

登録は次の順に行います。

1. `<registry>/staging/<dataset_id>-<random>/` を作り、manifest と shard を書きます。
2. 各ファイルと staging ディレクトリを `fsync` します。
3. 公開先 `<registry>/<dataset_id>/` へ `rename` します。
4. レジストリのレコード（`<dataset_id>.dataset`）を一時ファイルに書き、`fsync` し、`rename` します。このレコードの存在が commit marker です。
5. 親ディレクトリを `fsync` します。

読み手は commit marker のあるレコードだけを Dataset として扱います。staging の残りは、起動時に回収します。

### 7. 複数書き込み者の排他と回復

- Registry ディレクトリごとに `registry.lock` を置き、OS の排他ロック（Linux は `flock`、Windows は `LockFileEx`）を取ります。
- ロックは書き込み時だけ取ります。読み取りはロックなしで行い、commit marker のあるレコードだけを読みます。
- ロックの取得は待ち時間の上限を持ちます。上限は仮の値（#547）。
- プロセスが異常終了すると OS がロックを解放するため、古いロックファイルの自動削除は行いません。
- 起動時に、staging の残りと commit marker のない公開先を検出して回収します。回収した件数を記録します。

### 8. 互換移行

- 読み込みでは、レコードの先頭 `kadoka.dataset_registry.v1` と `kadoka.dataset_registry.v2` を見て形式を選びます。
- v1 の記録は書き換えません。`content_hash` と `manifest` がない記録として読みます。
- v1 の記録は、同じ `content_hash` の検査の対象外です。v2 の登録が v1 と同じ内容かどうかは判定しません（未解決事項）。
- 新規の登録だけを v2 で書きます。

## 代替案と退けた理由

| 案 | 内容 | 退けた理由 |
| --- | --- | --- |
| 同じ内容は警告だけにする | 登録を許し、警告を出す | 評価の二重計上を防げません。拒否を既定にします。 |
| 漏洩検査を実行時に任せる | 学習や評価の入口で検査する | 登録の時点で誤りを止めないと、派生の経路を後から追えません。 |
| データベースを使う | SQLite などで索引とロックを管理する | 依存が増え、v1 のファイル形式との移行も大きくなります。まずファイル形式で始めます。大規模化の時点で再検討します。 |
| 分散ロック | 複数マシンで排他する | 非目標です。単一マシンの前提で始めます。 |

## トレードオフとリスク

- `fsync` は登録の時間を増やします。大きな shard では、全体の書き込み時間が長くなります。
- 全 Dataset を読んで漏洩を検査するため、件数が増えると登録が遅くなります。索引の要否は規模の実測後に決めます（未解決事項）。
- `content_hash` の計算は shard の全読み取りを要します。大きな shard では I/O の負担になります。
- 漏洩検査は game_id と series_id の正しさに依存します。この ID を誤って付けると、検査は通っても漏洩は残ります。
- ロックは単一マシンの前提です。NFS 上で使うと、排他が効きません。

## 試験計画（実装時に行うもの。今回は実行していません）

| 試験 | 期待する結果 |
| --- | --- |
| 同じ内容の別 ID の登録 | 2件目を拒否し、既存の `dataset_id` を理由に含める |
| 派生による漏洩（benchmark の子を training に登録） | 拒否する |
| role 間で同じ `game_id` を持つ登録 | 拒否する |
| 同じ `dataset_id` への同時登録（複数スレッドまたは複数プロセス） | 1件だけ `true` を返し、他は `false` または例外。内容は混ざらない |
| 電源断の模擬（staging の書き込み後、commit 前に停止） | 再起動後、そのデータは Dataset として見えず、staging は回収される |
| 電源断の模擬（commit marker の書き込み途中で停止） | 途中のレコードは読み込み時に拒否され、再登録できる |
| v1 レコードの読み込み | 変換して読め、ファイルは変更されない |
| source 上限の超過 | 拒否する（上限の値は仮の値（#547）） |

## 未解決事項

1. 同じ内容の検出を v1 の記録にも及ぼすか。v1 には `content_hash` がないため、既存の shard を読んで計算する移行が必要です。移行の時期と対象は未決定です。
2. `series_id` の付与規則。既存の league 対局の ID と、どの単位で同じシリーズとみなすかは未決定です。[LEAGUE_DATASET_EXPORT_V1](LEAGUE_DATASET_EXPORT_V1.md) と照合する必要があります。
3. 漏洩検査の索引化。登録件数の上限と、索引を置く場所は未決定です。規模の実測が必要です。
4. source 別の上限の初期値（仮の値（#547））と、その根拠。
5. ロックの待ち時間の上限（仮の値（#547））。
6. #511（Territory の provenance）、#194、#198 との統合。どの Issue が v2 の実装を必要とするかは未確認です。依存する場合は、その Issue 番号をここに書きます。
7. 実装の着手条件。v2 の実装は、上の未解決事項 2 が決まるまで未実装（依存: 未決定の series_id 規則）とします。

## 検証

- 今回の作業は静的監査と設計提案です。ビルド・試験・再現実験は行っていません。
- 監査の根拠は、上の表に書いたファイルと関数です。
- 実装時の試験は上の試験計画に従います。
