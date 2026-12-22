# 神意ゼミの劣等生 ユナ（#316）v1

- 目的: 学習時だけ使える特権情報（隠し情報・深い探索・専門家の合議・対局後の再解析）を持つ教師の判断を、本番で合法に観測できる情報だけを受け取る生徒（ユナ）へ蒸留する方式を定めます。
- 状態: v1 実装（Issue #316）。完了条件は一部が達成、残りが未実装または未達です（後述の状態表）。
- 最終確認日: 2026-12-22
- 関連: [Issue #316 の対応状況](../ai_catalog/ISSUES_356-302.md)、[AI 開発の接続レビュー](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)、[汎用 Preset 契約](PRESET_CONTRACT_V1.md)（#302 の汎用 Privileged Teacher Preset とは分けて扱います）

## 要約

ユナは、教師だけが見られる情報で判断の目標（方策の分布と局面の評価）を作り、生徒がそれを本番入力だけから近似する学習型のAIです。生徒の入力は `DeployFeatures` という型だけで構成し、隠し情報や対局後の値を型として受け取れないようにしました。教師の合議は、深い探索・専門家・対局後の再解析を強さの重みで平均し、教師間の不一致から信頼度の重みを下げます。学習後の生徒は、本番入力だけで方策・価値・信頼度・不確かさ・上位 Expert へ回すかの判定を返します。

v1 は合成局面で動く最小の全体です。対局盤面や Core への接続、リーグ登録、麻雀の belief 目標は未実装です。また、寄与の分離（アブレーション）を実行した結果、確定値の合議を使う総合教師は、本番のみの比較対象を上回りませんでした（後述）。

## 対象読者と使い方

学習型の公式AIを作る開発者向けです。主な入口は次のとおりです（ライブラリ `kadoka_shogi_yuna`、ヘッダー `kadoka/yuna/yuna.hpp`）。

- `generate_synthetic_samples`: 本番で見える部分と隠し部分を持つ合成局面を、乱数種から決定論的に作ります。
- `build_deploy_dataset`: 教師付きの局面から、本番入力と教師の目標だけのデータを作ります。これが生徒の学習データを書き出す唯一の経路です。
- `train_student`: 生徒を蒸留します。
- `StudentModel::predict`: 本番入力から `StudentOutput`（方策・価値・信頼度・不確かさ・上位 Expert への判定・教師の出典・教師との差の見積もり）を返します。
- `audit_leakage`: 隠し情報・対局後情報を乱数化しても出力が変わらないか、呼び出し順で変わらないかを検査します。
- `run_ablation`: 教師の構成ごとに同じ設定で生徒を学習し、未学習局面で比べます。

## 意図の読み取りと判断

Issue #316 は「特権教師の判断を、本番で合法に観測できる情報しか持たない生徒へ圧縮する」ことを求めています。この蒸留は、教師の目標を使って生徒の重みを更新する学習です。そのため、ユナは学習のあるAIとして扱います。

数値（学習率・温度・誤差幅・合議の重み・閾値）は、Issue が求める「初期値は設定化し、既存コードの型名に合わせる」に従い、設定の構造体（`TeacherConfig`、`StudentConfig`）に置きました。初期値の値は Issue に書かれていないため、#316 の仮の値です（ソース上で `#316 初期値` と明記）。Issue は数値の自動更新を求めていないため、自動では動かしません。リーグ結果から人が判断して書き換える入口だけを用意します。

## 可視性と境界

| 可視性 (`Visibility`) | 意味                | 生徒の入力に入るか |
| ------------------ | ----------------- | --------- |
| `DEPLOY_VISIBLE`   | 本番で合法に観測できる       | 入る        |
| `TRAIN_PRIVILEGED` | 学習時の教師だけが見られる隠し情報 | 入らない      |
| `POST_GAME_ONLY`   | 対局終了後の再解析値        | 入らない      |
| `TEACHER_INTERNAL` | 教師の内部値（誤差の種）      | 入らない      |
| `TARGET_ONLY`      | 蒸留目標と評価専用の真の値     | 入らない      |

- 生徒の入力は `StudentInput` で、`DeployFeatures` だけで構成します。`PrivilegedFeatures` と `PostGameFeatures` は型として変換できず、静的検査（`static_assert`）で確認します。
- 本番特徴量の名前に `future_`、`hidden_`、`teacher_`、`post_game_`、`opponent_`、`source_`、`privileged_`、`outcome_` を含む接頭辞があれば拒否します（`visibility_violations`）。
- 生徒の署名（`ModelSignature`）は本番特徴量だけを宣言します。

## 蒸留の仕様

1. 教師の目標: 各教師の合法手ごとの評価を、強さの重み（`deep_strength` など）で平均します。不一致は重み付きの分散の平方根です。方策は平均評価を温度 `temperature` で割った softmax、価値は方策による期待値の `tanh` です。信頼度の重みは `1 / (1 + disagreement_scale × 不一致)` です。
1. 教師の構成: 深い探索（`deep_search`、隠し情報を使う誤差小）、専門家の合議（`expert_committee`、隠し情報を使う誤差大）、対局後の再解析（`post_game_reanalysis`）、本番のみの弱い評価（`shallow_deploy`、比較対象）です。
1. 生徒: 合法手ごとの線形スコア `w·x` の softmax を方策とし、局面の線形値 `u·x` の `tanh` を価値とします。学習は信頼度の重み付きの KL 勾配（方策）と平均二乗誤差（価値）で、1局面ずつの SGD です。初期値はゼロです。
1. 教師との差: 学習後の生徒と教師の目標の平均 KL を `teacher_gap_estimate` として保存します。
1. 不確かさ: 方策の正規化エントロピー（候補数の対数で割る）を不確かさとし、`1 - 不確かさ` を信頼度とします。不確かさが `uncertainty_threshold` を超えると `needs_stronger_expert` が真になり、探索量の増加や上位 Expert への振り分けに使えます。候補が1つの時は不確かさを0とします。

## 漏洩検査

`audit_leakage` は次の3つを確かめます。

- 隠し情報（`privileged_position`、`privileged_candidates`）、対局後の値（`post_game_candidates`）、教師の種（`noise_seed`）、評価専用の真の値（`evaluation_truth`）を乱数で置き換えると、出力が変わらないこと。
- 同じ局面を逆順に呼んでも、出力が変わらないこと（キャッシュ汚染の検査）。
- 生徒の経路を通すと、隠し値を混ぜた故意の漏洩モデルは不合格になること（試験で確認）。

## 試験

`kadoka_yuna_test`（CTest 名 `kadoka_yuna_test`）は次を確認します。可視性の名前と型の境界、禁止名の拒否と署名の作成、合成局面の再現性、深い探索が本番のみより真の値に近いこと、目標の範囲・同点の一様分布・空入力の拒否、蒸留で教師との差が縮むこと、不確かさによる上位 Expert の判定、不正設定の拒否、漏洩検査（合格と検出）、アブレーションの実行と判定器の一貫性です。

## アブレーションの実測（v1 の結果）

合成データ（学習 200 局面 seed 101、未学習 100 局面 seed 202、既定の設定）での結果です。

| 構成             | 教師                                                  | 未学習局面の真の分布との KL | 最善手一致率 |
| -------------- | --------------------------------------------------- | --------------- | ------ |
| deep_only      | deep_search                                         | 0.22553         | 0.460  |
| committee_only | deep_search, expert_committee                       | 0.22577         | 0.450  |
| post_game_only | post_game_reanalysis                                | 0.22553         | 0.460  |
| combined       | deep_search, expert_committee, post_game_reanalysis | 0.22567         | 0.450  |
| 本番のみ比較対象       | shallow_deploy                                      | 0.22431         | 0.460  |

- 同一本番計算量（同じ生徒の構造と学習設定）の強度判定（総合教師が本番のみを下回るか）は、**未達**です（0.22567 > 0.22431）。
- 原因の見立て: 教師の目標は隠し情報を含む確定値の合議で、Issue が警告する「確定値をそのまま渡す」形になっています。生徒は隠し情報を見られないため、この目標は近似できず、KL の下限が残ります。本番のみの弱い評価は、大きな誤差が偶然に目標を平らにし、この下限に近い値になっています。belief 型の目標（隠し情報の観測条件付きの期待値を、複数の隠し状態の標本平均で作る）へ変えることが次の課題です。
- 判定を通すために構成や設定を調整していません。

## 状態表（Issue #316 の完了条件）

| 完了条件                                           | 状態     | 根拠・未実装の理由                                               |
| ---------------------------------------------- | ------ | ------------------------------------------------------- |
| 公式AI manifest                                  | 未実装    | 公式個体の登録（manifest）は後続。                                   |
| Privilege Firewall                             | 達成     | `FeatureVector<V>` と `StudentInput`。型の静的検査。             |
| visibility-aware dataset schema                | 達成     | `TeacherSample` の可視性ごとの分割と `build_deploy_dataset`。      |
| deploy-only model signature                    | 達成     | `make_deploy_signature` と `visibility_violations`。      |
| future/hidden/teacher leakage CI               | 達成     | `audit_leakage` と試験。対局後の値も検査。                           |
| privileged Teacher                             | 達成（合成） | 隠し情報を使う合議。実対局の Core 接続は未実装。                             |
| deployable Student                             | 達成（合成） | 線形の方策・価値。                                               |
| rich-target distillation                       | 達成     | 方策分布・価値・信頼度・不一致。                                        |
| Student uncertainty                            | 達成     | 正規化エントロピー、上位 Expert の判定。                                |
| Teacher Committee                              | 達成     | 強さの重み付きの合議と不一致。                                         |
| post-game reanalysis                           | 達成（合成） | 対局後の再解析値を教師の1つとして使う。                                    |
| teacher-gap curriculum                         | 未実装    | 段階的な難易度・温度の調整は後続。                                       |
| imperfect-information belief-compatible target | 未実装    | 上記のとおり、現在は確定値の合議。belief 型は次の課題。                         |
| privilege ablation benchmark                   | 達成     | `run_ablation`。                                         |
| same-deploy-compute strength gate              | 未達     | 実測で総合教師が本番のみを下回らない（上記）。判定器は動く。                          |
| AI Pool / League登録                             | 未実装    | 対局の登録は後続。                                               |
| 賢者メリースライム Expert I/F                           | 部分     | `StudentOutput` の形（方策・価値・信頼度・出典・差・上位 Expert の要否）。接続は後続。 |
| 汎用 Privileged Teacher Preset との分離              | 達成     | ユナのコードは Preset に依存せず、#302 の契約とは別のライブラリにした。              |

## 境界の外

- 対局盤面（将棋）・麻雀の隠し状態の標本化は含みません。合成データだけで検証しています。
- 数値の自動調整、リーグ結果からの自動更新は行いません（Issue が求めていないため）。

承認: 主担当 / 承認日: 2026-12-22
