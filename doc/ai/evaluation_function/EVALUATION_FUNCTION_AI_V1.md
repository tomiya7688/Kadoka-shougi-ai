# 評価関数型AI v1

- 目的: 学習を使わない「手作り評価 + 強化探索 + 信頼度つき時間管理」の基準AIと、評価関数学習型との境界を定めます。
- 状態: v1 仕様（実装済み）。対局アプリと USI エンジンへの接続は未接続です。
- 最終確認日: 2026-12-28

## 要約

評価関数型AI（`EvaluationFunctionEngine`）は、[手作り評価](HANDCRAFTED_EVALUATOR_V1.md)、[αβ探索](../tree/ALPHA_BETA_SEARCH_V1.md)の強化機能（置換表・静止探索・千日手）、[Search Confidence](SEARCH_CONFIDENCE_V1.md)、[時間管理](ADAPTIVE_TIME_MANAGER_V1.md)を組み合わせます。簡単な局面では早く返し、最善手が安定しない局面では上限まで読みます。

## 評価関数学習型との境界

| 項目     | 評価関数型（本仕様）          | 評価関数学習型                   |
| ------ | ------------------- | ------------------------- |
| 重みの正本  | コード内の固定値（手作り）       | 学習済みモデル                   |
| 学習済み評価 | 読み込まない              | 必須                        |
| 強さの主要因 | 探索・評価の特徴・時間管理       | 学習データと学習器                 |
| 共有する部分 | 探索器と `Evaluator` 境界 | 同じ探索器へ `Evaluator` を差し替える |
| 別の責務   | なし                  | データセット・最適化                |

強化探索は `AlphaBetaSearch` の設定なので、評価関数型の専用品ではありません。

## 構成と接続

| 部品                                  | 場所                                |
| ----------------------------------- | --------------------------------- |
| `AlphaBetaSearch`                   | `tools/alpha_beta`                |
| `HandcraftedEvaluator`              | `tools/handcrafted_evaluator`     |
| `score_search_confidence`           | `tools/search_confidence`         |
| `EvaluationFunctionEngine`・Registry | `tools/search_time_manager`       |
| 対局ベンチマーク                            | `tools/evaluation_function_bench` |

- `register_participant` は、重み・置換表・静止探索の設定を `search_config_hash`、時間管理の設定を `time_control_config_hash` にして、Participant Registry へ登録します。
- `register_model` は、重みの SHA-256 を持つ同梱モデル（`model_type=handcrafted_weights`）を Model Registry へ登録します。

## 未接続

- USI エンジン（`kadoka_usi_engine`）と AI パッケージから `EvaluationFunctionEngine` を選ぶ口は未接続です（Issue #206 の実装順 13）。

## テストとベンチマーク

- `kadoka_evaluation_function_ai_test` は、置換表の有無で点が同じこと、固定深さの再現性、静止探索、詰みの距離、外部停止と未完了 iteration の破棄、千日手、評価の内訳、時間上限の超過 0、Registry 登録を確かめます。
- `kadoka_evaluation_function_bench` は、同じ序盤（seed で決めた 4 手）を先後入れ替えて指し、160 手で引き分けにします。`strength <組数> <ノード数>` は手作り評価 + 強化探索と駒の価値 + 従来の探索を固定ノードで比べます。`time <組数> <基準ms>` は信頼度つきと固定時間を比べます。持ち時間は両者とも基準 ms × 80 で、固定時間は 1 手を基準 ms、信頼度つきは上限を 3 倍にして soft の割合を 1/3 にします。

## ベンチマーク結果

BENCH_RESULT
