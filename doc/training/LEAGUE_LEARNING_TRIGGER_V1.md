# リーグ学習の契機（League Learning Trigger）v1

- 目的: 対局数の累計から、学習サイクルを「今起動すべきか」を決める判定の仕様を定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-25
- 関連: [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)

## 要約

`tools/league_learning/learning_trigger.py` は、終了した対局の累計と前回の起動時点の累計から、学習サイクルを起動すべきかを判定します。方式は `per_game`（1局ごと）と `every_n`（N局ごと）の2つだけです。判定結果を JSON で出し、起動するなら終了コード 0、起動しないなら 1、入力エラーなら 2 を返します。学習そのものは起動しません。N の既定値はなく、`every_n` では必ず指定します。

## 目的と範囲

- 解決する問題: Issue #428 の完了条件 2 である「終局ごと・N局ごとの契機で学習サイクルが動く」ための、契機の判定部分を作ります。
- 対象: 累計と前回値から起動の要否を決める判定、状態ファイルの読み込み、判定結果の JSON 出力、終了コードの決定。
- 対象外: 学習の起動、学習前後比較（Adoption Gate）への接続、リアルタイムの契機、Dataset Registry への登録。

## 契機の定義

- `per_game`: 終了した対局の累計が、前回起動時の累計より増えていれば起動します。
- `every_n`: 前回起動時からの増分が N 局以上になれば起動します。ちょうど N 局、N 局を超えた場合も起動します。

## 判定式

- `per_game`: `trigger = finished_games_total > last_trigger_total`
- `every_n`: `trigger = (finished_games_total - last_trigger_total) >= N`

## 入力

- 関数 `should_trigger(finished_games_total, last_trigger_total, policy, every_n=None)` の引数です。
- CLI の `--state` には、次の形式の JSON ファイルを指定します。

```json
{ "finished_games_total": 15, "last_trigger_total": 10 }
```

- 両方の値は 0 以上の整数である必要があります。`finished_games_total` が `last_trigger_total` より小さい場合はエラーです。
- `policy` は `per_game` か `every_n` だけです。それ以外の値はエラーです。
- `every_n` の N は 1 以上の整数です。欠落、0 以下、整数でない値（小数や真偽値を含む）はエラーです。

## 既定値を置かないこと

- `policy` の既定値はありません。CLI では `--policy` が必須です。
- N の既定値はありません。`policy` が `every_n` のときは `--every-n` が必須です。`per_game` と一緒に `--every-n` を指定した場合もエラーにします。

## 出力と終了コード

標準出力には、判定結果を次の形式の JSON 1つで出します。

```json
{"trigger": true, "reason": "前回の起動から 5 局たまり、N=5 局に達したため起動します"}
```

| 終了コード | 意味                                         |
| ----- | ------------------------------------------ |
| 0     | 起動する（`trigger` が `true`）                   |
| 1     | 起動しない（`trigger` が `false`）                 |
| 2     | 入力エラー（状態ファイルの読めない・項目の欠落や不正・policy や N の不正） |

入力エラーの理由は、標準エラーに書きます。このとき標準出力には何も出しません。

## CLI（コマンドライン）

```text
python3 tools/league_learning/learning_trigger.py \
  --state <累計を持つ JSON ファイル> --policy <per_game|every_n> [--every-n <1以上の整数>]
```

## 未対応

- 学習の起動: この判定は起動の要否を返すだけで、学習は起動しません。
- 学習前後比較への接続: Adoption Gate との接続は後続の作業です。
- リアルタイムの契機: 対局の終了を待たずに判定する仕組みは後続の作業です。
- Dataset Registry への登録: 学習サイクルの成果物の登録は後続の作業です。
