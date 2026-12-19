# Doorsへようこそ（Issue #320）の設計と実装状況 v1

- 目的: 名前付き AI「Doorsへようこそ」の設計を、Issue #320 の完了条件ごとに実装箇所・計測・状態で対応づけます。
- 状態: 一部実装（CPU での学習・推論・計測・対局の枠まで。GPU は未確認。完了ではない）
- 最終確認日: 2026-12-18
- 関連: [学習基盤 v1](../training/LEARNING_CORE_V1.md)（tools/learning_core）、[Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)、[AI 構築キュー](../development/AI_BUILD_QUEUE.md)（行 22）

> 要約: Doorsへようこそは、人間が意味を与えた評価関数や駒価値を使わず、盤・持駒・手番の低水準な状態から NN で方策と価値を学ぶ公式 AI です。v1 では、入力の整数トークン化、行動空間と合法マスク、tools/learning_core を使う 3 種類のモデル（ResNet・Transformer・残差 MLP）の学習、直接方策、固定予算の 1 手先読み、ランダム自己対局による学習データ、CPU での計測と対局の枠を実装しました。学習データは「ランダム方策」だけで、強さの根拠になる結果は出ていません。GPU は未確認です。完了条件 17 項目はまだ全部は満たしていません。

本文は日本語が正本です。

## 1. 設計の原則（Issue 本文より）

- 手作りの評価（駒価値、王の安全、機動力、定跡、戦術スコア、記号的評価）を入れない。
- 入力は盤・持駒・手番などの低水準な状態に限る。意味付きの特徴を与えない。
- 合法手判定とゲーム進行は既存のルールエンジンを使ってよい。合法マスクは評価知識ではなく、ゲームの正しさの基盤として扱う。
- 探索を併用する場合は、直接方策（探索なし）と固定予算の探索を併設して比較する。

## 2. 実装の構成

| 層 | 場所 | 役割 |
| --- | --- | --- |
| C++ 符号化 | `tools/doors/include/kadoka/doors/state_encoder.hpp`、`tools/doors/src/state_encoder.cpp` | 盤・持駒・手番のトークン、行動番号、合法マスク |
| C++ コマンド | `tools/doors/src/doors_tool.cpp`（`kadoka_doors_tool`） | `encode`（SFEN を符号化し、合法手と子局面を JSON で返す）、`selfplay`（ランダム自己対局） |
| Python 中核 | `tools/doors/py/doors_ai/core.py` | 平面化、行動の復号、ツールの常駐、直接方策、固定予算探索、Expert I/F |
| Python 学習 | `tools/doors/py/doors_ai/train.py` | 自己対局からシャードを作り、`learning_core.trainer.train` で学習する |
| Python 対局 | `tools/doors/py/doors_ai/play.py` | ランダム・直接方策・固定予算探索の対局（先後を入れ替える） |
| Python 計測 | `tools/doors/py/doors_ai/benchmark.py` | 全構成の学習、検証損失、遅延、パラメータ数、対局を 1 回の実行にまとめる |
| マニフェスト | `tools/doors/manifest/doors_welcome_v1.json` | 公式 AI の構成と状態（重みは含まない） |
| 検査 | `tests/doors_state_encoder_test.cpp`、`tests/doors/doors_pipeline_test.py` | 符号化、データ、学習、直接方策、探索、対局、マニフェスト |

学習器は `tools/learning_core`（PyTorch 既定、GPU 自動、CPU フォールバック。Issue #428）を使います。GPU が使えない時は CPU に戻り、結果の `device` と `gpu_checked` に記録します。

## 3. Issue 完了条件と実装箇所の対応表

