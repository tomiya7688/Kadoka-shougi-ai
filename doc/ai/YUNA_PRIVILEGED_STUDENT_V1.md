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

- 手数上限の引き分けの価値: 駒割で裁定し、先手の駒割の符号を勝敗にする（同点は 0）。自己対局の 1 局目で全局が 160 手の引き分けになり、価値が 0 ばかりで学習信号が消えたため（退けた案: 引き分けを 0 のまま使う。信号が消えるため不可。Kadoka 探索の合議値を価値にする。USI が評価値を返さず、局の途中の値を作る新しい経路が要るため今回は退けた。手数上限だけを延ばす。循環が続けば決着しないため退けた）（#316）。ゲートの勝敗集計は生の結果のまま（裁定は学習の価値だけに使う）。
- 循環の対策: 方策の最大値選択は決定的で、同じ 4 手の往復に入った（例: 5i6i 8e7d 6i5i 7d8e）。温度 1.0 で合法手の方策を 1/T 乗してサンプリングし、種を固定する（退けた案: 完全な一様乱数は手が弱くなるため不可。温度を 0 のまま手数上限だけを延ばす。循環が続くため退けた）（#316）。

## 仮の値（#316）

| 項目 | 値 | 理由 |
| --- | --- | --- |
| 学習重み下限（`distill_weight`） | 0.1 | 実測の前の初期値（#316） |
| 委譲の不確実性閾値（`NEED_STRONGER_EXPERT_UNCERTAINTY`） | 1.0 | 実測の前の初期値（#316） |
| 蒸留の損失重み（`w_result` 0.5、`w_unc` 0.1 など） | 上記の値 | 実測の前の初期値（#316） |
| 手数上限（`--max-plies`、`DEFAULT_MAX_PLIES`） | 320 | 温度付き選択でも決着が少ないため、当初の 160 から延ばした（#316） |
| 方策のサンプリング温度（`--temperature`、`DEFAULT_TEMPERATURE`） | 1.0 | 決定的な循環を避けるための初期値（#316） |
| 駒割裁定の駒の価値（P1 L3 N3 S5 G6 B8 R10） | 上記の値（成駒は基本の駒と同じ） | 手数上限の局の勝敗を決めるための近似値（#316） |
| 学習率・バッチ・クリップ | `learning_core` の既定（#428） | 既存の初期値を流用（#428） |

## USI エンジンと 1 サイクル（#316）

- 生徒の USI エンジン: `tools/yuna/usi_engine.py` が生徒モデル（`yuna.bundle.v1`）の方策で合法手から 1 手を選びます（探索なし、価値は選択に使わない）。`tools/usi_match` からそのまま起動できます。
- 将棋の入出力: `tools/yuna/shogi_codec.py`。方策の添字は「通常手 81×81」「成り（同じ升の組）」「持ち駒 7 種 × 打つ升」の 13689 です。入力は盤面の 42 枚の平面、合法手の 0/1 マスク、直前 8 手の添字、残り時間（手数の割合）です。
- 教師: `tools/yuna/kadoka_teacher.py`。Kadoka の USI エンジンを深さ 1 と深さ 3 で動かし、2 つの最善手の合議（`TeacherCommittee`）を教師の方策にします。価値は局の結果です（局後の再解析）。賢者メリースライムの専門家への置き換えは #16 に依存します。
- 1 サイクル: `tools/yuna/cycle.py`。自己対局（g0 同士、自分のリーグだけ）→ 教師サンプル → 段階学習で g1 → g1 対 g0 の判定対局 → `match_gate` の Wilson 下限。結果は作業場所の `cycle_result.json` に出ます。

### 実測（1 サイクル、#316）

| 項目 | 値 |
| --- | --- |
| 自己対局 g0 同士 | 16 局、全て手数上限の引き分け（W/L/D = 0/0/16） |
| 教師サンプル | 1280 行（自分のリーグ由来、他個体の除外 0 行）、易しい段 640 行、容量超過 592 行 |
| 学習前の方策 KL（自分の行） | 8.618（初期化直後のモデル） |
| 学習後の方策 KL（自分の行） | 7.676（同じ行で測定。学習に使った行なので汎化の指標ではない） |
| 漏洩検査（先頭 64 行） | 9 項目すべて合格 |
| 判定対局 g1 対 g0 | 20 局、W/L/D = 0/0/20、score 0.5、Wilson 95 % 区間 [0.299, 0.701] |
| 強さゲート | 未達（下限 0.352 が 0.5 を超えない）。全局が引き分けで、判定の情報が無い |
| 計算量 | g1 と g0 は同じ構造（重み 1001211）で、同じ本番計算量 |
| 学習の計算機 | CPU（CUDA が無い）。GPU の bf16 は未検証 |

