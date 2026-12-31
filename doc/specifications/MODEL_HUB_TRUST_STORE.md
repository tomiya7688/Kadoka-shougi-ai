# Model Hub の AI Package 信頼状態ストア v1

- 目的: AI Package の版ごとの信頼状態（official、verified、unverified、blocked）と、その監査情報を保持し、直列化して往復させる仕組みを定めます。
- 状態: 現行（v1）
- 最終確認日: 2026-12-31

> **この文書は日本語正本（canonical document）です。** 信頼状態ストアの仕様については、この日本語版を正として扱います。

## 要約

信頼状態ストアは、AI Package の「パッケージID」と「版」の組ごとに、信頼状態、配布物の SHA-256、発行元と署名の参照、理由、更新時刻を保持します。状態は set（登録・更新）、get（取得）、list（一覧）、revoke（遮断）で操作します。遮断された版は、同じ版では信頼状態を戻せません。新しい版を登録すると、その版は独立して判断されます。内容は `kadoka.model_hub_trust_store` の version 1 として、決定的な JSON に直列化します。ファイルへは `save_model_hub_trust_store_file` で一時ファイルを経由して置き換えて保存し、`load_model_hub_trust_store_file` で厳格に復元します。読み込み時は、未対応の版と未知の信頼状態を構造化されたエラーで拒否します。ファイルの読み込みに失敗した場合、呼び出し側の状態は変わりません。

## 目的と範囲

この仕組みは、Model Hub が AI Package を利用させてよいかを判断するための「状態の記録」を担います。どの版を信頼するかの審査や、署名そのものの検証は範囲外です。

範囲に含むもの:

- 版ごとの信頼状態、内容の SHA-256、発行元・署名の参照、理由、更新時刻
- メモリ上の登録・取得・一覧・遮断
- JSON への直列化と、JSON からの厳格な復元
- ファイルへの保存（同じ階層の一時ファイル `<path>.tmp` へ書いてから rename で置き換える）と、ファイルからの厳格な復元

範囲に含まないもの:

- 署名・ハッシュの検証（AI Package の整合性検査は [AI Package の整合性検査](AI_PACKAGE_INTEGRITY_CHECKER.md) が担う）
- 現在時刻の取得（更新時刻は呼び出し側が与える）
- 権限・資源の宣言（[AI Package の権限・資源 schema](AI_PACKAGE_MANIFEST_PERMISSIONS.md) が担う）

## 信頼状態

| 値            | 意味                   | 発行元参照 | 署名参照 |
| ------------ | -------------------- | ----- | ---- |
| `official`   | 公式配布元が発行し、署名がある      | 必須    | 必須   |
| `verified`   | 発行元の確認が済んでいる         | 必須    | 任意   |
| `unverified` | 確認が済んでいない            | 任意    | 任意   |
| `blocked`    | 失効または遮断された。同じ版では戻せない | 任意    | 任意   |

JSON の値は小文字の文字列で書きます。それ以外の文字列は `unknown_trust_level` として拒否します。

## 版との束縛

- キーは「パッケージID」と「版」の組です。どちらも英数字で始まり、英数字と `.`、`_`、`-` だけを使い、連続する `..` を含みません。
- 同じ版には、常に同じ `content_sha256` を登録します。内容が変わった場合は、`content_hash_mismatch` で拒否します。内容が変わったら、新しい版を使います。
- `blocked` の版は、`set` で `blocked` 以外へ戻せません。`revoked_locked` で拒否します。遮断の理由だけを `blocked` のまま更新することは許します。その場合は理由と更新時刻（`updated_at`）を新しい登録の値にし、内容のハッシュと参照は遮断時の値のまま残します。
- 新しい版は、同じパッケージIDでも独立した記録です。遮断された版を再信頼するには、新しい版を登録します。

## 操作

| 操作       | 処理                                        | 失敗時                                              |
| -------- | ----------------------------------------- | ------------------------------------------------ |
| `set`    | 1件の信頼状態を検査し、登録または更新する                     | 検査コード、`content_hash_mismatch`、`revoked_locked`   |
| `get`    | 版を探す。無ければ空の値を返す                           | 例外は投げない                                          |
| `list`   | キー順の一覧を返す。信頼状態で絞り込める                      | 例外は投げない                                          |
| `revoke` | 版を `blocked` にし、理由と時刻を上書きする。内容のハッシュと参照は残す | `not_found`、`missing_reason`、`invalid_timestamp` |
| `save_model_hub_trust_store_file` | 直列化した JSON を `<path>.tmp` へ書き、`<path>` を置き換える。ストアは変えない | `file_write_failed`（既存の `<path>` は残る） |
| `load_model_hub_trust_store_file` | `<path>` を上限付きで読み、厳格に復元して新しいストアを返す | `file_read_failed`、`too_large`、JSON の読み込みと同じコード |

### 理由と時刻

- 理由（`reason`）は必須です。空または空白だけの理由は `missing_reason` で拒否します。理由は1行で、制御文字を含めず、512バイト以内にします。双方向制御文字（U+202A〜U+202E、U+2066〜U+2069）とゼロ幅文字・BOM（U+200B、U+200E〜U+200F、U+FEFF）も含めません。ZWNJ（U+200C）と ZWJ（U+200D）は正当な文字の結合に使われるため、許可します。この制限は発行元参照・署名参照にも同じく適用します。
- 更新時刻（`updated_at`）は UTC の `YYYY-MM-DDTHH:MM:SSZ` 形式にします。形式が違う場合、または暦上に存在しない日時（例: `2026-02-31`、平年の `2025-02-29`）の場合は `invalid_timestamp` で拒否します。うるう年は、4で割れて100で割れない年、または400で割れる年です。

