# Game Discovery AI群 Cross-Game研究基盤 v1（#328）

- 目的: ルールを事前に完全には与えず、環境との相互作用からルールを発見しながら強くなるAI群の、純粋な共通部品（知識段階・ルール信念・競合する規則候補・能動発見の式・費用計上・失敗分類）を定義します。
- 状態: v1 仕様（純粋部分と最小の実行・比較の枠を実装済み。実ゲーム・学習・Core への接続は未実装で、依存先を明記）
- 最終確認日: 2026-12-31
- 関連: [Issue #328](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/328)、[タダシサノウタ #318](../ai_catalog/ISSUES_356-302.md)、[Pure / Reference #317](../ai_catalog/ISSUES_356-302.md)、[#323 可視化](../ai_catalog/ISSUES_356-302.md)、[Cross-game 親 #205](../ai_catalog/ISSUES_251-203.md)

## 要約

Game Discovery は、ルールを学ぶことを手段とし、未知のゲームで勝つことを目的とする研究家系です。この文書は、どのゲームにも依存しない共通の部品を定義します。環境が隠すルールの段階（R0からR5）、ルールを確率と件数の分布として持つ Rule Belief（Beta 事後分布）、競合する規則候補の比較、反例を捨てない保存、行動の価値とルールを調べる価値の式、Rule Discovery Cost の計上、失敗分類の識別名です。実装は `tools/game_discovery/` の `kadoka_shogi_game_discovery` ライブラリで、テストは `kadoka_game_discovery_test` です。ゲームの状態生成・合法手生成・学習器・Core への接続は、この段階では含めません。規則モデルと戦略を分けた実行の枠と比較の行は、小さな試験用の環境で確かめます。

## 対象と対象外

| 区分       | 内容                                                                                                                                      |
| -------- | --------------------------------------------------------------------------------------------------------------------------------------- |
| 対象（実装済み） | 環境・規則モデル・戦略の入出力契約、実行の枠、比較の行、適合率と再現率、知識段階の項目、Rule Belief、反例の保存、評価段階、行動スコア、ルール価値、回復までの相互作用数、Cost の計上、失敗分類、Discovery dataset の1件の検査と食い違い判定 |
| 対象外（未実装） | 下の「未実装と依存先」に列挙した項目。ゲームの Adapter・学習・Core の接続を要する                                                                                         |

## 入出力契約と実行の枠

```mermaid
flowchart LR
  E[環境 IDiscoveryEnvironment] -->|観測| L[run_episode]
  R[規則モデル IRuleModel] -->|合法確率と情報利得| L
  S[戦略 IStrategy] -->|勝率寄与| L
  L -->|行動| E
  E -->|合法性と報酬と終局| L
  L -->|合法性| R
  L -->|合法な行動の報酬| S
```

- 観測は局面の識別子と行動語彙です。合法手は R0 だけが持ちます。R1 以上の観測に合法手があれば、情報漏れとして拒否します。
- 戦略は規則モデルを参照せず、合法に実行できた行動からだけ学びます。同じ局面で違法だった行動は、局面が進むまで候補から外します。
- Frozen では規則モデルも戦略も更新しません。online は対局中の更新、between-game は利用側が dataset の記録を規則モデルへ再投入する段階です。
- R0 では規則モデルを呼ばず、違法危険と情報利得を 0 にします（全ルールを与える対照）。
- 費用の単位は呼び出し回数です。時計の消費の計測は未実装です（依存: #323 と対局実行）。
- `TabularRuleModel` は局面と行動の組ごとの信念を持つ基準の実装です。情報利得は `1/(1+観測件数)` の仮の式です（#328）。
- 環境の契約は #208 の Game Adapter が取り込まれるまでの最小形です。取り込み後は Adapter を包んで実装し、型を二重に持ち続けません。
- 退けた案: #208 の型を先に推測して作る案は、後で二重の契約になるため退けました。規則モデルと戦略を1つの interface にする案は、Rule / Strategy 分離を検査できないため退けました。

## 比較の枠

`BenchmarkRow` は AI、ゲーム（変種を含む識別子）、知識段階、学習器の出発点ごとの1行です。`missing_full_rules_controls` は R0 の対照が無い組を列挙します。空でない比較は成立しません。Issue の6条件は次のように表します。

| Issue の条件                           | 知識段階               | 学習器の出発点     |
| ----------------------------------- | ------------------ | ----------- |
| full rules supplied                 | R0                 | Scratch     |
| legality only supplied              | R1（合法・違法の応答だけを与える） | Scratch     |
| transition unknown                  | R2                 | Scratch     |
| almost no rules                     | R5                 | Scratch     |
| pretrained rule learner             | 対象の段階              | Pretrained  |
| cross-game transferred rule learner | 対象の段階              | Transferred |

- 「legality only supplied」は R0（合法手の一覧を渡す）とも読めます。R0 は full rules の対照と区別できなくなるため、合法性の応答だけを与える R1 と解釈しました（#328）。
- 条件ごとの列挙型を別に持つ案は、知識段階と重複して食い違うため退けました。
- 現在の試験環境が隠すのは合法性だけです。R2 以上で遷移や報酬を実際に隠すことは、環境側（#208 の Adapter）の実装に依存します。
- 適合率と再現率は、試した行動だけから求めると偏ります。比較には固定した探査集合を使います（正解率は `probe_accuracy`）。実ゲームの探査集合の作成は未接続です（依存: #208）。
- Rating と time to X Rating はリーグの実行が必要です（依存: #323）。
- cross-game の実ゲーム（Shogi、Othello、Chess、Mahjong、Tetris）は #205 と #208 に依存します。Mahjong の隠れた情報と chance は、観測の拡張が #208 で決まるまで扱いません。
- 回復の測り方: 変更後の記録から相互作用ごとの正誤（食い違いなしを 1）を作り、`interactions_to_recover` へ渡します。1件ごとの値は粗いため、探査集合の正解率が使えるようになれば置き換えます（#328）。

## 最初の公式 AI の設計（未実装）

最初の「ルールを覚えつつ勝つ」AI は、Family A の Rule-Belief Planner とします。公式名と機械名は未定です（#328）。`pure_rule_belief_planner_v1` は同じ系統の表形式の参照個体で、公式 AI とは別です。

| 案                           | 判定       | 理由                                     |
| --------------------------- | -------- | -------------------------------------- |
| A. Rule-Belief Planner      | 採用       | 信念と反例を読めるため失敗分類を確かめやすい。この基盤の部品をそのまま使える |
| B. Latent Game Scientist    | 後続       | World Model の学習が必要で、規則の誤りを直接確かめにくい     |
| C. Active Experimenter      | A の設定で表す | 情報利得の重み β を上げた形に当たる                    |
| D. Bayesian Rule Hunter     | A に含める   | 複数の規則候補は `RuleHypothesisSet` で持てる      |
| E. Program-Synthesis Player | 後続       | 規則を書く DSL の設計が別に必要                     |
| F. Meta-Rule Learner        | 後続       | 複数ゲームの Adapter が前提（#205、#208）          |

- 最初の対象: 将棋の R1。このリポジトリに合法手の判定器があり、環境の審判に使えます。Othello から始める案は、判定器と Adapter がこのリポジトリに無いため退けました。
- 構成: 規則モデルは局面の特徴から合法確率を出す学習器（#318 の legality head を再利用）、戦略は #210 の探索を予測合法手の上で使います。`TabularRuleModel` は汎化しないため、公式 AI には使いません。
- 合格の目安: Frozen で、ランダム合法手に対する勝率の 95% 下限が 0.5 を超え、違法な提案の割合を併記する（仮の値、#328）。
- 依存: #208、#210、#318、評価実行は #323。大規模な学習はこれらの取り込みまで始めません。

## Rule Knowledge Level

環境が隠すルールの段階です。段階は累積で、番号が大きいほど隠す項目が増えます（R3 は legality・transition・terminal_reward を隠す）。同じ AI を R1 から R5 で評価し、どこまで自力で発見できるかを測ります。

| 段階  | 隠す項目（累積）              | 意味             |
| --- | --------------------- | -------------- |
| R0  | なし                    | 合法手を渡す基準（全部既知） |
| R1  | legality              | 行動の合法性が未知      |
| R2  | legality・transition   | 状態遷移の規則も未知     |
| R3  | 上に加えて terminal_reward | 終局判定と報酬の意味も未知  |
| R4  | 上に加えて object_roles    | 駒や対象物の役割も未知    |
| R5  | 上に加えて game_structure  | ゲーム全体の構造も未知    |

識別名は `R0` から `R5` の完全一致だけを受け付けます。それ以外は `std::invalid_argument` で拒否します。段階の定義は Issue の R0 から R5 の記述に従い、「段階は累積」は本書の解釈です。

## Rule Belief（ルールの信念）

ルールは単一の確定表ではなく、Beta 事後分布として持ちます。合法の件数を `legal_count`、違法の件数を `illegal_count`、予測と食い違った件数を `contradiction_count` とします。

- 事後平均: `(prior_legal + legal_count) / (prior_legal + prior_illegal + legal_count + illegal_count)`
- 状態:
  - 観測 0 件なら **未知**（Unknown）
  - 件数の下限を満たし、事後平均が `confirm_tail` 以下、または `1 - confirm_tail` 以上なら **確定**（Confirmed）
  - それ以外は **不確実**（Uncertain）
- 観測の更新は評価段階に従います。Frozen では更新を禁止し、`std::logic_error` を送出します。
- 食い違いの観測（`is_counterexample`）は、食い違ったかどうかにかかわらず `CounterexampleStore` に保存します。失敗した行動も学習上の価値が高いため、捨てません。

## 評価段階

3 つを混同しないために、段階を型で区別します。

| 段階                       | 意味                       | 信念の更新 |
| ------------------------ | ------------------------ | ----- |
| OnlineDiscovery          | 対局中にも規則の信念を更新する（時計を消費する） | 許可    |
| BetweenGameConsolidation | 対局後に規則を整理・圧縮・検証する        | 許可    |
| Frozen                   | 学習済みの規則を固定し、純粋な棋力を評価する   | 禁止    |

## 競合する規則候補（Rule Hypothesis）

同じ対象の合法性について、競合する規則の規則候補を複数並べて持ちます。`RuleHypothesisSet` は規則候補を名前付きで登録し、1回の観測を各規則候補の予測と照らして、それぞれの `RuleBelief` へ加えます。規則候補の予測値は利用側（ゲームの Adapter）が与え、この型は予測を生成しません。

- `observe` は、評価段階と予測の件数を先に検査します。Frozen や件数の不一致では、どの規則候補も変更しません。
- 最有力の規則候補（`leading`）は次の順で選びます。
  1. 食い違いの件数が最も少ない規則候補
  1. 同点なら観測件数が多い規則候補
  1. さらに同点なら登録順が先の規則候補
- 退けた案: 事後平均が最も高い規則候補を選ぶ案は、予測が外れた件数を見ないため、合法が多い環境で「何でも合法」とする規則候補を有利にしてしまうので退けました。食い違いの件数を主にすると、観測件数の違う規則候補を比べられるよう、同点の基準に件数を置きました（#328）。
- 名前は空にできず、重複も拒否します。

## 行動の価値とルールを調べる価値

対局目的（`DiscoveryMode`）で情報利得の重み β を変えます。学習中は探索的に試し、対局中は既知のルールを優先します。

```text
Score(action) = WinValue + β * InformationGain - IllegalRisk - CatastrophicRisk
RuleQueryValue = StrategicValue / (InteractionCost + ComputeCost)
```

- `score_action` は全入力の有限性と範囲を検査します。情報利得は 0 以上、危険度は 0 から 1 です。
- `rule_query_value` は費用の和が 0 の時に `std::invalid_argument` を送出します。費用 0 の価値は無限大になるため、拒否します。
- `select_rule_to_query` は、調べる候補の中から規則を調べる価値が最大のものの位置を返します。候補が空なら空を返し、同点なら先頭の候補を選びます。候補の列挙はゲーム側の Adapter が行います。
- 王手周辺の未知の合法性のように、勝率へ効く規則を優先するために、戦略価値の大きさで比べます。

## Rule Plasticity（ルール変更への適応）

ルールが変わった後、正解率が閾値に達するまでの相互作用数を `interactions_to_recover` で求めます。変更前の知識に固執した場合は、閾値に達しないことがあり、その時は空を返します。先頭の要素は 1 回目の相互作用後の正解率です。

## Rule Discovery Cost（計算量と相互作用の計上）

`DiscoveryCostLedger` は、環境との相互作用数と、計算の種類ごとの計算量を記録します。計算の種類は次の 7 つで、Total Compute の式に対応します。

```text
TotalCompute = RuleDiscovery + ActionProposal + LegalityInference + TransitionInference
             + StrategyEvaluation + Search + LearningUpdate
```

- 計算量は抽象単位です。ノード数や時間などの単位は、利用側が 1 つに統一します。
- 節目（`mark_milestone`）は初到達の時点だけを記録します。`first_legal_competence` や `first_win` の時点の相互作用数と Total Compute を、後から比べられます。
- `rule_discovery_share` は、Total Compute に占める Rule Discovery の割合です。合計が 0 なら 0 を返します。
- 通常の AI との比較では、この不利を隠しません。

## Discovery dataset（1件の記録）

Rule Discovery dataset の1件を `DiscoveryRecord` で表します。observation、提案行動、予測の合法性と遷移、規則候補、確信度、実際の feedback、食い違い、情報利得、戦略価値、モデル版を持ちます。失敗した行動も捨てず、このレコードとして残す対象です。

- `validate_record` は、提案行動とモデル版が空でないこと、確信度が 0 以上 1 以下であること、情報利得が有限かつ 0 以上であること、戦略価値が有限であることを検査し、違反は `std::invalid_argument` で拒否します。
- `is_contradiction` は、予測と feedback の両方があり値が異なる時だけ真にします。どちらか欠ければ偽です。
- observation は利用側が直列化した文字列を入れます。直列化の形式は仕様不足のため未定です。保存先（dataset_registry）への登録は未実装です。

## 失敗分類（failure taxonomy）

`DiscoveryFailure` は次の 14 件です。識別名は `to_string` で得られ、この表と一致します。

| 識別名                           | 意味                |
| ----------------------------- | ----------------- |
| RULE_HALLUCINATION            | 存在しない規則を信じる       |
| ILLEGAL_CONFIDENCE            | 違法な行動に高い確信を持つ     |
| RULE_UNDEREXPLORATION         | 必要な規則を調べ足りない      |
| RULE_OVEREXPLORATION          | 勝敗に効かない規則を調べすぎる   |
| STRATEGY_BEFORE_RULES         | 規則が分かる前に戦略へ進む     |
| RULES_WITHOUT_STRATEGY        | 規則は分かったが勝てない      |
| CATASTROPHIC_RULE_PERSISTENCE | 古いルールを信じ続ける       |
| SPURIOUS_RULE                 | 偶然の相関を規則とみなす      |
| REWARD_MISIDENTIFICATION      | 報酬の意味を取り違える       |
| TERMINAL_RULE_FAILURE         | 終局の規則を誤る          |
| ACTION_SPACE_COLLAPSE         | 行動の候補が一種類に偏る      |
| COMPUTE_DROWNED_BY_DISCOVERY  | 発見の計算に押されて強さが伸びない |
| TRANSFER_NEGATIVE             | 別ゲームの規則の移植が害になる   |
| VARIANT_ADAPTATION_FAILURE    | 変種のルールに適応できない     |

## 既定値

仕様が固まっていない数値は、次の既定値を使います。既存の類似実装に同種の定数はありません（既存の confidence scorer の基準値は探索量や評価値に対するもので、ルール発見には当てはまりません）。そのため一般的な値を採り、すべて #328 として明記します。

| 名前                          | 既定値  | 根拠                                   |
| --------------------------- | ---- | ------------------------------------ |
| prior_legal / prior_illegal | 1    | 一様事前分布（Laplace 型）。#328               |
| confirm_min_evidence        | 10   | 観測件数の下限。事後平均の条件が主で、下限は混在した観測を補う。#328 |
| confirm_tail                | 0.05 | 事後平均を両端 5% の外に置いて確定とみなす。#328         |
| 学習時の β（Training）            | 0.5  | 探索的な試行を残しつつ、勝率を主にする。#328             |
| 対局時の β（Tournament）          | 0    | 既知のルールを優先する。#328                     |
| 回復の閾値                       | 0.9  | 変更後の正解率がこの値に達したら回復とみなす。#328          |

## 実装状況（完了条件との対応）

| 完了条件                          | 状態                                                                                     |
| ----------------------------- | -------------------------------------------------------------------------------------- |
| Rule Knowledge Level 仕様       | 実装済み（段階と隠す項目）                                                                          |
| Rule Belief 共通 contract       | 実装済み（Beta 事後分布、状態、反例の保存、競合する規則候補 `RuleHypothesisSet`）。規則候補の予測の生成は未実装（依存: ゲームの Adapter） |
| Active Rule Discovery         | 実装済み（行動スコア、ルール価値、対局目的の β、調べる候補の選択 `select_rule_to_query`）。候補の列挙は未実装（依存: ゲームの状態と行動の列挙）  |
| Rule / Strategy 分離            | 実装済み（`IRuleModel`・`IStrategy`・`run_episode`）。Core の探索・評価との接続は未実装（依存: #208、#210）        |
| Discovery dataset の1件         | 実装済み（レコードの型、検査、食い違い判定）。保存は未実装（依存: dataset_registry）                                    |
| online / offline / frozen 評価  | 実装済み（評価段階と更新の可否、Frozen の実行、対局後の整理 `consolidate_records`）。対局の時計は未接続（依存: リーグの対局実行 #323）  |
| Rule Discovery Cost telemetry | 実装済み（相互作用、計算種別、節目）。実測値の収集は未実装（依存: 学習・対局の計測）                                            |
| variant adaptation benchmark  | 実装済み（適応曲線 `run_variant_adaptation`、試験環境の変種）。実ゲームの変種は未接続（依存: #208）                      |
| cross-game benchmark          | 比較の行、R0 対照の検査、移植の利得を実装済み（試験環境2種）。実ゲームは未接続（依存: #205、#208）                               |
| failure taxonomy              | 実装済み（14 件と識別名）                                                                         |
| Pure / Reference 登録           | 実装済み（`pure_registry` の2手法）。AI Pool / League への投入は未接続（依存: #209、#317）                    |
| #323 統合                       | 渡す値と1行の JSON 出力 `to_json_line` を実装済み。画面の表示は未接続（依存: #323）                               |
| 最初の「ルールを覚えつつ勝つ」公式 AI の設計      | 設計済み（上の節）。実装と学習は未実装（依存: #208、#210、#318）                                                |

## Pure / Reference 登録

学習（信念の更新）と評価（Frozen の実行）が揃う手法だけを `pure_discovery_entries` に登録します。

| 機械名                           | 表示名                                  | 学習時の対局目的 | Frozen の対局目的 |
| ----------------------------- | ------------------------------------ | -------- | ------------ |
| pure_rule_belief_planner_v1   | Tomiya pure Rule Belief Planner AI   | Training | Tournament   |
| pure_active_rule_discovery_v1 | Tomiya pure Active Rule Discovery AI | Training | Training     |

どちらも `TabularRuleModel` を使う参照個体です。汎化しないため、下の節の公式 AI とは別です。`pure_latent_game_discovery_v1`、`pure_program_synthesis_rules_v1`、`pure_meta_rule_learning_v1` は学習器が無いため登録しません。名前だけを先に登録する案は、実行できない個体が一覧に出るため退けました。

## 対局後の整理・適応曲線・移植の利得・出力

- 対局後の整理: `consolidate_records` は Frozen などで貯めた記録を `BetweenGameConsolidation` 段階で反映し、反映直前の食い違いを数えます。この段階の `run_episode` は `std::invalid_argument` で拒否します。整理段階でも対局できる案は、オンライン発見と区別できないため退けました。
- 適応曲線: `run_variant_adaptation` は学習器に見せない探査集合の正解率を、変更直後とエピソードごとに記録します。試した行動だけの正解率は偏るため退けました。未回復のうち、正解率が一度も上がらなければ CATASTROPHIC_RULE_PERSISTENCE、上がったが届かなければ VARIANT_ADAPTATION_FAILURE とします。
- 移植の利得: `1 - 移植後の相互作用数 / 未学習の相互作用数` です。同じ到達目標を使います。負の値は TRANSFER_NEGATIVE に当たります。どちらかが未到達なら値を持ちません。到達時点の正解率の差を使う案は、環境ごとの相互作用の節約を比べられないため退けました。
- #323 向けの出力: `to_json_line` は比較の1行を JSON の1行にします。未測定の値は `null` にします。

## 未実装と依存先

- 実ゲームの状態生成・合法手の列挙・近傍状態の生成、遷移と終局の隠蔽: 依存: #205、#208
- 予測合法手の上の探索: 依存: #210
- manifest と AI Pool / League への投入: 依存: #209、#317
- 合法性の学習器の再利用: 依存: #318
- Dataset の保存（レコードの型と検査は実装済み）: 依存: dataset_registry への登録
- observation の直列化形式: 仕様不足（利用側の表現が決まってから定める）
- 画面の表示、Rating、時計: 依存: #323
- 実ゲームでの移植の利得の測定: 依存: #205、#208

## 仕様不足（#328）

Issue #328 の本文に次の定義がなく、推測で決めずに未定として残します。決めるまで、該当する値は利用側が与え、この部品は値の算出方法を持ちません。

| 項目                                    | 不足している内容                                 | 現状の扱い                            |
| ------------------------------------- | ---------------------------------------- | -------------------------------- |
| WinValue・IllegalRisk・CatastrophicRisk | 勝率への寄与、違法の危険、壊滅的な危険をどう数値化するか             | 利用側が 0 以上（危険は 0 から 1）の値を渡す（#328） |
| InformationGain                       | 情報利得の算出方法（例: 信念の分散の減少量か、エントロピーか）         | 利用側が 0 以上の有限値を渡す（#328）           |
| StrategicValue                        | 規則を解決した時の戦略価値の見積もり方法                     | 利用側が有限値を渡す（#328）                 |
| InteractionCost・ComputeCost の単位       | 相互作用と計算量を同じ尺度で比べるための換算                   | 利用側が 1 つの単位に統一する（抽象単位、#328）      |
| 規則候補の予測の生成                            | 観測から予測の合法性と遷移を作る手続き（ゲーム側の Adapter の I/F） | 未実装（依存: #205 の共通 I/F）            |
| observation の直列化形式                    | 利用側の表現と保存形式                              | 未定（依存: dataset_registry）         |
| 段階の累積                                 | Issue は R0 から R5 の一覧だけを示す                | 累積と解釈する（本書の解釈、#328）              |
| 既定値の根拠                                | β、回復閾値、確定の件数下限・両端                        | 一般的な値を採る（#328。類似実装に同種の定数がない）     |
| 変種（variant）の定義                        | 運動規則・得点・盤の大きさなどの変更の表し方                   | 未定（依存: ゲーム側の変種定義）                |
| 最初の公式 AI                              | 公式名、評価の打ち切り条件                            | 未定（#328。対象と勝率の目安は上の設計節）          |
