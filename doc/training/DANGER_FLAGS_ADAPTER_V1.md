# 危険フラグアダプタ（Danger Flags Adapter）v1

- 目的: 局ごとの解析記録から危険手の判定ファイルを作るアダプタの仕様を定めます。
- 状態: 現行（v1）
- 最終確認日: 2026-12-28
- 関連: [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)

## 要約

`tools/league_learning/danger_flags.py` は、局面ごとの解析記録（JSON Lines）と `games.jsonl` を照合し、危険手の判定ファイルを作ります。出力は採用判定の `dangerous_move_rate` が読む形式で、`adoption_gate.py` の `--danger-flags-before` と `--danger-flags-after` にそのまま渡せます。危険の判定は、悪手ラベル生成器と同じ3条件（評価の急落・駒損・玉の安全度の低下）で行います。閾値は必ず指定し、既定値は持ちません。

## 目的と範囲

- 解決する問題: 採用判定の危険手率に必要な判定ファイルを、人手で作らずに機械的に作ります。
- 対象: 解析記録と `games.jsonl` の読み込み、局・手数の照合、3条件による判定、判定ファイルの新規書き出し。
- 対象外: 解析記録を作る処理（エンジンで各局面を評価すること）、閾値の実測、悪手ラベル生成器の C++ との自動照合。

## 入力

- `--analysis`（必須）: 1行が1局面の解析記録の JSON Lines です。

```json
{"game": 0, "ply": 1, "eval_before_cp": 120, "eval_after_cp": -40, "material_loss": 0, "king_safety_drop_cp": 0}
```

- `game` は整数、`ply` は 1 以上の整数（手の順、1 始まり）です。GameHistory の `ply` との対応は [解析記録](ANALYSIS_RECORD_V1.md) を参照してください。
- `eval_before_cp`・`eval_after_cp`・`material_loss`・`king_safety_drop_cp` は有限な数です。nan・inf はエラーです。
- 同じ局の `ply` は 1 から欠けなく連番である必要があります。欠けや重複はエラーです。
- `--games-file`（必須）: 対応する `games.jsonl` です。`game` と `plies` を読みます。
  - 解析記録の局の集合と `games.jsonl` の局の集合が一致しない場合はエラーです。
  - 各局の解析記録の手数（`ply` の最大値、連番の個数）が `plies` と一致しない場合はエラーです。

## 出力

- `--out`（必須）: 判定ファイルの JSON です。既存のファイルがある場合は上書きせず、エラーにします。

```json
{"games": [{"game": 0, "flags": [false, true, false]}]}
```

- `games` は局番号の昇順です。各局の `flags` は手の順（`ply` の順）に並びます。
- 出力は `adoption_gate.py` の `load_danger_stats` が読む形式と同じです。

## 判定の3条件

悪手ラベル生成器（[悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)）と同じ条件で、次のどれか1つでも満たせば危険手（`flag` が `true`）とします。

| 条件       | 式                                      | 閾値（CLI）                           |
| -------- | -------------------------------------- | --------------------------------- |
| 評価の急落    | `eval_before_cp - eval_after_cp >= 閾値` | `--eval-drop-threshold-cp`        |
| 駒損       | `material_loss >= 閾値`                  | `--material-loss-threshold`       |
| 玉の安全度の低下 | `king_safety_drop_cp >= 閾値`            | `--king-safety-drop-threshold-cp` |

- 閾値ちょうどは危険、閾値未満は非危険です。
- 判定の式は `is_dangerous` の1関数にまとめています。
- 数は10進数として扱います（JSON の 0.3 は 3/10 とみなし、閾値 0.3 と誤差なく比べます）。

## 閾値

- 3つの閾値はすべて必須です。省略、負の値、nan・inf はエラー（終了コード 2）になります。
- 閾値の既定値は設けません。既定値は実測後に決めます。仮の値の扱いは Issue #52 に紐づけます。

## 終了コード

| 終了コード | 意味                                                             |
| ----- | -------------------------------------------------------------- |
| 0     | 判定ファイルを書き出した                                                   |
| 2     | 入力の不備（閾値の欠落・不正、解析記録の欠けや重複、局・手数の不一致、既存の出力先）。理由は標準エラーへ出し、出力は作らない |

## テスト観点

- 3条件それぞれの危険判定と、閾値ちょうど（危険）・閾値未満（非危険）の境界。
- 閾値の欠落・負・nan でエラーになること。
- 解析記録の ply の欠け・重複でエラーになること。
- 局の集合・手数が `games.jsonl` と一致しない場合にエラーになり、出力を作らないこと。
- 既存の `--out` を上書きしないこと。
- 出力が `adoption_gate.load_danger_stats` で読めること。

テストは `tests/league_learning/danger_flags_test.py` にあります。

## 未対応

- 解析記録を作る処理（エンジンで各局面を評価し、評価の前後・駒損・玉の安全度低下を求めること）は、このアダプタの範囲外です。
- 閾値の実測と既定値の決定は未対応です（Issue #52）。
- 悪手ラベル生成器の C++ との判定結果の自動照合は未対応です。
