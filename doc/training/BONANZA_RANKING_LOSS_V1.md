# 探索連動型の順位損失 v1（桐川南 #439）

- 目的: 桐川南（#439）の探索連動型学習のうち、Core・探索・棋譜に依存しない純粋な数式部分の仕様を定めます。
- 状態: 現行（v1。純粋部分のみ実装。依存部分は未実装）
- 最終確認日: 2026-12-23

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

教師手 a\* と代替手 a の根側評価 V(a\*)、V(a) から、教師手が高く評価されるための順位損失 `softplus((V(a) - V(a*)) / tau)` を求めます。線形評価 `E(w, phi) = w・phi` の重みに対する勾配は、教師手と代替手の葉の特徴差で表せます。この式と勾配を、標準ライブラリだけの純粋関数として `tools/bonanza_ranking` に実装しました。L2係数の既定値は既存の学習レシピに合わせ、tau は評価値の単位が未確定のため 1 とします。Core・探索・教師データ・対局評価に依存する部分は、下の「未実装」に書きます。

## 実装範囲（v1）

- 実装場所: `tools/bonanza_ranking/include/kadoka/bonanza_ranking/ranking_loss.hpp` と `tools/bonanza_ranking/src/ranking_loss.cpp`（CMake の `kadoka_shogi_bonanza_ranking`）
- テスト: `tests/bonanza_ranking_test.cpp`（CTest の `kadoka_bonanza_ranking_test`）
- 関数:
  - `softplus(x)`、`sigmoid(x)`: 溢れない式で計算します。
  - `pairwise_ranking_loss(V(a*), V(a), tau)`: `softplus((V(a) - V(a*)) / tau)` を返します。教師手が高いほど小さくなります。
  - `pairwise_slope(V(a*), V(a), tau)`: 代替手側の勾配係数 `sigmoid((V(a) - V(a*)) / tau) / tau` を返します。教師手側はこの負数です。
  - `linear_evaluate(w, phi)`: 線形評価の内積です。
  - `pairwise_objective(w, phi_t, phi_a, tau, l2)`: `softplus((w・(phi_a - phi_t)) / tau) + (l2 / 2) |w|^2` を返します。
  - `pairwise_weight_gradient(w, phi_t, phi_a, tau, l2)`: 上の目的関数の重みに対する勾配 `sigmoid(z) / tau * (phi_a - phi_t) + l2 * w` を返します。PV固定区間の末端特徴差による近似勾配として使います。
- 入力の検査: tau は有限かつ正、l2 は有限かつ0以上、評価値と特徴は有限、長さは重みと同じであることを求めます。違えば `std::invalid_argument` を送出します。

## 既定値と根拠

| 名前            | 既定値  | 根拠（#439）                                                                                                   |
| ------------- | ---- | ---------------------------------------------------------------------------------------------------------- |
| `kDefaultTau` | 1.0  | 評価値の単位は未確定です。単位を1とし、学習の実測で校正します（#439）。                                                                     |
| `kDefaultL2`  | 1e-4 | 既存の学習レシピの `weight_decay` 既定値 1e-4 に合わせます（`tools/training_recipe/src/training_template_registry.cpp`。#439）。 |

R(w) は (1/2)|w|^2 と定めます。損失の形は本文の現代的比較損失の例に従い、原Bonanzaの厳密な目的式とは断定しません。

## 検証

- softplus と sigmoid の既知値、大きい値・小さい値での有限性と非有限入力の拒否を確かめます。
- 順位損失が教師手の評価に対して単調であり、代替手側の勾配係数が数値微分と一致することを確かめます。
- 重みの勾配が目的関数の中心差分と一致し、小さい勾配降下で目的関数が下がることを確かめます。
- 教師と代替の役割を入れ替えた時の符号を確かめます。
- 既定値（tau = 1、l2 = 1e-4）と、長さの違い・負の tau・負の l2 の拒否を確かめます。

## 未実装（依存）

次の部分は、依存先が無いため実装しません。実装しないのは、依存先の仕様が未確定だからです。

- 合法手・履歴・終局判定を使う部分: Core（#217）に依存します。
- 教師手 PV と代替 PV の抽出、同一探索条件での葉評価、再探索: 探索（#439 の実戦探索節と #217）に依存します。
- 教師データ 1 件の構造（TrainingSample 相当）と、教師の強さ・出所・信頼度の記録: 内部型は設計上「承認前に実装しない」とされています（#498）。
- 教師棋譜の収集、対局単位の分割、教師漏洩の防止: 学習データの仕様（`doc/training/TRAINING_DATA_SOURCES_V1.md`）と、対局評価に依存します。
- 再探索学習 runner、checkpoint、Registry・Engine への接続: 学習サイクルと対局評価に依存します。
- KPP/KKP 等の拡張特徴、疎特徴の索引と差分更新: 特徴定義の版が確定してから実装します。
- 昇格判定、固定時間・固定ノードの対局評価: 対局評価に依存します。

## 関連

- 元の Issue: [#439](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/439)
- 教師データの出所: [教師データの出所と過学習の防止 v1](TRAINING_DATA_SOURCES_V1.md)
