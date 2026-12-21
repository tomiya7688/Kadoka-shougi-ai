# TrainingRecord schema v1

- 目的: 学習・評価用レコードの形式を定める
- 状態: 現行
- 最終確認日: 2026-12-21

## 要約

TrainingRecord は、BoardState JSONL と GameAux JSONL を `game_id` と `ply` で参照する学習・評価用のレコードです。盤面や対局の正本は複製せず、学習固有の情報（参加者、層、observed move と training target の分離、provenance）だけを持ちます。実装は `runtime/include/kadoka/runtime/training_record.hpp` にあり、テストは `tests/training_record_test.cpp` です。

## 位置づけ

- 盤面の正本: BoardState JSONL（`kadoka.board_state`、[対局履歴 Record v1](GAME_HISTORY_RECORD.md)）
- 補助対局情報の正本: GameAux JSONL（`kadoka.game_aux`、同上）
- TrainingRecord: 上記を参照する学習・評価の層。Core の原本 schema は重複定義しません。

## 形式（schema v1）

1行が1レコードの JSON（JSONL）です。

```json
{"schema":"kadoka.training_record","version":1,"game_id":"<ULID>","ply":1,
 "source":{"participant":"...","layer":"self_play"},
 "opponent":{"participant":"...","layer":"league"},
 "observed_action":{"type":"move","move":"7g7f"},
 "training_target":{"action":{"type":"move","move":"2g2f"}},
 "provenance":{"model_id":null,"checkpoint_hash":null,"config_hash":null}}
```

- `source` は必須。`opponent`、`observed_action`、`training_target.action`、`provenance` の各項目は任意で、未設定は `null` として出力します。
- `observed_action`（実際に指された手）と `training_target.action`（学習に使う教師）は別項目です。
- `participant` と `layer` は空文字不可です。
- 未知のキーは無視します（前方互換）。
- `version` が 1 以外、`schema` 名が違う場合は読み込みを拒否します。

## API

- `serialize_training_record` / `deserialize_training_record`: 1行の JSON との相互変換。
- `serialize_training_record_jsonl` / `deserialize_training_record_jsonl`: 1レコード1行の列。空行は読み飛ばします。
- `join_board_state`: `game_id` と `ply` が一致する BoardState を返します（reader hook）。
- `find_game_aux_events`: `game_id` と `ply` が一致する GameAux 事象を全て返します。

## 非対象（v1）

AI評価値、policy、value、Q などの教師値、confidence 計算、relabel、Dataset Pool、Core 履歴の出力は含みません。必要になった時に版を上げて追加します。