## JSON 形式

```json
{
  "schema": "kadoka.model_hub_trust_store",
  "version": 1,
  "records": [
    {
      "package_id": "candidate-a",
      "package_version": "1.0.0",
      "content_sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
      "trust_level": "blocked",
      "publisher_ref": "",
      "signature_ref": "",
      "reason": "脆弱性が見つかったため",
      "updated_at": "2026-12-06T10:00:00Z"
    }
  ]
}
```

- 項目の順序は固定です。`schema`、`version`、`records` の順に書きます。各レコードの項目も上の順に書きます。
- `records` はキー順（パッケージID、次に版）に並びます。挿入の順序は出力に影響しません。
- 出力は改行とインデントを含む固定の形式で、末尾は改行1つです。同じ内容なら、常に同じバイト列になります。

### 読み込みの規則

登録（`set`）と遮断（`revoke`）では、変更後の表を直列化した結果が 64 KiB を超えるなら `too_large` で拒否し、変更前の状態に戻します。このため、直列化した結果は必ず読み込めます（往復の契約）。

1. 入力が 64 KiB（65536 バイト）以下であることを確認します。超えれば `too_large` で拒否します。
2. JSON の構文を厳格に読みます。重複したキーと、末尾の余分な文字は拒否します（`invalid_json` または `duplicate_field`）。整数は `0` 以外で先頭に `0` を付けられません（`01` は `invalid_json`）。
3. 未知の項目は `unknown_field`、必須項目の欠落は `missing_field` で拒否します。
4. `schema` が `kadoka.model_hub_trust_store` でなければ `unsupported_schema` で拒否します。
5. `version` が 1 でなければ `unsupported_version` で拒否します。整数でなければ `invalid_type` です。
6. 各レコードの `trust_level` が4種類以外なら `unknown_trust_level` で拒否します。
7. 各レコードは `set` と同じ規則で検査します。同じ版が2回出てくれば `duplicate_record` で拒否します。

## エラー

失敗は `TrustStoreError` で通知します。例外には次の情報があります。

- `code()`: 安定したコード（例: `missing_reason`、`unsupported_version`）
- `path()`: 問題が起きた場所（例: `$.records[0].reason`）
- `what()`: 人が読むための日本語の説明

ファイルの操作で追加されたコードは `file_read_failed`（通常のファイルでない、開けない、読み取り失敗）と `file_write_failed`（一時ファイルの作成・書き込み・置換の失敗）です。

## 検証

- 単体テストは `tests/model_hub_trust_store_test.cpp` にあります。設定、取得、一覧、遮断、理由の必須化、層ごとの参照の必須化、識別子・ハッシュ・時刻の検査、往復のバイト一致、未対応の版・未知の信頼状態・構造の不備の拒否を確認します。
- ファイルの試験は一時ディレクトリで行います。保存と読み込みの往復、途中で切れたファイル・余分な文字・未知の信頼状態・上限超過の拒否（読み込み先の状態が変わらないこと）、既存ファイルの置換、`<path>.tmp` を作れない時に既存ファイルが残ることを確認します。
- 実装は `tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp` と `tools/model_registry/src/model_hub_trust_store.cpp` にあります。

## 判断記録

- 信頼状態は Issue の用語（official、verified、unverified、blocked）に合わせました。遮断は `blocked` で表し、別の「revoked」状態は作りません。
- 同じ版の内容は、ハッシュで束縛します。版を変えずに内容だけ差し替えることを防ぐためです。
- 時刻と理由は呼び出し側が与えます。ストアは時計とファイルに依存しないため、テストと再現が容易です。

## Issue #78 の完了条件の確認

- Issue #78 は、main に実装が既にある状態で再確認しました（#78）。作業開始時点で、この枝は本文書の差分のみを持っていました（#78）。
- 完了条件「store」: 版ごとの信頼状態、発行元・署名の参照、理由、更新時刻を保持し、`set`・`get`・`list`・`revoke` で登録と検索（lookup）と更新（update）を行います。`tests/model_hub_trust_store_test.cpp` の `test_set_get_list` と `test_audit_and_validation` で確認しました（#78）。
- 完了条件「persistence」: 直列化と厳格な復元を実装し、`test_round_trip`（往復のバイト一致）と `test_strict_deserialize`（未対応の版、未知の信頼状態、重複キー、未知の項目の拒否）で確認しました（#78）。
- 完了条件「blocked handling tests」: `test_revoke_and_relock` で、遮断された版を `blocked` 以外へ戻せないこと、理由だけを更新できることを確認しました（#78）。
- 「persistence」の選択肢の比較（#78）:
  - 案 A: ストア内でファイルを読み書きする。時計と同じくファイルへの依存が増え、テストに一時ファイルが要り、失敗時の後始末も必要になるため退けました。
  - 案 B: 直列化と厳格な復元（JSON 文字列の往復）だけを持ち、保存先は呼び出し側に任せる。ストアを純粋に保ち、往復のバイト一致と厳格な拒否を試験で確認できるため採用しました。
- 範囲の注意（#78）: Issue の persistence の完了条件をファイル保存・読み込みと読み、`save_model_hub_trust_store_file` と `load_model_hub_trust_store_file` を追加しました。保存は `<path>.tmp` へ書いてから rename で置き換え、読み込みは直列化と同じ厳格な復元を通します。失敗時は呼び出し側の状態を変えません。fsync は行わないため、電源断時の耐久性は保証しません（#78）。
- 確認結果（#78）: `taskset -c 0` と `-j1` で `model_hub_trust_store_test` のみをビルドし、`ctest -R model_hub_trust_store_test -j1` が終了コード 0 で成功しました。
