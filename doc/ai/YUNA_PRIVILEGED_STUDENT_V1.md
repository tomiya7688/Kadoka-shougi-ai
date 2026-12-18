# 神意ゼミの劣等生 ユナ（特権教師からの生徒蒸留）v1

- 目的: 学習時だけ使える特権（探索・専門家の合議・局後の再解析・隠し情報）を持つ教師から、本番で観測できる情報だけを使う生徒へ判断を移す、公式個体ユナの設計と実装の範囲を定めます。
- 状態: 現行（v1 実装）
- 最終確認日: 2026-12-18
- 関連: [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[共通学習基盤 v1](../training/LEARNING_CORE_V1.md)、Issue #316（親 #205、関連 #16 #302）

## 要約

ユナは、教師だけが見られる情報を、生徒の入力から構造的に除いたまま蒸留するAIです。
汎用の仕組みは `tools/privileged_distill/`（Preset 本体、Issue #302 の汎用部品）に置き、ユナ固有の schema・マニフェスト・リーグ登録・ゲート・メリースライム接続は `tools/yuna/` に置きます。
境界は型と schema で強制します。生徒の入力は `DeployInput` だけで、特権項目を渡すと例外になります。
学習は自分のリーグの対局から作った教師 target だけを使い、他個体の棋譜は除外します。
学習の塊読み・デバイス選択（GPU が無ければ CPU）・資源上限・チェックポイント・残差 MLP の部品は `tools/learning_core` を使います。

## 完了条件と実装箇所

| 完了条件（Issue #316） | 実装 | 検査 |
| --- | --- | --- |
| 公式 AI manifest | `official/yuna/manifest.json`、`tools/yuna/config.py` の `load_manifest` | `yuna_test`（読込・特権入力の拒否） |
| Privilege Firewall | `privileged_distill/firewall.py`（`Visibility`・`DeployInput`・`run_student`） | `firewall_test` |
| visibility-aware dataset schema | `privileged_distill/dataset.py`（`TeacherSample` の 4 領域・`export_deploy_dataset`） | `dataset_test` |
| deploy-only model signature | `StudentFn` は `DeployInput` だけを受ける。`StudentNet.forward` は特徴量だけを受ける | `firewall_test`、`student_distill_test` |
| future / hidden / teacher leakage CI | `privileged_distill/leakage.py`（`run_leakage_ci`） | `leakage_test` |
| privileged Teacher | `privileged_distill/teacher.py`（`TeacherCommittee`・`ComputeLedger`）。深い探索の基準は `tools/yuna/merry_slime.py` の包みで扱う | `teacher_test`、`yuna_test` |
| deployable Student | `privileged_distill/student.py`（`StudentNet`・`student_fn`） | `student_distill_test` |
| rich-target distillation | `teacher.py`（`RichTarget`）、`distill.py`（`distill_loss`） | `teacher_test`、`student_distill_test` |
| Student uncertainty | `StudentNet.unc`（隠れ表現からの不確実性ヘッド）、`distill_loss` の不確実性項 | `student_distill_test` |
| Teacher Committee | `TeacherCommittee`（較正・過去の強さ・信頼度の積で重み付け） | `teacher_test` |
| post-game reanalysis | `privileged_distill/reanalysis.py`（`reanalyze`、provenance を保存） | `dataset_test` |
| teacher-gap curriculum | `privileged_distill/curriculum.py`、`yuna/pipeline.py`（易しい段 → 全体） | `curriculum_belief_ablation_test`、`yuna_test` |
| imperfect-information belief-compatible target | `privileged_distill/belief.py`（`belief_target`） | `curriculum_belief_ablation_test` |
| privilege ablation benchmark | `privileged_distill/ablation.py`（`run_ablation`） | `curriculum_belief_ablation_test` |
| same-deploy-compute strength gate | `tools/yuna/gate.py`（`same_deploy_compute_gate`） | `yuna_test` |
| AI Pool / League 登録 | `tools/yuna/league.py`（Registry 行の冪等登録） | `yuna_test` |
| 賢者メリースライム Expert I/F | `tools/yuna/merry_slime.py`（`MerrySlimeExpert`・`DeployReply`） | `yuna_test` |
| 自分のリーグで学習を繰り返す | `tools/yuna/pipeline.py`（`run_yuna_cycles`、世代ごとに自分のリーグだけを累積して蒸留） | `yuna_test` |
| 汎用 Privileged Teacher Preset との分離 | `tools/privileged_distill/`（汎用）と `tools/yuna/`（個体）。manifest の `preset` が `privileged_distill.v1` | `yuna_test`（manifest の検査） |

## 設計の要点

### 可視性と境界

- 可視性は `DEPLOY_VISIBLE`・`TRAIN_PRIVILEGED`・`POST_GAME_ONLY`・`TEACHER_INTERNAL`・`TARGET_ONLY` の 5 種です。
- `DeployInput` はコンストラクタに内部トークンを要求し、`from_mapping` でだけ作れます。特権項目・不足・未知の項目は拒否します。
- 入力テンソルの並びは schema の順序で固定します。

### 漏洩検査

- 特権項目（隠し情報・教師専用・局後・target）と出所 metadata を、同じ形の乱数に差し替えても生徒の出力が変わらないことを確かめます。
- 出所の入れ替え（metadata swap）、局後項目の静的混入、キャッシュの有無による差を検査します。
- 検査名は Issue の一覧に対応します（future・hidden・teacher・opponent・metadata・post-game・cache）。

### 教師の target

- 教師の出力は方策（温度付き）・価値・WDL・regret・信頼度・不一致です。生の特権値は含みません。
- 信頼度は「重み付き平均の方策の最大値」と「1 から不一致を引いた値」の積です。学習重みは信頼度と不一致から作り、下限 0.1 を置きます（#316 実測後に見直す）。

### 生徒と損失

- 生徒の胴体と方策・価値ヘッドは `learning_core.models.build_model`（`residual_mlp`）を使い、隠れ表現に不確実性ヘッドを載せます。
- 損失は 4 つを別々に計算します。教師方策の KL、教師価値の二乗誤差、自己対局結果の二乗誤差（NaN の行は除外）、不確実性の回帰（教師の不一致と価値の標準偏差の和）。
- 自己対局結果の重み `w_result` を 0 にすると、結果項は総和から消えます（検査済み）。

### 学習の実行

- 損失は `learning_core.trainer.train` の固定損失では表せないため、ループと損失は `distill.py` にあります。塊読み・デバイス・資源・チェックポイントの関数は `learning_core` を使います。
- 再開は指紋（設定と段階計画）で照合します。途中で止めて再開しても、一括実行と同じパラメータ要約になることを検査しています。
- デバイスは `resolve_device` が決めます。`gpu` を要求しても CUDA が無ければ CPU に落ち、理由を結果に残します。

### 自分のリーグだけを学習に使う

- `select_own_league` は `provenance` が `yuna_league:<自分の ID>` のサンプルだけを残し、他の件数を記録します。
- 全 AI の棋譜を全 AI に与えません（D-46〜D-48 に従う）。

### 汎用 Preset との分離

- `privileged_distill` は名前付きの個体を知りません。ユナの schema・manifest・リーグ・ゲートは `tools/yuna` だけにあります。
- manifest の `preset` が汎用 Preset の ID と一致することを読込時に検査します。

## 判断の記録（1 行ずつ）

- 損失の拡張: `learning_core.train` の固定損失では自己対局結果の別 loss を表せないため、損失だけを `distill.py` で拡張する（退けた案: 結果を教師価値へ混ぜる。別 loss にしないと教師と結果の寄与が測れないため）。
- 不確実性: 隠れ表現から予測するヘッドにする（退けた案: 出力値からの回帰。隠れ表現の方が入力に依存する情報を持つため精度が高い）。
- 信頼度の重み付け: 学習重みを信頼度 × (1 − 不一致) にする（退けた案: 不一致だけで重みを決める。方策が鋭い専門家の信頼を落とさないため）。
- ゲートの判定: Wilson 95 % 下限が 0.5 を超えることを求める（退けた案: 点推定の勝率 0.5 超え。小標本で偶然に通るのを防ぐため）。
- 本番計算量の比較: 基準以下（同じ本番計算量）を要求する（退けた案: 時間の絶対値。計算機の差に左右されないため）。
- 教師の計算量: 単位は専門家ごとのコストの合計で、予算を超える専門家は除外して記録する（退けた案: 途中で打ち切る。部分結果の品質が不明になるため）。
- 明示的な SIMD: 実装しない。学習と推論は numpy・torch のベクトル演算に任せ、独自の SIMD 核は持たない（退けた案: 独自の intrinsics。対象の計算は既存の最適化済み演算で足り、保守の負担が大きいため）。
- 将棋の隠し情報: 使わない（将棋は完全情報）。ablation の隠し情報条件は適用ゲームのみで、ユナでは非適用。

## 仮の値（#316）

| 項目 | 値 | 理由 |
| --- | --- | --- |
| 学習重み下限（`distill_weight`） | 0.1 | 実測の前の初期値（#316） |
| 委譲の不確実性閾値（`NEED_STRONGER_EXPERT_UNCERTAINTY`） | 1.0 | 実測の前の初期値（#316） |
| 蒸留の損失重み（`w_result` 0.5、`w_unc` 0.1 など） | 上記の値 | 実測の前の初期値（#316） |
| 学習率・バッチ・クリップ | `learning_core` の既定（#428） | 既存の初期値を流用（#428） |

## 未実施の範囲（#316）

- 実際の対局（USI 対局や時間制御）による強さの測定は、この実装では行っていません。ゲートの判定関数と検査は実装済みです。実測の値を入れて判定するのは、対局基盤の接続後に行います（#316）。
- Registry への実登録は、登録関数（冪等）と検査までです。リーグ本体の登録ファイルの置き場所は、リーグ側の設定が決まった時点で指定します（#316）。
