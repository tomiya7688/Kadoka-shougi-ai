# Model Download v1

- 目的: Model Registry へ登録する外部モデル配布物の取得、SHA-256 照合、再試行、原子的な配置の契約を定めます。
- 状態: 取得の核（通信非依存）を実装済みです。通信方式の実装は未実装です（依存: 通信ライブラリの選定と TLS 検証方針）。
- 最終確認日: 2026-12-23

> 要約: 配布物の取得は、通信処理を注入する `download_model_artifact` で行います。取得は試行ごとに一時ファイルへ書き、SHA-256 が `expected_sha256` と一致した時だけ同じディレクトリ内の rename で確定名へ移します。一時的な失敗と hash 不一致は最大3回まで再試行し、永続的な失敗と配置先の衝突は再試行しません。

関連: [Model Registry v1](MODEL_REGISTRY_V1.md)、[ユーザーモデルの通し検査 v1](USER_MODEL_E2E_V1.md)、Issue #40、Issue #10

## 範囲

| 項目 | 状態 |
| --- | --- |
| 取得の要求・再試行・進捗通知・一時ファイル・SHA-256 照合・原子的配置 | 実装済み（`kadoka_shogi_model_registry`） |
| HTTP/HTTPS による `ArtifactFetcher` の実装 | 未実装（依存: 通信ライブラリの選定と TLS 検証方針。リポジトリに HTTP クライアントが無い） |
| 出典の許可一覧（どの `source_reference` を取得してよいか） | 未実装（依存: Model Hub の信頼一覧の設計） |
| 取得後の manifest 登録 | 呼び出し側の責務です。`LocalModelRegistry::add` を別途呼びます |
| セキュリティ sandbox、GUI の進捗表示 | 対象外 |

## 取得の流れ

`download_model_artifact(request, fetcher, policy, progress)` は次の順で動きます。

1. 要求と方針を検証します。`source_reference` は空でなく4096 byte 以下、`expected_sha256` は小文字16進64桁、`destination` は確定名を含み、`max_attempts` は1以上10以下、`backoff` は0以上です。違反は `invalid_request` で、取得は始めません。
2. 配置先に既存の項目（リンクを含む）があれば `destination_exists` で拒否します。上書きはしません。
3. 配置先の親ディレクトリを作成します。
4. 試行ごとに `<配置先>.download.part` を空から作り直し、`fetcher` へ断片の書込み関数を渡します。書いた断片ごとに `DownloadProgress{attempt, downloaded_bytes}` を通知します。
5. 取得結果の種類で分岐します。
   - `permanent_failure`: 再試行せず、一時ファイルを消して `permanent_failure` を投げます。
   - `retryable_failure`: 一時ファイルを消し、待ってから次の試行へ進みます。
   - `delivered`: 一時ファイルの SHA-256 を計算します。一致すれば配置へ進みます。不一致なら `hash_mismatch` として一時ファイルを消し、次の試行へ進みます。
6. 配置の直前に配置先の存在を確かめ、一時ファイルを `rename` で確定名へ移します。
7. 試行回数を使い切っても成功しなければ `retries_exhausted` を投げます。どの場合も、失敗時に確定名のファイルは作られず、一時ファイルも残りません。

`fetcher` 自体が例外を投げた場合は再試行せず、例外をそのまま呼び出し元へ伝えます。一時ファイルは削除されます。

## 値の決定と根拠

| 値 | 既定値 | 根拠 |
| --- | --- | --- |
| `max_attempts` | 3（初回と再試行2回） | 通信の一時的な断を吸収しつつ、壊れた配布物や誤った出典で長く待たないための最小限の回数です。上限10は無限の再試行を防ぎます。 |
| `backoff` | 500ms | 瞬断の直後に同じ要求を連続させない最短の間隔です。固定値で、試行記録を見て後から調整できます。 |
| 断片の読込単位 | 64KiB | 大きな配布物を全部メモリへ載せないための上限です。 |
| 一時ファイル名 | `<配置先>.download.part` | 同じディレクトリに置くことで、`rename` を同一ファイルシステム内の確定操作にします。 |
| `source_reference` の上限 | 4096 byte | `kadoka.model_manifest.v1` の `source_reference` と同じ上限です。 |

再試行の対象は、通信の一時的失敗と、取得完了後の hash 不一致（途中での破損）だけです。永続的な失敗と配置先の衝突は再試行しません。再試行では途中の断片を再利用せず、毎回空から取り直します。途中の断片を混ぜると、一致しない内容が配置される恐れがあるためです。

## 試行の記録

`DownloadResult::history` と `DownloadError::history()` は、試行ごとに `attempt`、`outcome`（`verified`、`retryable_failure`、`permanent_failure`、`hash_mismatch`）、`downloaded_bytes`、`message` を返します。将来 `backoff` や `max_attempts` を実績から調整する時の入力に使えます。現時点では自動調整は行いません。

## 検査

`kadoka_model_registry` の `model_download_test` は次を検査します。

- SHA-256 の既知値（空、短い入力、2ブロックにまたがる入力、150000 byte の断片読込み）。
- 断片で届いた取得の成功、進捗の増加、一時ファイルの消去。
- 途中失敗後の再試行で、部分的な断片が混ざらないこと。
- hash 不一致の再試行、試行回数の使い切り、永続的失敗の1回停止。
- 既存の配置先の保護、不正な要求の取得前拒否、取得処理の例外時の後始末。

## 未実装（依存: 通信方式）

HTTP/HTTPS の取得処理は未実装です（依存: 通信ライブラリの選定と TLS 証明書検証の方針）。取得処理は `ArtifactFetcher` の型で注入するため、通信方式が決まれば本体の変更なしに接続できます。
