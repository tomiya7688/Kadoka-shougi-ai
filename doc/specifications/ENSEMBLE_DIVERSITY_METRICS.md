# アンサンブル多様性指標 v1

- 目的: アンサンブルの強さに加えて、メンバー間の誤りの相関と一意正解の寄与を純粋関数で測る
- 状態: 一部実装（指標の計算のみ。変種の生成と直列化は未実装。依存: 学習データの variant 生成、Issue #262）
- 最終確認日: 2026-12-25

## 要約

本書は、同じ評価サンプル群に対する各メンバーの正誤から、多数決の強さ、メンバー組の誤り相関、一意正解の寄与を求める `kadoka::dataset::compute_ensemble_diversity_metrics` を定義します。入力は正誤の2値だけで、学習器や外部状態には依存しません。

同じ dataset・architecture・seed の違いだけのアンサンブルは誤りが似やすく、強さの上積みが小さくなります。本指標は、その相関誤差を数値で示すために使います。

## 目的

Issue #262 は、異なる loss・data・opponent・style を与えたメンバーで相関誤差を減らすことを求めます。その効果を測るには、次の2つが必要です。

- アンサンブル全体の強さ（多数決の正答率）だけでなく、メンバー間の誤りの相関
- 他メンバーが誤った局面でだけ正解するメンバーの寄与（一意正解）

## 入力

入力は `EnsembleMemberOutcome` の配列です。2件以上必要です。

| フィールド | 型 | 意味 |
| --- | --- | --- |
| `member_id` | `string` | メンバーの識別子。空は不可、重複不可 |
| `correct` | `vector<bool>` | サンプルごとの正誤。全メンバーで同じ長さ（1以上） |

正誤の定義（局面の最善手一致、対局の勝敗など）は呼び出し側が決めます。

## 計算規則

| 指標 | 定義 |
| --- | --- |
| 多数決の正答率 | 正解票が 2 × 正解票 > メンバー数 のサンプルを正解とした割合。同数票は誤りとする |
| メンバー正答率 | そのメンバーの正解数 / サンプル数 |
| 単純平均の正答率 | メンバー正答率の平均 |
| 一意正解 | 正解票がちょうど1票で、その1票がこのメンバーのサンプル数。割合は一意正解数 / サンプル数 |
| 誤り相関（phi係数） | 誤りを1、正解を0とする指示関数どうしのPearson相関。`(n·Σxy − Σx·Σy) / sqrt(Σx(n−Σx) · Σy(n−Σy))` |

- 誤り相関は入力順で `i < j` の全組を出力します。
- どちらかのメンバーの誤りが全サンプルで同じ（全て誤り、または全て正解）場合、相関は定義できないため empty とします。分散の判定は整数の件数で行います。
- 平均誤り相関は、定義できた組の相関の平均です。定義できた組が無い時は empty です。
- 多数決の正答率から平均正答率を引いた値が、多数決による強さの上積みを表します。

## エラー

| 条件 | 扱い |
| --- | --- |
| メンバーが2件未満 | `invalid_argument` |
| サンプルが0件 | `invalid_argument` |
| メンバーIDが空または重複 | `invalid_argument` |
| メンバー間でサンプル数が一致しない | `invalid_argument` |

## 未実装（依存先あり）

- variant の生成（bootstrap datasets、opponent-specialized、opening/style-specialized、architecture diversity）。依存: 学習データ生成と学習パイプライン。disagreement regularization の純粋部分（予測不一致率と多様性を入れた損失）は [Diversity-Regularized Ensemble v1](../ai/ENSEMBLE_DIVERSITY_REGULARIZER_V1.md) で実装済み（#262）
- 直列化と版管理。依存: 利用先が決まった後の形式決定
- 対局内容に基づく指標（move agreement など）。依存: 対局結果の記録形式

## 仕様不足（#262）

次の項目は仕様が決まっていません。推測では決めず、学習基盤と対局評価の設計が決まった後に決めます。

- bootstrap datasets: 再標本の件数（元と同じ件数か）、乱数の種の管理、乱数生成器の選び方。`std::uniform_int_distribution` などは処理系で結果が変わるため、再現性の方式を決める必要があります。
- opponent-specialized: 相手の一覧、棋力帯の区切り、メンバーへの割り当て比率が未定です。
- opening/style-specialized: 戦型の分類の定義と、分類器の出所が未定です。
- architecture diversity: 候補の構成一覧と、比較の基準（精度か多様性か）が未定です。
- 各 variant の比較基準: ensemble strength と unique-win contribution のどちらを優先するか、採用の閾値が未定です。
- 予測分布の差による多様性指標（Jensen-Shannon や total variation 等）を入れるかどうか。

## 検証

検証は `tests/ensemble_diversity_metrics_test.cpp` で行います。多数決の閾値、一意正解、誤り相関の値と入力順、定義できない組の扱い、不正入力の拒否を確認します。CMake に `kadoka_shogi_ensemble_diversity_metrics` と `ensemble_diversity_metrics_test` を登録しています。
