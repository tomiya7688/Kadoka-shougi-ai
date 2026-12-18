# 経路つき候補評価 v1

- 目的: 湯のみコウモリ（Issue #57）の最小評価器について、入力・情報源の順・空モデルの退避・評価値・検証規則を定めます。
- 状態: v1 実装（最小モデル境界）
- 最終確認日: 2026-12-18
- 関連: [経路履歴 v1](PATH_HISTORY_V1.md)、[Training Sample v1](../../training/TRAINING_SAMPLE_V1.md)、[TrainerV1](../../training/TRAINER_V1.md)、[湯のみコウモリ v1](YUNOMI_KOBATO_V1.md)

## 要約

現在局面と経路履歴（PathHistory）を入力に、合法な候補手を評価値の降順に並べます。評価値は、学習器（TrainerV1）の統計から求めた平滑化した選択頻度です。経路つきの統計があればそれを使い、無ければ局面のみの統計、どちらも無ければ空モデルとして入力順のまま返します。学習器を持たない空の評価器でも動きます。

## 入力

- 現在局面と経路: `kadoka::shogi::ai_package::PathHistory`。現在局面は `current_position_sfen()`、保持着手列は `moves_usi()` を使います。同じ局面でも経路が違えば、経路つきの統計は別のものになります。
- 候補手: USI 表記の列。現在局面で合法な手だけを受け付けます。

## 情報源と退避の順

評価器は `PathFeatureSource` の列を先頭から順に引きます。これが履歴特徴の差し込み口です。最初に記録が見つかった情報源で評価し、その名前を結果の `source` に書きます。

| 順 | 情報源の名前 | 記録の作り方 | 使う条件 |
| - | --- | --- | --- |
| 1 | `trainer_history` | 経路つき（position_sfen と moves_usi）の TrainerV1 | 現在局面と保持着手列の統計が件数1以上あるとき |
| 2 | `trainer_position` | 局面のみの TrainerV1 | 1 が無く、現在局面の統計が件数1以上あるとき |
| - | `empty` | なし | どちらも無いとき。全候補の評価値は 0 |

`TrainerModelSource` は TrainerV1 の `make_key` で学習時と同じ keyを作ってから統計を引きます。

## 評価値

記録が見つかったとき、候補 m の評価値は次の式です。

```text
score(m) = (c(m) + s) / (n + s * k)
```

- `n`: その局面の取り込み件数。
- `c(m)`: 候補 m が選ばれた件数。
- `k`: 候補数。
- `s`: 平滑化の係数。既定値は 1.0 です。これは仮の値で、実測後に定義します（[#57](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/57)）。

評価値は降順に並べます。同点は入力の並び順を保ちます（安定ソート）。空モデルでは全候補が 0 になり、入力順のまま残ります。

## 検証規則

`evaluate` は次を検査し、違反したら `std::invalid_argument` を送出します。

1. 候補手が空文字でないこと。
2. 候補手に重複が無いこと。
3. 候補手が現在局面で合法であること（`move_from_usi` で解決できること）。
4. 評価器の平滑化の係数が有限かつ正であること。
5. 情報源に空の要素（null）が無いこと。

候補が空のときは、順位が空で `source` が `empty` の結果を返します（例外にしません）。

## 実装の場所

| 部品 | 場所 |
| --- | --- |
| 評価器・情報源・結果の型 | `tools/path_evaluator/include/kadoka/path_evaluator/path_evaluator.hpp`（`PathAwareEvaluator`、`PathFeatureSource`、`TrainerModelSource`） |
| 実装 | `tools/path_evaluator/src/path_evaluator.cpp` |
| 実行口（CLI） | `tools/path_evaluator/main.cpp`（ターゲット `kadoka_path_evaluator`） |
| CMake | `kadoka_shogi_path_evaluator`（依存: `kadoka_shogi_ai_package`、`kadoka_shogi_trainer_v1`） |
| テスト | `tests/path_evaluator_test.cpp`（ctest 名 `path_evaluator_test`） |

CLI の使い方は次のとおりです。学習sample（JSON Lines）を省くと空モデルになります。

```text
kadoka_path_evaluator --samples <file.jsonl> [--initial <sfen|startpos>] [--moves "<usi ...>"] --candidates "<usi ...>"
```

出力は `source: <名前>` の行、その後に `rank`・`move`・`score` の表（タブ区切り）です。着手は CLI で合法性を確かめてから履歴に記録します。

## テスト観点

`tests/path_evaluator_test.cpp` は次を確認します。

- 空モデルでは情報源が `empty`、評価値が全て 0、順が入力順であること。
- 経路つきで学習した手が、同じ経路の評価で先頭になり、評価値が式どおり（件数1・候補2・係数1 のとき 2/3 と 1/3）であること。
- 同じ局面でも経路が違えば経路つきの統計は使われず、局面のみの統計へ退くこと（`trainer_position`）。
- 学習していない局面では `empty` になること。
- 空文字・重複・非合法な候補、0・負・NaN の係数を拒否すること。
- 候補が空のとき、空の順位と `empty` を返すこと。
- 同点の候補が入力順を保つこと。

## 未了と残件

- 採用条件（[#57](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/57)）: 「同一条件の未学習評価で固有目的が改善」の比較は、まだ実施していません。閾値は実測後に定義します（#57）。経路寄与・棋力の測定は次の作業です（#57）。
- 平滑化の係数 1.0 は仮の値です（#57）。
- 評価器は USI のエンジンへ接続していません。今回は局面と経路から候補を順位づける最小の境界だけです（#57）。実際の指し手選択への組み込みは次の作業です（#57）。
- 学習の入口（学習データの選び方、N局ごとの学習）は、この v1 の範囲外です。
