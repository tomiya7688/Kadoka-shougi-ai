# 過去公式AI 実装アーキテクチャ再監査 v1

- 目的: 過去の公式AI（Issue #205〜#362 付近）を、AIの identity がどこにあるかで5分類し、共通化してよい部品と個別に残す部品を決めます。
- 状態: 監査（v1）。共通部品のうち SearchEvidence だけ実装済み。他の完了条件は未完了で、依存 Issue を明記しています。
- 最終確認日: 2026-12-28
- 関連: Issue #382（正本の本文）、SpecialtyObjective 基盤 #378、評価関数型AI #206、Move Selector #44

## 要約

全ての公式AIを SpecialtyObjective へ統一しません。AI の identity（何が本体か）で次の5分類に分け、1体が複数分類に当たる場合は主 identity を primary class として実装します。

| Class       | identity                       | 実装境界                                         |
| ----------- | ------------------------------ | -------------------------------------------- |
| A Objective | 候補手の特殊な採点・選択                   | SpecialtyObjective（#378）、または Selector family |
| B Stateful  | 棋譜・一局内の状態                      | Objective + EpisodeState                     |
| C Search    | 探索アルゴリズム自体                     | Engine / SearchStrategy                      |
| D Learning  | 学習ループ・Trainer・Data             | Trainer / Recipe / Dataset                   |
| E System    | 複数 component の統合・外部 simulation | 独立 Engine / Orchestrator                     |

既存の基盤（合法手生成、局面遷移、Runtime・時計、match runner、Participant の identity とハッシュ、BoardState / GameAux、Score Fusion、Risk Search、Move Selector、checkpoint・model・dataset registry）は再実装せず、公式AIがこれを組み合わせます。

## 対象と対象外（#378）

| 区分  | 内容                                                                                               |
| --- | ------------------------------------------------------------------------------------------------ |
| 対象  | 候補手1手に対する特殊な採点（Class A）、EpisodeState を使う一局内の評価（Class B）、探索結果を構造化して渡す SearchEvidence              |
| 対象外 | 探索アルゴリズムそのもの（Class C）、学習ループ（Class D）、複数 component の統合（Class E）、かどか・まる のような不完全情報 Player（専用の境界を維持） |

## 完了条件の判定

判定は次の3種類です。「完了」は実装とテストがある状態、「文書で完了」は本書が判断を記録した状態、「未完了」は依存先の Issue が必要な状態を指します。

| #   | 完了条件                                        | 判定        | 根拠・依存先                                                                                                                                                               |
| --- | ------------------------------------------- | --------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1   | AI catalog へ primary architecture class を付与 | 未完了       | 本書の分類表は主要 AI のみ。catalog 全件への付与は後続作業                                                                                                                                  |
| 2   | #378 の対象・対象外を明記                             | 文書で完了     | 上の「対象と対象外」                                                                                                                                                           |
| 3   | CandidateSelector 共通 I/F                    | 未完了       | CandidateProvider と EvaluationProvider の定義が無い。依存: #378（CandidateContext）、#213（Meta-selector）                                                                         |
| 4   | Turn / Episode / Persistent lifecycle       | 未完了       | TurnContext は `tools/rom`、EpisodeState は `tools/specialty` に既存。PersistentProfile / Memory の契約が無い。依存: #378（EpisodeState lifecycle）、#307（OpponentProfile）、#314（Memory） |
| 5   | SearchEvidence                              | 完了（v0）    | `tools/search_evidence`。Objective 側での採用は #378 の対象                                                                                                                    |
| 6   | LeagueDBSnapshot 共通 reader                  | 未完了       | 3 体（GO / INDEX / MINOR）の共通 reader。依存: #345、#346、#351                                                                                                                 |
| 7   | BoardDelta 共通 calculator                    | 一部完了      | `tools/dynamic_machine` の BoardDeltaEvaluator が既存。Static 側（#360）の接続は未実施                                                                                              |
| 8   | representative AI を各 class から1体ずつ実装         | 未完了       | 依存: Class A は #325 など、Class B は #378 の流砂の番人（FlowState）、Class C/D/E は各 Issue                                                                                          |
| 9   | 同一 rule / runtime / search 基盤を再利用           | 文書で完了（方針） | 上の既存基盤の一覧。個別 AI で再実装が無いかは各 Issue の審査で確認                                                                                                                              |
| 10  | AI 固有ロジックが Core へ侵入しない                      | 未完了       | 依存境界を検査する仕組みが無い。後続で依存検査を追加する                                                                                                                                         |

