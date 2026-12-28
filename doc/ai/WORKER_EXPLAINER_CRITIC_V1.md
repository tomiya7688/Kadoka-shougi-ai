# Worker–Explainer–Critic v1

- 目的: 1手の採用を Worker（候補手）、Explainer（根拠）、Critic（反証）の3役割へ分け、「その手が反対尋問に耐える根拠を示せるか」を採用条件にする討論制御の契約と実装の状況を定めます（Issue #332）。
- 状態: v1 部分実装（Issue #332）。契約・討論制御・反例記憶（JSON Lines の保存と復元を含む）・Critic選択・記録は実装とテストがあります。学習ループ、具体的な検証道具、蒸留の学習、対局による評価、画面表示は未実装です（依存先は後述の対応表）。
- 最終確認日: 2026-12-28

## 要約

Worker が候補手を1つ出し、Explainer がその手を擁護する説明（検証可能な claim の列）を作り、Critic が説明と検証結果から反証します。説明が弱ければ Explainer へ戻し、手そのものが危険なら Worker へ戻します。説明が作れなければ Worker へ戻します。採用には、必須の claim が非言語の検証道具で支持されることを要求します。言語だけの説明は真偽判定に使いません。討論はラウンド上限と計算予算で必ず止まり、期限切れの時は best-so-far の合法手を返します。

実装は `tools/worker_explainer_critic/`（ライブラリ `kadoka_wec`）にあり、テストは `tests/worker_explainer_critic_test.cpp`（`kadoka_wec_test`）です。

## 対象読者と使い方

討論の制御を組み込む開発者と、テストで挙動を確かめる開発者向けです。`DebateController` に次の5つを渡します。

- `WorkerPolicy`: 局面と合法手と除外手から提案を返します。
- `ExplainerPolicy`: 提案と過去の反証から説明を作ります。
- `CriticPolicy`: 説明と検証結果から反証の判定を返します。
- `ClaimVerifier`: 1つの claim を1つの検証道具で確かめます。
- `CounterexampleMemory`（任意）: 手が反証された記録を保存し、再利用します。

`decide` が1手と記録（`DebateTrace`）を返します。記録は `trace_to_json` で JSON 文字列にできます。

## 境界

| 境界                     | 役割                             | v1 の実装                                            |
| ---------------------- | ------------------------------ | ------------------------------------------------- |
| `WorkerPolicy`         | 候補手を出す                         | 契約のみ。実体は呼び出し側（学習済みモデルや探索）。未実装（依存: 学習済み Worker、探索） |
| `ExplainerPolicy`      | 説明と claim を作る                  | 契約のみ。未実装（依存: 学習済み Explainer、探索）                   |
| `CriticPolicy`         | 反証と判定を返す                       | 契約のみ。未実装（依存: 学習済み Critic）                         |
| `ClaimVerifier`        | claim を道具で確かめる                 | 契約のみ。CoreRuleCheck などの実体は未実装（依存: Core、探索、教師エンジン）  |
| `DebateController`     | 上限・予算・突き返し先・fallback を決める      | 実装済み                                              |
| `CounterexampleMemory` | 反例を（局面パターン, 手）で保存する            | 実装済み（メモリ内と JSON Lines の保存・復元。保存先のファイル管理は未実装）      |
| `CriticPool`           | 過去世代と held-out の Critic を分けて選ぶ | 選択規則のみ実装                                          |

## 役割の契約

- Worker の出力は `Proposal`（手、評価値、信頼度、比較した他の手）です。Worker は説明しやすさではなく評価の高い手を出します。
- Explainer の出力は `Explanation` です。表現形式（`RepresentationKind`）は自然言語、構造化 claim、戦術述語、PV、因果グラフ、特徴量帰属、潜在根拠、証明、混合の9種です。claim は識別子・表示文・種類・必須かどうかに加え、検証道具が読む予測結果・検証可能条件（`predicate` と `arguments`）を持ちます。局面と候補手は検証時に `ClaimVerifier::verify` の引数で渡します。`validate_explanation` は信頼度の範囲、識別子の空と重複、必須 claim の不足、必須 claim の `predicate` の欠落を検出します。共通の項目は、claim、根拠の参照、前提、予測される相手の応手、崩れる条件、信頼度、根拠が無い点の申告、根拠を作れなかった時の `cannot_justify`、任意の自然言語です。
- Critic の出力は `CriticReport` です。判定は `Accept`、`ExplanationFlaw`、`MoveFlaw` の3種で、反証の筋、問題のある claim の識別子、最小の反例を持ちます。

