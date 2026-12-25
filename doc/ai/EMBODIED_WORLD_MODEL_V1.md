# 危ない筋肉 World Model v1

- 状態: v1 実装（部分実装。未実装の部分は「完了条件の状態」に依存先つきで明記）
- 最終確認日: 2026-12-24
- 関連 Issue: [#331](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/331)（親 #328、関連 #205 #302 #317 #323 #301）

## 要約

観測を潜在表現（latent）へ写し、行動条件付きの遷移・合法性・終局・報酬・行動提案を、実遷移から学習する CPU 実装です。複数の member による ensemble disagreement を不確実性として使い、短い想像（imagination）で行動を選びます。既知で確信できる局面は muscle memory で即答し、未知や不確実な局面だけ planning を増やします。対戦相手は予測誤差・不確実性を含む SamplingPriority で選びます。

ゲーム固有のルールは入力しません。学習の正解として使うのは実遷移だけです。合法性は実遷移の `legal` から学び、明示的なルール記述は使いません。

この v1 は公式 AI「危ない筋肉」の中核部品です。GPU 本体接続、リーグ登録、実ゲームでの強さ評価は未着手です（後述）。

## 目的

- 「ルールを明示せず、経験から世界の法則を身体的に覚える」ための学習・計画の部品を提供する。
- 想像と実遷移の一致（reality check）を定期的に測り、誤った world model の中だけで強くなる失敗を検知する。
- 計算量（推論・想像・更新）を分けて数え、GTX1080 Standard の上限で制限できるようにする。

## 非目標

- 正解ルールの事前注入、symbolic rule の抽出。
- 強豪棋譜の模倣のみによる学習（対戦相手は多様性を優先する）。
- 勝率だけでの設計変更の正当化（採用条件は #428 の指示に従い、同一条件の未学習評価で固有目的の改善を確認する）。

## 構成

| 部品 | 型・関数 | 内容 |
| --- | --- | --- |
| Latent encoder | `LatentWorldModel::encode` | 固定 seed の乱数射影と tanh。全 member で共有する |
| Latent dynamics | `next_latent` と `accumulate` | `tanh(A z + M[a])`。行動埋め込み M と遷移行列 A を学習する |
| Legality head | `legal_probability` | `sigmoid(L[a]・z + b)`。失敗行動（legal=false）も含め全件から学ぶ |
| Terminal head | `terminal_probability` | 次状態の潜在表現から終局を予測する |
| Reward head | `reward` | outcome を線形に予測する |
| Action proposal | `policy_probabilities` | 合法だった行動の対数尤度を最大化する softmax |
| Ensemble | `WorldModelEnsemble` | member 間の平均と分散。分散の平均を uncertainty とする |
| Imagination planner | `plan_with_imagination` | top-k 候補を想像し、割引和から不確実性罰則を引いて選ぶ。採否は `prefer_plan_candidate` |

| Reality check | `reality_check` | 1-step・k-step 誤差、合法・終局の正答率、top-k 再現率、不確実性と誤差の相関 |
| Muscle memory | `MuscleMemory` | 量子化した latent と行動ごとの出現回数・平均誤差。閾値を満たす行動を即答に使う |
| Decision mode | `choose_mode` | skill があり不確実性が閾値以下なら FastMuscle、それ以外は Planning |
| SamplingPriority | `sampling_priority` / `select_by_priority` | strategic value + model error + uncertainty + novelty + coverage gain（重み既定値は全て 1） |
| Variant shock | `VariantShockDetector` | 予測誤差が基準の spike_ratio 倍を超えたら shock とし、一定 step の間だけ予算を 2 倍にする |
| Transfer | `LatentWorldModel::transfer_from` | encoder と dynamics を引き継ぎ、行動埋め込みと head は再初期化する |
| Compute profile | `standard_profile` / `strong_profile` / `clamp_profile` | latent・rollout・batch・ensemble・top-k の上限 |
| Compute meter | `ComputeMeter` | 推論呼び出し数、想像 step 数、更新 step 数を回数で数える |
| Registry 個体 | `make_embodied_participant` | 設定から `kadoka::best::Participant`（kind は experimental、search hash は設定の hash）を作る。登録と保存は Participant Registry v1 の API を使う |

## 学習と更新

- 学習は mini-batch SGD です。`profile.max_batch` 件の勾配を平均して更新します。
- epoch ごとの並べ替えは `seed` から決まる乱数で行い、同じ入力と seed なら同じ結果になります。
- 更新は実遷移だけで行います。非合法手は次状態が存在しないため、合法性 head だけを更新します。
- `train_online` は 1 件ずつの即時更新（online model update）です。`train` は一括の consolidation として使い、凍結した大会（frozen tournament）では呼びません。

## 安全機構

- 不確実性罰則: `value - uncertainty_penalty * sum(uncertainty)`。
- 信頼領域: 根の不確実性が `trust_uncertainty` を超えると想像は 1 step に限る。
- 合法性の閾値: `legal_threshold` 未満の行動は候補から外す。
- 保守的評価: 候補の評価値は割引和から罰則を引いた値のみで比較する。

## 計算プロファイル（提案値）

| profile | latent | rollout | batch | ensemble | top-k |
| --- | --- | --- | --- | --- | --- |
| `gtx1080_standard` | 32 | 4 | 64 | 3 | 8 |
| `strong_experimental` | 128 | 8 | 256 | 5 | 16 |

すべて提案値です（#331）。GPU 実測後に見直します。`clamp_profile` は要求値を上限以内に切り詰めます。

## 完了条件の状態

| 完了条件 | 状態 | 備考 |
| --- | --- | --- |
| latent dynamics | 部分実装 | 遷移は学習する。encoder は固定の乱数射影で、表現学習は未実装（依存: 学習データの量と対局評価の実測、#331） |
| learned action proposal | 実装 | softmax の行動提案を学習する |
| legality+terminal heads | 実装 | 線形 head を学習する |
| imagination planner | 実装 | 信頼領域つきの短い想像。候補の採否は `prefer_plan_candidate` で判定（同点は小さい index） |
| reality checks | 実装 | 1-step・k-step・合法・終局・top-k・相関 |
| prediction-error curriculum | 部分実装 | SamplingPriority の式と選択まで。対戦スケジューラへの組込みは未実装（依存: League の対局スケジューラ、#331） |
| muscle memory | 実装 | 量子化鍵と採用条件 |
| continual adaptation | 部分実装 | shock 検知と予算倍率まで。between-game consolidation の運用は未実装（依存: 対局評価の frozen tournament、#331） |
| cross-game transfer | 部分実装 | encoder・dynamics の引き継ぎまで。転移効果の評価は未実装（依存: 対局評価と複数ゲームの実遷移、#331） |
| League integration | 部分実装 | Registry へ入れる個体の作成・id・検証・保存は実装（`make_embodied_participant`）。League 対局と対局スケジューラへの組込みは未実装（依存: 対局評価、#331）。層（layer）と orchestrator・時間制御の hash は未定のため呼び出し側が指定する（仕様不足、#331） |

## 失敗様式（FailureMode）

Issue #331 の Failure 一覧は `FailureMode` と `failure_mode_name` で値として表します。検出の基準値は持ちません。基準は対局評価で実測して定めるため、検出の実装は未実装（依存: 対局評価、#331）です。

| FailureMode | 名前 | 検出の入力（依存） |
| --- | --- | --- |
| MuscleMemoryWrong | MUSCLE_MEMORY_WRONG | 即答した skill の実遷移誤差（依存: 対局評価） |
| LatentRuleAliasing | LATENT_RULE_ALIASING | 異なる状態の潜在衝突（依存: Core の局面） |
| ModelExploitation | MODEL_EXPLOITATION | 想像と実対局の結果の乖離（依存: 対局評価） |
| ImaginationDrift | IMAGINATION_DRIFT | k-step 誤差（`reality_check` で測定済み） |
| ActionSpaceBlindness | ACTION_SPACE_BLINDNESS | 行動提案の top-k 再現率（`reality_check` で測定済み） |
| PredictionConfidentlyWrong | PREDICTION_CONFIDENTLY_WRONG | 不確実性と誤差の相関（`reality_check` で測定済み） |
| NoveltyAddiction | NOVELTY_ADDICTION | 対局の強さの推移（依存: 対局評価） |
| StrongOpponentTunnel | STRONG_OPPONENT_TUNNEL | 対戦相手の分布（依存: League） |
| WeakOpponentOverfit | WEAK_OPPONENT_OVERFIT | 対戦相手の分布（依存: League） |
| TransferNegative | TRANSFER_NEGATIVE | 転移前後の強さ（依存: 対局評価） |
| VariantShockFailure | VARIANT_SHOCK_FAILURE | shock 検知後の回復時間（shock 検知は実装、回復の計測は依存: 対局評価） |
| ComputeDrownedByWorldModel | COMPUTE_DROWNED_BY_WORLD_MODEL | `ComputeMeter` の回数（計測は実装、対局時間との比は依存: 対局評価） |

## 評価指標と Pure ベンチマーク

| 指標 | 状態 |
| --- | --- |
| 1-step・k-step の潜在誤差、合法・終局の正答率、top-k 再現率、不確実性と誤差の相関 | 実装（`reality_check`） |
| 計算量（推論・想像・更新の回数） | 実装（`ComputeMeter`）。時間換算と強さの比は未実装（依存: 対局評価） |
| 強さ（Rating/WLD）、interaction efficiency、variant recovery time、transfer gain | 未実装（依存: 対局評価・Core） |
| 人間の愉快なヒーローとの比較（同一の unknown-rule benchmark） | 未実装（依存: 対局評価・Core） |
| Pure ベンチマーク `pure_latent_game_discovery_v1`、`pure_world_model_rule_learning_v1` | 名前のみ実装（`PureBenchmark`）。実行は未実装（依存: 対局評価・Core） |
| 明示 rule probe（研究用、任意） | 未実装（依存: 研究用の probe 設計と Core の局面） |

## 計算バックエンド（CPU と GPU の自動選択）

`compute_backend.hpp` の `ComputeBackend` が CPU 実装と CUDA 実装の共通 I/F です（現在の演算は行列ベクトル積 `matvec`）。`select_backend` が実行時に GPU の有無を調べ、CUDA GPU があれば GPU、無ければ「GPU 未検出で CPU を選択」して CPU に落ちます。CUDA 実装は CMake が CUDA コンパイラを見つけた時だけビルドされます（`KADOKA_WITH_CUDA`）。

- テスト `backend_selection` は、GPU 未検出なら CPU 選択と理由を検査し、GPU 検出時は CPU 基準実装との同等性（誤差 1e-9）を検査します。skip はしません。
- 自動導入スクリプトは不要です。理由は、PyTorch を使わず、CUDA Toolkit と CMake の標準機能だけで GPU 実装を持つためです。PyTorch を使う実装を足す場合は、手動導入手順を書かず自動導入スクリプトを用意します。
- 未実装（依存: `LatentWorldModel` の `ComputeBackend` 経由化、GPU 実機の検証、#331）: `LatentWorldModel` の学習・推論本体はまだ `ComputeBackend` を経由せず CPU の直接計算です。CUDA 実装は GPU 実機で未検証で、転送を毎回行う単純な実装です。

## 判断の記録（2026-12-24）

- 同点規則: 評価値が同点の候補は行動 index が小さい方を採用する。決定的で seed に依存しないため、再現性を優先した。退けた案は、乱数で同点を割る案（seed の管理が増えるため退けた）と、index が大きい方を採る案（根拠がないため退けた）。
- 取消（cancel）: `PlanOptions` に取消の入力を入れない。取消は対局の時間制御と一緒に決めるもので、Core や対局ループ（#16、#323）に依存するため今回は見送った。
- 既定値: 同点規則に閾値はない。学習率 0.05 と閾値 0.5 は前節の提案値のままで、実測前の仮の値（#331）。

## 仕様不足（#331）

Issue #331 の本文だけでは決まらず、実装では推測で決めなかった項目です。決まるまで該当部分は未実装のままにします。

- 採用の閾値: 「同一条件の未学習評価で固有目的が改善」の数値（閾値は実測後に定義する、#428）。強さ・適応速度・合法率の目標値は未定です。
- 失敗様式の検出基準: FailureMode の検出に使う閾値は、対局評価の実測後に定める。
- 層（layer）と orchestrator・時間制御の hash: League の登録に必要だが未定。呼び出し側が指定する。
- 取消（cancel）と先後反転: 試験には Core の局面と対局ループ（#16、#323）が必要。Core 連携後に試験を足す。
- 潜在表現の学習: encoder の表現学習（学習方式と損失）は未定。現在は固定の乱数射影のみ。
- GPU の転送方式: 現在の CUDA 実装は転送を毎回行う単純な実装。常駐化の方針は GPU 実機で決める。

## 既知の制限

- 観測は既に特徴量化されたベクトルを入力とします。盤面からの特徴量化は呼び出し側の責務です。
- 想像や予測の質は学習データの量と多様性に依存します。ゲームでの強さは未評価です。
- 量子化鍵（小数第 2 位）と学習率 0.05、閾値 0.5 などの既定値は実測前の提案値です（#331）。学習率 0.05 は既存の reference_trainer の smoke 設定（`tools/reference_trainer/smoke/main.cpp`）と同じ桁に合わせました（#331）。対局評価の実測で調整します。

## テスト

`tests/kadoka_embodied_world_model_test.cpp`（`kadoka_embodied_world_model_test`）は次を確認します。

- profile の上限と clamp
- 不正な設定と入力の拒否
- 学習で損失が下がり、合法性 head が合法・不合法を区別すること、同じ seed で再現すること
- ensemble の不確実性が有限で、member 間で差が出ること
- reality check の件数・範囲・k=0 の拒否
- 信頼領域で想像 step 数が変わること、割引の範囲外を拒否すること
- 候補が空なら found=false になり想像しないこと、終局の次状態で候補ごとに 1 step で止まること（取消と先後反転は Core の局面が必要なため未試験、依存: Core、#331）
- 計画の候補選択の同点規則（`prefer_plan_candidate`）: found=false は採用、評価値が大きい候補を採用、同点は小さい行動 index を採用
- muscle memory の採用・不採用、Planning と FastMuscle の選択
- SamplingPriority の式、同点の選択、不正値の拒否
- variant shock の検知と予算倍率の復帰
- transfer による encoder の引き継ぎと次元不一致の拒否
- 計算上限が想像 step を制限すること
- 失敗様式の名前が Issue の表記と一致し、定義外の値を拒否すること（`FailureMode`、`PureBenchmark`）

`tests/kadoka_embodied_participant_test.cpp`（`kadoka_embodied_participant_test`）は次を確認します。

- 個体が Registry の検証を通り、登録と保存・復元で id が一致すること
- 同じ設定は同じ id、seed・profile・層が違えば別の id になること
- 寸法 0、空の family、不正な hash を拒否すること

## 実装場所

- `tools/embodied_world_model/include/kadoka/embodied/world_model.hpp`
- `tools/embodied_world_model/src/world_model.cpp`
- `tools/embodied_world_model/include/kadoka/embodied/participant.hpp`
- `tools/embodied_world_model/src/participant.cpp`
- CMake: `kadoka_shogi_embodied_world_model`（ライブラリ）、`kadoka_embodied_world_model_test`（テスト）、`kadoka_shogi_embodied_participant`（個体作成のライブラリ、`kadoka_shogi_best_manifest` に依存）、`kadoka_embodied_participant_test`（テスト）
