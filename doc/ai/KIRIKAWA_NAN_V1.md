# 桐川南 v1 探索連動型評価関数学習（Issue #439）

## 要約

- 目的: Bonanza Method 系の探索連動型評価関数学習を、線形評価と比較損失の数式部品から段階的に作るための親ページです。
- 状態: 部分実装（数式部品と固定 PV 上の全件勾配降下まで。探索・棋譜・checkpoint・昇格は未着手または仕様不足）
- 最終確認日: 2026-12-25
- 関連文書: [全体設計の目次](../README.md)、[酒酔いアメーバ v1](SAKEYOI_AMEBA_V1.md)（評価・探索の既存 AI の例）、[Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md)（サンプリングの既存設計）

## 範囲と対象外

- 範囲: 線形評価 E(s)=w・phi(s) の疎特徴、差分更新、pairwise softplus 損失、固定 PV 末端の勾配、L2 項、境界種別による探索値の大小判定。
- 対象外: 局面・棋譜の読込、探索（PV の再生成）、TrainingSample の確定、KPP/KKP の特徴定義、checkpoint、Champion 昇格。これらは下の「未解決事項」に書きます。
- 本ページは Issue #439 の本文（設計提案）を正本とし、本文と食い違う場合は Issue を優先します。

## 構成

| 部品 | 場所 | 役割 |
| ---- | ---- | ---- |
| `kadoka::linear_eval` ヘッダ | `tools/linear_eval/include/kadoka/linear_eval/linear_eval.hpp` | 公開型と関数の宣言。各宣言の直前に JSON 風コメントを置きます。 |
| 実装 | `tools/linear_eval/src/linear_eval.cpp` | 内積、差分更新、損失、勾配、学習器の本体。 |
| 試験 | `tests/kadoka_linear_eval_test.cpp` | 合成データによる数式と更新式の検証。 |
| CMake 登録 | `CMakeLists.txt`（`kadoka_shogi_linear_eval`、`kadoka_linear_eval_test`） | ライブラリと試験の登録。 |

## 線形評価と差分更新

- `LinearEvaluator` は重み w と疎特徴 phi(s) の内積 E(s)=w・phi(s) を返します。特徴は（添字, 値）の組で、同じ添字の重複は拒否します。
- `IncrementalLinearScore` は特徴の追加と削除を差分で反映します。`full_recompute` は全件計算で、差分の誤差検査に使います。重みを変えた後は `recompute` で評価値を作り直します。

## 探索連動学習の数式部品

教師手 a* と代替手 a の PV 末端の評価値 V(a*)、V(a) について、次を使います。

- 損失: L = softplus((V(a)-V(a*))/tau)（`pairwise_softplus_loss`）。数値的に安定な形で計算します。
- 勾配: dL/dw = sigmoid(d)/tau × (phi(a)-phi(a*))（`accumulate_pairwise_gradient`）。d は (V(a)-V(a*))/tau です。
- 正則化: R(w)=0.5×||w||^2 の値と勾配 lambda×w（`add_l2_regularization`）。
- 固定 PV の全件勾配降下（`train_fixed_pairs`）: 各エポックで全組の勾配と L2 項を平均し、重み -= learning_rate × 勾配で更新します。各エポック前の目的値を返します。PV の再探索は行いません。

これは Issue #439 の「PV 固定区間では末端特徴差で勾配を近似する」部分の実装です。Issue の損失式は現代的比較損失の例であり、原 Bonanza の厳密な目的式とは断定していません。

## 探索値の大小判定

探索値は根側視点に統一した値と境界種別（`BoundKind`）の組で表します。

| 種別 | 真の値の区間 | 意味 |
| ---- | ----------- | ---- |
| Exact | [v, v] | 正確値 |
| Lower | [v, +inf) | 下界（fail-high 相当） |
| Upper | (-inf, v] | 上界（fail-low 相当） |

`judge_search_order` は両区間の位置関係から次のいずれかを返します。

- `TeacherHigher`: 教師区間の下端が代替区間の上端より大きい。
- `AlternativeHigher`: 代替区間の下端が教師区間の上端より大きい。
- `Undecided`: 上記以外。同点の正確値同士もここに入ります。

学習では `Undecided` の比較を正例・負例に使わない方針です。保留するか重みを下げるかは未決定です（下の未解決事項）。

## 試験と検証

試験は次の観点を含みます（`tests/kadoka_linear_eval_test.cpp`）。

- 内積と差分更新の結果が全件再計算と一致すること。
- 損失と勾配が有限差分と一致すること。
- 同じ特徴の組で勾配が 0 になること、役割を入れ替えると更新の符号が反転すること。
- 固定 PV の学習で目的値が単調に減り、教師手の特徴の重みが増えること。
- L2 項の値と勾配。
- 境界種別による大小判定の確定と保留。
- 不正な入力（空の組、学習率 0、非有限値、範囲外の添字、重複）の拒否。

実行例（一時ディレクトリで行い、作業場には生成物を残しません）:

```text
g++ -std=c++17 -Wall -Wextra -Werror -O1 -Itools/linear_eval/include tools/linear_eval/src/linear_eval.cpp tests/kadoka_linear_eval_test.cpp -o <一時ディレクトリ>/t
<一時ディレクトリ>/t
```

## 実装順序の状態（Issue #439 の checklist）

| 項目 | 状態 | 根拠・不足 |
| ---- | ---- | ---------- |
| 原論文・公開ソース・ライセンス・特徴と目的関数の版を確認し研究登録 | 未着手 | 外部資料の確認が必要です（仕様不足 #439）。 |
| 線形特徴評価器・差分更新・固定探索 baseline | 部分 | 評価器と差分更新は実装済みです。固定探索 baseline は Core（#217）の探索接続が必要で、仕様不足（#439）です。 |
| 教師棋譜と候補 PV 抽出器・比較学習 trainer | 部分 | 固定 PV 上の trainer は実装済みです。棋譜読込と PV 抽出は未着手です。 |
| 再探索学習 runner・checkpoint・データ分離 | 未着手 | 探索の接続と checkpoint 形式が未決定です（仕様不足 #439）。 |
| KPP/KKP 拡張・速度最適化・ablation | 未着手 | 特徴定義の版が未確定です（仕様不足 #439）。 |
| Champion 昇格・rollback・リーグ登録 | 未着手 | 閾値は pilot 後に固定する方針です（仕様不足 #439）。 |

## 未解決事項

- 仕様不足（#439）: 詰み値の扱い（通常評価の回帰対象から外す規則と詰み値の定数）。
- 仕様不足（#439）: 探索が不十分な候補の扱い（保留か重み低下か、重みの値）。
- 仕様不足（#439）: trust region の制限値と、再探索時の順位反転率の閾値。
- 仕様不足（#439）: 量子化の方式と、量子化前後の順位差の許容値。
- 承認待ち（#498）: `TrainingSample` の内部型。Issue の v3 は「承認前に実装しない」としているため、本ページでは実装していません。
- 仮の値（#439）: `FixedPairTrainingConfig` の既定値（tau=1.0、learning_rate=0.1、lambda=0.0、epochs=10）は暫定の初期値で、pilot 実験で定めます。

## 次に必要な作業

1. 原資料と特徴定義の版を確定し、研究登録を行う（#439）。
2. Core（#217）の探索接続を決め、固定探索 baseline を作る（#439）。
3. 棋譜由来の教師データと PV 抽出器を、データ分離の規則と一緒に設計する（#439）。
