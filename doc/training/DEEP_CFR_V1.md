# Deep CFR / Neural Regret Approximation（v1）

- 目的: 不完全情報ゲーム（Mahjong 研究系）で、CFR の後悔と平均戦略を NN で近似する Deep CFR の部品の仕様を定めます。Issue #230 の対象です。
- 状態: 一部実装（純粋部分と口のみ。学習の実行とゲーム環境への接続は未実装）。
- 最終確認日: 2026-12-23
- 関連: [後悔を最小化する選択（Minimax Regret）（v1）](MINIMAX_REGRET_V1.md)（後悔を使う別系統の方式）。Issue #205（CFR family）の一部です。

> **この文書は日本語正本（canonical document）です。**

## 要約

Deep CFR は、CFR の反復で作る後悔（regret）と平均戦略を、情報集合ごとの表（tabular）の代わりに NN で近似します。手作業の抽象化への依存を減らすことが狙いです（Brown et al., ICML 2019）。

本 v1 では、式どおりに計算する純粋部分を `kadoka::deep_cfr` に実装しました。対象は regret matching、反実仮想後悔の累積、重み付き平均戦略（linear averaging の重み t）、reservoir サンプリング（Algorithm R）です。学習器（advantage・strategy の NN）とゲーム環境（Mahjong の情報集合）への接続は、口（インターフェース）だけを定義しました。

## 範囲

### 実装済み（テスト付き）

| 部品 | 関数・型 | 内容 |
| --- | --- | --- |
| regret matching | `regret_matching` | 正の後悔に比例する戦略。正の後悔が無ければ一様 |
| 後悔の累積 | `add_regret` | `R(a) += reach * (v(a) - v_node)` |
| 期待価値 | `expected_value` | `sum_a sigma(a) v(a)` |
| 重み付き平均戦略 | `add_strategy` / `average_strategy` | `S(a) += t * sigma(a)`、正規化。累積0なら一様 |
| 反復の重み | `linear_iteration_weight` | 反復番号 t を重みにする（1以上） |
| reservoir | `ReservoirSampler<T>` | 固定容量の一様な無作為保持。seed で再現する |

テストは `tests/deep_cfr_test.cpp` にあります。じゃんけんの自己対戦（両者が regret matching と重み付き平均戦略を使う）で、平均戦略が各 1/3 に収束することを確かめます。

### 口のみ（未実装）

| 口 | 役割 | 待っている前提 |
| --- | --- | --- |
| `AdvantageModel` | 特徴から行動ごとの値を予測し、教師データで学習する | NN バックエンドの学習器（main に無い） |
| `DeepCfrGameAdapter` | 情報集合の特徴化、特徴長・行動数を与える | Mahjong 環境（main に無い） |
| `TrainingSample` | 学習器へ渡す1件（特徴・目標値・重み t） | 上の2つの実装 |

## 前提の状態

- Mahjong 研究系の環境は main にありません。マージャンを扱うソースは無く、情報集合・公開/私的観測・偶然事象を与える仕組みが未実装です。このため `DeepCfrGameAdapter` は口だけです。
- NN 学習器（advantage・strategy ネットワーク、学習の実行）は main にありません。`AdvantageModel` は口だけです。
- reservoir の容量・反復数・学習の回数などの既定値は、学習器と環境が決まってから定めます。v1 の関数は引数で受け取るだけで、既定値を持ちません。
- 「explicit abstraction baseline との比較」と「opponent-model 統合（別 variant）」は、環境と学習器の後の作業です。

## 完了条件の状態

| 完了条件（Issue #230） | 状態 |
| --- | --- |
| advantage / regret network | 口のみ（`AdvantageModel`） |
| strategy network | 口のみ（`AdvantageModel` を strategy にも使う想定。別の口は未定） |
| reservoir / replay sampling | 実装済み（`ReservoirSampler`）。replay の運用は未実装 |
| explicit abstraction baseline との比較 | 未実装（環境と学習器が前提） |
| opponent-model 統合 | 未実装（別 variant） |
| 小規模ルールから段階検証 | 未実装（小規模ゲームの環境が前提） |

## 補足

- 情報集合のキーは環境が決める不透明な文字列です。特徴化は環境側で、公開情報と自分の私的情報だけから作ります。
- 反復の重みは linear averaging の t です。他の重み方式を比べる場合は、別の関数として追加します。
