# TrainingRecord v1

- 目的: Game Core の BoardState / GameAux を参照し、学習・評価固有の情報を1局面ずつ JSON Lines で表す共通 schema を定める。
- 状態: 現行仕様（TrainingRecord schema v1）です。
- 最終確認日: 2026-12-20
- 関連: [対局履歴 Record v1](GAME_HISTORY_RECORD.md)、[Training Sample v1](../training/TRAINING_SAMPLE_V1.md)
- Issue: #6（BoardState/GameAux 参照型 TrainingRecord）、基になる対局原本は #85

## 要約

TrainingRecord v1 は、Game Core が出力する BoardState JSONL と GameAux JSONL を原本として、self-play・league・external game の1局面を学習・評価へ接続する共通の record です。

- 盤面と対局イベントは複製しません。`game_id + ply` で BoardState と GameAux を参照します。
- 観測された着手（`observed_move_usi`）と学習の目標（`training_target`）を別の項目にします。
- 参加者・モデル・チェックポイント・設定のハッシュを持ちます。
- 1 record は JSON Lines の1行です。行単位で読めるため、全体を一度に保持しなくてもよいです。

## 層の位置

```text
GameHistoryRecorder (#85)
        ├─ BoardState JSONL（盤面の正本）
        └─ GameAux JSONL（操作・拒否・終局の正本）
              ↓ game_id + ply で参照
TrainingRecord v1（学習・評価固有情報だけを追加する層）
              ↓
League / Dataset / Analyzer（後続。本仕様の非対象）
```

Core の対局原本 schema（BoardStateRecord・GameAuxRecord）は再定義しません。TrainingRecord は runtime の型を読むだけです。

## wire schema

```json
{
  "schema": "kadoka.training_record",
  "version": 1,
  "game_id": "01ARZ3NDEKTSV4RRFFQ69G5FAV",
  "ply": 1,
  "source": { "participant_id": "agent-a", "layer": "self_play" },
  "opponent": { "participant_id": "agent-b", "layer": "league" },
  "observed_move_usi": "3c3d",
  "training_target": { "move_usi": "2b2a", "value": 0.25 },
  "model": {
    "model_hash": "sha256-model",
    "checkpoint_hash": "sha256-checkpoint",
    "config_hash": "sha256-config"
  }
}
```

| 項目 | 型 | 内容 |
|---|---|---|
| `schema` | 文字列 | 必ず `kadoka.training_record` |
| `version` | 整数 | 必ず `1` |
| `game_id` | 文字列 | 正規の ULID。BoardState/GameAux の `game_id` と一致させる |
| `ply` | 非負整数 | 参照する局面の ply（合法着手数）。BoardState/GameAux と join する |
| `source` / `opponent` | オブジェクト | `participant_id`（空不可・制御文字不可）と `layer` |
| `layer` | 文字列 | `self_play`・`league`・`external_game` のいずれか |
| `observed_move_usi` | 文字列 | その局面で実際に指された着手（正規の USI） |
| `training_target.move_usi` | 文字列または null | 学習が目標とする着手（正規の USI） |
| `training_target.value` | 数値または null | 学習が目標とする値（有限な数値） |
| `model.*_hash` | 文字列 | モデル・チェックポイント・設定のハッシュ（空不可） |

## observed move と training target の分離

- `observed_move_usi` は対局で実際に指された手です。GameAux の accepted な action と照合します。
- `training_target` は学習が使う目標です。再ラベル等で observed move と異なる値を入れてもよいです。
- 目標が無い場合は `move_usi` と `value` を null にします。observed move は必ず残ります。

## join（reader hook）

`join_training_record(record, resolve_board, game_aux)` は次の順に確認します。

1. record を検証します。
2. `resolve_board(game_id, ply)` で BoardState を取り出します。無ければ拒否します。
3. BoardState の `game_id` と `ply` が record と一致するか確認します。
4. GameAux から、同じ `game_id` と `ply` の accepted な move を探し、`observed_move_usi` と一致する事象を `matched_event` とします。一致が無ければ拒否します。

違法手は GameAux に `illegal` として残り、ply も変わりません。そのため違法手は observed move として採用できません。

`make_span_board_resolver(boards)` は BoardState の列を検索する標準の hook を返します。呼び出し側は、検索対象の列をリゾルバより長く保持する必要があります。

## 読込・書込

| 関数 | 内容 |
|---|---|
| `serialize_training_record` / `deserialize_training_record` | 1 record と JSON 1行の相互変換 |
| `serialize_training_jsonl` / `deserialize_training_jsonl` | JSON Lines 文字列との相互変換 |
| `write_training_jsonl` / `read_training_jsonl` | ストリームへ1件ずつ書く・読む（streaming 向け） |
| `validate_training_record` | 必須項目と値の形式を検査する |

## 互換性

v1 の reader は次を守ります。

- `schema` を厳密に確認します。
- `version == 1` を厳密に確認します。版が違えば拒否します。
- 必須項目の欠落・型不一致・未知の `layer` を拒否します。
- 数値は有限な値だけを受け付けます。
- 未知の項目は無視します。
- 1行の上限は `kMaxTrainingRecordLineBytes`（1 MiB）です。空行は拒否します。

破壊的な変更がある場合だけ `version` を上げます。

## 非対象

- confidence の計算
- relabel 処理（目標の決定は呼び出し側）
- Dataset Pool
- Core 履歴の出力（#85 の範囲）
- AI 評価値・policy・value・Q の項目（v1 には入れない。追加する場合は版を上げる）

## 実装場所

- 型・API: `tools/training_record/include/kadoka/training_record/training_record.hpp`
- 実装: `tools/training_record/src/training_record.cpp`
- テスト: `tests/training_record_test.cpp`（CTest 名 `training_record_test`）
- CMake: `kadoka_shogi_training_record`（依存は `kadoka_shogi_runtime` と `kadoka_shogi_json`）

## テスト観点

- round-trip（1 record・JSON Lines・stream）
- game_id + ply による BoardState と GameAux の join
- observed move と training target の分離
- 違法手は observed move として join できないこと
- 未知の optional 項目を無視すること
- schema・version の不一致を拒否すること
- 不正な ULID・USI・非有限数・空の参加者・行の上限超過の拒否
