# Model Download v1

- 目的: Model Registry へ登録する外部モデル配布物の取得、SHA-256 照合、再試行、原子的な配置の契約を定めます。
- 状態: 取得の核と、libcurl による HTTPS の取得処理を実装済みです。出典の許可一覧との接続は未接続です。
- 最終確認日: 2026-12-28

> 要約: 配布物の取得は、通信処理を注入する `download_model_artifact` で行います。取得は試行ごとに一時ファイルへ書き、SHA-256 が `expected_sha256` と一致した時だけ同じディレクトリ内の hard link で確定名を作り、一時ファイルを外します。既存の配置先は上書きしません。一時的な失敗と hash 不一致は最大3回まで試行し、永続的な失敗と配置先の衝突は再試行しません。HTTPS の取得は、libcurl がある環境で `make_https_artifact_fetcher` を使います。

関連: [Model Registry v1](MODEL_REGISTRY_V1.md)、[ユーザーモデルの通し検査 v1](USER_MODEL_E2E_V1.md)、Issue #40、Issue #10

## 範囲

| 項目                                                       | 状態                                                      |
| -------------------------------------------------------- | ------------------------------------------------------- |
| 取得の要求・再試行・進捗通知・一時ファイル・SHA-256 照合・原子的配置                   | 実装済み（`kadoka_shogi_model_registry`）                     |
| HTTPS の `ArtifactFetcher`（`make_https_artifact_fetcher`） | 実装済み（libcurl がある時だけ `kadoka_shogi_model_https_fetcher`） |
| 平文の HTTP                                                 | 対象外（拒否します）                                              |
| 出典の許可一覧（どの `source_reference` を取得してよいか）・信頼状態の確認          | 未接続（依存: Model Hub の呼び出し側。Issue #40 の範囲外の接続部分）           |
| 取得後の manifest 登録                                         | 呼び出し側の責務です。`LocalModelRegistry::add` を別途呼びます            |
| セキュリティ sandbox、GUI の進捗表示                                 | 対象外                                                     |

## 取得の流れ

`download_model_artifact(request, fetcher, policy, progress)` は次の順で動きます。

1. 要求と方針を検証します。`source_reference` は空でなく4096 byte 以下、`expected_sha256` は小文字16進64桁、`destination` は確定名を含み、`max_attempts` は1以上10以下、`backoff` は0以上です。違反は `invalid_request` で、取得は始めません。
1. 配置先に既存の項目（リンクを含む）があれば `destination_exists` で拒否します。上書きはしません。
1. 配置先の親ディレクトリを作成します。
1. 試行ごとに `<配置先>.download.part` を空から作り直し、`fetcher` へ断片の書込み関数を渡します。書いた断片ごとに `DownloadProgress{attempt, downloaded_bytes}` を通知します。
1. 取得結果の種類で分岐します。
   - `permanent_failure`: 再試行せず、一時ファイルを消して `permanent_failure` を投げます。
   - `retryable_failure`: 一時ファイルを消し、待ってから次の試行へ進みます。
   - `delivered`: 一時ファイルの SHA-256 を計算します。一致すれば配置へ進みます。不一致なら `hash_mismatch` として一時ファイルを消し、次の試行へ進みます。
1. 配置先の存在を確かめてから、一時ファイルを `std::filesystem::create_hard_link` で確定名に結びつけ、一時ファイルを削除します。hard link は既存の配置先があると失敗するため、確かめと配置の間に他者が同名を作っても上書きされません。既存の配置先による失敗は `destination_exists` で、一時ファイルを外せなかった場合は作った確定名を消して `io_failure` を投げます。
1. 試行回数を使い切っても成功しなければ `retries_exhausted` を投げます。どの場合も、失敗時に確定名のファイルは作られず、一時ファイルも残りません。

`fetcher` 自体が例外を投げた場合は再試行せず、例外をそのまま呼び出し元へ伝えます。一時ファイルは削除されます。

## 値の決定と根拠

