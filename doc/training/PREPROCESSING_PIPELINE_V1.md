# 学習用前処理 Pipeline v1

- 目的: `ParsedRecord` を再現可能な手順で学習向けに整える仕組みを示します。
- 状態: 現行
- 最終確認日: 2026-12-28

## 要約

parser が出力する `ParsedRecord` に、不正な局面の除外、手番の正規化、局面の展開、重複除去を順に適用します。
段は差し替えと並べ替えができ、構成は版付きJSONとして保存して読み戻せます。
対象は Issue #41 です。Runtime/Core からこのツールへの依存は追加しません。

## 合成

`PreprocessingPipeline` は `ParsedRecordSink` なので、parser が直接書き込めます。
各段は1件を受け取り、除外、素通し、複数件の出力のいずれかを行います。
段は設定に書いた順に実行します。解析エラーは変更せず下流へ渡します。

標準の構成は次の4段です。

1. `exclude_invalid`: SFEN を読めない記録と、`side_to_move` が SFEN と一致しない記録を除外します。指し手の合法性は検査せず、後段が `ActionResultStatus` で判断します。
2. `normalize_side_to_move`: 後手番の局面を180度回転し、駒の先後、持ち駒、持ち時間、指した側、勝者、指し手を入れ替えます。出力は常に先手番です。
3. `expand_file_mirror`: 元の記録と、左右反転した記録を出力します。指し手も反転します。
4. `deduplicate`: 同じ SFEN、持ち時間、出来事の列を持つ2件目以降を捨てます。対局ID、手数番号、出所は比較しません。

`exclude_invalid` を省く場合、変換する段が不正な SFEN を受けると `std::invalid_argument` を送出します。

## 利用側の段の追加

`PreprocessorRegistry` に安定したIDと生成関数を登録します。
段は `apply` の `PreprocessorContext` に状態を置きます。

## 設定

```json
{
  "schema": "kadoka.training_preprocessing_pipeline",
  "version": 1,
  "steps": ["exclude_invalid", "normalize_side_to_move", "expand_file_mirror", "deduplicate"]
}
```

未知の項目、重複した項目、不正な JSON、未対応の版、空のIDは拒否します。
文字列との変換は `serialize_...` と `deserialize_...`、ファイルは `save_...` と `load_...` を使います。
保存は `<保存先>.tmp` に書いてから置き換えるため、書込みに失敗しても以前の設定は残ります。
未登録のIDは、読込み時ではなく Pipeline の構築時に拒否します。

## 件数

| 項目                  | 意味        |
| ------------------- | --------- |
| `input_records`     | 受け取った記録   |
| `emitted_records`   | 下流へ渡した記録  |
| `invalid_records`   | 除外した不正な記録 |
| `duplicate_records` | 除去した重複    |
| `expanded_records`  | 反転で追加した記録 |
| `forwarded_errors`  | 転送した解析エラー |

独立したデータセットに再利用する前に `reset()` を呼びます。

## 採用した仕様と理由

| 論点      | 採用               | 退けた案と理由                                                            |
| ------- | ---------------- | ------------------------------------------------------------------ |
| 重複判定の状態 | 段ごとに持つ           | 全段で共有する案は、`deduplicate`、展開、`deduplicate` の順で2回目が元の記録を全て捨てるため退けました。 |
| 重複判定のキー | 局面、持ち時間、出来事の列    | 局面だけの案は、同じ局面で異なる指し手の教師例を失うため退けました。                                 |
| 手番の判定   | 正規化は SFEN の手番を使う | `side_to_move` を使う案は、不一致の記録を誤って回転するため退けました。                        |
| 設定の保存   | 版付きJSONの文字列とファイル | 文字列だけの案は、利用側ごとに保存処理が重複するため退けました。                                   |
| 段の順序    | 正規化、展開、重複除去の順を標準 | 展開前に重複を除く案は、反転で生じる衝突が残るため退けました。                                    |

## 対象外と未接続

出力は `ParsedRecordSink` までです。次の接続は各 Issue の範囲です。

- データセット分割への受け渡し（#42）。
- `TrainingRecord` への変換（#6）。
- trainer と GUI。
