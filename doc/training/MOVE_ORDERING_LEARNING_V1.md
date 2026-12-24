# Move Ordering Learning v1

- 目的: 探索の結果から、cutoff を起こしやすい手を先に探すための着手順序の学習器と、その評価の仕様を定義します。
- 状態: 現行（v1、部分実装）
- 最終確認日: 2026-12-23
- 関連: [αβ探索 v1](../ai/tree/ALPHA_BETA_SEARCH_V1.md)、[League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、Issue #254（親: #205、関連: #210）

## 要約

`tools/move_ordering/move_ordering.py` は、探索トレースから次の2つを学びます。1つ目は線形ロジスティック回帰による着手の優先度です。教師は「cutoff を起こした手」か「PV に入った手」です。2つ目は history 表で、cutoff を起こした手に深さの2乗を積み上げる、経験からの調整です。学習後の順序で cutoff が何番目に来るかを、基準の順序と比べて評価します。盤面は知らず、呼び出し側が与えた数値の特徴だけを使うため、ゲームに依存しません。

## 目的と範囲

- 解決する問題: Issue #254 の「探索順序そのものを学習する」ための、学習器と評価の部分を作ります。
- 対象: 探索トレースの読込と検査、cutoff・PV を教師にした学習、history 表、基準と学習後の cutoff 順位の比較、学習結果の JSON 出力。
- 対象外: 探索エンジンへの組込み、ノード数と時間の実測、対局による棋力の比較、Shougi・Chess・Othello 固有の特徴の抽出。

## 探索トレースの形式

1行に1ノードの JSON を書く JSON Lines です。

```json
{"node_id": "n1", "depth": 3, "cutoff_move": "7g7f", "moves": [{"move": "2g2f", "features": {"history": 1.0, "is_capture": 0.0}, "in_pv": true}, {"move": "7g7f", "features": {"history": 4.0, "is_capture": 0.0}, "in_pv": false}]}
```

- `moves` は基準の順序（探索エンジンが今使っている順）で並べ、合法手をすべて入れます。
- `features` は有限な数値だけの辞書です。bool と NaN・無限大は拒否します。特徴名は呼び出し側が決めます。
- `in_pv` は必須です。
- `cutoff_move` は cutoff を起こした手です。cutoff が無かったノードは `null` にします。`moves` の中の手でなければなりません。
- `depth` は 1 以上の整数です。history 表の重みに使います。

## 教師（target）

- `cutoff`: cutoff を起こした手を 1、それ以外の手を 0 とします。cutoff の後の手は、結果が分からないので含めません。cutoff が無いノードは使いません。
- `pv_in`: PV に入った手を 1、それ以外を 0 とします。全合法手を使います。
- 既定の target はありません。CLI では `--target` が必須です。

## 学習器

- 優先度は `score = bias + Σ weight[name] × features[name]` です。特徴が無い手は、その値を 0 として扱います。
- 学習は確率的勾配降下のロジスティック回帰です。例を seed つきの乱数で並べ替え、epochs 回回します。損失の勾配には L2 罰則を加えます。
- 並べ替えは、スコアの大きい順にします。同点は基準の順序のまま残します。結果は決定的です。
- 学習率・L2・epochs・seed は既定値を置かず、CLI で必ず指定します。

## history 表

- cutoff を起こした手に、ノードの深さの2乗を足します。深いノードの cutoff ほど重く数えます。
- 減衰はしません。学習に使うノードの範囲だけで積み上げます。
- history の得点は、呼び出し側が `history` などの特徴として学習器に渡せます。

## 評価

- 評価用のノードで、cutoff を起こした手の順位（1始まり）を、基準の順序と学習後の順序で数えます。
- 報告する値は、ノード数、平均順位、先頭（1番目）に来た割合です。
- 平均順位は、cutoff までに探した手の数の代理指標です。ノード数の実測ではありません。
- 評価用の分け方は決まった規則です。添字を `--test-every` で割った余りが 0 のノードを評価用にし、それ以外を学習用にします。`--test-every` は 2 以上です。

## CLI

```text
python3 tools/move_ordering/move_ordering.py --trace <trace.jsonl> --target cutoff --out <result.json> --epochs <n> --learning-rate <x> --l2 <x> --seed <n> --test-every <n>
```

- 出力の JSON には、学習器（`model`）、history 表、学習用と評価用のノード数、評価結果を入れます。
- 終了コードは、成功が 0、入力の不備が 2 です。

## 試験

- `tests/move_ordering/move_ordering_test.py` を CTest の `move_ordering_learning_test` として登録しています（CMake の `add_test`、`python3 -I` で実行）。

## 未実装（依存）

- 探索エンジンへの組込み: 探索の着手順序に学習器を差し込む処理は、探索側の契約を決めてから行います（依存: ALPHA_BETA_SEARCH_V1 の順序の差し替え口）。
- 探索の値の順位（search value rank）と、ノードの削減への寄与（node reduction contribution）の教師: 探索が値と削減量を記録する形式が必要です（依存: 探索トレースへの値・削減量の記録）。
- 同一 strength での nodes と time の比較、同一 time での strength の比較: 対局と計測の実行が必要です（依存: 探索エンジンへの組込み）。
- Shougi・Chess・Othello の特徴の抽出: ゲームごとの特徴の定義が必要です（依存: 各ゲームの探索トレースの出力）。
