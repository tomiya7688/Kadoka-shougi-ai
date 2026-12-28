# Model Hub Security Profile

- 目的: Model Hub で利用者が選ぶ権限プロファイル（strict / standard / permissive と利用者作成のプロファイル）の内容と、取得・設定・一覧・初期化 API、および JSON 保存形式を定義します。
- 状態: 実装済みの核（状態・直列化・復元・ファイルへの保存と再読込）の仕様です。保存先の場所の決定は呼び出し側が行います。
- 最終確認日: 2026-12-28

## 要約

Security Profile は、AI Package の 6 種の権限（network / filesystem / child_process / native_library / environment / gpu）それぞれに `allow`・`deny`・`ask` のいずれかを割り当てた名前つきの設定です。組み込みの `strict`・`standard`・`permissive` と、利用者が作る任意の名前のプロファイルを持ち、既定のプロファイルを 1 つ選びます。

パッケージごとに既定とは別のプロファイルを割り当てられます（パッケージ上書き）。適用は上書きが既定より優先します。API は `SecurityProfileStore` が担い、指定されたパスへの保存（`save`）と再読込（`load`）を行います。プロファイルごとに資源上限（CPU コア・RAM・VRAM）も設定できます。保存形式は `kadoka.model_hub_security_profile` の version 1 で、直列化した文字列を読み直すと、もう一度直列化した結果がバイト単位で一致します。未知の版・未知の権限種別・不正な値は、構造化された `SecurityProfileError`（問題の種類・場所・理由）で拒否します。

## 対象と参照

- 権限種別は AI Package の `kadoka::shogi::ai_package::PermissionKind` を再利用します（[AIパッケージのmanifest権限](AI_PACKAGE_MANIFEST_PERMISSIONS.md) を参照）。
- 実装は `tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp` と `tools/model_registry/src/model_hub_security_profile.cpp` にあります。
- 検査は `tests/model_hub_security_profile_test.cpp` で行います。

## 判断の意味

| 判断      | 意味               |
| ------- | ---------------- |
| `allow` | 要求を確認なしで許可します。   |
| `deny`  | 要求を確認なしで拒否します。   |
| `ask`   | 要求のたびに利用者へ確認します。 |

## 組み込みプロファイル

工場出荷時の判断は次のとおりです。並びは network・filesystem・child_process・native_library・environment・gpu です。

| プロファイル         | 判断                                   |
| -------------- | ------------------------------------ |
| `strict`       | deny, deny, deny, deny, deny, ask    |
| `standard`（既定） | ask, ask, deny, ask, ask, allow      |
| `permissive`   | allow, allow, ask, ask, allow, allow |

`standard` は既定に選ばれ、子プロセスだけを拒否します。`permissive` は子プロセスとネイティブライブラリを都度確認にします。

## 状態と操作

`SecurityProfileStore` は、名前からプロファイルへの写像と既定の名前を保持します。組み込み 3 種は常に存在します。

| 操作                                         | 内容                                                                   |
| ------------------------------------------ | -------------------------------------------------------------------- |
| `set_profile`                              | プロファイルを検査して追加または置き換えます。上限は組み込みを含めて 64 件です。                           |
| `get_profile`                              | 名前で内容を取得します。未登録なら `unknown_profile` です。                              |
| `list_profiles`                            | 名前順に全件を返します。                                                         |
| `reset_profile`                            | 組み込みは工場出荷時の内容に戻し、利用者作成のものは削除します。削除した名前が既定だった場合は既定を `standard` に戻します。 |
| `reset_all`                                | 組み込み 3 種だけの工場出荷時の状態に戻し、既定を `standard` にします。                          |
| `set_default_profile`                      | 既定を選び直します。未登録なら `unknown_profile` です。                                |
| `default_profile_name` / `default_profile` | 既定の名前と内容を返します。                                                       |

プロファイル名は 1〜64 文字で、先頭は英数字、以降は英数字・`_`・`.`・`-` だけを使えます。6 種の権限は必ず揃っている必要があります。

## 資源上限

`SecurityProfile::limits` は、[Security View](../../tools/model_registry/include/kadoka/model_registry/security_view.hpp) の `ResourceLimits`（`cpu_cores`・`ram_mb`・`vram_mb`）を再利用します。

