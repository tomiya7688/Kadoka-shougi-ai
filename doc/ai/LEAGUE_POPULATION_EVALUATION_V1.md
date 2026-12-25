# AIリーグ Population 評価（Nash averaging）v1

- 目的: Elo（Glicko）だけに頼らず、個体同士の対局結果（payoff matrix）からNash重みと集団寄与を求める方式を定めます。
- 状態: v1 実装済み（C++ API とテストあり。保存形式と League への接続は未実装。依存: #323 League 登録、#205 参加者登録）
- 最終確認日: 2026-12-23
- 関連文書: [AIリーグRating Store v1](LEAGUE_RATING_STORE_V1.md)（入力となる対局履歴と Glicko rating）、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)（個体ID）

## 目的

Balduzzi et al., NeurIPS 2018（Nash averaging, arXiv:1806.02643）の考え方に沿い、弱い個体や冗長な個体を大量に足しても評価が歪まないよう、集団としての価値を個体ごとに見ます。Elo（Glicko）は個体の強さの順位として維持します。循環相性がある場合、Eloが低くても集団には必要な個体（別の個体の天敵になる個体）を検出できるようにします。

本文書の対象は、確定済みの対局結果から評価値を計算するまでです。対局の実行、結果の収集、保存先の決定は対象外です。

## 評価の4項目

`PopulationEvaluation` は次の4種類の値を、互いに変換せず別々の配列で保持します。添字はすべて `participants`（ParticipantId の安定順）に揃えます。

| 項目 | 配列 | 意味 |
| --- | --- | --- |
| individual rating | `individual_ratings`、`individual_uncertainties` | RatingStore の Glicko rating と RD をそのまま使う |
| matchup vector | `matchup_vectors`、`matchup_games` | i 行 j 列の得点率（勝ち1・引分け0.5・負け0）と対局数 |
| Nash weight | `nash_weights` | 全個体の対称ゼロ和ゲームの Nash 均衡の重み（非負、合計1） |
| population contribution | `population_contributions` | i を除いた集団の Nash 混合に対して i が勝つ度合い（0以上） |

## 計算方式

1. `RatingStore::history()` の各対局を先手・後手の両方向から集計し、組ごとの得点率と対局数を作ります。
2. 得点率から0.5を引いた値を利得行列とします。これは反対称（`payoff[j][i] = -payoff[i][j]`）になり、対称ゼロ和ゲームとして扱えます。対局の無い組の利得は0（中立）です。
3. Nash 重みは、利得に定数を足して全要素を1以上にした行列 `B` について、`max 1·w` subject to `B·w <= 1, w >= 0` を単体法（Bland の規則）で解き、`w` を合計で割って求めます。反対称な利得では、列側の最適戦略が行側の最適戦略にもなります。
4. 集団寄与は個体ごとに求めます。個体 i を除いた集団で Nash 重みを求め、その混合に対する i の利得 `sum_j p_j * payoff[i][j]` を計算します。正の値だけを残し、負の値は 0 にします。0 は「その集団に必要ない」ことを表します。
5. `find_rating_hidden_members()` は、Glicko rating が中央値より厳密に低く、集団寄与が `1e-9` を超える個体を返します。これが「Eloだけなら捨てるが集団には必要な個体」の検出です。

### 決めた値と理由

- 中央値の判定: rating が中央値より厳密に低い個体を対象にする。中央値と同じ rating は対象外にする。理由: 「Eloだけなら捨てる」は下位側の個体を指すため。
- 集団寄与の下限 `1e-9`: 単体法と浮動小数の丸め誤差を、正の寄与と区別するための値。
- 単体法の許容誤差 `1e-12`、反復上限 `1000000`: 利得が `O(1)` の入力を前提にした値。上限に達した場合は `std::runtime_error` を送出する。

## 制約と注意

- Nash 重みは一意とは限りません。全個体が同じ結果の場合など、複数の混合が均衡になる時は、単体法が決まった順で基底を選んだ結果を返します。
- 集団寄与は個体ごとに Nash 計算を1回行うため、個体数 n に対して n+1 回の LP を解きます。大規模な集団では計算量が増えます。
- 対局の無い組は、対戦ベクトルの得点率 0.5 と利得 0 で表されます。`matchup_games` が 0 の組は未対局として区別してください。
- individual rating は Glicko の値です。Nash 重みと集団寄与は対局結果の循環相性を反映するため、rating とは一致しないことがあります。

## 未実装（依存先）

- 4項目の保存形式（ファイル形式と読み込み検証）は未実装です。依存: 評価結果の保存先の決定、#323 League 登録。保存形式が決まるまでは、評価は `RatingStore` の対局履歴から再計算できます。
- League の対局結果から評価を定期的に更新する接続は未実装です。依存: #323 League 登録、#205 参加者登録。
- 循環相性を含む大規模な集団の性能評価は未実施です。

## 仕様不足（#239）

Issue #239 の本文に無く、本文書で推測して決めていない項目です。決めるまでは実装を追加しません。

- 4項目の保存先と保存形式（ファイル名、スキーマ、版番号、読み込み時の検証）が未定です。Issue 本文は「別々に保存」とだけ書いています。
- 評価を更新するタイミング（League の対局確定ごと、定期、手動）が未定です。
- 集団寄与の定義が未定です。本文書は「i を除いた集団の Nash 混合に対する i の勝ち度合い」を採用していますが、Issue 本文には定義がありません。
- 「Eloだけなら捨てる」の判定基準（中央値より低い、閾値、上位何%）が未定です。本文書の中央値と `1e-9` は仮の規則で、Issue 番号付きの確定値ではありません。
- 対局数が少ない組の扱い（重み付けするか、最低対局数未満を未対局とみなすか）が未定です。現在は得点率を対局数で重み付けせずに使います。
- Nash 重みが複数ある時に採用する解の規則（最大の台集合、辞書順など）が未定です。現在は単体法の基底の選び方に従います。
- 循環の評価に使う対局数の下限、および rating と Nash 重みが食い違った時の表示方法が未定です。

決定の依存先: #323 League 登録、#205 参加者登録。

## C++ API

`tools/ai_league/include/kadoka/league/population_evaluation.hpp` が次を提供します。

- `PopulationEvaluation`: 4項目を別々の配列で保持する構造体。
- `evaluate_population(const RatingStore&)`: 対局履歴から評価を算出します。
- `find_rating_hidden_members(const PopulationEvaluation&)`: rating が低く集団寄与が正の個体を返します。

CMake のライブラリは `kadoka_shogi_population_evaluation` です。テストは `kadoka_population_evaluation_test` で、循環3個体と全敗の個体、rating は低いが集団に必要な個体、手で作った評価結果による判定規則、空と1個体の集団を検証します。

## 検証

- `kadoka_population_evaluation_test`: 循環（各組2勝1敗）の Nash 重みは 1/3、全敗の個体は 0、集団寄与は循環の個体が 1/6、全敗の個体が 0 になることを確認します。