## 説明の claim と検証

claim は種類（`ClaimKind`）ごとに、使う検証道具の並びが決まります（`tools_for`）。

| claim の種類      | 使う道具（順に）                        |
| -------------- | ------------------------------- |
| Tactical       | TacticalSolver, SearchPv        |
| Strategic      | SearchPv, ValueDelta            |
| RuleCheck      | CoreRuleCheck                   |
| Counterfactual | Counterfactual, ActualRollout   |
| ValueDelta     | ValueDelta, TeacherEngine       |
| Other          | TeacherEngine, LaterGameOutcome |

1つの claim の状態は `aggregate_claim_status` で決まります。道具の1つでも Refuted なら Refuted、無く1つでも Verified なら Verified、それ以外は Unverified です。`VerificationTool::None` の結果は、何と報告されても無視します。したがって言語だけの根拠は Verified になりません。

## 拒否の区別

| 事象                                   | 突き返し先                       | 記録される失敗分類                                                              |
| ------------------------------------ | --------------------------- | ---------------------------------------------------------------------- |
| Explainer が根拠を作れない（`cannot_justify`） | Worker                      | WORKER_UNJUSTIFIABLE                                                   |
| 合法でない手、または除外済みの手を提案した                | Worker                      | WORKER_UNJUSTIFIABLE                                                   |
| Critic が説明の欠陥を指摘した（ExplanationFlaw）  | Explainer（修正）               | 反駁された claim があれば EXPLAINER_HALLUCINATION、無ければ EXPLANATION_NOT_FAITHFUL |
| 必須の claim が未検証、または反駁された              | 説明の欠陥として扱う（ExplanationFlaw） | 同上                                                                     |
| Critic が手の欠陥を指摘した（MoveFlaw）          | Worker（反例を記憶）               | WRONG_MOVE_PERSUASIVE_REASON                                           |
| 説明の修正が上限に達した                         | Worker                      | DEBATE_LOOP                                                            |

「根拠を作れない」は説明の欠陥として Explainer へ戻しません。Issue の基本ループの図どおり、Worker へ戻します。

## 反証の判定規則

Critic の判定は、次の順に直してから使います。上の行が優先です。

| 順   | 条件                                       | 扱い                              |
| --- | ---------------------------------------- | ------------------------------- |
| 1   | MoveFlaw だが、反証の筋も反例も無い                   | ExplanationFlaw へ格下げ（反例記憶に残さない） |
| 2   | 根拠のある MoveFlaw                           | Move Reject（反例記憶に残す）            |
| 3   | Accept だが、`validate_explanation` が問題を返した | ExplanationFlaw                 |
| 4   | Accept だが、反駁された claim か未検証の必須 claim がある  | ExplanationFlaw                 |
| 5   | Accept で、上に当たらない                         | 採用                              |

## 討論の制御

1. 反例記憶にある（局面パターン, 手）の手を、最初から除外します。`DistilledFastPath` は件数が `fast_path_min_count` 以上のものだけを除外します。
2. Worker に提案を求めます。提案が無ければ、ここで打ち切ります。
3. 提案ごとに、Explainer が説明を作り、claim を検証し、Critic が判定します。判定が ExplanationFlaw なら、Explainer に過去の反証を渡して作り直させます。これを `max_rounds` 回までに限ります（`OneRound` と `DistilledFastPath` は1回まで）。
4. 採用、突き返し（Worker へ）、上限到達の順で結果が決まります。上限に達した口論は決着させず、手を Worker へ戻します。
5. 計算予算（`budget_units`）は、役割の呼び出しと検証の呼び出しごとに `cost_per_call` を引きます。足りなくなったら DEADLINE_REJECT として打ち切ります。

決め方（`DecisionKind`）は次のとおりです。

- Accepted: Critic が通し、必須の claim が検証された手です。
- FallbackBestSoFar: 期限切れ、または提案が尽きた時の、手が反証されていない合法な提案のうち評価値が最も高い手です。説明だけが弱かった手は候補に残します。
- FallbackFirstLegal: 上の候補が無い時の、突き返していない先頭の合法手です。無ければ反証していない先頭の合法手、全て反証済みなら先頭の合法手です。
- NoLegalMove: 合法手が無い時の結果です。