## 判定の要点

### 共通化する部品

- **SearchEvidence**: 深さ・評価値・ノード数・読み筋・完了の有無・不確実性を1つの型で表します。探索結果は既存の探索器が作り、Objective は受け取るだけにします。Objective 内部で別の探索器を生成しません。
- **CandidateSelector**: Selector 自体が identity になる方式（乱数系、猫の手、Median-Band、ノットマイナス、hejkrfikf）のために、評価の供給と選択を別の境界にします。I/F は依存先が揃ってから定義します。
- **LeagueDBSnapshot reader**: 3 体の DB 公式AIが同じ immutable snapshot を読みます。snapshot の cutoff は participant identity に含めます。
- **BoardDelta**: 盤面変化量の計算は1つにします。selector の向き（最大化・最小化）だけを個別に持ちます。

### 個別に残す部品

- **かたいやつ（#15 系）**: BadMoveEvaluator を source of truth にします。#378 へは adapter で参照するだけにします。
- **賢者メリースライム（#16）**: Expert を振り分ける上位 Orchestrator として独立させます。Objective にしません。
- **湯のみコウモリ（#17 系）**: PathHistory を EpisodeStateView へ変換する adapter だけを置き、EpisodeState へ置換しません。
- **つめるやつ（#190〜196）**: 詰み・必至の証明 Search を独立させます。通常局面の寄せ評価だけ Objective adapter 化できます。
- **まる（#203）・かどか（#216）**: 不完全情報の PlayerObservation から ProposedAction を作り、Runtime が検証する境界を維持します。合法手列挙の CandidateContext には載せません。
- **ランダム系（#207 / #352）・猫の手（#353）・Median-Band（#354）・ノットマイナス（#358）・hejkrfikf（#322）**: Selector family として実装します。Objective へ変換しません。
- **真昼のほうき星（#308）**: Distributional Value を別 contract で持ち、RiskPolicy の後で scalar にします。ObjectiveResult へ早期に圧縮しません。
- **涙のハートゴーレム（#309）と若者（#374）**: どちらも regret を扱いますが、学習時の累積 regret と、着手時の scenario regret は別の contract です。混ぜません。

### 寿命の区別

| 寿命                         | 内容       | 例                                   |
| -------------------------- | -------- | ----------------------------------- |
| TurnContext                | 1手の中だけ共有 | rom の TurnContext                   |
| EpisodeState               | 1局の中だけ保持 | specialty の EpisodeState、流砂の番人      |
| PersistentProfile / Memory | 複数局をまたぐ  | トラップネズミの OpponentProfile、ピピの Memory |

PersistentProfile を EpisodeState へ入れません。confidence が 0 のとき、base engine と完全に一致する試験を必須にします。

## 実装優先順位

依存を先に解消する順番を次のとおりにします。

1. Tier 0（共通部品）: AlphaBeta と Evaluator の強化（#206）、CandidateSelector I/F、SearchEvidence（完了）、BoardDelta calculator（既存、Static 接続待ち）、LeagueDBSnapshot reader、persistent context lifecycle。
2. Tier 1（小さく完成）: 酒酔いアメーバ（#325）、鳴（#357）、Dynamic / Static（#359 / #360）、猫の手（#353）、ノットマイナス（#358）、hejkrfikf（#322）。
3. Tier 2 以降: 既存部品の再利用で実装する AI と、training / system の AI。

## 未解決点

- catalog 全件への primary class の付与（完了条件 1）。
- BoardDelta の v0 成分。Issue 本文は placement・material・control map の3成分を挙げていますが、既存の `tools/dynamic_machine` は10成分です。成分の絞り込みは #360 で決めます。
- CandidateSelector I/F の定義（依存先の #378、#213 が揃うまで保留）。
- 依存境界の検査（完了条件 10）の方式。
