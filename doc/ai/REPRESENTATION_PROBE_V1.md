# 表現診断（linear probe）v1

- 目的: モデルの内部表現から概念（mobility、risk、king safety、holes など）を線形に復元できるかを測る手順と、入出力の形式を定めます。
- 状態: 部分実装（合成データでの測定手順は実装・テスト済み。実モデルでの測定は未実施）
- 最終確認日: 2026-12-28
- 関連Issue: [#289](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/289)

## 要約

`tools/representation_probe/representation_probe.py` は、表現の書き出しファイル（dump）を読み、概念ごとに線形回帰（probe）を当てて、test 局面での復元度を報告します。2つの報告を比べて、世代ごとの低下（negative transfer の候補）と表現の潰れ（feature collapse）を調べます。

**復元できることは、モデルがその概念を着手に使っていることや、判断が正しいことを意味しません。** 報告と差分には `use: diagnostic_only` を付け、合否の項目は持ちません。モデルの採否や着手の正誤の判定には使いません。

## 入力（`kadoka.representation_dump.v1`）

JSON Lines です。1行目が header、2行目以降が局面ごとの sample です。

| 場所     | 項目                    | 内容                              |
| ------ | --------------------- | ------------------------------- |
| header | `schema`              | `kadoka.representation_dump.v1` |
| header | `model_id`            | モデルの識別子                         |
| header | `generation`          | 世代の識別子                          |
| header | `representation_kind` | `raw` または `integrated`          |
| header | `layer`               | 表現を取り出した層の名前                    |
| sample | `position_id`         | 局面の識別子（重複不可）                    |
| sample | `split`               | `train` または `test`              |
| sample | `representation`      | 数値の配列（全件同じ次元）                   |
| sample | `concepts`            | 概念名から数値への対応（全件同じ項目）             |

不正な形式、非有限値、`position_id` の重複、`train` または `test` が2件未満の dump は拒否します。同じ対局の局面が `train` と `test` に分かれないようにすることは、書き出す側の責任です（対局の識別子は dump に持ちません）。

概念の値は呼び出し側が与えます。このツールは概念を計算しません。`king_safety` は `kadoka_position_metrics --term king_safety` の定義（手番側の玉の周囲で相手が利いているマス数）を使えます。

## 測定手順

1. 局面を `position_id` の順に並べます（入力順に結果が依らないようにします）。
2. 次元ごとに `train` の平均と標準偏差で標準化します。`train` で一定の次元は 0 にします。
3. 概念ごとに ridge 回帰（L2 正則化、既定 `ridge = 1.0`）を解きます。
4. `test` で二乗誤差と R2 を求めます。R2 の基準は「常に `train` 平均を返す予測」です。基準の誤差が 0 の場合は `null` です。
5. 対照実験として、`train` の正解を seed 付きで並べ替えて同じ手順を行います（`control_r2`）。`selectivity = r2 - control_r2` です。
6. 全局面の表現から、次の退化指標を求めます。`dead_dimensions`（全件で同じ値の次元数）と `effective_rank`（共分散の参加率 `trace(C)^2 / ||C||_F^2`。1 に近いほど1方向に潰れています）。

## 世代比較

`compare` は、評価集合の hash（局面、split、正解）、表現の種別、層の名前、`ridge`、`seed` が一致する報告だけを比べます。概念ごとの R2 の差、`effective_rank` と `dead_dimensions` の差を出します。R2 が閾値より大きく下がった概念を `negative_transfer_candidates` に挙げます。閾値の既定は 0.05 の仮の値で、実モデルの世代比較で較正します（#289）。候補は調査の対象で、原因の証明ではありません。

```bash
python3 tools/representation_probe/representation_probe.py run --input dump.jsonl --output report.json
python3 tools/representation_probe/representation_probe.py compare --base old.json --target new.json --output diff.json
```

終了コードは、成功 0、入力の読み取りや検査の失敗 1、引数の誤り 2 です。

## 仕様の選択

| 論点   | 選んだ案                 | 退けた案と理由                                                                                                       |
| ---- | -------------------- | ------------------------------------------------------------------------------------------------------------- |
| 解き方  | ridge 回帰を直接解きます      | [reference trainer](../training/REFERENCE_TRAINER_V1.md) の SGD。学習率と epoch 数で結果が変わり、「復元できない」と「収束していない」を区別できません |
| 実装言語 | 標準ライブラリだけの Python    | C++。対局や探索の経路から呼ばないオフライン分析で、ビルドを増やす利点がありません                                                                    |
| 概念の値 | dump で受け取ります         | ツール内で計算する案。mobility、risk、holes の定義は未確定で、仮の定義を固定することになります                                                      |
| 分割   | dump の `split` を使います | 乱数で分割する案。同じ対局の局面が両側に入ることを防げません                                                                                |
| 対照実験 | 正解の並べ替え              | 非線形 probe との比較。Issue の要求は linear probe 等で、追加の学習設定が増えます                                                        |
| 退化指標 | 参加率                  | 固有値の entropy。固有値分解が必要で、診断の目的には参加率で足ります                                                                        |

## 制約

- 純粋な Python のため、表現の次元は数百、局面は数千が実用の目安です（計算量は次元の2乗×局面数と、次元の3乗）。
- R2 は概念の値の分布に依存します。異なる評価集合の値は比べません。

## 未実装と依存

| 内容                           | 必要なもの                   | 依存先                                                                                                                                                |
| ---------------------------- | ----------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------- |
| Raw / Integrated の表現の書き出し    | 内部表現を持つ学習済みモデルと、層の値を出す口 | 表現を持つモデル系統の実装（[#221](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/221)、[#244](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/244)） |
| mobility、risk、holes などの正解ラベル | 概念の定義と計算器               | [#283](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/283)（Game Concept Ontology）                                                           |
| 実モデルでの測定と閾値の較正               | 局面集（対局単位で分割）、2世代以上の重み   | 上の2件の後に #289 で実施します                                                                                                                                |

## 実装と検査

| ファイル                                                 | 役割                       |
| ---------------------------------------------------- | ------------------------ |
| `tools/representation_probe/representation_probe.py` | dump の検査、probe、退化指標、世代比較 |
| `tests/representation_probe_test.py`                 | 合成データでの検査                |

CTest の `representation_probe_test` で実行します。
