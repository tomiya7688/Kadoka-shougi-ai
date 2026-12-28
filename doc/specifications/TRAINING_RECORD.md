# TrainingRecord schema v1

- 目的: 学習・評価用レコードの形式を定める
- 状態: 現行
- 最終確認日: 2026-12-28

## 要約

TrainingRecord は、BoardState JSONL と GameAux JSONL を `game_id` と `ply` で参照する学習・評価用のレコードです。盤面や対局の正本は複製せず、学習固有の情報（参加者、層、observed move と training target の分離、provenance）だけを持ちます。実装は `runtime/include/kadoka/runtime/training_record.hpp` にあり、テストは `tests/training_record_test.cpp` です。

## 位置づけ

- 盤面の正本: BoardState JSONL（`kadoka.board_state`、[対局履歴 Record v1](GAME_HISTORY_RECORD.md)）
- 補助対局情報の正本: GameAux JSONL（`kadoka.game_aux`、同上）
- TrainingRecord: 上記を参照する学習・評価の層。Core の原本 schema は重複定義しません。

## 形式（schema v1）

1行が1レコードの JSON（JSONL）です。

```json
{"schema":"kadoka.training_record","version":1,"game_id":"<ULID>","ply":0,
 "source":{"participant":"...","layer":"self_play"},
 "opponent":{"participant":"...","layer":"league"},
 "observed_action":{"type":"move","move":"7g7f"},
 "training_target":{"action":{"type":"move","move":"2g2f"}},
 "provenance":{"model_id":null,"checkpoint_hash":null,"config_hash":null}}
```

- `ply` は行動を選ぶ局面の手数です。その `ply` の BoardState が局面で、同じ `ply` の GameAux の行動事象がその局面で指された手です（指した後の局面は `ply + 1`）。
- `source` は必須。`opponent`、`observed_action`、`training_target.action`、`provenance` の各項目は任意で、未設定は `null` として出力します。
- `observed_action`（実際に指された手）と `training_target.action`（学習に使う教師）は別項目です。
- `participant` と `layer` は空文字不可です。
- 未知のキーは無視します（前方互換）。
- `version` が 1 以外、`schema` 名が違う場合は読み込みを拒否します。
- `ply` と `version` は 64 ビット符号なし整数の範囲だけを受け付けます。範囲超過は丸めずに拒否します。

## API

- `serialize_training_record` / `deserialize_training_record`: 1行の JSON との相互変換。
- `serialize_training_record_jsonl` / `deserialize_training_record_jsonl`: 1レコード1行の列。空行は読み飛ばします。
- `join_board_state`: `game_id` と `ply` が一致する BoardState を返します（reader hook）。
- `find_game_aux_events`: `game_id` と `ply` が一致する GameAux 事象を全て返します。

## 設計判断

| 論点 | 採用 | 退けた案と理由 |
| --- | --- | --- |
| 大きな JSONL の読み込み | 呼び出し側が1行ずつ読み、空行を除いて `deserialize_training_record` へ渡します。 | 専用の stream reader の追加。1行が1レコードで完結するため、利用者がいない現時点では API が増えるだけです。 |
| join の入力 | 読み込み済みの列を `std::span` で受けます。 | ファイルや索引を持つ reader の追加。必要な索引の形は利用側の読み方で変わります。 |
| 同じ `game_id` と `ply` の BoardState が複数ある場合 | 最初の一致を返します。 | エラーにする案。原本の重複検査は reader hook の責務ではありません。 |
| 範囲外の整数 | 拒否します。 | 丸める案。別の手数の盤面を join する恐れがあります。 |

## 未接続の利用側

次の機能は TrainingRecord を読み書きする側であり、この形式からはまだ接続していません。

- 中間 Record を扱う Parser 共通 I/F（Issue #11）
- 複数 AI による再評価と追記（Issue #8、#38）
- 派生 Dataset を作る Transformer（Issue #49）

## 非対象（v1）

AI評価値、policy、value、Q などの教師値、confidence 計算、relabel、Dataset Pool、Core 履歴の出力は含みません。必要になった時に版を上げて追加します。
