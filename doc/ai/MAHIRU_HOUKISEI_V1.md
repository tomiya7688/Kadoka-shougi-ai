# 真昼のほうき星（Distributional Value + Risk-aware）v1

- 状態: v1 仕様（一部実装）
- 最終確認日: 2026-12-25
- 関連: [Issue カタログ（#308）](../ai_catalog/ISSUES_356-302.md)、[鳴（Promotion 特化 AI）v1](MEI_PROMOTION_V1.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)

## 要約

真昼のほうき星は、単一の平均値ではなく結果分布（勝ち・引き分け・負けの離散分布）を候補手ごとに保持し、局面の優勢・互角・劣勢・終盤に応じてリスク方針を選ぶ公式AIです。v1 では、分布の指標、局面区分、強制結果の優先、校正指標、リーグ結果から方針を自動で更新する採用判定（信頼区間の下限で判定）を、探索に依存しない純粋関数として実装します。盤面からの分布推定（学習済みモデル）、探索との統合、リーグ登録は未実装で、後続の段階として残します。

## 目的と非目標

- 目的: 同じ平均値でも安定・大崩れ・引き分け寄り・逆転を区別し、局面に合ったリスクを選ぶ。
- 非目標: 常に慎重に指す「守るAI」にすること。平均値だけで設計を正当化すること。

## 学習と調整の扱い（判断の根拠）

Issue #308 は「どの局面でどの risk metric を重視すると勝率が上がるか自体を学習対象にする」「learned/adaptive risk policy」「リーグ対局で最終的な実戦勝率を主指標にする」と書いています。学習は機械学習だけを指さないため、対局結果から方針の数値（区分の境界・重み・alpha）を変える仕組みを Issue が求めていると判断しました。

2026-12-22 の主担当の追加指示により、数値の更新は既定の経路として自動で行います（リーグを繰り返すと強くなる自動調整）。手動で数値を書き換える入口は作りません。

- 更新は、リーグ対局の後に呼び出し側が `tune_policy_from_league` を呼ぶことで行います。人が数値を入力しません。
- 候補は現在の方針の近傍（後述の固定の刻み幅）から決定的に作ります。乱数は使いません。
- 採用するのは、候補の勝率（引き分けは0.5）の 95% Wilson 信頼区間の下限が、閾値 0.5 を超えた時だけです。超えなければ現在の方針を残します。これは「既存設定を上回る」ことの判定として読みます。
- 採用した方針は版（`version`）を変えて記録します。
- 盤面から結果分布を推定する学習モデルは v1 では作りません。分布は呼び出し側が与えます（後続段階）。

## 結果分布の表現

値は [-1, 1] で、正が勝ち、0が引き分け、負が負けです。支持点（昇順、重複なし）と確率（非負、合計1、許容差 1e-9）の組で表します。Issue の候補のうち、categorical（離散分布）を v1 の表現とします。quantile や expectile は後続の比較対象です。

## 指標

| 指標                   | 定義                                        |
| -------------------- | ----------------------------------------- |
| expected_value       | 確率で重みづけした平均                               |
| win_probability      | 値が正のビンの確率（引き分けは勝ちに数えない）                   |
| variance             | 平均まわりの分散                                  |
| downside_probability | 値が downside_level 以下の確率（既定 -0.5、仮の値 #308） |
| comeback_probability | 値が upside_level 以上の確率（既定 0.5、仮の値 #308）    |
| cvar_lower（alpha）    | 最悪側 alpha 確率分の平均                          |
| cvar_upper（alpha）    | 上振れ側 alpha 確率分の平均                         |
| entropy              | ビン数の対数で正規化したエントロピー（不確実性）                  |

alpha の既定値は 0.2（仮の値 #308）です。alpha = 1 のとき CVaR は平均と一致します。

## 局面区分と方針

区分は次の順に決めます（既定値はすべて仮の値 #308）。

1. 局面段階が終盤なら、終盤方針。
1. 優勢度が 0.25 以上なら、優勢方針。
1. 優勢度が -0.25 以下なら、劣勢方針。
1. それ以外は、互角方針。

| 区分  | 点数                                 | 狙い                       |
| --- | ---------------------------------- | ------------------------ |
| 優勢  | (1 - w) * 平均 + w * 下側CVaR（w = 0.5） | 大崩れを避けて勝ち切る              |
| 互角  | 勝率                                 | 期待勝率を中心に選ぶ               |
| 劣勢  | (1 - w) * 平均 + w * 上側CVaR（w = 0.5） | 上振れ・逆転の目を取りにいく           |
| 終盤  | 平均                                 | 分布より詰み・確定結果を優先する前提の単純な比較 |

優勢度・残り時間・不確実性は文脈として受け取ります。v1 の区分判定に使うのは局面段階と優勢度だけで、残り時間と不確実性は再現用の記録（trace）に残します。

## 強制結果の優先

探索が証明した強制結果は分布より優先します。

1. 強制勝ちがあれば、手数の最も短い候補を選ぶ（点数 1）。
1. 全候補が強制負けなら、手数の最も長い候補を選ぶ（点数 -1）。
1. 強制負けを除き、区分の点数が最大の候補を選ぶ。同点は添字の小さい方。

引き分けの証明は、値0だけの点分布として表します。

## 校正（calibration）

- 予測勝率の校正: Brier、log-loss、ECE（既定 10 ビン）を測ります。勝ちを1、引き分けと負けを0とします。
- 分位点カバレッジ: 実際の値が予測の q 分位点以下に入る割合を測ります。良く校正されていれば q に近くなります。
- 群別（source・相手・持ち時間別）の測定は、呼び出し側が群ごとに分けて渡します。
- モデルの版と校正の版は、呼び出し側で別々に記録します。

## リーグ結果による方針の自動更新

1. `make_policy_candidates` が、現在の方針から近傍の候補を作ります。区分の境界（優勢・劣勢の境界）は ±0.05、CVaR の重みは ±0.1、alpha は ±0.05 を1つずつ動かします（刻み幅は仮の値 #308）。候補は 8 件で、範囲外の値は作りません。
1. 呼び出し側が候補をリーグで対局させ、候補ごとの勝ち・引き分け・負けを `LeagueArmResult` として渡します。
1. `tune_policy_from_league` が、対局数が `min_games`（既定 50、仮の値 #308）以上の候補ごとに勝率と 95% Wilson 下限を求めます。
1. 下限が最大の候補を選びます（同点は添字の小さい方）。その下限が `lower_bound_threshold`（既定 0.5、仮の値 #308）を超えたときだけ採用し、超えなければ現在の方針を残します。

採用の判定は、勝率を単独で見ず信頼区間の下限で見ます。少ない対局の偶然の勝ちで方針が動かないようにするためです。

## 実装状況と残り

実装済み（`tools/mahiru_houkisei/`、テスト `tests/mahiru_houkisei_test.cpp`、CMake 名 `kadoka_shogi_mahiru_houkisei` と `mahiru_houkisei_test`）:

- 結果分布と指標（distribution）
- 局面区分、方針の点数、強制結果を優先する着手選択（risk_policy）
- 校正指標と分位点カバレッジ（calibration）
- リーグ結果からの方針の自動更新（採用判定、候補の近傍生成、Wilson 下限）（risk_policy）

未実装（残り、Issue #308 の完了条件に対応）:

- 公式AI manifest、AI Pool / League 登録、Core 盤面からの分布入力（Core adapter）
- 分布を推定する学習モデル（Distributional Value model）と教師データ構築
- 探索との統合（MultiPV の分布、distribution-aware root reranking）と、同一 compute の scalar baseline A/B
- held-out 相手の benchmark、latency・memory・強さの Pareto 評価
- checkpoint と版の管理、賢者メリースライムの Risk-aware Expert I/F

## 完了条件の状態（#308）

| 完了条件 | 状態 | 理由・根拠 |
| --- | --- | --- |
| 公式AI manifest | 未完了 | 依存: AI Pool / Registry（`kadoka_shogi_best_manifest`） |
| Distributional Value model | 未完了 | 依存: 学習モデルと教師データ（#498・#500） |
| 複数distribution representationのbenchmark | 未完了 | categorical のみ実装。quantile・expectile の追加は表現の承認後（#308） |
| calibrated win/return distribution | 未完了 | 校正指標は実装済み。校正済みの出力は学習モデルが必要（#498・#500） |
| adaptive risk decision | 完了 | 区分方針と、リーグ結果による方針の自動更新（`tune_policy_from_league`） |
| 優勢/互角/劣勢でのrisk policy検証 | 完了 | `mahiru_houkisei_test` の方針検査 |
| search integration | 未完了 | 依存: 探索 Core（MultiPV の分布と root reranking） |
| same-compute scalar baseline A/B | 未完了 | 依存: search integration、リーグ対局 |
| AI Pool / League登録 | 未完了 | 依存: AI Pool / Registry（`kadoka_shogi_best_manifest`） |
| held-out opponent benchmark | 未完了 | 依存: AI Pool / League |
| latency/memory/strength Pareto評価 | 未完了 | 依存: search integration、League 対局 |
| checkpoint/versioning | 未完了 | 方針の版（`version`）は実装済み。モデルの checkpoint は学習モデルが必要（#498・#500） |
| 賢者メリースライムRisk-aware Expert I/F | 未完了 | 依存: #16（Meta-AI）、Core 盤面からの分布入力 |
| 汎用Distributional/Risk Presetとの分離 | 完了 | `tools/mahiru_houkisei` は標準ライブラリのみに依存し、Preset 登録（`preset_catalog`）を参照しない |

## 仕様不足（#308）

次の項目は、依存する Issue または未確定の仕様があるため、この段階では実装しません。推測の値は置きません。

- 依存: #217（履歴付きの局面・合法手・終局判定）。Core 盤面からの分布入力（Core adapter）が必要です。
- 依存: #498・#500（学習・推論の固有契約）。Distributional Value model、校正済みの分布、モデルの checkpoint が必要です。
- 依存: #16（賢者メリースライムの Expert I/F）、#302（汎用 Preset 側の契約）。
- 依存: `kadoka_shogi_best_manifest`（AI Pool / Registry）。公式AI manifest と League 登録が必要です。
- 依存: 探索 Core の MultiPV 分布（search integration）。same-compute の比較、held-out 対局、Pareto 評価はこれに依存します。
- 未確定: quantile・expectile の表現の内部型と、benchmark の指標の閾値（承認後に決める）。現在の既定値（既定 -0.5、0.5、alpha 0.2 など）も同様です（#308）。

## 完了確認

`mahiru_houkisei_test` は、同平均の分布の区別、優勢・互角・劣勢・終盤の方針、強制結果の優先、同点と trace、不正入力の拒否、リーグ結果からの方針の採用判定と近傍候補の生成、校正指標と分位点カバレッジを検査します。

承認: 主担当 / 承認日: 2026-12-22