- 判断: 自己対局が全て引き分けなので、価値の教師は 0 だけになります。学習は Kadoka の深さ 1 と 3 の合議の方策だけで進みます。精度を上げるには、深さのある教師か、より長い対局で勝敗が付く設定が要ります（退けた案: 勝敗の出ない局を捨てる。全部捨てると学習データが残らないため）。
- 判断: 将棋の合法手は python-shogi で作る。Kadoka の規則（`kadoka::shogi`）とは `kadoka_legal_dump`（C++ の `generate_legal_moves` を USI で出すツール）で照合し、乱歩 40 局（最大 160 手、6335 局面）で合法手の集合が完全一致することを `tests/yuna/legal_parity_test.py` で検査しています（退けた案: Kadoka の合法手だけを使う。学習の入力を Python 側で作るため、照合で代替）。
- 判断: 残り時間の特徴量は `1 - 手数 / 320` にします（退けた案: 実時間。学習棋譜に時間の記録を使うと、対局の時間制御に学習が依存するため）。

### 仮の値（#316）の追加

| 項目 | 値 | 理由 |
| --- | --- | --- |
| 最善手の確信（`BEST_MASS`） | 0.9 | 実測の前の初期値（#316） |
| 探索のノード上限（`DEFAULT_NODES`） | 5000 | 時間の都合の初期値（#316） |
| 時間の割合の分母（`MAX_PLIES_FEATURE`） | 320 | 対局の最大手数と揃えた初期値（#316） |
| 直前の手の履歴の長さ（`HISTORY_LEN`） | 8 | 初期値（#316） |
| 漏洩検査の件数（`DEFAULT_LEAKAGE_SAMPLES`） | 64 | 全件は時間がかかるため（#316） |
| 教師サンプルの手数（`DEFAULT_SAMPLE_PLIES`） | 80 | 教師の探索の時間を抑えるため（#316） |
| 1 サイクルの局数・手数・エポック | 自己対局 16、判定 20、最大 160 手、易しい段 2、全体 4 | 時間の都合の初期値（#316） |

### 多サイクルの実測（3 サイクル、#316）

自分のリーグの中で、自己対局（g0 同士、温度 1.0、手数上限 320）→ 学習 → 判定（候補対チャンピオン）を 3 回繰り返しました（`tools/yuna/cycle.py --cycles 3`、CPU、seed 0）。各サイクルの候補は、ゲートを通った時だけチャンピオンへ昇格します。学習は毎サイクル新しいモデルから行います。

| サイクル | 自己対局 | 判定（候補 対 チャンピオン） | スコア | Wilson 95%（生の勝敗） | ゲートの下限（引分を半勝ちで数える式） | 判定結果 | 方策 KL（学習前 → 後、自分の行） |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | 16 局（先 0 勝・後 8 勝・引分 8；上限到達 8） | 20 局 W/L/D = 10/0/10（上限到達 10） | 0.75 | [0.531, 0.888] | 0.598 | 通過（昇格） | 8.498 → 7.775 |
| 1 | 16 局（先 8 勝・後 0 勝・引分 8；上限到達 8） | 20 局 W/L/D = 10/0/10（上限到達 10） | 0.75 | [0.531, 0.888] | 0.598 | 通過（昇格） | 8.401 → 7.733 |
| 2 | 16 局（先 0 勝・後 8 勝・引分 8；上限到達 8） | 20 局 W/L/D = 0/10/10（上限到達 10） | 0.25 | [0.112, 0.469] | 0.142 | 未達（昇格せず） | 8.313 → 7.759 |

- 漏洩検査は各サイクルで自分の全 1280 行に対して行い、全項目が通りました（CPU の結果）。
- 判定の下限は、ゲートの式（引分を 2 半勝として試行 2 倍で数える）と、表の Wilson 区間（生の勝敗の区間）で値が違います。昇格の判断はゲートの式に従いますが、引分が多い時は式が楽観的になるため、この差を注記します（#316）。
- 強さの基準はチャンピオン（自己リーグ内）だけです。Kadoka の探索や、他 AI との対局では測っていないため、強さの主張はできません（#316）。
- GPU は使っていません（CPU のみ）。GPU の実行は未検証です（#428）。

### 結果（Kadoka 探索との対局、#316）

