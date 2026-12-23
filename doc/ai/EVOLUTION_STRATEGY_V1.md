# Evolution Strategies v1（非微分可能なAI構成の最適化）

- 目的: 勾配が取りにくいFull Engine構成の数値を、進化戦略（Evolution Strategies）で最適化する純粋部分の仕様を定めます。
- 状態: v1 仕様（純粋部分のみ実装。対局評価と Core 接続は未実装）
- 最終確認日: 2026-12-23
- 関連: Issue #249（本文は GitHub の Issue #249 を参照）、Simulated Annealing（#484）の設定の桁

## 要約

構成パラメータを平均と次元ごとの分散で表した探索分布から候補を生成し、適応度の上位の候補で平均と分散を更新します。適応度は呼び出し側の関数で与え、本仕様は対局や Core を使いません。乱数は seed と世代から決まるため、同じ入力は同じ結果になります。

## 対象と範囲

| 区分            | 内容                                            |
| ------------- | --------------------------------------------- |
| 実装する（純粋部分）    | 候補の集団生成（決定的な乱数seed）、適応度による順位付け、平均と分散の更新、世代の反復 |
| 未実装（依存: 対局評価） | 構成（評価関数・探索定数・手順の重み など）を対局で評価する適応度の作成          |
| 未実装（依存: Core） | 最適化した構成を Core や Orchestrator へ接続する処理          |

本文 #249 の「対象」の7項目（evaluation weights、search constants、move ordering weights、Orchestrator thresholds、randomizer、opening selection mixture、specialist routing）は、構成を数値ベクトルへ写す作業を含むため、対局評価の実装時に決めます。本仕様は次元数だけを扱います。

## 設定（EsConfig）

| 項目                     | 既定値  | 意味                                        |
| ---------------------- | ---- | ----------------------------------------- |
| seed                   | 0    | 集団生成の乱数seed                               |
| population_size        | 16   | 1世代の候補数（1以上）                              |
| parent_count           | 4    | 平均と分散の更新に使う上位の親の数（1以上 population_size 以下） |
| generations            | 32   | 世代数の上限（0なら評価せず初期分布を返す）                    |
| initial_sigma          | 0.3  | 初期の標準偏差（全次元共通、0より大きい）                     |
| min_sigma              | 1e-3 | 標準偏差の下限（0より大きい）                           |
| variance_learning_rate | 0.3  | 分散の更新で標本分散を混ぜる割合（0より大きく1以下）               |

既定値は Simulated Annealing（#484）の設定と同じ桁に合わせた値です。仕様が固まっていないため、Issue #249 で確定します（対局評価を実装する時に値を見直します）。

## アルゴリズム

1. 世代 g の分布（平均 m、分散 v の次元ごと）から、候補 x = m + sqrt(v) ⊙ z（z は標準正規）を population_size 個作ります。z は世代ごとの乱数seedから Box-Muller 法で作ります（`std::normal_distribution` は実装系で値が変わるため使いません）。
2. 候補を適応度の大きい順に並べます。同点は番号の小さい方を先にします。
3. 上位 μ（parent_count）個に、重み w_i = ln(μ + 1/2) − ln(i) を正規化したものを付けます（i は順位 1 から）。
4. 新しい平均: m' = Σ w_i x_i。
5. 新しい分散: v' = max((1 − c) v + c Σ w_i (x_i − m)², min_sigma²)。c は variance_learning_rate です。
6. 世代を1つ進めます。

適応度関数が予算切れ（`std::nullopt`）を返した時は、その世代の更新を行わず止めます（停止理由 BudgetExhausted）。

## API

- `make_initial_state`: 初期の平均から世代0の分布を作ります。
- `sample_population`: 世代ごとに決まる乱数で候補を作ります。
- `rank_by_fitness`: 適応度の大きい順の番号を返します。有限でない値は拒否します。
- `update_distribution`: 上位の候補から平均と分散を更新します。
- `run_evolution_strategy`: 上の処理を世代数の上限まで繰り返し、最良候補・評価の回数・世代ごとの最良の記録・最終分布を返します。

すべての関数は範囲外の設定や次元の不一致を `std::invalid_argument` で拒否します。

## 検証

`tests/evolution_strategy_test.cpp`（CTest 名 `kadoka_evolution_strategy_test`）で次を確かめます。

- 範囲外の設定、次元0の初期平均、次元や長さの不一致、有限でない適応度を拒否すること。
- 初期分散が initial_sigma の2乗で、min_sigma の下限へ底上げされること。
- 同じ入力から同じ候補が生成され、世代や seed が変わると候補が変わること。
- 同点の順位が番号順になること。
- 親が1つのとき平均が最良の候補に一致すること。
- 目的関数（負の二乗和）で原点へ収束し、最良の記録が減らず、同じ seed で再現すること。
- 予算切れで更新せず止まり、世代0では評価しないこと。

## 未決事項

- 対局評価の適応度（勝率・robustness・diversity の合成）は未実装です。依存: 対局評価。
- Core や Orchestrator への接続は未実装です。依存: Core。
- 既定値（population_size・parent_count・generations・initial_sigma・min_sigma・variance_learning_rate）の確定は #249 で行います。
