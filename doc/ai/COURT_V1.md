# 司法裁判所 v1（Worker・Explainer・Critic の審理）

- 状態: v1 仕様（一部未実装、残件は #333）
- 最終確認日: 2026-12-23

## 要約

司法裁判所は、作業者（Worker）が出した候補手に、説明者（Explainer）が根拠を立て、評価者（Critic）が反対尋問する審理を1局面分行い、判決と全記録を返す部品です。判決は ACCEPT、EXPLANATION_REMAND（説明だけを差し戻す）、MOVE_REMAND（盤面反証が成立し手を差し戻す）、ESCALATE、DEADLINE_ACCEPT_BEST_SO_FAR のいずれかです。多数決は行わず、盤面で成立した反証1件で手を棄却します。説明が成立しない手は捏造せず差し戻します。この v1 は、契約・判決・予算・上訴・記録・判例・評価者の選択を、外部の探索や学習に依存しない形で提供します。盤面の検証、学習、Fast Court、League、可視化は残件です（#333）。

## 目的と範囲

着手に「反対尋問に耐える根拠」を要求し、悪手を減らせるかを検証する基盤を作ります。説明可能性は副次的な成果です。

本 v1 が提供するもの:

- 三者の契約（`WorkerRole`・`ExplainerRole`・`CriticRole`）と、主張・反証の検証器の境界（`ClaimVerifier`・`RefutationVerifier`）
- 判決・差戻しの protocol と、審理の深さ（Summary Judgment・One Hearing・Full Trial・Appeal）
- 論理時間による予算と、予算切れ時の合法 fallback
- 上訴（ESCALATE 後の専門評価者による1回の審理）
- Case Record と、型による判例検索（判決を直接決めない）
- held-out・過去世代を含む評価者の再現可能な選択
- 4象限と失敗分類の定義

本 v1 が提供しないもの（残件 #333）は後述します。

## 実装の場所

- ヘッダ: `tools/court/include/kadoka/court/court.hpp`
- 実装: `tools/court/src/court.cpp`
- CMake: ライブラリ `kadoka_shogi_court`、テスト `kadoka_court_test`
- 依存: なし（標準ライブラリのみ。Core の合法手・局面表現には依存しない）

## 三者の契約

| 役割 | 境界 | 入力 | 出力 |
| --- | --- | --- | --- |
| 作業者 | `WorkerRole::propose` | 局面、提出番号、差し戻し済みの手 | `Candidate`（手・確信度 [0,1]・次点候補） |
| 説明者 | `ExplainerRole::explain` | 局面、候補、再提出番号 | `Explanation`（表現・`can_explain`・主張一覧） |
| 評価者 | `CriticRole::cross_examine` | 局面、候補、説明 | `Objection` の一覧 |

説明表現は `ExplanationRepresentation`（structured_claims、pv_variation、tactical_certificate、causal_relation、value_decomposition、latent_rationale、hybrid）から選びます。説明者は根拠が無ければ `can_explain` を false にし、捏造しません。

異議の種類は `ObjectionKind`（false_premise、omitted_reply、tactical_refutation、horizon_failure、counterexample、rule_history_oversight、value_inconsistency、overconfidence）です。

## 判決と差戻しの protocol

1候補の審理（1 hearing）は次の順に進みます。

1. 説明者が根拠を提出する。
2. 各主張を検証器に渡す。証拠参照（`evidence_ref`）が空の主張は検証器を呼ばず `unverifiable` とする。
3. 評価者が反対尋問する。反証線（`refutation_line`）を持つ異議は盤面で再生し、`proven`・`unproven`・`invalid` を得る。反証線の無い異議は、対象主張が `refuted` の時だけ説明への決定的な異議になる。
4. 判決を次の表で決める。上から順に適用する。

