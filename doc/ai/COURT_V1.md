# 司法裁判所 v1（Worker・Explainer・Critic の審理）

- 状態: v1 仕様（他 Issue への接続は未接続、#333）
- 最終確認日: 2026-12-31

## 要約

司法裁判所は、作業者（Worker）が出した候補手に、説明者（Explainer）が根拠を立て、評価者（Critic）が反対尋問する審理を1局面分行い、判決と全記録を返す部品です。判決は ACCEPT、EXPLANATION_REMAND（説明だけを差し戻す）、MOVE_REMAND（盤面反証が成立し手を差し戻す）、ESCALATE、DEADLINE_ACCEPT_BEST_SO_FAR のいずれかです。多数決は行わず、盤面で成立した反証1件で手を棄却します。説明が成立しない手は捏造せず差し戻します。この v1 は、契約・判決・予算・上訴・記録・判例・評価者の選択を、外部の探索や学習に依存しない形で提供します。加えて、Core を使う盤面検証と競技個体、記録の保存と集計、敵対学習、Fast Court、League 対局を別ライブラリで提供します。可視化の画面（#323）と外部専門家（#16、#314）は未接続です。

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

未接続の部分は後述します。

## 実装の場所

- ヘッダ: `tools/court/include/kadoka/court/court.hpp`
- 実装: `tools/court/src/court.cpp`
- CMake: ライブラリ `kadoka_shogi_court`、テスト `kadoka_court_test`
- 依存: `kadoka_shogi_court` は標準ライブラリのみ
- 拡張ライブラリ `kadoka_shogi_court_core`: `core_adapter`（盤面検証・競技個体・League）、`court_log`（保存・集計）、`training`（敵対学習・蒸留）。テストは `kadoka_court_core_test`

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

## Core 接続（盤面検証と競技個体）

局面の識別子には SFEN を使います。`legal_fallback_move` は Core の合法手の先頭です。

主張の `evidence_ref` は次の形式です。他の形式は `unverifiable` です。

| 形式 | verified の条件 |
| --- | --- |
| `pv:<手>,<手>...` | 全ての手が順に合法 |
| `no_mate:<候補>` | 候補の後、相手に `mate_plies` 手以内の王手連続の詰みが無い |
| `material:<候補>` | 駒取りを読み切った後の駒損が `material_loss_cp` 未満 |

反証線は、候補の後の相手の手から始まる USI の空白区切りです。非合法な手があれば `invalid` です。proven の条件は、相手の初手の後に受け方の全応手を読んで詰むか、駒取りを解決しても駒損が残ることです。反証線の2手目以降は合法性だけを確認します。手順の再生だけで判定する案は、受け方の悪手に頼る手順が成立してしまうため退けました。駒損の判定は駒取りの読み（4手まで）に限る有限の証拠で、駒取りでない受けや反撃は読みません（#333 の初期値）。

`CourtEngine` は、駒得順の Worker、戦術証明の Explainer、最小の反例を1件出す Critic で審理します。上訴の Critic と反証の再生器は、詰みを2手深く読みます。判決で手が出ない場合は fallback を指し、合法手が無ければ投了します。`run_court_league` は個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局します。

## Case Record の保存と集計

`case_to_json` と `case_from_json` は `kadoka.court.case.v1` を往復します。`append_case` は JSON Lines へ追記し、`load_cases` で読み戻します。判例は読み戻した記録を `PrecedentMemory::add` へ渡して作り直します。

`court_report_json` は `kadoka.court.report.v1` を出力します。漏斗、判決と深さの内訳、反証の理由、上訴、fallback、計算量、役割の版の組ごとの成績、全記録の時系列を含みます。Worker 単独との Rating 差は League の結果（Rating Store）から求めます。画面は #323 がこの JSON を読んで作ります。

## 敵対学習と蒸留（Fast Court）

`train_adversarial` は線形の説明者と評価者を交互に更新します。説明者は検証済みの根拠だけを選べて、反証されにくい案へ更新します。評価者は教師の正誤を当てるように更新します。共謀を避けるため、評価者は過去世代の説明者の選択と全ての検証済み案でも学びます。教師の報酬を説明者にも与える案は、二者が同じ目的になり敵対しないため退けました。

`distill_fast_court` は Full Court の記録から、着手差戻しと説明差戻しの確率を別々に学びます。2つを1つのラベルへ混ぜません。どちらとも言えない場合は Full Court へ回します。`measure_gap` は誤採用と誤差戻しを数えます。Worker はこの確率を差戻し予測として使えます。

## 未接続の部分（#333）

- #323: 可視化の画面。
- #16（Merry Slime）・#314（判例の検索）: 外部の専門家と検索。`appeal_critic` と `PrecedentMemory` が接続口です。

次は制限です。

- `CourtEngine` は SFEN だけを読むため、千日手の履歴を反対尋問に使いません。千日手は対局側の判定に任せます。
- 途中の取消は受け付けません。時間の上限は論理時間で打ち切ります。
- 学習の教師データと実測は未取得です。棋力の改善は未評価です。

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

`kadoka_court_core_test` は次を検査します。

- 主張と反証の盤面判定、非合法な手順、先後反転
- 競技個体の合法手、予算0の fallback
- 記録の往復、集計、未知の schema の拒否
- 敵対学習の再現性と分離、蒸留のラベル分離と Full Court との差
- League 登録と先後を含む対局
