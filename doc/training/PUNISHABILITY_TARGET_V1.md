# Counterfactual Punishability 教師 v1

- 目的: ある手を指したときに、相手がその手を罰せる（報復できる）度合いを反事実の評価から求め、教師信号にする仕様を定めます。
- 状態: 現行（v1。正規化・CVaR・来歴・hidden false negative と false positive 候補の判定・budget-aware サンプリングの純粋部分を実装。反事実の評価の実行と学習への接続は未実装）
- 最終確認日: 2026-12-25
- 関連: [Issue #298](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/298)、[Issue #264](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/264)、[悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

実戦で相手が咎めなかった悪手が、安全手として学習に残ることを防ぐため、候補手ごとに「相手に罰せられる度合い」を求めます。度合いは、候補手を指した後の評価と、相手の応手の評価（最悪応手または下位 alpha 割の平均 CVaR）との差を 0 以上 1 以下に正規化した値です。度合いが閾値以上の手だけを教師にし、重みは度合いとします。教師には出所（observed / counterfactual / proven）と来歴を残します。安全と判定されたが実戦では咎められず、反事実では罰せられる手（hidden false negative）を抽出し、再評価の予算は優先度の順に配分します。本版は、これらの純粋な計算と検査だけを対象にします。

## 目的と範囲

対象は次の純粋な処理です。

- 罰せる度合いの計算（最悪応手、または CVaR による応手の代表値との差を正規化）
- 度合いが閾値以上の手だけを教師に変換する（重みは度合い）
- 教師の出所（source）の既知の識別名の判定と、来歴（provenance）の検査・設定
- hidden false negative の抽出（安全判定・実戦結果・反事実の度合いの判定）
- false positive 候補の抽出（浅い探索の度合いと深い探索の度合いの判定。探索の実行は含まない）
- budget-aware サンプリング（予算の中で優先度の高い候補手から選ぶ）
- 入力の検査（非有限値・値域外・応手が空・件数や予算の不正を拒否）

次は対象外です。

- 反事実の評価の実行（相手の応手探索・multi-engine relabel）。依存: 対局評価 / 学習基盤
- 応手を探索から作り、教師を生成する一連の処理。依存: 対局評価
- Core への接続と、学習本体への接続、教師の保存形式。依存: Core / 学習基盤
- observed punishment（実戦で実際に咎められた）と proven punishment（詰み等の証明）を実際に判定する処理。本版は識別名と来歴の型だけを用意します。反事実の教師は `source` が `counterfactual` です
- 浅い探索と深い探索の結果そのものの生成（false positive 候補の判定の純粋関数は実装済み）。依存: 対局評価
- #198 dataset pipeline への接続。依存: 学習データ生成（#198）。仕様が未確定のため、接続の形式は未定です

## API

`tools/punishability/include/kadoka/punishability/punishability.hpp` が次を提供します。

- 定数: `kSourceObserved`、`kSourceCounterfactual`、`kSourceProven`（出所の識別名）。`kNearBoundaryWindow`（既定 0.1）と `kDisagreementMin`（既定 0.2）は仮の値で、#298 の実測後に決めます。
- `punishability_degree(move_value, reply_values)`: 候補手の評価と、相手の応手の評価のうち最小値（相手に最も有利な応手）との差を、値域の幅 2 で割り、0 以上 1 以下に切り詰めた値を返します。
- `reply_cvar(reply_values, alpha)`: 応手の評価を昇順に並べ、下位 `ceil(alpha * 件数)` 件の平均を返します（件数は 1 以上。浮動小数の誤差で件数が増えないよう 1e-9 を引いてから切り上げます）。`alpha` は 0 より大きく 1 以下です。`alpha = 1` は全件の平均、件数が 1 件になる小さい `alpha` は最悪応手と一致します。
- `punishability_degree_cvar(move_value, reply_values, alpha)`: CVaR を応手の代表値にして度合いを求めます。
- `PunishabilityConfig`: 採用条件 `min_degree`（既定 0.5）。
- `validate_punishability_config(config)`: `min_degree` が有限で 0 以上 1 以下かを検査します。
- `PunishabilityProvenance`: 来歴（`source`、`evaluator`、`search_depth`）。
- `validate_provenance(provenance)`: `source` が既知の識別名か、`evaluator` が空でないか、`search_depth` が 0 以上か、`counterfactual` の場合は 1 以上かを検査します。
- `attach_provenance(target, provenance)`: 来歴を検査し、教師の `source` と一致する場合だけ来歴を設定した教師を返します。
- `PunishabilityTarget`: 教師 1 件（`candidate_action`、`degree`、`weight`、`source`、`provenance`）。`provenance` は既定で未設定です。
- `to_punishability_target(candidate_action, move_value, reply_values, config)`: 採用された教師を `std::optional<PunishabilityTarget>` で返します。採用しない場合は `std::nullopt` です。
- `ReviewedMove`: 候補手ごとの判定（`candidate_action`、`safe_by_evaluator`、`observed_punished`、`degree`）。
- `is_hidden_false_negative(move, config)`: 評価器が安全と判定し、実戦で咎められず、度合いが採用条件を満たす手かを判定します。
- `mine_hidden_false_negatives(moves, config)`: hidden false negative の候補手名を入力の順に返します。
- `SamplingCandidate`: 再評価の予算配分に使う候補手の属性（`candidate_action`、`safe_high_confidence`、`played_in_practice`、`distance_to_threshold`、`disagreement`）。
- `sample_for_relabeling(candidates, budget)`: 再評価に回す候補手名を返します（下記の優先度に従い、予算まで）。
- `DepthReview`: 同じ候補手の浅い探索と深い探索の結果（`candidate_action`、`shallow_degree`、`deep_degree`、`shallow_depth`、`deep_depth`）。
- `is_false_positive_candidate(review, config)`: 浅い探索の度合いが採用条件を満たし、深い探索の度合いが満たさない手かを判定します。
- `mine_false_positive_candidates(reviews, config)`: false positive 候補の候補手名を入力の順に返します。

評価値は手番側から見た値で、-1 以上 1 以下とします（#264 の評価値の範囲と揃えます）。範囲外・非有限値は `std::invalid_argument` で拒否します。

## 正規化の規則

1. 度合いは `d = clamp((move_value - r) / 2, 0, 1)` です。`r` は最悪応手（応手の最小値）または CVaR です。
2. 分母の 2 は値域 `[-1, 1]` の幅です。評価差の最大がこの幅なので、差を幅で割ると 0 から 1 に収まります。
3. 差が 0 以下の場合（相手が報復できない場合）は度合い 0 とします。
4. 最悪応手を使うのは、相手が最も有利な応手を指すと仮定する最悪ケースの評価のためです。CVaR は、最悪の一部だけでなく下位の分布を見る場合に使います。

退けた案: 応手の平均を使う案。相手の最善応手を見逃すため、危険手を安全と誤って判定します。採りません。

## 教師への変換の規則

採用条件は次の 2 つを両方満たすことです。

- 度合いが 0 より大きい
- 度合いが `min_degree` 以上

採用した教師の値は次のとおりです。

- `degree`: 正規化した度合い
- `weight`: 度合いと同じ値
- `source`: `counterfactual`
- `provenance`: 未設定（呼び出し側が `attach_provenance` で設定します）

閾値の初期値 0.5 は、#264 の採用閾値（`min_confidence`、`max_uncertainty` の既定 0.5）と同じ桁に合わせた値です。評価値の範囲では、度合い 0.5 は評価差が 1.0 以上に相当します。この値は #298 の実測後に見直します。

## 出所と来歴

- `observed`: 実戦で実際に咎められた。探索を伴わないので `search_depth` は 0 でもよい。
- `counterfactual`: 反事実の再評価で見つけた。`search_depth` は 1 以上が必要です。
- `proven`: 詰みや強制手順など証明に近い根拠。判定処理は未実装です。

来歴の `source` は教師の `source` と一致させます。来歴を付けるときは `attach_provenance` が検査し、一致しない・不正な来歴を拒否します。教師を作る処理（`to_punishability_target`）は来歴を自動では付けません。

## hidden false negative

次の 3 条件を全て満たす手を hidden false negative とします。

- 評価器が安全と判定した
- 実戦で咎められていない
- 反事実の度合いが 0 より大きく、`min_degree` 以上

閾値ちょうどの度合いは含みます。浅い探索だけが危険と判定した手（false positive 候補）は、次の判定で抽出します。

- 浅い探索の度合いが採用条件を満たす（0 より大きく `min_degree` 以上）
- 深い探索の度合いが採用条件を満たさない
- 浅い探索の深さは 1 以上で、深い探索より浅い

この手は、浅い探索の危険判定が誤りだった候補です。安全の教師にはせず、再評価の確認対象として扱います。深い探索の結果を生成する処理は対象外です。

## budget-aware サンプリング

再評価の件数は予算 `budget` で上限を決めます。優先度は次の順です。

1. 評価器が高い確信度で安全と判定した手（`safe_high_confidence`）
2. 実戦で採用された手（`played_in_practice`）
3. 閾値に近い手（`distance_to_threshold` が `kNearBoundaryWindow` 以下）
4. 評価器どうしの不一致が大きい手（`disagreement` が `kDisagreementMin` 以上）

どれにも当たらない手は選びません。同じ優先度では入力の順を保ちます。予算が 0 なら空を返します。全合法手を深掘りしないための規則です。

## 仕様不足（#298）

次の項目は仕様が不足しているため、本版では推測で決めず、未決定のまま残します。

- 反事実の評価の方式の最終決定（最悪応手か、CVaR か、その両方か）。依存: 対局評価。本版は両方を使える形にします。
- 閾値 `min_degree` の実測による決定。#298 で、同一条件の未学習評価で確定します。
- `kNearBoundaryWindow`（0.1）と `kDisagreementMin`（0.2）の実測による決定。#298 で確定します。
- 評価値の単位（勝率換算か、正規化した評価か）。依存: Core。本版は -1 以上 1 以下の値を前提とします。
- CVaR の下位割合 `alpha` の既定値。仕様不足のため、本版は既定値を置かず、呼び出し側が指定します。
- observed と proven の判定処理。依存: 対局記録（observed）、詰み探索（proven）。
- #198 dataset pipeline への接続の形式。依存: #198。
</content>