- 結果: 40 局、W/L/D = 0/0/40、手数上限到達 40/40（全局が 320 手の引分）。スコア 0.50。
- 判定式（引分を半勝、試行 80、成功 40）の下限は約 0.393。閾値 0.5 を満たさないため、判定は未達です（#316）。
- 開始局面は 20 局とも同じ 8 手でした（`usi_match` の開始局面の作り方に、局ごとの変化が無い。残件 #316）。このため、今回の 40 局は実質 1 つの開始局面の結果です。
- 原因の切り分けは未実施です。学習の周回を増やした再測定は、この結果の後に行う作業として残します（#316）。

### 原因の切り分け（#316）

- 手数上限到達が半分（20 局中 10 局）の原因（項目 4）: 観測では、残りの局は投了（合法手なし）で決着しました。上限に届いた局は、両者が盤上で駒を往復させ、詰みに至らなかったものです。学習した方策は駒の得失を直接は見ていないため、決着の手を選びきれないと考えられます。温度 1.0 により、初期の 4 手周期の循環は見られなくなりました。ただし上限到達の割合は下がっていません。原因を実験で特定したものではありません（残件）。
- サイクル 2 が未達（項目 2）: サイクル 2 の候補の学習の量は、サイクル 0・1 と同じ（エポック数は同じ）です。方策 KL は 8.31 から 7.76 へ下がり、サイクル 0・1 とほぼ同じです。判定は 20 局で、0/10/10 は点推定のスコア 0.25 に対応します。学習の周回は増やしていません。目標の作り方も変えていません。再測定は、Kadoka 探索との対局（上の「強さの基準」）で行います。学習の周回を増やす作業は未実施です（残件）。
- 学習の周回が足りない可能性は残ります。毎サイクル新しいモデルから学習するため、前サイクルの学習が積み上がりません。

### 学習の前提（#316）

- 既存の commit（9414f53 より前）の末尾には、Co-Authored-By の行が残っています。履歴の書き換えは行わず、この設計書に記録します。9414f53 以降の commit には入れていません（#316）。
- GPU は未確認です。すべての実測は CPU で行いました。GPU の bf16 の実行は未検証であり、「CPU のみで完了」とは書きません（#428）。

## 強さの基準と判定の前提（#316）

### 判定式の決定時期（項目 3）

- ゲートの判定式（引分を半勝として数える Wilson 下限。試行 2N、成功 2W+D）は `tools/yuna/gate.py`（c8b7fdd）と `tools/yuna/match_gate.py`（47a63e1）で決めました。どちらも多サイクルの測定（自己リーグの 3 サイクル）より前のコミットです。
- 測定の後で判定式は変えていません。Kadoka 探索との対局の判定も、同じ式（下限 > 0.5）を使います。閾値 0.5 は測定の前に決めた値です（#316 本文は「閾値は実測後に定義する」としているため、この値は仮の値です #316）。

### Kadoka 探索との対局（項目 1）

- 相手: `kadoka_usi_engine`（`go nodes 1`）。ユナも `go nodes 1` 相当（1 手あたり方策の推論 1 回）。同じ探索予算（1 手あたりのノード数 1）で対局します（#316）。
- 先後: 先後交互（`usi_match` の既定）。手数上限 320、開始局面は 8 手の乱歩（`opening_plies 8`）。
- 対象: 自己リーグで昇格したチャンピオン（サイクル 1 の g1）。
- 局数: 40 局（偶数）。判定: 同じ式の下限 > 0.5 で通過（仮の値 #316）。

## 未実施の範囲（#316）

- 強さゲートは 3 サイクルのうち 2 回通り（サイクル 0・1 で昇格）、サイクル 2 は未達です（上の表）。Kadoka 探索との対局の結果は「強さの基準と判定の前提」を参照してください（#316）。
- ユナの USI エンジンの対局は `tools/usi_match` で行えます。学習済みの生徒が探索なしの 1 手読みのため、強さは弱いです（#316）。
- 賢者メリースライム（#16）: 専門家の呼び出しと、C++ の `ParticipantRegistry` への登録は #16 に依存します。現在の教師は Kadoka の探索で代替しています（#16）。
- GPU の bf16 autocast: 経路（`_autocast`）は GPU のときだけ有効化されます。CPU では無効（`amp=False`）を検査済みです。GPU 上の実行はこの環境に GPU が無いため未検証です（#428）。
- Registry への実登録は、登録関数（冪等）と検査までです。リーグ本体の登録は #16 の接続後に行います（#16）。
