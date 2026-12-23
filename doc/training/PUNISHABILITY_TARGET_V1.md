# Counterfactual Punishability 教師 v1

- 目的: ある手を指したときに、相手がその手を罰せる（報復できる）度合いを反事実の評価から求め、教師信号にする仕様を定めます。
- 状態: 現行（v1。純粋部分のみ実装。反事実の評価の実行と学習への接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [Issue #298](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/298)、[Issue #264](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/264)、[悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

実戦で相手が咎めなかった悪手が、安全手として学習に残ることを防ぐため、候補手ごとに「相手に罰せられる度合い」を求めます。度合いは、候補手を指した後の評価と、相手の最善応手を指した後の評価の差を 0 以上 1 以下に正規化した値です。度合いが閾値以上の手だけを教師にし、重みは度合いとします。本版は、この正規化・閾値判定・入力検査の純粋な計算だけを対象にします。

## 目的と範囲

対象は次の純粋な処理です。

- 罰せる度合いの計算（候補手の評価と、相手の応手の評価の最小値との差を正規化）
- 度合いが閾値以上の手だけを教師に変換する（重みは度合い）
- 入力の検査（非有限値・値域外・応手が空の入力を拒否）

次は対象外です。

- 反事実の評価の実行（相手の応手探索・multi-engine relabel・CVaR の計算）。依存: 対局評価 / 学習基盤
- Core への接続と、学習本体への接続、教師の保存形式。依存: Core / 学習基盤
- observed punishment（実戦で実際に咎められた）と proven punishment（詰み等の証明）の判定。本版が出すのは counterfactual の教師だけです（`source` は `counterfactual`）
- hidden false negative の抽出と budget-aware sampling。依存: 対局評価

## API

`tools/punishability/include/kadoka/punishability/punishability.hpp` が次を提供します。

- `punishability_degree(move_value, reply_values)`: 候補手の評価と、相手の応手の評価のうち最小値（相手に最も有利な応手）との差を、値域の幅 2 で割り、0 以上 1 以下に切り詰めた値を返します。
- `PunishabilityConfig`: 採用条件 `min_degree`（既定 0.5）。
- `validate_punishability_config(config)`: `min_degree` が有限で 0 以上 1 以下かを検査します。
- `to_punishability_target(candidate_action, move_value, reply_values, config)`: 採用された教師を `std::optional<PunishabilityTarget>` で返します。採用しない場合は `std::nullopt` です。

評価値は手番側から見た値で、-1 以上 1 以下とします（#264 の評価値の範囲と揃えます）。範囲外・非有限値は `std::invalid_argument` で拒否します。

## 正規化の規則

1. 度合いは `d = clamp((move_value - min(reply_values)) / 2, 0, 1)` です。
2. 分母の 2 は値域 `[-1, 1]` の幅です。評価差の最大がこの幅なので、差を幅で割ると 0 から 1 に収まります。
3. 差が 0 以下の場合（相手が報復できない場合）は度合い 0 とします。
4. 応手の最小値を使うのは、相手が最も有利な応手を指すと仮定する最悪ケースの評価のためです。

退けた案: 応手の平均を使う案。相手の最善応手を見逃すため、危険手を安全と誤って判定します。採りません。

## 教師への変換の規則

採用条件は次の 2 つを両方満たすことです。

- 度合いが 0 より大きい
- 度合いが `min_degree` 以上

採用した教師の値は次のとおりです。

- `degree`: 正規化した度合い
- `weight`: 度合いと同じ値
- `source`: `counterfactual`

閾値の初期値 0.5 は、#264 の採用閾値（`min_confidence`、`max_uncertainty` の既定 0.5）と同じ桁に合わせた値です。評価値の範囲では、度合い 0.5 は評価差が 1.0 以上に相当します。この値は #298 の実測後に見直します。

## 未決定事項

- 反事実の評価の方式（最悪応手か、CVaR か）。依存: 対局評価。本版は最悪応手（最小値）だけを扱います。
- 閾値 `min_degree` の実測による決定。#298 で、同一条件の未学習評価で確定します。
- 評価値の単位（勝率換算か、正規化した評価か）。依存: Core。本版は -1 以上 1 以下の値を前提とします。