どの経路でも、合法手が1つでもあれば合法手を返します。

## 反例記憶と蒸留

- 記憶するのは手の反証（MoveFlaw）だけです。説明の突き返しは記録に残しますが、手の除外には使いません。
- 同じ（局面パターン, 手）は件数を増やし、最初の反証を残します。
- `DistilledFastPath` は、件数が閾値以上の反証手を事前に除外して1ラウンドだけ討論する高速経路です。これは反例の蒸留にあたりますが、学習で Worker や受理ヘッドを作るものではありません（学習による蒸留は未実装。依存: 学習基盤）。

### 反例記憶の保存形式（JSON Lines）

- 形式は JSON Lines（1件1行、改行で終わる）に決めました。`CounterexampleMemory::to_jsonl` が書き出し、`CounterexampleMemory::from_jsonl` が読み戻します。
- 1行のキーは `pattern_key`・`move`・`kind`（失敗分類の表示名）・`refutation_line`・`counterexample`・`final_result`・`count` の7つで、過不足なく1回ずつ現れなければなりません。値は文字列か、先頭に0を置かない非負整数だけです。
- 空行は読み飛ばします。件数は1以上、局面パターンと手は空でないことが必要です。同じ（パターン, 手）の重複、未知の分類名、未知のキー、制御文字、サロゲートは拒否します（`std::invalid_argument`）。
- 行の並びは（パターン, 手）の順で決まるため、同じ記憶からは同じ文字列ができます。
- 保存先のファイルの場所、読み書きの排他、世代をまたぐ統合は未実装です（呼び出し側の仕事。依存: 学習基盤の保存規則）。

## Critic の選択（historical / held-out）

- 討論用の Critic は、現世代より前の世代で、held-out でないものから seed で決定的に選びます（`pick_for_debate`）。
- 昇格の評価用は held-out から選びます（`pick_for_promotion`）。
- 同じ世代の Critic を、独立した証拠として数えません。

## Pure/Reference

- 識別子は `pure_worker_explainer_critic_v1` です（`kPureReferenceName`）。
- 既定設定は単一の Critic で、1ラウンドの討論（`OneRound`）です（`make_pure_reference_config`）。
- 強さの比較（対局による評価）は未実施です。

## #323 向けの記録

`DebateTrace` は、提案数、Worker・説明・手の突き返し数、反証数、修正後の採用、ラウンド数、計算単位、再利用した反例数、初回通過の有無、checkpoint 識別子、失敗分類を持ちます。`trace_to_json` は、これを #323 が表示する JSON 文字列にします。画面の表示は #323 側の仕事で、ここでは扱いません。

## 完了条件の対応状況（Issue #332）

| 完了条件                                 | 状態                         | 実装場所 / テスト                                                                                                                                                                           |
| ------------------------------------ | -------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| role contracts                       | 実装                         | `WorkerPolicy`・`ExplainerPolicy`・`CriticPolicy` / テスト `kadoka_wec_test`                                                                                                              |
| explanation representation interface | 部分（claim の共通形と検査を実装）       | `Explanation`・`RepresentationKind`・`validate_explanation`（信頼度の範囲、claim の識別子の空と重複、claim 不足を検出）/ テスト `validate_explanation`。各表現の生成と `predicate` の語彙は未実装（依存: #208 Game Adapter、#210 探索） |
| explanation vs move rejection        | 実装                         | `DebateController::decide`（突き返し先と失敗分類）/ テスト                                                                                                                                          |
| claim grounding/verification         | 部分                         | `tools_for`・`aggregate_claim_status`・必須 claim の強制。道具の実体（TacticalSolver など）は未実装（依存: #208 Game Adapter、#210 探索、教師エンジン）。合成局面（石取り）の試験で流れを確認                                              |
| adversarial training loop            | 未実装（依存: #208、#210、対局による評価） | 学習ループは無し（依存: #208 の Trainer / Adapter 契約、#210）。反例の保存先（`CounterexampleMemory`）のみ                                                                                                      |
| historical/held-out critics          | 部分                         | `CriticPool`（選択規則）/ テスト。学習中の使い方は未実装（依存: 学習基盤）                                                                                                                                        |
| counterexample memory                | 実装                         | `CounterexampleMemory`・再利用・JSON Lines の保存と復元 / テスト。保存先のファイル管理は未実装（依存: 学習基盤の保存規則）                                                                                                     |
| deadline/fallback                    | 実装                         | 計算予算と `FallbackBestSoFar` / テスト。壁時計の期限は採らない（計算予算で決定的に止める）                                                                                                                            |
| distillation                         | 部分                         | `DistilledFastPath`（反例表の閾値）/ テスト。学習による蒸留は未実装（依存: 学習基盤）                                                                                                                               |
| Pure/Reference                       | 部分                         | `make_pure_reference_config`・`kPureReferenceName`。対局による評価は未実施（依存: 対局評価基盤）                                                                                                            |
| #323 integration                     | 部分                         | `DebateTrace`・`trace_to_json`。画面表示は未実装（依存: #323 の表示側）                                                                                                                                |

