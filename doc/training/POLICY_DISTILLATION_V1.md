# Policy Distillation / Multi-teacher Consolidation の soft target と交差エントロピー（v1）

- 目的: 複数の teacher（Full・Integrated・外部AI など）の方策分布を、強さと信頼度で重み付けした soft target へ統合し、teacher 間の不一致を保持する純粋計算と、soft target に対する交差エントロピーと勾配の仕様を定めます。
- 状態: 一部実装済み（純粋計算のみ、テスト付き、CMake に登録済み）。学習本体・teacher の推論・student の学習・league による再評価は未実装です（後述の「未実装（依存）」）。
- 最終確認日: 2026-12-23
- Issue: [#241](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/241)（親: #205、関連: #211）
- 親ページ: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

Policy Distillation は、expert の方策を小さい network へ圧縮し、複数 task の方策を1つへまとめる手法です。Kadoka では、teacher を Full・Integrated・外部AI などから選び、one-hot ではなく soft target で student を学習させます。この版は、その中で依存なしに作れる部分だけを実装します。`build_soft_target` は、teacher の方策分布を「強さ × 信頼度」の有効重みで統合し、統合分布と不一致度（teacher 間の割れ具合）と teacher ごとの元の分布を返します。`soft_cross_entropy` と `soft_cross_entropy_gradient` は、student の出力 logits と soft target の交差エントロピーとその勾配を返します。

## 範囲

- 対象: teacher 方策の統合（`build_soft_target`）、有効重みの正規化、teacher disagreement の計測と保存、soft target に対する交差エントロピーと勾配（温度付き）。
- 対象外: teacher の推論、student の学習ループ、重みや温度の自動調整、league による再評価、Small/Standard モデルの生成。下の「未実装（依存）」に従い、後続の作業で扱います。

## インターフェース

| 名前                                                         | 役割                                                                                                  |
| ---------------------------------------------------------- | --------------------------------------------------------------------------------------------------- |
| `TeacherPolicy`                                            | teacher の `name`（空不可）、行動ごとの確率 `probabilities`、強さ `strength`（0 以上）、信頼度 `confidence`（0 以上 1 以下）を持ちます。 |
| `TeacherContribution`                                      | 統合に使った teacher の名前、正規化後の有効重み `weight`、元の分布 `probabilities` を持ちます。                                   |
| `SoftTarget`                                               | 統合分布 `distribution`、不一致度 `disagreement`（nat）、teacher ごとの寄与 `contributions` を持ちます。                   |
| `build_soft_target(teachers)`                              | teacher の列から `SoftTarget` を作ります。有効重みが無ければ `nullopt` を返します。                                          |
| `soft_cross_entropy(target, logits, temperature)`          | soft target に対する交差エントロピー（nat）を返します。                                                                 |
| `soft_cross_entropy_gradient(target, logits, temperature)` | 交差エントロピーの logits に対する勾配を返します。                                                                       |

## 規則

- 有効重みは `strength × confidence` です。合計で割って正規化し、合計が 1 になります。重みが 0 の teacher も `contributions` に残します（teacher disagreement を失わないため）。
- 統合分布は、正規化した重みによる加重平均です。
- 不一致度は、統合分布の entropy から、teacher 各分布の重み付き entropy の平均を引いた値です（重み付き Jensen-Shannon 型）。全員が同じなら 0 になり、行動数を n とすると log n 以下です。浮動小数の誤差で負になった値は 0 に丸めます。
- soft target は one-hot ではありません。observed action（実際に指した手）とは別の教師値として扱います。
- 交差エントロピーは `-Σ target_a × log softmax(logits / T)_a` です。勾配は `(softmax(logits / T) - target) / T` です。温度 `T` は呼び出し側が渡します。この版では既定値を定めません（[学習レシピ](TRAINING_RECIPE_V1.md) で決めます）。
- 確率の合計と 1 との差の許容誤差は 1e-9 です（[dataset_splitter](DATASET_SPLITTER_V1.md) と同じ値）。
- 有効重みの合計が 0 のときは `nullopt` を返します（0 で割りません）。
- 次は `invalid_argument` にします: teacher が空、名前が空、行動数が一致しない、確率が負・非有限・合計が 1 でない、強さが負または非有限、信頼度が 0 から 1 の外、logits が非有限、温度が正の有限値でない、target と logits の長さが一致しない。
- 処理は純粋な計算です。乱数や状態を使わないため、同じ入力なら同じ結果になります。

## 未実装（依存）

| 項目                                           | 依存先                                                              |
| -------------------------------------------- | ---------------------------------------------------------------- |
| teacher（Full・Integrated・外部AI）の方策分布を生成する      | 推論経路と Core の合法手（対局 Runtime）                                      |
| student（Small/Standard）を soft target で学習する   | 学習本体（[Trainer 契約](TRAINER_V1.md)、[学習レシピ](TRAINING_RECIPE_V1.md)） |
| teacher の強さ `strength` を実力から求める              | 対局評価（[League rating store](../ai/LEAGUE_RATING_STORE_V1.md)）     |
| 蒸留後に league で実力を再評価する                        | 対局評価（league 対局）                                                  |
| teacher disagreement を学習データへ記録する（provenance） | 学習データ形式（[Training sample](TRAINING_SAMPLE_V1.md)）                |

## 検査

`kadoka_policy_distillation_test`（CTest 登録）で次を確かめます。

- 全員が同じ分布なら、統合分布が元と同じになり、不一致度が 0 になること。
- 正反対の2 teacher を等しい重みで統合すると、統合分布が 0.5 ずつになり、不一致度が log 2 になること。teacher の名前と元の分布が寄与に残ること。
- 強さ 3 と 1 の重みが 0.75 と 0.25 になり、信頼度 0 の teacher が統合に効かず、重み 0 で残ること。
- 有効重みの合計が 0 のとき `nullopt` になること。
- 不正な teacher（空、名前が空、行動数の不一致、負の確率、合計が 1 でない、負の強さ、範囲外の信頼度、NaN）が拒否されること。
- soft target の交差エントロピーが log 2 になり、勾配が `softmax - target` になること（one-hot と違う値になること）。
- 勾配が数値微分と一致し、温度 `T` が logits を `1/T` 倍することと一致すること。
- 大きな logits でも損失と勾配が有限のままになること。
- 不正な温度、長さ不一致、分布でない target、非有限の logits が拒否されること。
