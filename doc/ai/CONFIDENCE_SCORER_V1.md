# Confidence / Uncertainty Scorer v1

- 状態: v1 仕様
- 最終確認日: 2026-12-20

## 目的と利用

Scorerは、保存済みの探索・評価要素から学習サンプルのconfidenceとuncertaintyを再現可能に計算します。ConfidenceInputsは受け取った要素をそのままConfidenceResult.inputsに保持するため、計算結果を保存しても元の根拠を失いません。Scorerは対局のrating計算や、再評価対象の選択は行いません。

利用側は、利用できる指標だけを設定してDefaultConfidenceScorer::scoreを呼びます。最低1つのconfidence根拠が必要です。出典ratingだけでは信頼性の根拠にならないため、その値は結果に保存しますがconfidenceへ加算しません。

## 入力契約

| 入力                  | 単位・範囲                   | confidence根拠                    |
| ------------------- | ----------------------- | ------------------------------- |
| source_rating       | 有限値。符号は問わない             | 使わず、出典情報として保持                   |
| source_uncertainty  | rating deviation相当、0以上  | 1 / (1 + RD / 350)              |
| search_depth        | ply、0以上                 | depth / (depth + 8)             |
| search_nodes        | node数、0以上               | log1p(nodes) / log1p(1,000,000) |
| search_time_ms      | ミリ秒、0以上                 | log1p(time) / log1p(30,000)     |
| candidate_gap_cp    | centipawn差、0以上          | gap / (gap + 100)               |
| policy_entropy      | 最大entropyで割った正規化値 [0,1] | 1 - entropy                     |
| engine_disagreement | disagreementの正規化値 [0,1] | 1 - disagreement                |
| result_consistency  | 結果との整合度 [0,1]           | その値                             |

探索深さ、nodes、時間、gapは基準値を超えても1を超えないよう飽和します。全ての提供根拠を同じ重みで平均し、uncertainty = 1 - confidence とします。根拠が1件だけでも値が1ならconfidenceは1です。指標の組み合わせによって各指標の実質的な重みは変わり、探索量の複数指標は相関し得ます。正規化済みの入力は利用側で算出し、Scorerは生のentropyやengine差の意味を推測しません。

NaN、無限値、負の実数、正規化範囲外はstd::invalid_argumentで拒否します。根拠がない入力（source ratingのみを含む）は同じく拒否します。全ての変換と集約は固定順・固定式で行い、同じ入力から同じ結果を返します。

## 版の付け方

`ConfidenceScorer::version()` は計算式の版を返し、`DefaultConfidenceScorer` は `kDefaultConfidenceVersion`（"v1"）を返します。`ConfidenceResult::scorer_version` にも同じ版を保存するため、結果だけを見ても計算式を特定できます。式・基準値・指標の意味を変えたら版を上げます。

## 停止判定への接続

Merry Slime（`tools/merry_slime`）は、評価済み候補の探索深さと最善・次点差から本Scorerで確信度を計算し、`InferenceStopPolicy` の確信度停止へ渡します。この接続では、探索深さ・最善次点差・ノード数・成分の食い違いを与えます。政策エントロピーと結果整合度は与えません（#16）。詳細は `doc/ai/tree/MERRY_SLIME_ENGINE_V1.md` の確信度の接続を参照してください。

## v1の基準値

RD 350、depth 8、1,000,000 nodes、30,000 ms、100 cpはv1の正規化基準です。これらは比較可能な0から1の手掛かりを得るための既定値であり、将来の学習品質を保証する閾値ではありません。変更する場合は形式・結果の変化として仕様とテストを同時に更新します。

## 完了確認

kadoka_confidence_scorer_testはgolden値、欠損指標、元入力保持、rating値非依存性、境界外と非有限値の拒否、版（v1）の一致を検査します。
kadoka_shogi_confidence_scorerは通常のC++ビルドへ含まれます。