- 未設定（`std::nullopt`）は「利用者が指定していない」を表します。組み込みの工場出荷時はすべて未設定です。
- 設定する場合は 3 項目すべてが必要で、0 はその資源を許さないことを表します。
- 権限の判断と Security View 用の方針（`UserSecurityProfile`）への変換は、まだ接続していません（[#64](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/64)）。`ask` の解決と対象の一覧が必要なためです。

## 保存と再読込

| 操作   | 内容                                                                                             |
| ------ | ------------------------------------------------------------------------------------------------ |
| `save` | `path.tmp` へ書いてから `path` へ rename します。失敗時は `io_error` で、既存の設定を残します。 |
| `load` | ファイルが無ければ工場出荷時の状態を返します。壊れた内容は拒否し、既定値に置き換えません。       |

- 保存先のパスは呼び出し側が指定します。書き手は 1 つを前提とし、`fsync` はしません。
- 壊れた設定を黙って既定値に戻すと、利用者が `strict` にした方針が緩むおそれがあるため、拒否を選びます。

## パッケージ上書き

`SecurityProfileStore` は、AI Package の識別子ごとに適用するプロファイル名を持ちます。上書きが無いパッケージは既定のプロファイルに従います。

| 操作                          | 内容                                                                 |
| --------------------------- | ------------------------------------------------------------------ |
| `set_package_override`      | パッケージに登録済みのプロファイルを割り当てます。同じパッケージは置き換えます。                       |
| `clear_package_override`    | 上書きを外します。無くても例外を投げません。                                             |
| `package_override`          | 割り当てられたプロファイル名を返します。無ければ `std::nullopt` です。                          |
| `list_package_overrides`    | パッケージ識別子の順に（識別子, プロファイル名）を返します。                                    |
| `effective_profile_name` / `effective_profile` | 適用されるプロファイル名と内容を返します。上書きが既定より優先します。                 |

- パッケージ識別子は、プロファイル名と同じ規則（1〜64 文字、先頭は英数字、以降は英数字・`_`・`.`・`-`）で検査します。
- 上書きの件数は 256 件までです（`kMaxPackageOverrides`）。同じパッケージの置き換えは件数に数えません。
- 上書きに使われている利用者作成のプロファイルは、`reset_profile` で削除できません（`profile_in_use`）。先に上書きを外すか付け替えます。組み込みの `reset_profile` は上書きに影響しません。
- `reset_all` は上書きも消します。

## JSON 形式

```json
{
  "schema": "kadoka.model_hub_security_profile",
  "version": 1,
  "default_profile": "standard",
  "profiles": [
    {
      "name": "permissive",
      "decisions": {
        "network": "allow",
        "filesystem": "allow",
        "child_process": "ask",
        "native_library": "ask",
        "environment": "allow",
        "gpu": "allow"
      }
    }
  ]
}
```

- `serialize` は、プロファイルを名前順に、権限種別を定義順に並べ、2 個の空白で字下げします。
- `deserialize` は次の順に検査します。入力が 128 KiB 以下であること、JSON 構文、重複キーの拒否、`schema`、`version`、未知の項目、既定の存在、件数上限（組み込みを含む総数で 64 件）、各プロファイルの名前・権限種別・判断値・必須項目です。
- 空白の違う入力も受け付けます。保存時は常に上記の固定形式になります。
- `package_overrides`（任意）は、パッケージ識別子から適用するプロファイル名への object です。例: `"package_overrides": { "pkg.a": "permissive" }`。上書きが無い場合は項目ごと省略するため、上書きを使わない保存内容は従来の版と同じバイト列になります。`profiles` の後、閉じ括弧の前に並べ、識別子の順に出力します。
- `resource_limits`（任意）は、プロファイルの `decisions` の後に `{"cpu_cores": 4, "ram_mb": 4096, "vram_mb": 8192}` の形で置きます。未設定なら省略します。
- 版は 1 のままです。`resource_limits` も任意の項目です。`package_overrides` は任意の項目として追加し、旧版の保存内容（項目が無いもの）もそのまま読めます。

## エラー

`SecurityProfileError` は `code()`（問題の種類）と `path()`（問題の場所、例: `$.profiles[0].decisions.clipboard`）を持ちます。主な問題の種類は次のとおりです。

| 問題の種類                                        | 主な原因                             |
| -------------------------------------------- | -------------------------------- |
| `invalid_json`                               | 構文エラー、途中で切れた入力、末尾の余分な文字          |
| `unsupported_schema` / `unsupported_version` | schema 名の違い、version が 1 以外       |
| `unknown_field`                              | 未知のトップレベルまたはプロファイルの項目            |
| `unknown_permission`                         | 6 種にない権限種別                       |
| `invalid_decision`                           | `allow`・`deny`・`ask` 以外の判断値      |
| `invalid_type`                               | 文字列・整数・配列・objectの型違い、真偽値・null・負数 |
| `invalid_value`                              | 名前の文字数・文字種の違反                    |
| `missing_field` / `incomplete_profile`       | 必須項目や権限種別の欠落                     |
| `duplicate_entry`                            | 同じキーやプロファイル名の重複                  |
| `unknown_profile`                            | 未登録の名前、一覧にない既定                   |
| `too_many_profiles` / `too_large`            | 件数上限、入力サイズ上限の超過                  |
| `profile_in_use`                             | 上書きに使われているプロファイルの削除                  |
| `too_many_overrides`                         | パッケージ上書きの件数上限（256件）の超過              |
| `io_error`                                   | 設定ファイルの読み書きの失敗、通常ファイルでないパス  |

## 決定事項

- 組み込み 3 種を含む全体を 1 つの JSON にまとめ、保存先の選択は呼び出し側に任せます。
- 未知の権限種別は、JSON でも型つき API でも拒否します。
- 既定の利用者プロファイルを削除した場合は、既定を `standard` に戻します。黙って別のプロファイルを選ぶことはしません。
- 組み込みの内容を変更できるようにし、`reset_profile` で工場出荷時の内容に戻せるようにします。
- `deserialize` で組み込み名（`strict`・`standard`・`permissive`）のエントリがあれば、その内容で組み込みを置き換えます。上書きされたことを戻り値に残すことはしません。上書き後の判定は、置き換えた内容でそのまま行います。
- パッケージ上書きは、既定より優先します。上書き先を黙って既定へ戻すことはしません。そのため、上書きに使われている利用者プロファイルは削除を拒否します（[#80](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/80)）。

## 未対応

- 既定の保存先の決定（呼び出し側がパスを指定します）。
- Security View・実行時の強制への接続（[#64](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/64)）。
- 版の移行処理。版は 1 だけで移行元の旧版が無いため、未知の版は `unsupported_version` で拒否します。版を上げる変更の時に移行を追加します。任意項目の追加は版を上げません。
