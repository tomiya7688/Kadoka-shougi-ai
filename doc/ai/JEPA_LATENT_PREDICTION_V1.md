# JEPA型潜在表現予測 v1（第2回リーグ候補 #551）

- 目的: 局面と合法手から将来の潜在表現を予測する JEPA 型の学習コアを、盤面再構成に頼らず定めます。
- 状態: 一部実装（線形版の学習コア・独立学習 recipe と provenance・根手の選択と停止判定・盤面と合法手からの特徴量・テスト）。残りは #551 の後続作業です。
- 最終確認日: 2026-12-25
- 関連: [まだない世界（#301）のカタログ](../ai_catalog/ISSUES_301-252.md)、[悪手評価I/F（かたいやつ）](katai_yatsu/BAD_MOVE_EVALUATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

予測対象は次の盤面そのものではなく、**次の局面の潜在表現**です。オンライン・エンコーダ `z = W x` と、行動を条件とする予測器 `p = V [z; a]` を持ち、EMA 教師 `t = W_ema x_next` との差を不変性損失として最小化します。表現が潰れることを防ぐため、VICReg 型の分散項（各次元の標準偏差を `gamma` 以上に保つ）と共分散項（次元間の共分散を抑える）を加えます。

v1 は依存のない線形・決定的な学習コアです。盤面からの特徴量化、相手応手条件、複数未来、Policy/WDL との接続、対局での強さの測定は未実装です（#551）。潜在予測は合法性と証明の正本ではありません。合法手の生成と判定は Core が担当し、本モデルは与えられた行動の特徴だけを使います。

## 決めた値と根拠

仕様に値が無いため、既存の設計書と既存コードから以下のとおり決めました。

| 項目 | 値 | 根拠 |
| --- | --- | --- |
| 学習率 `learning_rate` | 0.01 | `doc/training/TRAINING_RECIPE_V1.md` の既定値 |
| EMA 係数 `ema_momentum` | 0.996（検査では 0.99） | I-JEPA の開始値。既存コードに EMA の値は無い |
| 分散の下限 `variance_target`（gamma） | 1.0 | VICReg の既定値 |
| 重み 分散 / 共分散 / 不変性 | 25 / 1 / 25 | VICReg の既定値（不変性は 25 に合わせる） |
| 初期重み | 一様分布 `[-1/√fan_in, 1/√fan_in]`、seed から決定的 | 一般的な線形層の既定。同じ seed は同じ重み |
| 分散の数え方 | 学習は母分散（1/B）、報告は不偏（1/(B-1)） | 学習は勾配式と一致させ、報告は通常の統計値に合わせる |
| 数値の下駄 | 分散に `1e-4` を加えてから平方根 | 分散が0に近くても勾配を有限に保つ |
| 検査の合成世界 | 隠れ状態 3 次元、観測 12 次元、行動 4 種（one-hot） | 行動を条件とする遷移が予測可能な最小の世界 |

## I/F

- `LatentJepaConfig`: 次元、学習率、EMA 係数、gamma、損失重み、seed。
- `Transition`: 観測 `x_t`、行動 `a_t`、次の観測 `x_{t+1}`。
- `LatentJepa`: `encode`、`predict`、`compute_gradients`、`loss`、`train_step`、`collapse_report`、重みの参照と設定。
- 入力の件数・有限性は検査し、違えば `std::invalid_argument` を投げます。
- 更新後の重みが有限でなくなったら `std::runtime_error` を投げます（学習率を下げるよう案内）。
- `train_step` は更新後に非有限を検出するため、throw 時には W/V が非有限値を含んだまま更新済みです（巻き戻しなし）。呼び出し側は、その学習器の状態を捨てること。

## 独立学習 recipe と provenance

`LatentJepaRecipe`（recipe 名・構成・step 数）から `LatentJepaProvenance` を作ります。記録は次の項目です。

- `schema_version`: `latent_jepa_provenance/v1`。
- `recipe_id`、`steps`、`seed`（構成の seed の写し）。
- `config_hash`: 正規化した構成 JSON の SHA-256 を `sha256:` の後ろに小文字16進64桁で付けた値。

正規化は、キーを辞書順に並べ、空白を入れず、実数を `%.17g` で書きます。digest は `kadoka_shogi_dataset_transformer` の `sha256_hex` を使います。`verify_provenance` は recipe から作り直した記録と保存された記録を比べ、一項目でも違えば不一致とします。空の recipe 名、step 0、値域外の構成は `invalid_argument` で拒否します。

検査は `tests/latent_jepa_provenance_test.cpp`（CMake の `latent_jepa_provenance_test`）で行います。

## 特徴量（盤面と合法手から）

`kadoka_shogi_latent_jepa_features`（`tools/latent_jepa/include/kadoka/latent_jepa/jepa_features.hpp`）が、Core の局面と合法手から学習器の入力を作ります。学習器の `Transition` の `observation`・`action`・`next_observation` に対応します。

- 観測 `observation_features`（`kObservationFeatureDim` = 2282 件）: 盤面 81 マスに、先後と駒種（14 種）の one-hot を並べた 2268 件（マス番号 `(rank − 1) × 9 + (file − 1)`、先後・駒種は `先後 × 14 + (駒種 − 1)`）と、持ち駒の枚数 14 件（先手の歩から飛、後手の歩から飛）。手番は含めません。
- 行動 `action_features`（`kActionFeatureDim` = 170 件）: 移動元 81 件、移動先 81 件、打つ駒の種類 7 件、成りの有無 1 件。打ち駒では移動元の件が 0、通常の手では打つ駒の件が 0 です。
- 手は `generate_legal_moves` に含まれるかを確かめ、含まれない手は `std::invalid_argument` で拒否します（合法性の正本は Core）。
- 特徴量の並びは v1 の決めごとです。仕様に並びは無く、学習結果を比べる時は同じ並びを使います。値の正規化（持ち駒の枚数の上限など）は行いません。

検査は `tests/latent_jepa_features_test.cpp`（CMake の `latent_jepa_features_test`）で行います。平手の盤上の駒数 40、持ち駒の位置、通常の手・打ち駒・成りの位置、不正な手の拒否を確かめます。

## 学習の式

1. 不変性: `L_inv = mean_{b,d} (p - t)^2`。`t` は EMA 教師で、勾配を流しません。
2. 分散: `L_var = mean_d max(0, gamma - std_d)`。`std_d` は次元 `d` の潜在の標準偏差です。
3. 共分散: `L_cov = (1/D) Σ_{i≠j} C_ij^2`。`C` は潜在の共分散です。
4. 総損失 `L = 25 L_inv + 25 L_var + 1 L_cov`。勾配は解析的に求め、中心差分と一致することを検査しています。
5. SGD で `W` と `V` を更新し、EMA 教師を `m W_ema + (1 - m) W` で追従させます。

## 検査結果（v1）

`tests/latent_jepa_test.cpp`（CMake の `latent_jepa_test`）で次を確かめています。

- 構成の値域外（次元0、潜在1、学習率0、EMA係数1 以上、負の重み）を拒否する。
- 同じ seed は同じ重み、違う seed は違う重みになる。次元不一致と NaN を拒否する。
- 解析的な勾配が中心差分と一致する（相対誤差の最大 約 3e-8）。
- `train_step` で重みが動き、EMA 教師が式どおりに追従する。
- 合成世界の 300 step で不変性損失が 0.056 から 0.0024 に下がる。
- 崩壊の ablation: 正則化ありは全次元の標準偏差が 0.98 以上（平均 1.00）。正則化なしは平均 0.21、最小 0.04 まで潰れる。
- 同じ条件の学習結果は一致する（決定性）。

観測: 正則化ありでも最大相関は 0.9998 でした。合成世界の隠れ状態は 3 次元で、潜在 4 次元では相関を完全には消せないためと考えられます。共分散項の効果の評価は #551 の後続で扱います。

## 根手の選択と停止判定

探索の共通契約のうち、盤面に依存しない判定を `kadoka_shogi_latent_jepa_root_choice`（`tools/latent_jepa/include/kadoka/latent_jepa/jepa_root_choice.hpp`）として純粋関数で提供します。

- `choose_root_move`: 根手ごとの集計（完了件数・報酬の合計）から、完了した評価の平均が最大の手を返します。同点は添字の小さい手です。完了した評価が1つも無ければ合法手の先頭（添字 0）を返します（合法fallback）。空の集計と有限でない報酬は `invalid_argument` で拒否します。
- `decide_stop`: ノード数・経過時間・取消の状態から停止理由（`none`・`node_budget`・`time_limit`・`cancel`）を返します。取消を最優先し、次にノード数、最後に時間です。時間の上限は任意で、指定しない時は時間では止めません。`node_budget` が 0 なら拒否します。ノード数の既定値はこの関数では決めず、呼び出し側が指定します。確認間隔（256 ノードごと）は #484 の方針に従います。

検査は `tests/latent_jepa_root_choice_test.cpp`（CMake の `latent_jepa_root_choice_test`）で行います。

## 未実装と依存先（#551 の後続）

依存先の確認は、リポジトリ内の検索（2026-12-25 時点）に基づきます。

- 相手応手条件付き予測と複数未来の予測。#551（仕様不足。条件の表現と未来の数が Issue に無いため、推測では実装しません。決まり次第 `Transition` と予測器の入力を拡張します）。
- Policy/WDL の接続。#551（依存先: Policy/WDL のヘッドを持つ評価器。C++ 側に WDL の型や推論 I/F が無く、`ai_package` 側の推論の取り扱いとの接続仕様も未決です）。
- 探索への接続（根手の選択と停止判定の呼び出し元）。#551（依存先: JEPA 用の探索エンジン。根手の集計を作る探索器が無く、既存の共通 Engine I/F への登録も未決です）。
- 先後交換対局と未見相手での測定。#551（依存先: 対局の実行と League 登録。`usi_match`・`ai_league` は JEPA の Engine を持ちません）。
- 同予算での既存手法との ablation、速度・メモリ・停止遵守の測定。#551（依存先: 上の探索接続と対局の実行。測定の前提となる探索器がまだありません）。
- GPU による大規模学習。#551（依存先: 学習基盤。GPU 学習は Python 側の `tools/learning_core`（`device.py`・`models.py`・`trainer.py`）にあり、C++ の線形学習コアとの接続は未決です。学習の実行はこの文書の作業では行いません）。
- 第2回参加承認は別途です（本文の位置付けに従い、この文書は承認を含みません）。
