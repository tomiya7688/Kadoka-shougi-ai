# Uncertainty-aware Abstention / Escalation v1

- 状態: v1 仕様（依存の無い純粋部分を実装。Issue #300）
- 最終確認日: 2026-12-24

## 要約

不確かさ（0以上1以下）と2つの閾値から、「指す」「棄権（判断を保留）」「上位の判断へ回す（escalation）」の3択を決める純粋な規則を定めます。不確かさが大きいときに無理に手を決めないための規則であり、分からない局面を安全とみなすものではありません。閾値に既定値はなく、呼び出し側が必ず指定します。

## 目的と範囲

目的は、低信頼な判断をそのまま採用しないための行き先を一意に決めることです。棄権は判断の保留であり、対局の放棄ではありません。

本 v1 が扱うのは次の純粋部分だけです。

- 不確かさと閾値から3択を決める規則（`kadoka::uncertainty::decide_route`）
- 閾値の検査（0以上1以下、棄権閾値は上位閾値以下）
- 入力の検査（非有限値・範囲外の拒否）
- 不確かさ信号のスキーマ（`UncertaintySignal`）と方針（`EscalationPolicy`）
- 追加探索の段階 L0〜L2 の参照規則（`decide_escalation`）と予算の上限
- 時間管理の入力の型と検査（`TimeBudgetContext`: 残り時間・秒読み・候補数・不確かさ・危険な局面）
- 時間管理から予算の上限を決める規則（`budget_max_level`。閾値は仮の値、#300）
- 全候補 unsafe の fallback（`choose_fallback`、least-bad）

次は未実装です（#300）。

- 不確かさの推定（信号の値を作る処理）: 依存: 学習基盤
- 対局での評価と追加探索の実行（浅い返し手探索・最悪ケース探索）: 依存: 対局評価
- Core への接続（時間管理の実値を `TimeBudgetContext` に入れ、結果を探索へ渡す）: 依存: Core。換算規則 `budget_max_level` は定めたが、Core 側の呼び出しは未実装。接続点は `budget_max_level` の戻り値を `decide_escalation` の `max_level` 引数に渡すこと
- L3（追加の評価器）: 仕様不足。対局評価の依存先が無く、評価器の種類も未定
- 決定性モードの固定 budget・seed・profile の組み込み: 依存: 対局評価。本 v1 の純粋関数は乱数や時刻を使わないため、同じ入力から同じ結果になる

## 入力と閾値

| 入力                 | 単位・範囲                                              | 検査                                  |
| ------------------ | -------------------------------------------------- | ----------------------------------- |
| uncertainty        | 0以上1以下の不確かさ（`ConfidenceResult::uncertainty` と同じ向き） | 非有限値・範囲外は `std::invalid_argument`   |
| abstain_threshold  | 0以上1以下（棄権閾値）                                       | 非有限値・範囲外は `std::invalid_argument`   |
| escalate_threshold | 0以上1以下、かつ棄権閾値以上（上位閾値）                              | 範囲外・棄権閾値未満は `std::invalid_argument` |

`AbstentionThresholds` は既定コンストラクタを持たず、棄権閾値と上位閾値を両方指定しなければ生成できません。閾値の値は本文書で定めず、実測後に呼び出し側が決めます（#300）。

## 3択の規則

| 条件                                                   | 結果       | 意味               |
| ---------------------------------------------------- | -------- | ---------------- |
| uncertainty < abstain_threshold                      | Act      | 不確かさが小さく、指す      |
| abstain_threshold ≤ uncertainty < escalate_threshold | Abstain  | 判断を保留する          |
| escalate_threshold ≤ uncertainty                     | Escalate | 上位の判断（追加探索など）へ回す |

境界値は下側の帯に含めます。両閾値が等しい場合、棄権の帯は空になります。同じ入力からは必ず同じ結果を返し、乱数や時刻を使いません。

## 不確かさ信号と追加探索の段階

