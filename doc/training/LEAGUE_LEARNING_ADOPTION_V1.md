# League Learning Adoption Gate v1

- 目的: 学習前後の AI を同じ条件で対局させた結果から、更新を「採用」か「戻す」かを判定する CLI の仕様を定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-17
- 関連: [League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)

## 要約

`tools/league_learning/adoption_gate.py` は、学習前と学習後の usi_match の `summary.json` を比べ、指定した1つの指標が十分に改善していれば `adopt`、そうでなければ `reject` を出力します。判定はツールが行い、人が決めません。対局数が足りない場合は判定せず、`undetermined` を出します。学習の起動、複数指標の総合判定、リアルタイムの判定は含みません。

## 目的と範囲

- 解決する問題: Issue #428 の「学習前後を同じ条件で比べ、指標が改善した更新だけを採用し、下がったら戻す」を、人の判断に頼らず機械的に行います。
- 対象: 2つの `summary.json` と、その同じフォルダの `games.jsonl` の読み込み、指標の計算、判定、JSON の出力、終了コードの決定。
- 対象外: 学習の起動、複数指標を組み合わせた総合判定、対局の実行、リアルタイムの判定、採用・巻き戻しの実行（Checkpoint Manager の呼び出し）。

## 入力

- `--before` と `--after` に、usi_match が出した `summary.json` を指定します。
- 各 `summary.json` と同じフォルダにある `games.jsonl` を読みます。局数と勝ち数は `games.jsonl` から数えます。
- `summary.json` の `games` と `a_win` が `games.jsonl` の集計と一致しない場合は、判定せず終了コード 2 で終わります。
- `dangerous_move_rate` を使うときだけ、学習前後それぞれの危険判定ファイルを `--danger-flags-before` と `--danger-flags-after` で渡します。危険判定ファイルの形式は次のとおりです。

```json
{"games": [{"game": 0, "flags": [false, true, false, false]}]}
```

- `games` は局の配列です。各局の `game` は整数で、同じファイル内で重複できません。
- `flags` は真偽値の配列で、その局の各手（ply の順）が危険と判定されたかを表します。`flags` の長さは、同じ局の `games.jsonl` の `plies` と一致する必要があります。
- 判定ファイルの局の集合は、対応する `games.jsonl` の局の集合と一致する必要があります。before は before 側の `games.jsonl`、after は after 側の `games.jsonl` と照合します。
- 危険判定は、このツールでは行いません。悪手ラベル生成器などの外部が作った判定ファイルを読んで集計するだけです。

## 指標の定義

| 指標                    | 定義                                                             | 向き     |
| --------------------- | -------------------------------------------------------------- | ------ |
| `win_rate`            | `a_win` の局数 ÷ 局数                                               | 高いほど良い |
| `time_forfeit_rate`   | `result` が `b_win` かつ `reason` が `time_forfeit` の局数 ÷ 局数       | 低いほど良い |
| `dangerous_move_rate` | 危険と判定された手の総数 ÷ 手の総数（判定ファイルの `flags` の総数）。値は分数（Fraction）で比較します。 | 低いほど良い |

使える指標は上の3つだけです。`--metric` は必須で、既定値はありません。`dangerous_move_rate` の分母が 0 の場合は判定せず、`undetermined` にします。

## 判定式

改善量 `gain` を、指標の向きに合わせて次のように求めます。正なら改善、負なら悪化です。

- 高いほど良い指標: `gain = after - before`
- 低いほど良い指標: `gain = before - after`

次の条件をすべて満たすとき `adopt` にします。それ以外は `reject` です。

1. `gain > 0`（改善していること）
2. `gain >= --min-gain`

`--metric` で選んだ指標だけを判定に使います。別の指標が悪化していても判定は変わりません。その場合は `reason` にその指標の変化を書きます。

## 判定不能

次のどちらかの場合は判定せず、`decision` を `undetermined` にします。

- before と after のどちらかの局数が `--min-games` 未満。
- `summary.json` と `games.jsonl` が一致しない、または読めない。
- `dangerous_move_rate` で、before または after の手の総数（分母）が 0。

## CLI

```text
python3 tools/league_learning/adoption_gate.py \
  --before <学習前の summary.json> --after <学習後の summary.json> \
  --metric <win_rate|time_forfeit_rate|dangerous_move_rate> --min-gain <0以上の数> --min-games <1以上の整数>
  [--guard <指標=許容量> ...] [--danger-flags-before <JSON> --danger-flags-after <JSON>]
```

| 引数                      | 必須   | 内容                                                                   |
| ----------------------- | ---- | -------------------------------------------------------------------- |
| `--before`              | 必須   | 学習前の `summary.json`                                                  |
| `--after`               | 必須   | 学習後の `summary.json`                                                  |
| `--metric`              | 必須   | `win_rate`、`time_forfeit_rate`、または `dangerous_move_rate`。それ以外はエラーです。 |
| `--min-gain`            | 必須   | 採用に必要な改善量の下限。0 以上の数です。有理数として比較します。                                   |
| `--min-games`           | 必須   | before と after の両方に必要な最少局数。1 以上の整数です。                                |
| `--guard`               | 任意   | 安全指標と許容量（`指標=許容量`、許容量は 0 以上の数）。複数回指定できます。目的指標が採用でも、安全指標が許容量を超えて悪化すると `reject` にします。指定がなければ安全指標は見ません。同じ指標の重複、目的指標との同一指定はエラーです。 |
| `--danger-flags-before` | 条件付き | 学習前の危険判定ファイル。目的指標か `--guard` で `dangerous_move_rate` を使うときだけ必須で、それ以外では指定するとエラーです。 |
| `--danger-flags-after`  | 条件付き | 学習後の危険判定ファイル。目的指標か `--guard` で `dangerous_move_rate` を使うときだけ必須で、それ以外では指定するとエラーです。 |

## 出力

標準出力に、次のキーを持つ JSON を1つ出します。

| キー             | 内容                                    |
| -------------- | ------------------------------------- |
| `decision`     | `adopt`、`reject`、`undetermined` のいずれか |
| `metric`       | 判定に使った指標名                             |
| `before_value` | 学習前の指標の値（判定不能のときは `null`）             |
| `after_value`  | 学習後の指標の値（判定不能のときは `null`）             |
| `gain`         | 改善量（正なら改善。判定不能のときは `null`）            |
| `games_before` | 学習前の局数                                |
| `games_after`  | 学習後の局数                                |
| `reason`       | 判定の理由。別の指標が悪化した場合はその内容も書きます。          |

## 終了コード

| コード | 意味                                                  |
| --- | --------------------------------------------------- |
| 0   | `adopt`（採用）                                         |
| 1   | `reject`（戻す）                                        |
| 2   | 判定不能、入力の不備、または引数の誤り（`undetermined` のときは JSON も出します） |

## 未対応

- 学習の起動: 学習は行いません。判定結果を見て、呼び出し側が採用または巻き戻しを行います。
- 複数指標の総合判定: 採用の判定に使う目的指標は1つだけです。安全指標は `--guard` で悪化の上限を付けられますが、AI ごとの安全指標と許容量の決め方は学習プロファイル（LEARNING_PROFILE_V1）に従い、後続の作業で扱います。
- リアルタイムの判定: 対局が終わった `summary.json` を読む、バッチの判定だけを扱います。
- 危険判定の生成（悪手ラベル生成器との接続）: 危険手の判定は、このツールでは行いません。`dangerous_move_rate` は、外部が作った判定ファイルを読んで集計するだけです。判定ファイルを作る処理は、後続の作業で悪手ラベル生成器と接続して扱います。
