# Preset と個体の重複と差分の照合（#505）

- 目的: [Issue #302](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/302) の技術 Preset と個体を照合し、重複と差分を記録します（[Issue #505](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/505)）。
- 状態: 照合の記録です。実装の変更はありません。
- 最終確認日: 2026-12-28
- 関連: [Preset と公式 AI の契約](../ai/PRESET_CONTRACT_V1.md)、[名前なし手法単体AIの構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)、[監査台帳](AI_AUDIT_LEDGER.md)

## 要約

内蔵カタログの Preset は `alpha-beta` と `mcts-puct` の2件です（`tools/preset_catalog/cli/preset_cli.cpp`）。どちらも Pure 個体と手法が重なりますが、役割が違うため統合しません。Preset は設定つきの部品、Pure 個体は固定した条件の比較基準、公式 AI は目的を持つ個体です。

## 判定の案と理由

| 案                           | 判定   | 理由                                              |
| --------------------------- | ---- | ----------------------------------------------- |
| 同じ手法の Preset と Pure 個体を統合する | 退けます | Preset は利用者が設定を変えられ、比較基準の固定条件が崩れます。             |
| 別々に作り、実装も別にする               | 退けます | 同じ探索の実装が2つになります。                                |
| 実装は共有し、ID と設定と保存先を分ける       | 選びます | Preset 契約の名前空間の分離（`official/` と `users/`）と合います。 |

## 照合表

「未登録」は、内蔵カタログに Preset が無いことを表します。

| #302 の技術             | Preset         | Pure 個体                                                   | 公式 AI の例          | 差分と扱い                                                                         |
| -------------------- | -------------- | --------------------------------------------------------- | ----------------- | ----------------------------------------------------------------------------- |
| Alpha-Beta           | `alpha-beta`   | `pure_alpha_beta`、`pure_minimax`                          | 賢者メリースライムの部品      | Preset は depth 3（軽量）と 8（重い）。Pure の固定条件はこの値に依存させません。Negamax、PVS は preset 扱いです。 |
| MCTS / PUCT          | `mcts-puct`    | `pure_mcts_uct`、`pure_mcts_puct`、`pure_flat_monte_carlo`  | なし                | Preset は PUCT だけです。UCT と Flat Monte Carlo は別の手法で、Preset に含めません。               |
| MuZero / World Model | 未登録（#221）      | `pure_muzero`                                             | まだない世界            | World Model は公式 AI に限らず使えます。                                                  |
| CFR / Deep CFR       | 未登録（#229、#230） | `pure_cfr`                                                | なし                | Deep CFR の Pure 個体は候補にありません。                                                  |
| TD / Policy-Value    | 未登録（#211）      | `pure_td_lambda`、`pure_policy_value`                      | なし                | 学習則（TD）とモデルの形（Policy-Value）は別の軸です。                                            |
| NNUE                 | 未登録（#244）      | `pure_nnue`                                               | 評価器を使う公式 AI       | 重みの出所を Preset と公式 AI で分けます。                                                   |
| Transformer          | 未登録（#245）      | `pure_decision_transformer`、`pure_trajectory_transformer` | なし                | Pure の2つは系列の使い方が違い、Transformer の Preset 1件では表せません。                            |
| Distillation         | 未登録（#241）      | なし                                                        | なし                | 着手手法ではなく学習の部品です。Pure 個体を作りません。                                                |
| Quality-Diversity    | 未登録（#302）      | `pure_quality_diversity`、`pure_novelty_search`            | データ生成の特殊参加者（#500） | 集団を作る手法です。単体の着手では固有の指標を測れないため、Pure 側の条件に集団の指標を含めます。                           |
| confidence routing   | 未登録（#302）      | なし                                                        | 複数部品の公式 AI        | 部品を選ぶ部品です。単独では指せないため、Pure 個体を作りません。                                           |

## 残り

- 未登録の Preset は、表の Issue で追加します。登録した時は、この表を更新します（#302）。
- 公式 AI の列は例です。公式 AI の全件の照合は、[監査台帳](AI_AUDIT_LEDGER.md) の未監査の個体の監査で行います（#505）。
