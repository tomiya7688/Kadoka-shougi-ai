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
- 明示的な SIMD: `tools/privileged_distill/native` の AVX2+FMA 核（行列の内積・方策の混合）を実装し、実行時に `__builtin_cpu_supports` で選び、無い環境はスカラーへ落とす（D-54。退けた案: numpy だけに任せる。蒸留の評価の内積が学習のホットパスで、明示的な SIMD のほうが速度を確かめられるため）。検査は倍精度の参照値との一致（次元 1, 7, 8, 13, 64, 6561）と不正引数。ベンチは 2048 × 6561 の内積で約 15.6 ms（AVX2）。
- 信念 target（不完全情報向け）: 完了条件に含まれるため実装し、`run_yuna_training` の `belief_fn` として接続する。既定は `perfect_information_target`（盤面は完全情報なので恒等に近い target を返す）。将棋の盤面に隠し情報は無いが、Issue #316 の完了条件にあるため、適用の判定は `belief_fn` の有無で行う（退けた案: 将棋では完全に削除する。完了条件を満たさないため）。
- 容量フィルタ・中間教師（assistant）混合・ablation は `run_yuna_training` に接続済み（容量はそのまま使う。ablation は `run_yuna_ablation`）。

## 仮の値（#316）

| 項目 | 値 | 理由 |
| --- | --- | --- |
| 学習重み下限（`distill_weight`） | 0.1 | 実測の前の初期値（#316） |
| 委譲の不確実性閾値（`NEED_STRONGER_EXPERT_UNCERTAINTY`） | 1.0 | 実測の前の初期値（#316） |
| 蒸留の損失重み（`w_result` 0.5、`w_unc` 0.1 など） | 上記の値 | 実測の前の初期値（#316） |
| 学習率・バッチ・クリップ | `learning_core` の既定（#428） | 既存の初期値を流用（#428） |

## 未実施の範囲（#316）

- 対局結果からのゲート判定: `tools/yuna/match_gate.py` が `tools/usi_match` の `games.jsonl` を読み、ユナ側の勝ち・分け・負けを数えて Wilson 95 % 下限でゲートを判定します。他個体との対局は拒否します。検査は `tests/yuna/match_gate_test.py`。
- ユナ自身の対局の生成: ユナは USI エンジンとして未接続のため、`tools/usi_match` で実際に対局を生成できません。ユナの特徴量エンジン（盤面からの入力生成）と学習済み Student の順伝播を USI エンジンに載せる作業は、エンジン接続（#16）に依存します。その後に同じ harness でリーグ内の対局を生成し、値（勝ち・分け・負け、Wilson 下限）を記録します（#16）。
- 実棋譜の学習: 自分のリーグの対局棋譜を使う経路は、上の対局生成（#16）の後に接続します。現時点で使えるのは合成の教師サンプルだけです（#16）。
- GPU の bf16 autocast: GPU の有無にかかわらず、経路（`_autocast`）は GPU のときだけ有効化される。CPU では無効（`amp=False`）を検査済み。GPU 上での実行は、この環境に GPU が無いため未検証です（#428 の実行環境に依存）。
- Registry への実登録は、登録関数（冪等）と検査までです。リーグ本体の登録ファイルの置き場所は、リーグ側の設定が決まった時点で指定します（#316）。
