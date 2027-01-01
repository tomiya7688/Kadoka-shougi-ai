# Multi-sample Deliberation v1

- 状態: v1 仕様（候補手の集計と選択、および独立サンプルの生成駆動まで実装。確率的 policy・探索・value モデルへの接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [#257](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/257)（親 #205）、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)

## 要約

独立に生成した複数の候補手と、そのサンプル自身の評価 trajectory を受け取り、一致度と分散から confidence を求めます。最終的な候補手は多数決では選びません。候補手ごとに value モデルまたは探索で再評価し、再評価値が最も高い手を選びます。得票の多い手が再評価で負ければ、その手は選ばれません。稀な代替と Full Engine 向けの search seeds も同じ集計から返します。

## 目的と利用

- candidate proposal: 再評価値の上位を候補手として返します。
- uncertainty estimation: confidence と uncertainty を返します。Confidence Router（#213）の入力に使えます。
- rare alternative discovery: 得票率が低いが再評価値が選択手に近い手を返します。
- Full Engine への search seeds: 再評価値の上位 `seed_limit` 件を返します。

実装は `kadoka::deliberation::deliberate` と、サンプル生成の駆動 `kadoka::deliberation::draw_independent_samples` です。コードは `tools/multi_sample_deliberation/`、テストは `kadoka_multi_sample_deliberation_test` です。

## 入力契約

| 入力 | 内容 | 検証 |
| ---- | ---- | ---- |
| samples | 独立サンプル1件ごとの候補手（move）と、そのサンプルの評価値（value_cp、手番側から見て高いほど良い） | 空不可、move は空文字不可、value_cp は有限値 |
| reevaluate | 候補手1つを value モデルまたは探索で評価し、cp を返す関数 | 空の関数は拒否、戻り値は有限値 |
| options | seed_limit（1以上）、rare_share_threshold（0以上1以下）、rare_margin_cp（0以上）、spread_scale_cp（正） | 範囲外は拒否 |

再評価は必須です。`reevaluate` が無い場合、または候補手の再評価値が有限でない場合は `std::invalid_argument` を送出します。再評価値を欠いたまま多数決へ戻すことはしません。

## 選択規則

1. 候補手名で集計し、得票数、評価値の平均、評価値の母標準偏差（spread_cp）を求めます。
2. 候補手ごとに `reevaluate` を1回呼びます。
3. 再評価値の降順、得票数の降順、候補手名の昇順で並べます。
4. 先頭を選択手とします。同じ入力からは同じ結果になります。

## confidence

- agreement_rate = 選択手の得票数 / サンプル総数
- spread_confidence = 1 / (1 + spread_cp / spread_scale_cp)
- confidence = (agreement_rate + spread_confidence) / 2
- uncertainty = 1 - confidence

一致度と分散を等重みで平均します。これは CONFIDENCE_SCORER_V1 の「指標の単純平均」と同じ考え方です。spread_scale_cp の既定値は 100 cp です。これは CONFIDENCE_SCORER_V1 の候補差の基準（gap / (gap + 100)）に揃えた値です。

## 独立サンプルの生成

- `draw_independent_samples(sample_count, draw)` は index 0 から sample_count - 1 まで `draw(index)` を1回ずつ呼び、サンプルの一覧を返します。
- sample_count は1以上、draw は空不可です。生成された候補手は空文字不可、評価値は有限値でなければ `std::invalid_argument` を送出します。
- 独立性（乱数源の分離）は保証しません。draw の実装（確率的 policy からのサンプリング）は呼び出し側の責任です。
- 確率的 policy / model の推論 API への接続は未実装です（依存先）。

## 稀な代替と search seeds

- 稀な代替: 選択手以外で、得票率が rare_share_threshold 未満かつ再評価値が「選択手の再評価値 - rare_margin_cp」以上の候補手です。既定値は得票率 0.25 未満（サンプルの4分の1未満）と 50 cp です。
- search seeds: 候補手の並び順の先頭 seed_limit 件です。既定値は 3 件です。

既定値は v1 の基準値です。学習品質や対局成績で検証した閾値ではありません。変更する場合は、この文書とテストを同時に更新します。

## 未実装（依存先）

- 確率的 policy / model からの独立サンプル生成: 駆動部（`draw_independent_samples`）は実装済み。draw を policy / model に接続する部分は未実装（依存: stochastic policy または model の推論 API）。
- value モデルまたは探索による `reevaluate` の接続: 未実装（依存: Full Engine の探索 API と value モデル）。現在は関数を注入する形です。
- Full Engine の探索への search seeds の投入: 未実装（依存: Full Engine の探索 API）。
- Confidence Router（#213）への uncertainty の接続: 未実装（依存: #213）。
- 対局成績による効果の検証: 未実装（依存: 対局基盤での比較実験）。

## 仕様不足（#257）

Issue #257 の本文だけでは次の点が決まっていません。v1 では推測で決めず、現在の実装の扱いを下に記録します。決定は別の Issue で行います。

- 評価 trajectory の形式: Issue は「サンプル自身の評価 trajectory」と書いていますが、単位（手ごとの評価列か、探索の部分木か）が未定です。v1 の入力は1サンプルにつき最終評価値 1 件（value_cp）だけです。trajectory 全体を受け取る契約は未定です。
- 独立性の保証方法: 「独立に生成した」サンプルの乱数源の分離方法（seed の割り当て規則）が未定です。v1 は保証せず、呼び出し側の責任としています。
- 再評価の対象範囲: 全候補手を再評価するか、得票上位の一部だけを再評価するかが未定です。v1 は全候補手を1回ずつ再評価します。計算量の上限は決めていません。
- confidence の重み: 一致度と分散の等重み平均は v1 の選択です。Issue に根拠はありません。Confidence Scorer（CONFIDENCE_SCORER_V1）の基準との整合は確認していません。
- サンプリングの条件: 確率的 policy からサンプルを引く際の温度、サンプル数の既定値、seed の扱いは未定です（依存: stochastic policy の仕様）。

## 完了確認

- kadoka_multi_sample_deliberation_test は、多数決に頼らない選択、一致度と分散による confidence の値、稀な代替、search seeds の上限と順序、同点の決め方、不正入力と再評価欠損の拒否、独立サンプルの生成順と生成時の不正入力の拒否を検査します。
- kadoka_shogi_multi_sample_deliberation は通常のC++ビルドへ含まれます。