| 値                      | 既定値                         | 根拠                                                              |
| ---------------------- | --------------------------- | --------------------------------------------------------------- |
| `max_attempts`         | 3（初回と再試行2回）                 | 通信の一時的な断を吸収しつつ、壊れた配布物や誤った出典で長く待たないための最小限の回数です。上限10は無限の再試行を防ぎます。 |
| `backoff`              | 500ms                       | 瞬断の直後に同じ要求を連続させない最短の間隔です。固定値で、試行記録を見て後から調整できます。                 |
| 断片の読込単位                | 64KiB                       | 大きな配布物を全部メモリへ載せないための上限です。                                       |
| 一時ファイル名                | `<配置先>.download.part`       | 同じディレクトリに置くことで、hard link を同一ファイルシステム内の確定操作にします。                 |
| 確定配置の方式（Issue #40）     | hard link で確定名を作り、一時ファイルを削除 | 既存の配置先を上書きしない（no-clobber）操作です。`rename` は既存ファイルを黙って置換するため使いません。  |
| `source_reference` の上限 | 4096 byte                   | `kadoka.model_manifest.v1` の `source_reference` と同じ上限です。        |

### 確定配置の退けた案（Issue #40）

- `rename`: POSIX では既存の配置先を置換します。存在の確認と rename の間に同名が作られると、検証済みでない内容で既存の配布物を上書きするため退けました。
- 排他的な作成（`O_EXCL`）で配置先を先に作り、そこへ書く方式: 途中の失敗で不完全な配置先が残り、原子的な確定になりません。
- 一時ファイルの内容をコピーする方式: 複製の途中で失敗すると不完全な配置先が残るため退けました。
- 採用の制約: 一時ファイルと配置先が同じファイルシステムにあり、hard link に対応している必要があります。hard link に対応しないファイルシステムでは `io_failure` となり、黙って上書きの窓を作る代替は行いません。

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
- 取得中に他者が配置先を作った場合に、その内容を上書きせず `destination_exists` で失敗し、一時ファイルを残さないこと。

`model_https_fetcher_test`（libcurl がある時だけ）は、手元に一時的な HTTPS server と自己署名証明書を作り、成功、https への転送、http への転送の拒否、状態ごとの分類、本文の途中切断、接続拒否、信頼していない証明書の拒否、sink の例外の伝播を検査します。実行には Python と `openssl` コマンドが必要です。

## HTTPS の取得処理（Issue #40）

`https_fetcher.hpp` の `make_https_artifact_fetcher(options)` が返す処理を、`download_model_artifact` の `fetcher` に渡します。

- 出典は `https://` で始まる URL だけです。転送先も https だけで、追従は既定5回までです。
- サーバー証明書と接続先名を常に検証します。検証を無効にする設定はありません。`ca_bundle_path` で信頼する CA ファイルを指定でき、空なら libcurl の既定の信頼ストアを使います。
- 本文を sink へ渡すのは状態200の応答だけです。
- 接続は30秒、受信の停滞（毎秒1 byte 未満）は60秒で打ち切ります。大きな配布物があるため、全体の時間は制限しません。
- proxy は libcurl の既定どおり、環境変数の設定に従います。
- 失敗の理由には URL を含めません。URL に認証用の値が入る場合があるためです。

| 結果                                       | 分類                  |
| ---------------------------------------- | ------------------- |
| 状態200で全体を受信                              | `delivered`         |
| 状態408、429、5xx、名前解決・接続・受信の失敗、本文の途中切断、時間切れ | `retryable_failure` |
| その他の状態、証明書の検証失敗、https 以外の URL、転送回数の超過    | `permanent_failure` |

### 通信方式の決定と退けた案

- 採用: libcurl（7.85 以上）。TLS の証明書検証が実績のある実装で、protocol の制限と転送の上限を本体の設定で保証できます。
- 依存の扱い: libcurl がある時だけ別の target を作ります。`kadoka_shogi_model_registry` は libcurl に依存せず、無い環境でも build できます。CI（Linux）は `libcurl4-openssl-dev` を入れて build と試験を行います。
- 退けた案: 外部の `curl` コマンドを子プロセスで呼ぶ方式は、検証の設定を実行環境の外部コマンドに委ねるため退けました。
- 退けた案: 自前の HTTP/TLS 実装は、証明書検証を正しく書く負担が大きいため退けました。
- 退けた案: 平文の HTTP は、hash を配る経路が別でも通信内容と出典が観察・改変できるため受け付けません。
- 退けた案: libcurl を必須の依存にすると、取得を使わない利用者の build も止まるため退けました。

## 未接続の部分（Issue #40）

- どの `source_reference` を取得してよいか、および `ModelHubTrustStore` の `content_sha256` と `blocked` の確認は、呼び出し側（Model Hub の install 処理）が行う接続部分です。取得の核は `expected_sha256` を受け取るだけです。
- 取得後の manifest 登録は、呼び出し側が `LocalModelRegistry::add` を呼びます。
- Windows の build は、CMake が libcurl を見つけた場合だけ HTTPS の取得処理を含みます。