`UncertaintySignal` は追加探索の要否を決める信号の組です。数値（`best_uncertainty`・`top_gap`・`evaluator_disagreement`）は0以上1以下で渡し、フラグ（`collapse_badness_conflict`・`critical_state`・`all_unsafe`）は対局評価の結果から呼び出し側が立てます。

| 段階 | 意味                            | 要求される条件（いずれか）                                         |
| -- | ----------------------------- | ------------------------------------------------------- |
| L0 | 評価器のみ                         | どれも満たさない                                                |
| L1 | 浅い返し手探索                       | 棄権の帯、上位2候補の差が `min_top_gap` 未満、評価器間の不一致が `max_disagreement` 超 |
| L2 | 最悪ケース（CVaR）寄りの深い探索            | 上位の帯、collapse と badness の矛盾、危険局面、全候補 unsafe               |

L3（追加の評価器）は未実装です（#300）。`decide_escalation` は `UncertaintySignal` と `EscalationPolicy`（閾値の組）と `max_level`（予算の上限）を受け取り、`EscalationDecision` を返します。`EscalationDecision` は判定理由のフラグを持ち、テレメトリを兼ねます。

予算で段階が下がっても `route` は変わりません。棄権の帯や上位の帯のまま予算を使い切った場合、行き先は Act にならず、呼び出し側が次の fallback へ進みます。

## 時間管理と予算の上限

`budget_max_level` は `TimeBudgetContext` から追加探索の最大段階を決めます。換算は次のとおりです（閾値は仮の値で、実測後に見直します。#300）。

1. 残り時間と秒読みを合計し、候補手の数で割って「1候補あたりの時間」を求める
2. 1候補あたり 100ms 未満は L0、100ms 以上 500ms 未満は L1、500ms 以上は L2 を上限にする

既定値の理由と退けた案は次のとおりです。

- 候補数で割る: 追加探索は候補ごとに行うため、候補数が多いほど1候補に割ける時間が減る。候補数を無視する案は、候補が多い局面で時間を超える探索を許すため退けた。
- 秒読みを合計する: 秒読みは1手ごとに保証される時間で、持ち時間と合わせて使えるとみなす単純化。秒読みを無視する案は、持ち時間を使い切った終盤で探索が止まりすぎるため退けた。
- 危険な局面で上限を上げない案: 危険な局面でも時間を超えて深く探すと時間切れで負けるため退けた。危険な局面は `decide_escalation` の要求段階に反映され、上限は時間だけで決める。
- 不確かさで上限を変える案: 不確かさは `UncertaintySignal` で既に段階を要求する信号のため、予算に二重に入れると分離が崩れるため退けた。

`budget_max_level` は乱数や時刻を使わず、同じ入力から必ず同じ上限を返します。

## 全候補 unsafe と fallback

`choose_fallback` は候補の判定（`Verdict`: Safe・Unsafe・Unknown）と危険度の列から最後に指す手を選びます。

- Safe の候補が1つでもあれば、Safe の中で危険度が最小のものを選ぶ
- Safe が無ければ（全候補 unsafe、または unknown のみ）、危険度が最小のものを least-bad として選び `all_unsafe` を true にする
- Unknown は安全とみなさない。危険度が最小でも Safe の候補より優先しない
- 危険度が同じなら添字が小さい方を選ぶ

## 完了確認

`kadoka_uncertainty_abstention_test` は、帯の内側と境界値、両閾値が等しい場合、閾値と不確かさの無効値の拒否、同じ入力での決定性を検査します。

`kadoka_uncertainty_escalation_test` は、L0〜L2 の段階、予算の上限で段階だけが下がり行き先が変わらないこと、全候補 unsafe の least-bad と Unknown の扱い、無効な信号と方針の拒否、時間管理の入力（`TimeBudgetContext`）の値の保持と無効値の拒否、予算の上限の換算と境界値、危険な局面でも時間の上限を超えないこと、同じ入力での決定性を検査します。

`kadoka_shogi_uncertainty_abstention` は外部依存を持たない純粋な library です。