| 順 | 条件 | 結果 |
| --- | --- | --- |
| 1 | 反証線の再生が1件でも `proven` | MOVE_REMAND（Worker へ戻す。提出数は数えない） |
| 2 | 説明が成立しない（`can_explain` が false）、検証済みの主張が無い、`refuted` の主張がある、または主張を理由とする説明への異議がある | EXPLANATION_REMAND（Explainer が再提出する。上限まで） |
| 3 | 上記以外 | ACCEPT |

証拠の無い異議は採否を変えません。検証済みの主張が1件も無い説明は、成立していないものとして差し戻します。

説明の再提出は `full_trial_max_revisions` まで行います。上限を超えてなお説明が成立しない候補は、採用されず次の候補へ進みます。この候補は盤面反証されていないので、最善候補の候補になり得ますが、判決は採用になりません。

## 審理の深さと予算

審理の深さは `select_tier` で決めます。

| 深さ | 条件 | 候補数 | 再提出 |
| --- | --- | --- | --- |
| Summary Judgment | 残り時間が `summary_below_ms` 未満 | 1 | 0（安価な評価者を呼び出し側が渡す） |
| One Hearing | 重要度が `full_trial_min_importance` 未満、または時間が足りない | 1 | 0 |
| Full Trial | 重要度が下限以上かつ残り時間が `full_trial_min_remaining_ms` 以上 | `full_trial_max_attempts` | `full_trial_max_revisions` |
| Appeal | 予算内で決まらず、上訴の評価者があり、最善候補がある時のみ | 1（最善候補） | 1 |

予算は論理時間（ミリ秒）で計上します。`CourtCosts` が役割ごとの固定コストを与え、実時間は測りません。予算を超える計上は行わず、そこで打ち切ります。

判決の決め方:

- 候補が採用された: ACCEPT。
- 予算切れ: 盤面反証が `proven` になっていない候補のうち確信度が最大のもの（同点は先に提出されたもの）を DEADLINE_ACCEPT_BEST_SO_FAR として返す。無ければ `legal_fallback_move` を返し `fallback_used` を記録する。
- 予算内で決まらず上訴の評価者がある: 最善候補に対して上訴を1回行う。採用なら ACCEPT。予算切れなら DEADLINE_ACCEPT_BEST_SO_FAR。それ以外は ESCALATE。
- それ以外: ESCALATE（手は返さない。呼び出し側が上訴や深い探索へ進む）。

`legal_fallback_move` の合法性は呼び出し側が保証します。この v1 は局面の合法性を判定しません（#217 の Core adapter で確認する）。

## Case Record

`CaseRecord` は1審理の全記録です。保存する項目は次のとおりです。

- 局面、審理の深さ、予算と消費した論理時間
- 候補（提出順）、説明（提出順）、主張の検証結果、異議と反証の再生結果
- 差戻しの履歴（種類、差戻し先、候補番号、再提出番号）
- 参加した役割の identity（版と checkpoint）
- 判決、採用手、fallback と上訴の使用
- `failure_tags` と `later_outcome`。審理後に追記される項目で、判決とは別に保存する

EXPLANATION_REMAND と MOVE_REMAND は `RemandRecord.kind` で区別して保存します。学習データでもこの区別を潰しません。

## 判例（Precedent）

`PrecedentMemory::add` は Case Record から「説明表現と異議の種類の組」を型として保存します。`find` は型が一致する判例を `PrecedentHint` として返します。`PrecedentHint` は `requires_revalidation` を常に true とし、判決を直接決めません。判例は現在の局面で再検証されます。

## 評価者の選択（held-out・過去世代）

`select_critic` は評価者の候補から、seed で再現可能に1体を選びます。seed の下2桁で held-out・過去世代・現行の群を選び、群内の位置は seed の残りで決めます。割合は呼び出し側が与えます。割合の既定値は持たず、学習の方針が決まった時に定めます（#333）。

## 4象限と失敗分類

`classify_quadrant(move_correct, reason_supported)` は次の4象限を返します。