| 完了条件（#320） | 実装箇所 | 状態 | 計測・依存・備考 |
| --- | --- | --- | --- |
| 公式 AI manifest | `tools/doors/manifest/doors_welcome_v1.json` | 部分 | 構成と状態を記録。重みは無い。Preset 契約の依存は #302 |
| low-level input representation | `encode_state`、`encode_planes` | 達成 | 駒 one-hot 29 面、持駒 14 面、手番 1 面。履歴は未入力（依存 #217） |
| handcrafted evaluator なしの Pure 構成 | `tools/doors/` に評価関数を置かない | 部分 | 入力と学習器のみ。Pure 2 件の登録は未実施（依存 #317） |
| Direct Policy Mode | `direct_policy_move` | 達成（CPU） | 合法手の中で方策が最大の手を 1 回の順伝播で選ぶ。対局の強さは未確認（下の計測を参照） |
| Policy/Value network | `tools/learning_core/models.py` の ResNet・Transformer・残差 MLP（`ModelSpec` の入力 (44,9,9)、方策 13689） | 達成（CPU） | 価値は tanh の 1 出力。GPU 未確認 |
| multiple architecture benchmark | `benchmark.py`（3 種類 × 3 大きさ = 9 構成） | 達成（CPU） | 結果は下の表 |
| fixed-budget search mode | `fixed_budget_search_move` | 達成（CPU） | 方策の上位 budget 手の子局面だけを価値で評価する 1 手先読み。詰みの子は +1 |
| self-play / dataset training | `selfplay_records`（C++ の `selfplay`）、`build_dataset`、`train_run`、`doors_ai.ei.run_expert_iteration` | 達成（CPU・小規模） | ランダム方策とモデル方策（Expert Iteration）の自己対局を検査（`test_expert_iteration_runs_one_generation`）。大規模学習での強さは未確認（#320 の計測で扱う） |
| scaling benchmark | `SIZE_PRESETS`（tiny・small・standard） | 部分 | 3 大きさのみ計測。large・experimental は未計測（依存 #320） |
| compute / latency / VRAM 計測 | `measure_cost`、`run.json` の `train_seconds` | 部分 | 遅延・時間・パラメータ数を CPU で計測。VRAM は未計測（GPU 未確認）。FLOPs は未計算（依存 #320） |
| GTX1080 Standard | `standard` の大きさ | 未達 | GPU が無い（GPU 未確認）。CPU の計測を GPU の結果として書かない |
| AI Pool / League 登録 | `manifest` の `league` | 未達 | 既存の参加者 Registry（[PARTICIPANT_REGISTRY_V1](PARTICIPANT_REGISTRY_V1.md)）への登録は未実施（依存 #302） |
| historical checkpoints | `historical.json`（各構成のチェックポイントの場所と測定値） | 部分 | 保存と一覧まで。League への登録は未実施（依存 #302） |
| 不気味な種との同条件比較 | 未作成 | 未達 | 依存 #319 |
| `pure_end_to_end_policy_value_v1` | `manifest` の `pure_technique_ids` | 部分 | ID の記録のみ。Technique の登録は未実施（依存 #317） |
| `pure_giant_neural_evaluator_v1` | `manifest` の `pure_technique_ids` | 部分 | ID の記録のみ（依存 #317） |
| 賢者メリースライム Expert I/F | `doors_ai.core.expert_output` | 部分 | 方策・価値・候補順位・遅延を返す。不確実性は None（依存 #320）。#16 への接続は未実施（依存 #16） |

## 4. 入力表現と行動空間

- 入力は `encode_planes` が作る (44, 9, 9) の平坦な行です。面は駒トークン 0〜28 の one-hot 29 面、持駒の枚数 14 面（`HAND_SCALE` = 18 で割る。#320 の初期値）、手番 1 面です。
- マスの並びは (筋-1)×9 + (段-1) です。
- 行動空間は 13689 です。盤上の移動は `(移動元×81 + 移動先)×2 + 成り` の 13122 番、駒打ちは `13122 + 移動先×7 + 持駒番号` の 567 番です。
- 合法マスクは `legal_action_mask`（C++）と `legal` の一覧で行い、合法手以外の方策は選ばれません。

## 5. 学習データ

- データは `kadoka_doors_tool selfplay` が作るランダム方策の自己対局です。
- 方策の目標は合法手の一様分布、価値の目標は自己対局の勝敗（手番側の視点。+1、0、-1）です。
- 最大手数を超えた対局は引き分け（z = 0）です。最大手数は計測では 100 手（#320 の初期値）、既定では 120 手（#320 の初期値）です。
- 1 シャードは 512 行（#320 の初期値）。末尾 10%（#320 の初期値）を検証に使います。
- 学習器の出所（source）は `light_league`（軽量リーグ由来）に置きます。データの出所の正式な扱いは #428 の方針に従います。

## 6. 計測結果（CPU のみ。GPU 未確認）

計測条件: 20 局の自己対局（最大 100 手）、学習 1800 行、検証 200 行、各構成 2 エポック、乱数 seed 320（作業ディレクトリ `benchmark.json`）。

