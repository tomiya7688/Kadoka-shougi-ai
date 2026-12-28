# Worker–Explainer–Critic v1

- 目的: 1手の採用を Worker（候補手）、Explainer（根拠）、Critic（反証）の3役割へ分け、「その手が反対尋問に耐える根拠を示せるか」を採用条件にする討論制御の契約と実装の状況を定めます（Issue #332）。
- 状態: v1 部分実装（Issue #332）。契約・討論制御・反例記憶（JSON Lines の保存と復元を含む）・Critic選択・記録は実装とテストがあります。学習ループ、具体的な検証道具、蒸留の学習、対局による評価、画面表示は未実装です（依存先は後述の対応表）。
- 最終確認日: 2026-12-23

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

| 境界 | 役割 | v1 の実装 |
| --- | --- | --- |
| `WorkerPolicy` | 候補手を出す | 契約のみ。実体は呼び出し側（学習済みモデルや探索）。未実装（依存: 学習済み Worker、探索） |
| `ExplainerPolicy` | 説明と claim を作る | 契約のみ。未実装（依存: 学習済み Explainer、探索） |
| `CriticPolicy` | 反証と判定を返す | 契約のみ。未実装（依存: 学習済み Critic） |
| `ClaimVerifier` | claim を道具で確かめる | 契約のみ。CoreRuleCheck などの実体は未実装（依存: Core、探索、教師エンジン） |
| `DebateController` | 上限・予算・突き返し先・fallback を決める | 実装済み |
| `CounterexampleMemory` | 反例を（局面パターン, 手）で保存する | 実装済み（メモリ内と JSON Lines の保存・復元。保存先のファイル管理は未実装） |
| `CriticPool` | 過去世代と held-out の Critic を分けて選ぶ | 選択規則のみ実装 |

## 役割の契約

- Worker の出力は `Proposal`（手、評価値、信頼度、比較した他の手）です。Worker は説明しやすさではなく評価の高い手を出します。
- Explainer の出力は `Explanation` です。表現形式（`RepresentationKind`）は自然言語、構造化 claim、戦術述語、PV、因果グラフ、特徴量帰属、潜在根拠、証明、混合の9種です。共通の項目は、claim、根拠の参照、前提、予測される相手の応手、崩れる条件、信頼度、根拠が無い点の申告、根拠を作れなかった時の `cannot_justify`、任意の自然言語です。
- Critic の出力は `CriticReport` です。判定は `Accept`、`ExplanationFlaw`、`MoveFlaw` の3種で、反証の筋、問題のある claim の識別子、最小の反例を持ちます。

## 説明の claim と検証

claim は種類（`ClaimKind`）ごとに、使う検証道具の並びが決まります（`tools_for`）。

| claim の種類 | 使う道具（順に） |
| --- | --- |
| Tactical | TacticalSolver, SearchPv |
| Strategic | SearchPv, ValueDelta |
| RuleCheck | CoreRuleCheck |
| Counterfactual | Counterfactual, ActualRollout |
| ValueDelta | ValueDelta, TeacherEngine |
| Other | TeacherEngine, LaterGameOutcome |

1つの claim の状態は `aggregate_claim_status` で決まります。道具の1つでも Refuted なら Refuted、無く1つでも Verified なら Verified、それ以外は Unverified です。`VerificationTool::None` の結果は、何と報告されても無視します。したがって言語だけの根拠は Verified になりません。

## 拒否の区別

| 事象 | 突き返し先 | 記録される失敗分類 |
| --- | --- | --- |
| Explainer が根拠を作れない（`cannot_justify`） | Worker | WORKER_UNJUSTIFIABLE |
| 合法でない手、または除外済みの手を提案した | Worker | WORKER_UNJUSTIFIABLE |
| Critic が説明の欠陥を指摘した（ExplanationFlaw） | Explainer（修正） | 反駁された claim があれば EXPLAINER_HALLUCINATION、無ければ EXPLANATION_NOT_FAITHFUL |
| 必須の claim が未検証、または反駁された | 説明の欠陥として扱う（ExplanationFlaw） | 同上 |
| Critic が手の欠陥を指摘した（MoveFlaw） | Worker（反例を記憶） | WRONG_MOVE_PERSUASIVE_REASON |
| 説明の修正が上限に達した | Worker | DEBATE_LOOP |

「根拠を作れない」は説明の欠陥として Explainer へ戻しません。Issue の基本ループの図どおり、Worker へ戻します。

## 討論の制御

1. 反例記憶にある（局面パターン, 手）の手を、最初から除外します。`DistilledFastPath` は件数が `fast_path_min_count` 以上のものだけを除外します。
2. Worker に提案を求めます。提案が無ければ、ここで打ち切ります。
3. 提案ごとに、Explainer が説明を作り、claim を検証し、Critic が判定します。判定が ExplanationFlaw なら、Explainer に過去の反証を渡して作り直させます。これを `max_rounds` 回までに限ります（`OneRound` と `DistilledFastPath` は1回まで）。
4. 採用、突き返し（Worker へ）、上限到達の順で結果が決まります。上限に達した口論は決着させず、手を Worker へ戻します。
5. 計算予算（`budget_units`）は、役割の呼び出しと検証の呼び出しごとに `cost_per_call` を引きます。足りなくなったら DEADLINE_REJECT として打ち切ります。

決め方（`DecisionKind`）は次のとおりです。

