# 桐川南 線形評価と探索連動学習の数式部品 v1

## 要約

- 目的: 桐川南（Issue #439）の線形評価 E(s)=w・phi(s) と、探索連動学習の pairwise softplus 損失・勾配・L2 項・勾配降下の一手を、局面・探索・教師データに依存しない数式部品として提供します。
- 状態: 部分実装（数式部品のみ。探索連動の学習 runner、特徴定義、教師データ、昇格は未実装）
- 最終確認日: 2026-12-26
- 親ページ: [設計書の目次](../README.md)
- 関連機能・ADR: 桐川南 Issue #439（全体の設計提案）、[学習 Checkpoint 仕様](../training/TRAINING_CHECKPOINT_V1.md)

## 背景と範囲

- 解決する問題: 探索連動学習の中核となる数式（スコア、差分更新、損失、勾配）を、探索や局面表現と切り離して検証可能にする必要があります。
- 対象: `tools/linear_eval/` の疎特徴評価器、差分更新、損失と勾配、L2 項、勾配降下の一手。
- 対象外: 局面からの特徴抽出（KPP/KKP 含む）、教師棋譜の読み込み、候補 PV の探索、再探索 runner、checkpoint の保存、Champion 昇格。これらは後続の作業です（下の「未実装」を参照）。

## 要件

- 利用者が達成すること: 疎特徴の線形評価を差分で更新し、教師手と代替手の評価差から重みを学習する式を、探索なしで単体試験できること。
- 機能要件:
  - 疎特徴（index と value の組）の内積で評価値を返す。
  - 特徴の追加と削除を差分で反映し、全再計算と一致することを確かめられる。
  - pairwise softplus 損失 L=softplus((V(a)-V(a*))/tau) と、その重みに対する勾配を有限差分と一致させる。
  - L2 項 R(w)=0.5*||w||^2 とその勾配 lambda*w を返す。
  - 勾配降下の一手 w ← w − learning_rate * gradient を行う。
- 品質要件・制約:
  - 不正な入力（非有限値、負の温度、個数違い、添字の範囲外や重複）は例外で拒否する。
  - 標準ライブラリのみに依存する。
- 前提条件: 評価値の視点（根側視点）は呼び出し側が統一して渡す。

## 設計

- 構成要素と責務:
  - `LinearEvaluator`: 重み w を持ち、疎特徴との内積と重みの増分更新を行う。
  - `IncrementalLinearScore`: 疎特徴の追加と削除を差分で反映し、評価値を更新する。
  - `pairwise_softplus_loss` / `accumulate_pairwise_gradient`: 教師手と代替手の損失と勾配を求める。
  - `add_l2_regularization`: L2 項の値と勾配を求める。
  - `apply_gradient_step`: 勾配から重みを一手更新する。
- データ形式・状態:
  - `SparseFeatureEntry { index, value }` の一覧を1局面の疎特徴とする。同じ呼び出し内で index を重複させない。
  - 重みは `double` の配列で、個数は評価器の生成時に決める。
- 入力・出力・エラー: 各関数の宣言直前の JSON 風コメントに、引数・戻り値・エラーを書いています（`tools/linear_eval/include/kadoka/linear_eval/linear_eval.hpp`）。
- 権限・セキュリティ: 外部入力を扱わず、ファイルも読まない。
- 代替案と採用理由:
  - 探索や Core の局面型に直接結び付ける案は、数式の単体試験ができなくなるため採用しない。数式を先に分離する。
  - 学習率、温度 tau、係数 lambda に既定値は置かない。値の根拠が本文にないため、呼び出し側が指定する。テスト中の値は「仮の値（#439）」と同じ行に書く。

## 動作フロー

探索連動学習の1更新は、次の順で数式部品を使います（後続の runner が担う部分は点線で示す）。

```mermaid
flowchart LR
    A[教師手と代替手の疎特徴] --> B[LinearEvaluator: 評価値 V]
    B --> C[pairwise_softplus_loss: 損失]
    C --> D[accumulate_pairwise_gradient: 勾配]
    D --> E[add_l2_regularization: L2 の値と勾配]
    E --> F[apply_gradient_step: 重みを一手更新]
    F -.-> G[再探索 runner（未実装）]
```

- A: 疎特徴の入力。B: 重みとの内積で評価値を求める。C と D: 損失と勾配。E: 正則化を勾配へ加える。F: 重みを更新する。G: 更新後の再探索は未実装。

## インターフェース

- 呼び出し元 / 呼び出し先: 呼び出し元は後続の trainer（未実装）。呼び出し先は標準ライブラリのみ。
- API・イベント・永続化: 永続化はしない。CMake では `kadoka_shogi_linear_eval`（ライブラリ）と `kadoka_linear_eval_test`（試験）を登録している。
- 互換性: 既存の Engine、SearchRequest、TrainingSample には依存しない。

## 失敗時・運用

- 失敗パターンと復旧: 不正な入力は `std::invalid_argument` で拒否する。呼び出し側は例外を捕まえ、その更新を取り消す。
- ログ・監視: この部品は出力を持たない。
- 移行・ロールバック: 新しい部品なので、既存の機能への影響はない。

## 検証

- 正常系: 疎特徴の内積、差分更新と全再計算の一致、損失の値、勾配の有限差分一致、L2 項、勾配降下の一手（`test_gradient_step`）。
- 異常系: 学習率 0 と負、勾配の個数違い、NaN の勾配、負の lambda、負の温度を拒否すること。
- 性能・セキュリティ: 差分更新は特徴数に比例する。計測は後続の作業で行う。
- 完了条件（この版）: `kadoka_linear_eval_test` が成功すること。

## 未実装（依存を明記）

| 項目 | 状態 | 依存 |
| --- | --- | --- |
| 原論文・公開ソース・ライセンスの確認と研究登録 | 未実装 | 原資料の確認（外部接続なし） |
| 局面からの特徴抽出（KPP/KKP を含む） | 未実装 | #217（Core の局面と履歴） |
| 教師棋譜の読み込みと候補 PV 抽出器 | 未実装 | #217（Core）、#498（TrainingSample） |
| 固定探索 baseline と PV 再探索 | 未実装 | #217（Core の探索要求と結果） |
| trust region による更新幅の制限 | 未実装 | #217（PV 再探索） |
| 学習率・tau・lambda の既定値 | 未決（仮の値（#439）） | 比較実験の結果（#439） |
| 再探索学習 runner と checkpoint | 未実装 | 上の PV 抽出、[学習 Checkpoint 仕様](../training/TRAINING_CHECKPOINT_V1.md) |
| 対局単位の学習・選抜・holdout 分割 | 未実装 | #498（教師と局面の分離） |
| Champion 昇格と rollback | 未実装 | 競技個体 Registry（[PARTICIPANT_REGISTRY_V1](PARTICIPANT_REGISTRY_V1.md)） |

## 関連資料

- 実装: `tools/linear_eval/include/kadoka/linear_eval/linear_eval.hpp`、`tools/linear_eval/src/linear_eval.cpp`
- 試験: `tests/kadoka_linear_eval_test.cpp`（CMake の `kadoka_linear_eval_test`）
- 関連 Issue: #439（桐川南）、#217（Core）、#498（TrainingSample 契約）
