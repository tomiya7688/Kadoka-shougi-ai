# まだない世界 World Model 学習（段階2・項目1）

- 状態: 段階2項目1の設計（学習済み World Model 本体の学習基盤）
- 最終確認日: 2026-12-22
- 対象Issue: [#301 まだない世界](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/301)（親: #205）
- 関連文書: [World Model Planner v1（段階1）](WORLD_MODEL_PLANNER_V1.md)、[欠落リスト（mada-nai）](../development/gap_lists/mada-nai.md)、[学習基盤（learning_core）](../../tools/learning_core/)

## 要約

本書は、まだない世界の学習済み World Model 本体（representation・dynamics・prediction）と、その学習器を定めます。学習器は `tools/world_model_planning/learning/` に置き、既存の共通学習基盤 `tools/learning_core` の device 選択（GPU があれば GPU、無ければ CPU）を使います。学習データは JSON Lines の固定形式で受け取ります。Core 盤面からの学習データ作成は #217 の完了が前提のため、本書では扱いません。

## 承認

承認: 主担当 / 承認日: 2026-12-22

## 学習基盤の選択（承認手順の記録）

| 項目       | 決定                                                          | 理由                                                             |
| -------- | ----------------------------------------------------------- | -------------------------------------------------------------- |
| 深層学習の枠組み | PyTorch（既存の `tools/learning_core` が使う torch をそのまま使う）        | 学習基盤は既に repo にある。新しい OSS は導入しない                                |
| デバイス     | `learning_core.device.resolve_device("auto")`。GPU が無ければ CPU | 本環境は CPU のみ（torch 2.16 CPU 版、GPU 無し）。GPU がある環境では同じコードが GPU を使う |
| 新規の外部依存  | 無し                                                          | 追加の導入は行わない                                                     |

## モデルの構成

入力は観測ベクトル（`obs_dim` 次元の実数）、着手は `action_dim` 種類の整数 ID です。

| 部品             | 入出力                                      | 構成（初期値）                                                         |
| -------------- | ---------------------------------------- | --------------------------------------------------------------- |
| representation | 観測 → 潜在 h（`latent_dim`、各成分は tanh で -1〜1） | Linear → ReLU → Linear → tanh                                   |
| dynamics       | (h, 着手) → (次の h、報酬)                      | 着手を one-hot にして h と連結 → MLP で差分を作る → h + 差分 を tanh（残差） → 報酬は別の頭 |
| prediction     | h → (方策ロジット `action_dim`、価値 -1〜1)        | 共通の中間層 → 方策の線形層、価値は線形層 + tanh                                   |

初期値は `latent_dim` 64、`hidden` 128 です。これは仮の値（#301）で、リーグ対局の結果で調整する対象です（段階2項目3で接続します）。

## 学習の規則

1. 学習データは K 手の窓（unroll 長 K）です。窓は観測 `obs`、着手列 `actions`（K 個）、報酬の教師 `rewards`（K 個）、方策の教師 `policy`（K+1 個の確率分布）、価値の教師 `value`（K+1 個）を持ちます。
1. 損失は MuZero 型の unroll 損失です。時刻 k（0 から K）ごとに、方策は交差エントロピー、価値は二乗誤差を取ります。k < K では dynamics で次の潜在と報酬を作り、報酬の二乗誤差を取ります。
1. dynamics から representation へ流れる勾配は、1手ごとに 0.5 倍にします（MuZero の勾配スケール）。
1. 最適化は Adam です。学習率 1e-3、バッチ 32、エポック数 20、seed 0 は初期値です。
1. unroll 長 K の既定値は段階1の `standard_settings().max_horizon`（5）と同じにし、計画器と学習で想像の深さを揃えます。

## データ形式（JSON Lines）

1行が1窓です。

| キー        | 型                          | 検査                          |
| --------- | -------------------------- | --------------------------- |
| `obs`     | 実数の列（長さ obs_dim）           | 有限値                         |
| `actions` | 整数の列（長さ K）                 | 0 以上 action_dim 未満          |
| `rewards` | 実数の列（長さ K）                 | 有限値                         |
| `policy`  | 実数の列の列（K+1 行、各 action_dim） | 各値が 0 以上、各行の和が 1 から 1e-4 以内 |
| `value`   | 実数の列（長さ K+1）               | 有限値で -1 以上 1 以下             |

形式が違う行は、行番号つきの `ValueError` で拒否します（黙って捨てません）。

## 保存形式

チェックポイントは `torch.save` の辞書です。キーは `format`（`world_model_learning_v1`）、`spec`（WorldModelSpec の辞書）、`state_dict` です。読み込みは `weights_only=True` で行います。

## 段階2項目1の実装範囲

| 種類             | 場所                                                                                                 |
| -------------- | -------------------------------------------------------------------------------------------------- |
| モデル・窓・損失・学習・保存 | `tools/world_model_planning/learning/`（`world_model.py`、`dataset.py`、`trainer.py`、`checkpoint.py`） |
| 学習コマンド         | `tools/world_model_planning/learning/train.py`（JSON Lines を読み、チェックポイントを書く）                         |
| 試験             | `tests/world_model_learning_test.py`（CTest 名 `kadoka_world_model_learning_test`）                   |

試験は、形状、データ検査の拒否、unroll 長の不一致、学習で損失が下がること、保存と読込の往復、デバイス選択を検査します。学習の煙試験は、テスト内で生成した小さな合成データを使います。

## 未完了（段階2の残り）

| 項目                                                        | 理由                                           | 関連        |
| --------------------------------------------------------- | -------------------------------------------- | --------- |
| Core 盤面からの学習データ作成と Core adapter・Registry 登録               | #217（履歴付き局面・合法手・終局判定）が open で、完了が前提          | #217      |
| 固定条件の対局と benchmark（latency・search efficiency・calibration） | GTX1080 級の実測と、Core adapter が前提。本環境は GPU 無し   | #323、#428 |
| リーグ対局への接続（propose_trial と update_settings の実行）            | League GUI（#323）と対局からの学習（#428）が open で、完了が前提 | #323、#428 |
| 学習の具体値（latent・hidden・学習率・窓数）の調整                           | 実データと対局結果が無い。リーグ接続後にリーグ結果で調整する               | #301      |
