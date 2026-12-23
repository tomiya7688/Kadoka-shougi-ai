# NFSP / Fictitious Self-Play 系の混合戦略学習（v1）

- 目的: Neural Fictitious Self-Play 系を、best-response 学習と平均戦略学習を分離する混合戦略学習の baseline として導入するための部品と口を定めます。Issue #231 の対象です。
- 状態: 一部実装（純粋部分の補助記憶・平均戦略・混合・供給元の判定をテスト付きで CMake に登録済み）。学習系の実体（ゲーム環境への接続、強化学習器、教師あり学習器）は口のみで、後続です。
- 最終確認日: 2026-12-23
- 親ページ: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)
- 関連: [危険度を重視する探索戦略（最悪ケース・CVaR）（v1）](RISK_SEARCH_STRATEGY_V1.md)（混合戦略とは別の、厳しい側を見る方式）

> **この文書は日本語正本（canonical document）です。**

## 要約

NFSP は、2つの学習器を組み合わせます。強化学習器は最良応答に近い方策を学び、教師あり学習器は過去に選ばれた行動の履歴から平均戦略を学びます。実際の対局では、混合比 eta（anticipatory parameter）で2つの方策を混ぜ、1手ごとに供給元を選びます。この文書は、その中で依存を持たない純粋部分（補助記憶、平均戦略の表、混合、供給元の判定）の仕様と、学習系を接続する口を定めます。

## 思想

- reinforcement learner: current best-response 寄り
- supervised learner: historical average policy
- anticipatory mixing: eta で最良応答と平均戦略を混ぜて行動を決める

Mahjong を第一候補とし、Shogi / Chess / Othello では「平均戦略化が強さ・多様性へ何を与えるか」を研究枠で比較します。

## 範囲

| 区分 | 内容 | 状態 |
| --- | --- | --- |
| 補助記憶（reservoir） | 容量を上限に一様抽出し、重複なしに抽出する | 実装・テスト済み |
| 平均戦略の表 | 情報集合ごとの行動の重み付き頻度から確率を作る（未観測は一様） | 実装・テスト済み |
| anticipatory mixing | sigma = eta * best + (1 - eta) * average を作る | 実装・テスト済み |
| 供給元の判定 | 一様乱数 u が eta 未満なら最良応答、それ以外は平均戦略 | 実装・テスト済み（乱数は呼び出し側が引く） |
| 学習系の口 | GameEnvironment・BestResponseLearner・AveragePolicyLearner の抽象インターフェース | 口のみ（実装は後続） |
| 将棋 Core への環境接続 | GameEnvironment の実装 | 未了（後続。Core の局面・合法手の口に依存） |
| 強化学習器・教師あり学習器の実体 | BestResponseLearner・AveragePolicyLearner の実装 | 未了（後続。学習バックエンドに依存） |

## 構成

- `tools/nfsp/include/kadoka/nfsp/reservoir.hpp`: `ReservoirBuffer<T>`（Algorithm R。header-only の template）
- `tools/nfsp/include/kadoka/nfsp/average_policy.hpp` と `tools/nfsp/src/average_policy.cpp`: `AveragePolicy`
- `tools/nfsp/include/kadoka/nfsp/anticipatory.hpp` と `tools/nfsp/src/anticipatory.cpp`: `mix_policies`、`choose_behavior_source`、`BehaviorSource`
- `tools/nfsp/include/kadoka/nfsp/interfaces.hpp`: `GameEnvironment`、`BestResponseLearner`、`AveragePolicyLearner`（口のみ）
- `tests/nfsp_test.cpp`: 上記の純粋部分のテスト（CMake の `kadoka_nfsp_test`）
- CMake の登録: ライブラリ `kadoka_nfsp`、テスト `kadoka_nfsp_test`

## 方式

### 補助記憶

- 容量未満の間は全件を保持します。i 件目（i が容量を超える時）は確率 capacity / i で既存の1件と置換します。これにより、保持される要素は全追加件から一様になります。
- 抽出は Fisher-Yates の部分シャッフルで、重複なしに行います。件数が保持件数を超える時は全件を返します。
- 乱数は種を指定して作るため、同じ種と同じ入力なら結果は再現します。

### 平均戦略

- 情報集合ごとに、行動の重み付き頻度を積みます。重みは正の有限値です（1 なら頻度平均）。
- 確率は重みの比率です。未観測の情報集合、または累計が0の情報集合は一様分布を返します。これは NFSP の標準の初期値です。
- 合法手数が途中で食い違う観測は拒否します。

### 混合と供給元

- 混合は sigma = eta * best_response + (1 - eta) * average_policy です。eta は [0, 1] に限り、両分布は同じ長さで、有限な非負値の合計が1でなければなりません。
- 供給元は、呼び出し側が引いた [0, 1) の一様乱数 u で決めます。u < eta なら最良応答、それ以外は平均戦略です。乱数を引く処理は、この関数に入れません（純粋性を保つため）。

## 学習系の口

- `GameEnvironment`: 手番、合法手数、情報集合のキー、行動の適用、終局、報酬を定めます。将棋の局面との対応は、Core の接続として後続で与えます。
- `BestResponseLearner`: 情報集合ごとの方策、1遷移の経験の受け渡しを定めます。経験の蓄積は `ReservoirBuffer` を通す想定です。
- `AveragePolicyLearner`: 補助記憶から抽出した（情報集合、合法手数、行動）の組で学習し、方策を返します。
- 口の各関数は、実装が無い間は純粋仮想です。実装は未了で、後続の作業で与えます。

## 規則

- 仮の値・後回しの処理は、同じ行に Issue 番号を書きます（口のコメントの「未実装。#231 の後続」）。
- コメントは `/* */` 形式の JSON 風コメントです。
- 学習の実行、対局による比較、学習結果の評価は、この文書の範囲外です。

## 検査

- `kadoka_nfsp_test` は、補助記憶の容量・一様性（種を変えた 20000 回試行）・再現性、平均戦略の頻度・未観測の一様分布・不正入力の拒否、混合の端点と線形性・不正入力の拒否、供給元の境界と割合を検証します。

## 未解決事項

- 将棋 Core との接続（GameEnvironment の実装）。前提は、局面の手番・合法手・情報集合のキーを Core から取り出せることです。
- 強化学習器（最良応答側）と教師あり学習器（平均戦略側）の実体。前提は学習バックエンドです。
- Mahjong を第一候補とする比較の計画は、環境と学習器が揃った後に決めます。