- Accepted: Critic が通し、必須の claim が検証された手です。
- FallbackBestSoFar: 期限切れ、または提案が尽きた時の、合法な提案のうち評価値が最も高い手です。
- FallbackFirstLegal: 合法な提案が1つも無い時の、既知の反証を除いた先頭の合法手です。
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

| 完了条件 | 状態 | 実装場所 / テスト |
| --- | --- | --- |
| role contracts | 実装 | `WorkerPolicy`・`ExplainerPolicy`・`CriticPolicy` / テスト `kadoka_wec_test` |
| explanation representation interface | 部分（共通形の検査を実装） | `Explanation`・`RepresentationKind`・`validate_explanation`（信頼度の範囲、claim の識別子の空と重複、claim 不足を検出）/ テスト `validate_explanation`。各表現の生成と検証は未実装（依存: Core の局面表現、探索器） |
| explanation vs move rejection | 実装 | `DebateController::decide`（突き返し先と失敗分類）/ テスト |
| claim grounding/verification | 部分 | `tools_for`・`aggregate_claim_status`・必須 claim の強制。道具の実体（TacticalSolver など）は未実装（依存: Core、探索器、教師エンジン） |
| adversarial training loop | 未実装（依存: 学習基盤、対局による評価） | 学習ループは無し。反例の保存先（`CounterexampleMemory`）のみ |
| historical/held-out critics | 部分 | `CriticPool`（選択規則）/ テスト。学習中の使い方は未実装（依存: 学習基盤） |
| counterexample memory | 実装 | `CounterexampleMemory`・再利用・JSON Lines の保存と復元 / テスト。保存先のファイル管理は未実装（依存: 学習基盤の保存規則） |
| deadline/fallback | 実装 | 計算予算と `FallbackBestSoFar` / テスト。壁時計の期限は採らない（計算予算で決定的に止める） |
| distillation | 部分 | `DistilledFastPath`（反例表の閾値）/ テスト。学習による蒸留は未実装（依存: 学習基盤） |
| Pure/Reference | 部分 | `make_pure_reference_config`・`kPureReferenceName`。対局による評価は未実施（依存: 対局評価基盤） |
| #323 integration | 部分 | `DebateTrace`・`trace_to_json`。画面表示は未実装（依存: #323 の表示側） |

## 未解決事項

- Issue 本文の基本ループ図では「根拠を作れない」は Worker へ戻すとあり、「Explanation Reject は Explainer へ戻す」とは一致しない箇所があります。v1 は図に従い、根拠を作れない手を Worker へ戻します。
- 具体的な検証道具（TacticalSolver、CoreRuleCheck など）の実装と、その結果の信頼性を決める必要があります。
- 学習ループ（frozen snapshot、held-out の使い方、共適応の防止）は別の作業です。
- 反例記憶の保存先（ファイルの場所、排他、世代の統合）は未定です。保存形式は JSON Lines に決めました（上記）。
- 計算予算の単位（ノード数か、時間か）と、壁時計の期限を併用するかは未定です。

## 仕様不足（#332）

Issue 本文だけでは決まらず、v1 では推測で数値や方式を決めていない項目です。決まるまで実装は契約（インターフェース）止まりにします。

- 採用ゲート（Acceptance Gate）の閾値: 反証件数や確信度の閾値が未指定です。Issue は「閾値は実測後に定義する」としているため、v1 では閾値を固定せず、呼び出し側が与える形にします。依存: 対局による評価。
- ラウンド上限・予算の既定値: 「最大 round / deadline を設定」とあるが、既定値は未指定です。テストは明示的な値だけを使います。依存: 対局による評価。
- 検証道具の具体: TacticalSolver や CoreRuleCheck の入出力と、その結果を信頼する基準が未指定です。依存: Core の局面表現、探索器、教師エンジン。
- 説明表現（Explanation Representation）の既定: 自然言語・PV・latent などのどれを主表現にするかは未指定です。v1 は表現の種類を列挙するだけにします。
- 基本ループ図と Explanation Reject の戻し先の不一致: 図は「根拠を作れない」を Worker へ戻すとし、本文は Explainer へ戻すとしています。v1 は図に従います（上の未解決事項と同じ）。
- 反例記憶の保存先・排他・世代統合: 学習基盤の保存規則が決まるまで未指定です。依存: 学習基盤。
- Pure/Reference の名称: Issue は3候補を挙げるが、採用する名称は未指定です。v1 は `pure_worker_explainer_critic_v1` を既定とします。

## 検証

- `kadoka_wec_test`: 16件（説明の共通形の検査 `validate_explanation` を含む。説明と手の突き返しの区別、上限での停止、予算での fallback、反例の記憶と再利用、反例記憶の JSON Lines の往復と不正な行の拒否、言語だけの根拠の不採用、held-out の分離、JSON の escape など）。
- `python3 tools/check_json_comments.py --files <変更ファイル>` で、変更したC++のJSON風コメントを検査します。

## 退けた案

- 説明の文章だけで真偽を判定する案は退けました。Issue が言語説明だけで真偽判定をしないことを求めているためです。
- 1つの Critic の同意を独立の証拠として数える案は退けました。同じ世代の自己同意は独立しないためです。
- 壁時計の期限だけで討論を止める案は退けました。テストが時間に依存して不安定になるためです。計算予算の単位で決定的に止めます。
