# Game Discovery AI群 Cross-Game研究基盤 v1（#328）

- 目的: ルールを事前に完全には与えず、環境との相互作用からルールを発見しながら強くなるAI群の、純粋な共通部品（知識段階・ルール信念・競合する規則規則候補・能動発見の式・費用計上・失敗分類）を定義します。
- 状態: v1 仕様（純粋部分を実装済み。ゲーム側・学習・Core への接続は未実装で、依存先を明記）
- 最終確認日: 2026-12-25
- 関連: [Issue #328](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/328)、[タダシサノウタ #318](../ai_catalog/ISSUES_356-302.md)、[Pure / Reference #317](../ai_catalog/ISSUES_356-302.md)、[#323 可視化](../ai_catalog/ISSUES_356-302.md)、[Cross-game 親 #205](../ai_catalog/ISSUES_251-203.md)

## 要約

Game Discovery は、ルールを学ぶことを手段とし、未知のゲームで勝つことを目的とする研究家系です。この文書は、どのゲームにも依存しない共通の部品を定義します。環境が隠すルールの段階（R0からR5）、ルールを確率と件数の分布として持つ Rule Belief（Beta 事後分布）、競合する規則規則候補の比較、反例を捨てない保存、行動の価値とルールを調べる価値の式、Rule Discovery Cost の計上、失敗分類の識別名です。実装は `tools/game_discovery/` の `kadoka_shogi_game_discovery` ライブラリで、テストは `kadoka_game_discovery_test` です。ゲームの状態生成・合法手生成・学習器・Core への接続は、この段階では含めません。

## 対象と対象外

| 区分       | 内容                                                                  |
| -------- | ------------------------------------------------------------------- |
| 対象（実装済み） | 知識段階の項目、Rule Belief、反例の保存、評価段階、行動スコア、ルール価値、回復までの相互作用数、Cost の計上、失敗分類、Discovery dataset の1件の検査と食い違い判定 |
| 対象外（未実装） | 下の「未実装と依存先」に列挙した項目。ゲームの Adapter・学習・Core の接続を要する                     |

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

## 競合する規則規則候補（Rule Hypothesis）

同じ対象の合法性について、競合する規則の規則候補を複数並べて持ちます。`RuleHypothesisSet` は規則候補を名前付きで登録し、1回の観測を各規則候補の予測と照らして、それぞれの `RuleBelief` へ加えます。規則候補の予測値は利用側（ゲームの Adapter）が与え、この型は予測を生成しません。

- `observe` は、評価段階と予測の件数を先に検査します。Frozen や件数の不一致では、どの規則候補も変更しません。
- 最有力の規則候補（`leading`）は次の順で選びます。
  1. 食い違いの件数が最も少ない規則候補
  2. 同点なら観測件数が多い規則候補
  3. さらに同点なら登録順が先の規則候補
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

Rule Discovery dataset の1件を `DiscoveryRecord` で表します。observation、提案行動、予測の合法性と遷移、規則規則候補、確信度、実際の feedback、食い違い、情報利得、戦略価値、モデル版を持ちます。失敗した行動も捨てず、このレコードとして残す対象です。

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

| 完了条件                          | 状態                                                                |
| ----------------------------- | ----------------------------------------------------------------- |
| Rule Knowledge Level 仕様       | 実装済み（段階と隠す項目）                                                     |
| Rule Belief 共通 contract       | 実装済み（Beta 事後分布、状態、反例の保存、競合する規則規則候補 `RuleHypothesisSet`）。規則候補の予測の生成は未実装（依存: ゲームの Adapter） |
| Active Rule Discovery         | 実装済み（行動スコア、ルール価値、対局目的の β、調べる候補の選択 `select_rule_to_query`）。候補の列挙は未実装（依存: ゲームの状態と行動の列挙）    |
| Rule / Strategy 分離            | 未実装（依存: Core の探索・評価との接続）                                          |
| Discovery dataset の1件         | 実装済み（レコードの型、検査、食い違い判定）。保存は未実装（依存: dataset_registry）                  |
| online / offline / frozen 評価  | 実装済み（評価段階と更新の可否）。実際の運用は未実装（依存: リーグの対局実行）                          |
| Rule Discovery Cost telemetry | 実装済み（相互作用、計算種別、節目）。実測値の収集は未実装（依存: 学習・対局の計測）                       |
| variant adaptation benchmark  | 指標のみ実装済み（回復までの相互作用数）。変種の定義は未実装（依存: ゲーム側の変種定義）                     |
| cross-game benchmark          | 未実装（依存: Game Adapter と #205 の共通 I/F）                              |
| failure taxonomy              | 実装済み（14 件と識別名）                                                    |
| Pure / Reference 登録           | 未実装（依存: Pure 参照実装の学習・評価）                                          |
| #323 統合                       | 未実装（依存: #323 の可視化）                                                |
| 最初の「ルールを覚えつつ勝つ」公式 AI の設計      | 未実装（依存: 上記の学習・Adapter・Core の接続）                                   |

## Pure / Reference 候補（未登録）

Issue の候補名は、登録の条件（学習と評価の実装）が揃うまで登録しません。登録の候補は `pure_rule_belief_planner_v1`、`pure_active_rule_discovery_v1`、`pure_latent_game_discovery_v1`、`pure_program_synthesis_rules_v1`、`pure_meta_rule_learning_v1` です。

## 未実装と依存先

- ゲームの状態生成・合法手の列挙・近傍状態の生成: ゲーム側の Adapter（依存: #205 の共通 I/F）
- Rule Hypothesis（競合する規則候補）の表現と選択: 依存: 規則候補の定義
- Rule / Strategy 分離の接続: 依存: Core の探索・評価
- Dataset の保存（レコードの型と検査は実装済み）: 依存: dataset_registry への登録
- observation の直列化形式: 仕様不足（利用側の表現が決まってから定める）
- cross-game と variant のベンチマーク、#323 の表示: 依存: #205、#323
- 学習と公式 AI の設計: 依存: 上記すべて

## 仕様不足（#328）

Issue #328 の本文に次の定義がなく、推測で決めずに未定として残します。決めるまで、該当する値は利用側が与え、この部品は値の算出方法を持ちません。

| 項目 | 不足している内容 | 現状の扱い |
| --- | --- | --- |
| WinValue・IllegalRisk・CatastrophicRisk | 勝率への寄与、違法の危険、壊滅的な危険をどう数値化するか | 利用側が 0 以上（危険は 0 から 1）の値を渡す（#328） |
| InformationGain | 情報利得の算出方法（例: 信念の分散の減少量か、エントロピーか） | 利用側が 0 以上の有限値を渡す（#328） |
| StrategicValue | 規則を解決した時の戦略価値の見積もり方法 | 利用側が有限値を渡す（#328） |
| InteractionCost・ComputeCost の単位 | 相互作用と計算量を同じ尺度で比べるための換算 | 利用側が 1 つの単位に統一する（抽象単位、#328） |
| 規則候補の予測の生成 | 観測から予測の合法性と遷移を作る手続き（ゲーム側の Adapter の I/F） | 未実装（依存: #205 の共通 I/F） |
| observation の直列化形式 | 利用側の表現と保存形式 | 未定（依存: dataset_registry） |
| 段階の累積 | Issue は R0 から R5 の一覧だけを示す | 累積と解釈する（本書の解釈、#328） |
| 既定値の根拠 | β、回復閾値、確定の件数下限・両端 | 一般的な値を採る（#328。類似実装に同種の定数がない） |
| 変種（variant）の定義 | 運動規則・得点・盤の大きさなどの変更の表し方 | 未定（依存: ゲーム側の変種定義） |
| 最初の公式 AI | 対象ゲーム、勝率の閾値、評価の打ち切り条件 | 未定（依存: 学習と評価の実装） |