- 正しい手・理由が成立: correct_move_correct_reason
- 正しい手・理由が不成立: correct_move_wrong_reason（悪手として学習しない）
- 悪手・理由が成立（persuasive）: wrong_move_persuasive_reason（必ず攻撃できる必要がある）
- 悪手・理由が不成立: wrong_move_obviously_wrong_reason

`FailureKind` は Failure taxonomy の15種類です（WORKER_UNJUSTIFIABLE から FAST_COURT_DISTILLATION_LOSS まで）。後付けのタグとして保存します。自動分類は行いません。

## 初期値（#333）

次の数値は初期値です（#333）。実測の後に定義します。

- `CourtSettings`: `full_trial_min_importance` 0.7、`summary_below_ms` 500、`full_trial_min_remaining_ms` 5000、`full_trial_max_attempts` 4、`full_trial_max_revisions` 2
- `CourtCosts`: worker 10、explainer 10、critic 10、verifier 1（論理ミリ秒）

## 未実装の残件（#333）

Issue #333 の完了条件のうち、次は本 v1 では未実装です。

- adversarial training（Explainer と Critic の敵対学習）: 学習器と教師データが無いため未着手。
- distillation（Fast Court）: Full Court の教師データが無いため未着手。
- League integration: League のスケジューラ・rating への接続は未着手。
- #323 visualization: 可視化は未着手。
- 主張・反証の具体的な検証器（PV の盤面再生、戦術証明）: 境界（`ClaimVerifier`・`RefutationVerifier`）のみ。実装は #217 の Core adapter に依存する。
- 判例・Case Record の永続化: 現在はメモリ上のみ。
- 論理時間と実時間の対応: 呼び出し側の adapter で定める（依存: #217 の Core adapter）。
- Core 依存の試験（終局局面、先後反転、合法手の再確認、取消の実経路）: 未実装（依存: #217 の Core adapter）。

## 仕様不足（#333）

Issue #333 の本文だけでは決まらない点です。推測で値を定めず、次を未決定として残します（#333）。

- 審理の時間帯別の切替（Summary / One Hearing / Full Trial / Appeal）の時刻区分と、残り時間の単位・閾値（#333）。
- 反復上限と審理回数上限の既定値。Issue は「初期値は設定化」とのみ記すため、現行の初期値は暫定です（#333）。
- 説明の表現（structured・latent rationale・hybrid・言語）の選択規則と、表現の違いが判決へ与える扱い（#333）。
- 反証が「有効」と言えるための条件（盤面再生の成功条件、戦術証明の要求水準）（#333）。
- 上訴の価値判断（EVoC の式と閾値）と、上訴できる回数の上限（#333）。
- Case Record と判例の保存先・形式・保持件数、判例を再検証する条件（#333）。
- held-out・過去世代の Critic / Explainer の版管理と、分割の規則（#333）。
- 期限切れ時の fallback の順序（最善候補と合法手の優先関係）の正式な定義（#333）。

## テスト

`kadoka_court_test` は次を検査します。

- 審理の深さの切替と重要度の範囲外の拒否
- 4象限の分類
- 異議が無ければ ACCEPT で記録が残ること
- 説明できない手が捏造されず、説明者だけが差し戻されること
- 矛盾する主張が説明差戻しになり、手は棄却されないこと
- 盤面反証が成立した手は Worker へ差し戻され、次候補が採用されること
- 多数の異議が同意しても、反証1件で棄却されること
- 証拠の無い異議が採否を変えないこと
- 予算切れで最善候補、無ければ合法 fallback を返すこと
- 確信度が同点の候補では、先に提出された候補が最善候補として残ること
- 上訴が1回行われ、上訴の評価者が記録されること
- 空の手、範囲外の確信度、重複する主張識別子の拒否
- held-out・過去世代の選択と再現性、空の候補群の拒否
- 判例の型での検索と、判例が再検証を要求すること
- 判決と失敗分類の記録名
