# 評価の統合（Score Fusion）の共通I/Fと加重平均（v1）

- 目的: ML評価と手書き評価などの複数の評価値を、候補手1つ分のスコアへ統合する交換可能な `ScoreFusion` の共通インターフェースと、その参照実装（加重平均）の仕様を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。賢者メリースライムの評価器の実体と、探索への組み込みは未接続です（[#16](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/16)）。
- 最終確認日: 2026-12-24
- 親ページ: [着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

候補手の評価は、複数の成分（ML モデル、手書きの評価関数など）から来ます。`ScoreFusion` は、それらを1つのスコアにまとめます。参照実装の `WeightedFusion` は、各成分を尺度で正規化し、重みと信頼度を掛けた加重平均を返します。使えない成分（欠損）は外し、残りの重みで計算します。`fuse_recorded` は、同じ統合結果に加えて、使った成分と欠損の数、有効重みの合計を記録します。`fuse_candidates` は、呼び出し側が差し込む `ComponentScorer` で候補手ごとに成分を作り、候補手ごとの記録を返します。

## 範囲

- 対象: `ScoreFusion` の共通I/F、`FusionInput`、正規化、重み、信頼度（confidence hook）、欠損の扱い、`WeightedFusion`、統合の記録（`FusionRecord`、`fuse_recorded`）、評価関数の差し込み口（`ComponentScorer`、`fuse_candidates`）。
- 対象外: 成分ごとの学習、重みの自動調整、非線形な統合。後続の作業で扱います。
- 未接続: 賢者メリースライムの評価器（ML・手書き評価関数）の実体と、探索への接続は [#16](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/16) で扱います。この版は差し込み口までです。

## インターフェース

| 名前               | 役割                                                                                     |
| ---------------- | -------------------------------------------------------------------------------------- |
| `FusionInput`    | 評価値 `value`（欠損可）、尺度 `scale`（正の有限値）、重み `weight`（0 以上）、信頼度 `confidence`（0 以上 1 以下）を持ちます。 |
| `ScoreFusion`    | `fuse(成分の列)` で1つのスコアを返す抽象クラスです。                                                        |
| `WeightedFusion` | 参照実装です。`name()` は `weighted` を返します。                                                    |
| `FusionRecord`   | 統合スコア `score`、使った成分数 `used_count`、欠損で外した成分数 `missing_count`、使った成分の有効重みの合計 `effective_weight_sum` を持ちます。 |
| `fuse_recorded`  | 任意の `ScoreFusion` で統合し、`FusionRecord` を返します。統合の前に成分を検査するため、不正な成分は統合と同じく拒否されます。 |
| `ComponentScorer<Candidate>` | 呼び出し側が差し込む関数型です。候補手1つから成分1つ分の `FusionInput` を返します。評価器の実体は含みません。 |
| `fuse_candidates` | 候補手の列と `ComponentScorer` の列を受け、候補手ごとの `FusionRecord` の列を同じ順で返します。空の `ComponentScorer` は拒否します。 |

## 規則

- 各成分の正規化値は `value / scale` です。
- 有効重みは `weight × confidence` です。信頼度は、成分の確からしさを重みに反映する差し込み口です。
- 欠損の成分（`value` が無い）は外します。残りの有効重みで加重平均を取るため、重みは再正規化されます。
- 使える成分が無い、または有効重みの合計が 0 のときは `nullopt` を返します。0 で割ることはありません。
- 尺度が正の有限値でない、重みが負または非有限、信頼度が範囲外、評価値が非有限のときは `invalid_argument` です。
- 記録の数え方: 欠損でない成分を `used_count`、欠損の成分を `missing_count` に数えます。`effective_weight_sum` は使った成分の `weight × confidence` の合計で、欠損の成分は含みません。統合できない（使える成分が無い）ときも、記録は作ります（`score` は `nullopt`）。
- 成分の評価が無い（評価器が無い）ことは、`FusionInput.value` を欠損（`nullopt`）にして表します。欠損として扱うため、評価器が未接続の成分は統合に入りません。
- 処理は純粋な計算です。乱数や状態を使わないため、同じ入力なら同じ結果になります。

## 仕様不足（#73）

Issue #73 の本文だけでは次の点が決まらないため、この版では推測で決めず、呼び出し側に委ねています。

- 尺度（`scale`）の決め方: ML 評価と手書き評価の値の単位が違うときに、どの値で割るかは定めていません。呼び出し側が `FusionInput.scale` を指定します。
- 重み（`weight`）と信頼度（`confidence`）の値の出どころ: 固定値にするか、学習や実測で決めるかは定めていません。この版は値を受け取って掛けるだけです。
- 評価器の実体と探索への接続: [#16](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/16) の作業で定めます。

## 検査

`kadoka_score_fusion_test`（CTest 登録）で次を確かめます。

- 尺度で正規化した値の加重平均になること（例: 2 と 3 を重み 1 と 3 で統合すると 2.75）。
- 信頼度が重みに掛かること。
- 欠損の成分が外れ、残りの重みで再正規化されること。
- 使える成分が無い、または有効重みが 0 のとき `nullopt` になること。
- 不正な尺度・重み・信頼度・評価値が拒否されること。
- `fuse_recorded` が統合スコアと、使用数・欠損数・有効重みの合計を返すこと。
- `fuse_candidates` が候補手ごとに差し込んだ評価関数の結果を統合し、欠損の数を記録すること。
- 空の `ComponentScorer` が拒否されること。