| 種類 | 大きさ | パラメータ数 | 学習秒 | 方策の交差エントロピー | 価値の二乗誤差 | 1 手の中央値（ms） | 256 行の順伝播（行/秒） |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| resnet | tiny | 8,920,942 | 101.8 | 7.618 | 0.003 | 571.7 | 114.9 |
| resnet | small | 8,955,278 | 106.5 | 7.551 | 0.004 | 722.3 | 99.7 |
| resnet | standard | 9,227,214 | 218.7 | 8.072 | 0.005 | 1145.3 | 65.9 |
| transformer | tiny | 4,458,754 | 111.8 | 6.499 | 0.002 | 620.0 | 93.0 |
| transformer | small | 4,480,738 | 113.1 | 6.791 | 0.000 | 861.2 | 112.3 |
| transformer | standard | 4,661,538 | 207.1 | 6.708 | 0.004 | 1945.8 | 59.0 |
| residual_mlp | tiny | 1,134,906 | 44.1 | 8.605 | 0.046 | 182.5 | 394.6 |
| residual_mlp | small | 2,288,890 | 48.3 | 7.215 | 0.143 | 346.0 | 354.5 |
| residual_mlp | standard | 4,959,354 | 135.9 | 7.242 | 0.454 | 622.2 | 136.6 |

- 方策の交差エントロピーは、合法手の一様分布（約 ln 80 ≈ 4.4）よりも大きく、学習は不足しています（2 エポック・1800 行）。
- 価値の二乗誤差が小さいのは、データの z の大半が 0（上限手数での引き分け）だからです。意味のある価値の学習はまだできていません。
- 構成選びは、検証の方策交差エントロピーと価値二乗誤差の和が最小のものにしました。その結果、transformer tiny が選ばれました。
- VRAM と FLOPs は未計測です。学習時間は CPU の時間です。

## 7. 対局の結果（固定条件。CPU のみ）

| 比較 | 局数 | 勝 | 分 | 負 | 得点率 | 1 手の平均（ms） | 評価局面数（平均） |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 直接方策 対 ランダム | 4 | 0 | 4 | 0 | 0.5 | 618.6 | 1.0 |
| 固定予算探索（8） 対 ランダム | 4 | 0 | 4 | 0 | 0.5 | 2147.2 | 8.9 |
| 固定予算探索（8） 対 直接方策 | 4 | 0 | 4 | 0 | 0.5 | 2147.8 | 9.0 |

- 全局が最大手数 100 手で引き分けになりました。この結果は強さの証拠になりません。
- 強さを測るには、最大手数と学習量を増やし、ランダム以外の基準（既存の AI など）を置く必要があります（依存 #320）。
- 探索の 1 手が直接方策より遅いのは、子局面の評価の分です。予算 8 は #320 の初期値です。

## 8. 検証

- C++ の検査: `doors_state_encoder_test`（符号化・先後・持駒・合法マスク・行動番号の一意性・駒打ちの例外）。
- Python の検査: `doors_pipeline_test.py`（平面化、行動の復号、自己対局の整合、データ作成と 1 エポックの学習、直接方策と探索の合法性、対局、マニフェスト）。
- 検査は CPU の torch で動きます。GPU の検査は未実施です（GPU 未確認）。

## 9. 未達と依存

- 完了条件の未達: GTX1080 Standard（GPU 未確認）、AI Pool / League 登録（依存 #302）、不気味な種との比較（依存 #319）。
- 部分: manifest、Pure 2 件（依存 #317）、scaling（large・experimental は依存 #320）、計測（VRAM・FLOPs は GPU 未確認と依存 #320）、historical checkpoints（League 登録は依存 #302）、Expert I/F（#16 への接続は依存 #16）。
- 仮の値（#320）: 持駒の上限 18、盤の大きさの初期値、1 シャードの行数 512、検証割合 10%、最大手数 100 と 120、固定予算 8、大きさの幅・深さ・ヘッド数（tiny・small・standard）、学習のエポック数 2。いずれも #320 の初期値で、実データでの調整は #320 で行います。

## 10. 既存文書との関係

- 本書の対象は #320 の 1 体の AI です。名前なし Technique（#317）の Pure AI は、別の設計書で扱います。
- 公式 AI の配布範囲は `official/LICENSE.md` に従います。本書は重みや学習済みモデルを含みません。
