# Dataset Content Manifest v2

- 目的: Dataset の内容、複数の親、評価データの漏洩防止、同時公開の扱いを定めます。
- 状態: 現行（v2、Registry ライブラリのみ。生成側との接続は未実装）
- 最終確認日: 2026-12-28
- 関連: [Dataset Registry v1](DATASET_REGISTRY_V1.md)、[League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)、[Dataset Splitter v1](DATASET_SPLITTER_V1.md)

## 要約

`kadoka::dataset::ManifestRegistry` は、Dataset ごとに変更できない内容 manifest を `<dataset_id>.manifest` として v1 と同じディレクトリへ公開します（Issue #547）。公開時にデータ本体の hash を照合し、同じ内容の別 ID、用途をまたぐ系譜、別用途との対局の重複を拒否します。書き込みは排他し、1 ファイルの rename を唯一の確定点にします。v1 の record と API は変えません。

## manifest の内容

| 項目             | 内容                                                                          |
| -------------- | --------------------------------------------------------------------------- |
| `metadata`     | v1 と同じ出自情報。`parent_dataset_id` は空にします。                                       |
| `parent_ids`   | 直接の親（複数可）。世代は親の世代の最大値+1、親がなければ 0 です。`derived` は親が必須です。                       |
| `shards`       | データ本体のファイル名、SHA-256、byte 数。1 件以上。                                           |
| `games`        | 対局ごとの `game_id`、`series_id`、内容 hash、元の出所（`self_play`、`imported`、`external`）。1 件以上。 |
| `content_sha256` | `publish` が計算します。整列した shard hash と対局内容 hash から作るため、ID、ファイル名、並び順に依りません。         |

`game_content_sha256(start_position, moves)` は開始局面と USI の手順から内容 hash を作ります。開始局面の表記（`startpos` か SFEN）は生成側で揃えます。連戦がない対局は `series_id` に `game_id` を入れます。

## 公開の検査

`publish(manifest, data_directory)` は次のいずれかで `std::invalid_argument` を出し、何も公開しません。

1. shard の実ファイルがない、または byte 数か SHA-256 が違う。ファイル名はディレクトリ外を指せない文字だけを認めます。
2. 親がない、祖先をたどる途中で用途が違う Dataset がある、世代が違う。v1 の祖先もたどります。
3. 同じ `content_sha256` が別の ID で公開済み。
4. 用途（`training`、`validation`、`benchmark`、`league_eval`）が違う公開済み manifest と、shard hash、`game_id`、`series_id`、対局内容 hash のどれかが一致する。
5. 同じ対局内容に別の出所を宣言する、または `derived` の対局の出所がどの祖先にもない。

同じ ID の manifest があれば、上書きせず `false` を返します。壊れた manifest が 1 件でもあると、漏洩を確認できないため公開を拒否します。壊れたファイルは内容を確かめてから手動で除きます。

## 利用前の検査

- `verify_separation(training_ids, evaluation_ids)`: 学習側が `training`、評価側がそれ以外の用途で、重複がないことを確認します。manifest のない ID（v1 のみ）は確認できないため失敗します。
- `verify_source_quota(ids, quotas)`: 指定した Dataset の対局を内容 hash で重複除去し、出所ごとの上限（千分率）を超えたら失敗します。上限の値は呼び出し側が指定し、Registry は既定値を持ちません。実測による上限の決定は #428 です。
- `verify_shards(id, data_directory)`: 公開後にデータ本体が変わっていないことを確認します。

## 排他と障害復旧

- 書き込み（v1 の `add`、`remove` と v2 の `publish`）は `.registry.lock` の OS file lock（POSIX は `flock`、Windows は `LockFileEx`）で直列にします。process が落ちると OS が lock を解放します。
- 一時ファイルを書き、同期し、rename し、ディレクトリを同期します。Windows は write-through の `MoveFileExW` を使います。
- rename 前に中断した内容は公開されません。残った `*.tmp` は次の書き込みが削除します。rename 後に中断した内容は公開済みです。再実行は `false` を返し、ディレクトリを同期し直します。
- record の末尾に全体の SHA-256 を置き、切断や改変を読み取り時に拒否します。

## v1 からの移行

v1 の record はそのまま読めます。v1 の ID に内容を追加する時は、出自と親が v1 と完全に一致する manifest を同じ ID で公開します。v2 の manifest は v1 の Dataset を親にできます。manifest を持つ、または manifest の親である v1 の record は削除できません。manifest には削除 API がありません。v2 だけで公開した Dataset は、v1 の `get` と `list` には現れません。lock を持たない旧版の実行ファイルと同じディレクトリへ同時に書き込む運用は対象外です。

## 設計判断

| 論点        | 採用                        | 退けた案と理由                                                               |
| --------- | ------------------------- | --------------------------------------------------------------------- |
| 保存形式      | v1 と別の `.manifest` ファイル    | v1 record の拡張は、旧版の読み取りが壊れます。                                          |
| 確定点       | 1 Dataset 1 ファイルの rename  | v1 record と manifest の 2 ファイル公開は、間で中断すると半端になります。                        |
| 排他        | OS file lock              | lock ファイルの有無で判断する方式は、異常終了後に残り、時間切れの推測が必要です。                           |
| 系譜と用途     | 全祖先を子と同じ用途に限る             | 重複がなければ用途をまたげる案は、反転や加工で hash が変わった派生の混入を検出できません。                     |
| 分離の単位     | 4 用途すべてを互いに分離             | 学習と評価だけの分離は、validation での調整が benchmark へ漏れます。                          |
| 漏洩の単位     | 対局、連戦、shard               | 局面単位は、定跡の共通局面で正当な対局まで拒否します。                                           |
| quota の適用 | 利用前の検査                    | Registry 固定の上限は、値が未実測（#428）です。公開単位の検査は、複数 Dataset を混ぜた比率を表せません。      |

## 限界と依存先

- 生成側との接続は未実装です（依存先 #428）。`export_games.py` は `game_id`、`series_id`、内容 hash を出さず、Registry への公開もしません。
- shard の中身と `games` の対応は、生成側の申告です。Registry は shard の形式を解釈しません。対応の検査は、形式を知る取り込み側（#428）で行います。
- 対局の内容 hash は完全一致です。反転などの加工は、系譜の宣言がなければ検出できません。
- shard は読み込み時に全体をメモリへ置き、上限は 1 GiB です。manifest の上限は 64 MiB です。超える内容は Dataset を分けます。
- 公開のたびに全 manifest を読みます。件数が増えた時の索引化は未実装です。
- Windows の実装はこの環境では未ビルドで、CI で確認します。中断の process 試験は POSIX だけで実行します。

## テスト

`dataset_manifest_test` は、同一内容の別 ID、派生と複数親からの評価データ混入、DAG、出所の付け替え、quota、v1 からの移行、同じ ID と用途競合の同時公開、各段階で process を終了させる中断、書きかけと切断の扱いを確認します。OS と電源の停止そのものは再現していません。
