# Training Preprocessing Pipeline v1

- 目的: 解析済みの ParsedRecord を、学習前の入力へ再現可能に変換する前処理パイプラインの仕様を示す（Issue #41）。
- 状態: 現行（v1）。ソースと試験は実装済み。学習の実行は runner（tools/heavy_job/run_heavy_slot.sh）が main に入るまで行わない。runner 未着。
- 最終確認日: 2026-12-25
- 要約: 除外・手番正規化・左右反転・重複除去の段を順に合成し、段の順序を版付き JSON で保存・復元する。保存先のファイル入出力は呼び出し側が決める。学習ターゲット生成と学習本体は範囲外。

## Purpose

Convert parser `ParsedRecord` values into reproducible training inputs before
dataset splitting or trainer-specific target generation. The pipeline remains a
tooling component and does not add a dependency from Runtime/Core.

## Composition

`PreprocessingPipeline` is a `ParsedRecordSink`, so a parser can write directly
into it. Each configured preprocessor receives a record and can drop it, pass
it through, or emit multiple records. Stages run in the order saved in the
configuration. Parser errors pass through unchanged.

The reference configuration runs these stages:

1. `exclude_invalid` parses the SFEN and drops records whose `side_to_move`
   disagrees with the SFEN. Dropped records increment `invalid_records`.
   It validates the position representation; downstream target generation can
   use each action's `ActionResultStatus` when selecting accepted moves.
2. `normalize_side_to_move` rotates White-to-move positions by 180 degrees,
   swaps piece colors, hands, clocks, actors and terminal winners, and
   transforms recorded moves. The result always has Black to move.
3. `expand_file_mirror` emits the record and its left-right file reflection.
   Piece colors and side to move do not change. Recorded moves are reflected
   along with the board.
4. `deduplicate` removes a repeated normalized SFEN with the same clocks and
   event sequence. Game ID, ply and source provenance do not affect this key,
   so identical examples from separate games collapse while different action
   labels for the same board remain available.

The default stage order is deterministic. Applications may save another order
or omit stages. The order matters; for example, deduplication after expansion
also removes mirrored collisions.

The normalization and expansion stages assume that the SFEN can be parsed. Put
`exclude_invalid` before them. If a malformed SFEN reaches them, they throw
`std::invalid_argument`; the error is not counted as an invalid record.

## Configuration

Configurations use versioned JSON and stable preprocessor IDs:

```json
{
  "schema": "kadoka.training_preprocessing_pipeline",
  "version": 1,
  "steps": [
    "exclude_invalid",
    "normalize_side_to_move",
    "expand_file_mirror",
    "deduplicate"
  ]
}
```

Unknown fields, duplicate fields, invalid JSON, and unsupported versions are
rejected. A registry supplies preprocessor factories; the reference registry
contains the four stages above and permits applications to add their own
stages.

## Summary counters

- `input_records`: records received by the pipeline
- `emitted_records`: records sent to the downstream sink
- `invalid_records`: malformed or side-inconsistent positions dropped
- `duplicate_records`: records dropped by the deduplication stage
- `expanded_records`: reflected records produced by the expansion stage
- `forwarded_errors`: parser errors forwarded to the downstream sink

Call `reset()` before reusing a pipeline for an independent dataset. It clears
the deduplication state and summary counters.

Dataset splitting, training targets, and trainer behavior are outside this
pipeline's scope.

## 既定値と退けた案（Issue #41）

- 段の順序: 既定は exclude_invalid、normalize_side_to_move、expand_file_mirror、deduplicate とした。反転を先に行うと、同一局面の重複が反転の衝突として残るため、重複除去を最後に置く。
- 重複キー: 正規化した SFEN、時計、イベント列（種類・行為者・指し手・結果・終局）から作る。ゲームID・手数・出所は含めない。含めると、別ゲームの同一局面が残り、学習データの重複が増えるため。退けた案は「出所を含めて重複を残す」。
- 設定の形式: 版付きの JSON 文字列とし、未知・重複フィールド、未対応の版、空の段IDを拒否する。退けた案は汎用 JSON ライブラリでの読み込みで、依存を増やすため採らない。
- ファイルへの保存: この層は文字列の往復（serialize と deserialize）のみを持つ。保存先とファイル入出力の方針は呼び出し側（データセット管理）が決める。退けた案は本モジュール内のファイル入出力で、保存先の決定を二重に持つため採らない。
- 不正な SFEN の扱い: 変換段は不正な SFEN を黙って捨てない。exclude_invalid を前段に置く前提とし、違反時は std::invalid_argument を上流へ伝える。退けた案は変換段で静かに除外する方法（不正の見落としにつながる）と、ParseError へ変換する方法（パーサの例外処理と二重になる）である。
- コピーと移動: PreprocessingPipeline は集計先のポインタを持つため、コピーと移動を禁止する。
- 依存: 本モジュールは他 Issue の実装に依存しない。学習ターゲットの生成（ActionResultStatus の利用）は後段の仕事であり、本 Issue の範囲外とする。