## 仕様の決定

Issue 本文だけでは決まらない点は、次のように決めました。

| 論点                 | 決定                                | 理由                                                 | 退けた案                                                  |
| ------------------ | --------------------------------- | -------------------------------------------------- | ----------------------------------------------------- |
| 根拠を作れない手の戻し先       | Worker                            | Issue の基本ループ図と一致し、同じ手の口論を避けられます                    | Explainer へ戻す（作れない根拠の作り直しは捏造を促します）                    |
| 主張の検証可能な形          | `predicate` と `arguments` の文字列    | ゲームに依存せず、語彙を #208 側で定められます                         | 表示文の解析（言語だけで真偽を判定することになります）。ゲーム固有の型（#208 の前に固定できません）  |
| 必須 claim の無い説明     | 採用しない                             | 何も立証せずに採用されるためです                                   | 任意の claim の検証で可とする（必須でない主張だけで通ります）                    |
| 根拠の無い MoveFlaw     | ExplanationFlaw へ格下げ              | Issue は、手が悪いと証明されていない場合を Explanation Reject としています | そのまま Move Reject（誤った反例が記憶に残ります）。無視して Accept（懸念を捨てます）  |
| 反証された手の fallback   | 他に合法手があれば選ばない                     | 反証で危険と示した手を指すと、審理の意味が失われます                         | 評価値だけの best-so-far                                    |
| 上限と予算の既定値          | 呼び出し側が指定できる暫定値（#332）              | 実測前に固定しないためです。対局評価で調整します                           | 既定値を持たない（Pure/Reference が作れません）                       |
| 予算の単位              | 呼び出し回数の単位                         | 決定的で試験が安定します                                       | 壁時計（時間に依存します）。ノード数は #210 の接続時に `cost_per_call` へ反映します |
| Pure/Reference の名称 | `pure_worker_explainer_critic_v1` | Issue の候補の先頭で、3役の構成を表します                           | 他の2候補（手法の一部だけを表します）                                   |

## 依存先と止めた範囲

- #208（Strategy / Trainer / Game Adapter 契約）: 局面と指し手の型、`predicate` の語彙、実局面の検証道具、学習ループと蒸留の学習は、この契約の後に実装します。
- #210（探索ファミリの共通 Strategy）: 強い Worker、独立探索で反証する Critic、TacticalSolver / SearchPv、探索による escalation は、この後に実装します。
- #323（GUI）: `trace_to_json` の画面表示は、表示側で実装します。
- 反例記憶の保存先・排他・世代統合は、学習の保存規則（#208 の Trainer 契約）が決まるまで実装しません。

## 検証

- `kadoka_wec_test`: 20件（説明と手の突き返しの区別、上限での停止、予算での fallback、反証された手を避ける fallback、反例の記憶と JSON Lines の往復、言語だけの根拠と必須 claim の無い説明の不採用、根拠の無い手の否定の格下げ、held-out の分離、合成局面（石取り）の討論など）。
- `python3 tools/check_json_comments.py --files <変更ファイル>` で、変更したC++のJSON風コメントを検査します。

## 退けた案

- 説明の文章だけで真偽を判定する案は退けました。Issue が言語説明だけで真偽判定をしないことを求めているためです。
- 1つの Critic の同意を独立の証拠として数える案は退けました。同じ世代の自己同意は独立しないためです。
- 壁時計の期限だけで討論を止める案は退けました。テストが時間に依存して不安定になるためです。計算予算の単位で決定的に止めます。
