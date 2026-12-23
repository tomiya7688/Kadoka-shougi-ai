# Game Discovery 群 v1（ルールを発見しながら強くなる Cross-Game 研究）

- 目的: ゲームのルールを事前に完全には与えず、環境との相互作用からルールを発見しながら強くなる AI 群の共通契約（Rule Knowledge Level、Rule Belief、Active Rule Discovery、Rule/Strategy 分離、評価の3モード、Rule Discovery Cost、失敗分類）を定めます。
- 状態: v1 設計（共通契約の純粋層を実装。学習、Game Adapter、ベンチマーク、GUI は後続単位）
- 最終確認日: 2026-12-23
- 関連: [Issue #328](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/328)（親 #205）、[競技個体 Registry v1](../PARTICIPANT_REGISTRY_V1.md)、[鳴（Promotion 特化の公式AI）v1](../MEI_PROMOTION_V1.md)、関連 Issue #302 #317 #318 #323

## 要約

Game Discovery 群は、ルールを「与えられた前提」ではなく「学ぶ対象」として扱う研究 family です。ルールを学ぶことは手段で、未知のゲームで勝つことが目的です。この文書は、ルールの未知の段階（R0〜R5）、ルールを仮説の分布として持つ Rule Belief、問い合わせの価値、探索の混合スコア、評価の3モード、コストの記録、失敗分類を、既存の手法（鳴・酒酔いアメーバ・ダイナミックマシン）と同じ形で定めます。

タダシサノウタ（#318）は「合法手を学ぶこと」そのものが目的の純粋な Legality Learner として残し、勝つ AI へ拡張しません。Game Discovery 群は、その legality head や反例の生成を再利用する側です。

## 範囲と対象外

- 範囲: 共通契約（段階、Belief、価値、混合スコア、コスト、失敗分類）の純粋層、3モードと Rule/Strategy 分離の仕様、評価と比較の仕様、最初の公式AIの設計方針。
- 対象外: 学習器そのもの、Game Adapter（将棋以外のゲームの盤面と合法手）、variant 変更の実行、ベンチマークの実行、GUI（#323）、Pure/Reference の Registry への登録の実施。

## 構成

| 部品                                         | 場所                                                                                                                    | 状態             |
| ------------------------------------------ | --------------------------------------------------------------------------------------------------------------------- | -------------- |
| 共通契約（段階・Belief・価値・混合スコア・コスト・失敗分類）          | `tools/game_discovery/include/kadoka/game_discovery/rule_discovery.hpp`、`tools/game_discovery/src/rule_discovery.cpp` | 実装             |
| 検査                                         | `tests/game_discovery_test.cpp`（CTest の `game_discovery_test`）                                                        | 実装             |
| 学習器（legality head、反例生成）                    | #318 の成果を再利用する予定                                                                                                      | 前提不足（main に無い） |
| Game Adapter（Othello・Chess・Mahjong・Tetris） | 未作成                                                                                                                   | 後続単位           |

依存は標準ライブラリのみです。盤面や合法手の取得は含めません。観測の結果（合法か、予測と一致したか）は呼び出し側が渡します。

## Rule Knowledge Level

同じ AI を R0〜R5 で評価し、どこまで自力で発見できるかを測ります。段階 Rn は、R1〜Rn の側面を未知にします（累積）。

| 段階  | 未知にする側面（`RuleAspect`） | 意味           |
| --- | --------------------- | ------------ |
| R0  | なし                    | 合法手が与えられる    |
| R1  | Legality              | 行動の合法性が未知    |
| R2  | Transition            | 行動による状態遷移も未知 |
| R3  | TerminalReward        | 終局条件と報酬も未知   |
| R4  | PieceRole             | 駒・対象の役割も未知   |
| R5  | GameStructure         | ゲーム全体の構造も未知  |

`is_hidden(level, aspect)` は、段階 `Rn` で側面 `i`（R(i+1) に対応）が未知かを返します。

## Rule Belief（共通契約）

ルールは単一の確定表ではなく、仮説の分布として持ちます。1つの行動の合法性について、次の値を保存します。

- `legal_evidence` と `illegal_evidence`: 環境が答えた回数
- `contradictions`: 仮説の予測と環境の答えが食い違った回数（反例）
- `probability_legal()`: `(legal + a) / (legal + illegal + a + b)`。事前分布は `a = b = 1`（仮の値。#328）
- `confidence()`: `n / (n + 10)`（仮の値。#328）。証拠が増えるほど 1 に近づく
- `status()`: 次の区分を返す

| 区分        | 条件                                              |
| --------- | ----------------------------------------------- |
| Unknown   | 証拠が無い                                           |
| Contested | 反例がある（確率が極端でも確定にしない）                            |
| Confirmed | 反例が無く、証拠が 20 件以上（仮の値。#328）、確率が 0.95 以上か 0.05 以下 |
| Uncertain | 上記以外                                            |

反例は最重要のデータです。仮説が「合法」と予測し環境が「違法」と答えたら、`observe(false, true)` で記録します。反例の近傍の状態を生成して仮説の境界を絞る処理は、#318 の成果を使う後続単位です。

## Active Rule Discovery

全ルールを均等に調べません。未知の情報が分かると勝率がどれだけ改善するかで問い合わせを選びます。

```
RuleQueryValue = expected strategic gain / (interaction cost + compute cost)
```

- `rule_query_value` は、各費用が 0 より大きいことを要求します。0 以下なら `std::invalid_argument` を投げます。
- 王手周辺の未知の合法性は戦略価値が高く、端の特殊なケースは後回しにします。勝敗に影響しない規則は完全に理解しなくてもよいとします。

## Rule/Strategy 分離

Rule Model と Strategy Model は分離可能にします。Rule Model が未完成でも Strategy が進み、Strategy 上重要な未知ルールを優先して調べます。

```
Observation
 -> Rule Hypothesis / World Model
 -> candidate actions
 -> predicted legality / transitions
 -> Strategy / Search
 -> action
 -> environment feedback
 -> Rule update + Strategy update
```

## 探索の混合スコア

未知の行動は情報を得る一方で負ける危険があります。行動の評価は次の式です。

```
Score(action) = WinValue + beta * InformationGain - IllegalRisk - CatastrophicRisk
```

`exploration_score` がこの式を返します。`beta` はモードで決まり、既定値は Training が 1.0、Tournament が 0.0 です（仮の値。#328）。

## 評価の3モード

3つを混同しません。

| モード                        | 規則の扱い                          | beta           | 目的       |
| -------------------------- | ------------------------------ | -------------- | -------- |
| Online Discovery           | 対局中に Rule Belief を更新する。時計を消費する | Training は 1.0 | 学習中の探索   |
| Between-game Consolidation | 対局後に仮説を整理、圧縮、検証する              | 対局では使わない       | 仮説の整理    |
| Frozen Tournament          | 学習済みの Rule Model を固定する         | 0.0            | 純粋な棋力の評価 |

## Rule Discovery Cost

`RuleDiscoveryCost` は次を記録します。

- `environment_interactions`: 環境に試した回数
- `illegal_attempts` と `illegal_rate()`: 違法だった試行の数と割合
- `compute_units`: 計算量の累計（単位は呼び出し側が決める。#328）
- `interactions_to_first_legal_competence`: 合法手の判定が初めて安定した時点の相互作用の回数

通常の AI と比べるときは、このコストを隠しません。指標は、compute to first legal competence、compute to first win、interactions to X rule accuracy、strength per interaction、strength per total compute です。

## Dataset

Rule Discovery の記録は、通常の棋譜とは別に保存します。観測、提案行動、予測した合法性と遷移、仮説と確信度、実際の feedback、反例、情報利得、戦略価値、モデルの版を含みます。失敗した行動も捨てません。

## 変化への適応とベンチマーク（仕様のみ）

- Rule Plasticity: 環境の規則が変わってから適応するまでの速さを測ります。古い規則を信じ続けること（CATASTROPHIC_RULE_PERSISTENCE）を失敗として数えます。
- Variant benchmark: 既知のゲームで、移動の変種、得点の変更、盤の大きさ、特殊な行動、終局条件を途中で変えます。
- Cross-game benchmark: #205 の対象（Shogi、Othello、Chess、Mahjong、Tetris）を、同じ Rule Discovery の枠組みで Game Adapter 越しに評価します。Mahjong は隠し情報と偶然、Tetris は連続的な系列と得点を重く見ます。

これらの実行は、Game Adapter を作る後続単位です。

## 失敗分類

`FailureKind` は次の14種類です。名前は `to_string` で得られます。

RULE_HALLUCINATION、ILLEGAL_CONFIDENCE、RULE_UNDEREXPLORATION、RULE_OVEREXPLORATION、STRATEGY_BEFORE_RULES、RULES_WITHOUT_STRATEGY、CATASTROPHIC_RULE_PERSISTENCE、SPURIOUS_RULE、REWARD_MISIDENTIFICATION、TERMINAL_RULE_FAILURE、ACTION_SPACE_COLLAPSE、COMPUTE_DROWNED_BY_DISCOVERY、TRANSFER_NEGATIVE、VARIANT_ADAPTATION_FAILURE

## 比較の組

「ルールを全部教えた対照」と必ず比べます。比較は次の6組です。

1. full rules supplied
2. legality only supplied
3. transition unknown
4. almost no rules
5. pretrained rule learner
6. cross-game transferred rule learner

これにより、ルールを知らない代償と、ルールを学ぶ能力の価値を分けます。

## Pure / Reference と #323

- Pure 候補名（登録は未実施）: `pure_rule_belief_planner_v1`、`pure_active_rule_discovery_v1`、`pure_latent_game_discovery_v1`、`pure_program_synthesis_rules_v1`、`pure_meta_rule_learning_v1`。登録の方式は [競技個体 Registry v1](../PARTICIPANT_REGISTRY_V1.md) に従い、実装の後続単位で行います。
- #323（可視化）: Rule Knowledge Level、Belief の確率と確信度、合法手の precision と recall、違法の試行数、Rule Discovery Cost、相互作用の回数、variant の適応曲線、cross-game の transfer gain を表示する対象です。画面は #323 の範囲で、この文書では定義しません。

## 最初の公式AI（設計方針）

最初の「ルールを覚えつつ勝つ」公式AIは、Rule-Belief Planner（候補 A）を基にします。明示的な仮説と探索を使い、解釈しやすさを優先します。Active Experimenter（候補 C）の探索項は、混合スコアの beta で入れます。学習は、#318 の legality head が main に入ってから始めます。

## 完了条件と状態

| 完了条件                          | 状態       | 根拠                                                |
| ----------------------------- | -------- | ------------------------------------------------- |
| Rule Knowledge Level 仕様       | 達成       | 本書の表、`RuleKnowledgeLevel`、`is_hidden`             |
| Rule Belief 共通 contract       | 達成       | `RuleBelief`（確率、確信度、反例、区分）                        |
| Active Rule Discovery         | 達成（式と検査） | `rule_query_value`                                |
| Rule/Strategy 分離              | 仕様のみ     | 本書。Strategy 側の実装は後続                               |
| online/offline/frozen 評価      | 仕様のみ     | `ExplorationMode`、`default_beta`。モードの実行は後続        |
| Rule Discovery Cost telemetry | 達成（記録の型） | `RuleDiscoveryCost`。保存形式は後続                       |
| variant adaptation benchmark  | 仕様のみ     | 本書。実行は Game Adapter の後続                           |
| cross-game benchmark          | 仕様のみ     | 本書。Othello・Chess・Mahjong・Tetris の Adapter が無い（後続） |
| failure taxonomy              | 達成       | `FailureKind` と14の名前                              |
| Pure/Reference 登録             | 未達       | 候補名のみ。実装が無いため登録しない（後続）                            |
| #323 統合                       | 未達       | 表示は #323。依存 #323                                  |
| 最初の公式AI の設計                   | 達成（方針）   | 本書の「最初の公式AI」。学習の実装は後続                             |

## 前提の確認

- #318（タダシサノウタ、legality learner）: main に学習器も legality reward も無い（`doc/ai_catalog/ISSUES_356-302.md` の調査でも確認済み）。Belief の学習と反例生成は #318 の成果を前提にするため、この単位では含めず前提不足として扱います。
- #323（GUI）: main に表示の実装が無いため、表示は後続です。
- #317（Pure/Reference）: 候補名の定義のみ。登録の実装は後続です。
- #302: 本書の対象外です。

## 検証

- `tests/game_discovery_test.cpp` で、段階の累積、Belief の確率と区分、反例、価値の式と例外、混合スコアの beta 0 の挙動、コストの記録、失敗名を検査します。
- 検査コマンド: `cmake --build <build> --target game_discovery_test` と `<build>/game_discovery_test`。

## 未解決の事項

- 仮の値（事前分布、確信度の半減、確定の証拠数と確率の閾値、Training の beta、コストの単位）は #328 で管理します。対局結果で調整します。
- Rule/Strategy の結合方式、Online/Offline の時計の扱い、Dataset の保存形式は、後続単位で決めます。
- 失敗分類の判定条件（例: SPURIOUS_RULE の判定）は、ベンチマークの後続単位で定義します。
