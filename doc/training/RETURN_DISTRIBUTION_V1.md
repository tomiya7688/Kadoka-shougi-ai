# 結果分布（Return Distribution）の表現・危険度の選択・経験からの更新（v1）

- 目的: 1局の結果（勝敗・得点・順位など）を、期待値だけでなく分布として表し、同じ期待値でも安定勝ちと高リスクの逆転狙いを区別する `kadoka::return_distribution` の v1 仕様を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。学習器・Orchestrator・Opponent Exploit Router への接続は未実装です（依存: #211、#213、#243）。
- 最終確認日: 2026-12-23
- 関連文書: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)、[危険度を重視する探索戦略（最悪ケース・CVaR）（v1）](RISK_SEARCH_STRATEGY_V1.md)、[リーグ多様性メトリクス](../specifications/LEAGUE_DIVERSITY_METRICS.md)
- Issue: #260（親 #205）

> **この文書は日本語正本（canonical document）です。**

## 要約

期待値だけでは、「どの結果も同じ確率で起きる局面」と「ほぼ確実に引き分けになる局面」を区別できません。この v1 は、結果を有限個の値と確率の組（`ReturnDistribution`）で表します。危険度の好み（`RiskPreference`）は分散に掛ける重みとして表し、効用 `mean - variance_weight * variance` で候補を選びます。重みが0なら平均だけを見る中立、正なら安定を好み、負なら分散の大きい逆転を狙います。対局結果は `OutcomeTable` に文脈（局面などの番号）ごとに数えておき、疑似回数を足した事後平均として分布を予測します。純粋な計算だけで、乱数や外部状態に依存しません。

## 範囲

- 対象: 分布の検証、期待値・分散・下側期待値（CVaR）、危険度の好みによる候補選択、文脈ごとの結果の回数からの分布予測。
- 対象外: 分布を予測する学習モデル（ニューラルネットなど）、盤面からの文脈の作り方、ゲーム別の結果の定義（Mahjong の放銃・順位、Tetris の score と survival など）、保存形式。

## 型と関数（v1）

| 名前 | 種類 | 役割 |
| --- | --- | --- |
| `ReturnDistribution` | 構造体 | `support`（結果値）と `probabilities`（確率）の組。確率は0以上で合計1 |
| `RiskPreference` | 構造体 | `variance_weight`（分散の重み）。0は中立、正は安定、負は逆転 |
| `validate_distribution` | 関数 | 個数・有限性・確率の範囲・合計1を検査する |
| `mean` / `variance` | 関数 | 期待値と分散を返す |
| `lower_tail_mean` | 関数 | 最も悪い `alpha` の割合の平均（CVaR）を返す。`alpha = 1` は期待値と同じ |
| `utility` | 関数 | 好みに応じた効用 `mean - variance_weight * variance` を返す |
| `select_by_preference` | 関数 | 効用が最大の候補の番号を返す。同じ効用は番号の小さい候補。候補が無ければ `nullopt` |
| `OutcomeTable` | クラス | 文脈ごとの結果の回数を `observe` で増やし、`predict` で分布を返す |

`OutcomeTable` の `predict` は、結果値 `i` の確率を `(疑似回数 + 観測重み_i) / (K * 疑似回数 + 観測重みの合計)` とします（K は結果値の個数）。観測の無い文脈は一様分布になります。疑似回数は利用側が必ず指定し、既定値は持ちません。

## 決めた値と根拠

- 確率の合計の許容誤差は `1e-9` です。倍精度の丸め誤差より十分大きく、合計が1でない分布を通さない小ささにしました。
- 好みの既定値は `variance_weight = 0`（平均だけを見る）です。危険度を見ない場合を既定にし、利用側が明示的に安定や逆転を選ぶようにしました。
- 疑似回数に既定値を置かない理由は、観測量と結果の尺度によって適切な値が変わるためです。

## テスト

- テスト: `tests/return_distribution_test.cpp`（CTest 名 `kadoka_return_distribution_test`）。
- 確認すること: 期待値が同じで分散が違う分布を区別すること、好みの符号と大きさで選択が変わること、CVaR の値（値の並びに依らない）、不正な入力（個数違い、負の確率、合計違い、非有限値、範囲外の alpha・重み・番号）の拒否、観測の無い文脈が一様分布になること、対局結果の更新で安定型と逆転型の選択が分かれること。

## 未実装（依存）

- 学習器への接続（依存: #211 の共通 Trainer）。分布を予測する学習モデルは未実装です。
- Orchestrator と Opponent Exploit Router での利用（依存: #213、#243）。`select_by_preference` を呼ぶ接続は未実装です。
- ゲーム別の結果定義（Mahjong の放銃と順位、Tetris の score と survival、Shougi・Chess・Othello の draw と win と loss の calibration）は未実装です。
- 分布の保存と再開（依存: [学習 Checkpoint](TRAINING_CHECKPOINT_V1.md) への接続）は未実装です。

## 仕様不足（#260）

Issue #260 の本文には完了条件が無く、次の点は本文から決められませんでした。v1 では推測で決めず、次の項目を未決のままにしています。

- 完了条件の数と内容: 本文は目的と応用だけです。`doc/ai_catalog` の [x] は、v1 の範囲（分布の表現と選択）だけを数えています。
- 危険度の好みの形: 分散の重みだけか、CVaR の alpha など複数の好みを組み合わせるかは未定です。v1 は分散の重みだけです。
- ゲーム別の結果の値と単位: Mahjong の放銃・順位、Tetris の score と survival、Shougi・Chess・Othello の draw・win・loss を、どの数値で表すか未定です。
- 予測モデルの形と接続 I/F: 分布を予測する学習モデルの種類と、Trainer・Orchestrator への接続の形は未定です（依存: #211、#213、#243）。
- 疑似回数の既定値: 本文に無いため、利用側が必ず指定する形にしています。
