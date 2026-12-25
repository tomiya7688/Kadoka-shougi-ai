# 松本陽菜生徒会長 v1（異議申立てと再評価の手続き）

- 状態: v1 部分実装（Issue #419 の純粋な手続き部品のみ。評価器・League・GUIは未実装）
- 最終確認日: 2026-12-25

## 要約

松本陽菜生徒会長は、強い評価器の答申（EvaluationReport）に型付きの異議（Objection）を申し立て、Objection Judge が採択した異議の成分だけを評価器自身に再評価させる非対称な手続きです。Critic（異議側）は評価値を決めません。本 v1 は評価器に依存しない純粋な型と関数だけを提供し、強い評価器（#206）と League 登録は含みません。

## 目的と利用

利用側は、評価器の答申を `EvaluationReport` として作り、異議の列と再評価関数 `ReevaluationFn` を `run_council` に渡します。再評価関数は採択された異議と再評価マスク（RecheckMask）を受け取り、評価器自身が出し直した答申とノード数を返します。`run_council` は評価値を書き換えず、再評価の答申をそのまま採用します。

## 実装範囲

| 部品 | 場所 | 状態 |
| --- | --- | --- |
| EvaluationReport・ComponentScore・CandidateScore と validate_report | tools/matsumoto_council/include/kadoka/matsumoto/council.hpp | 済 |
| 型付き Objection（評価値の欄なし）と objection_hash | 同上 | 済 |
| 異議の型（4種: Overvalued・Undervalued・DoubleCount・Counterexample） | 同上 | 済（3〜5種の範囲） |
| ObjectionJudge（judge・judge_within_budget） | tools/matsumoto_council/src/council.cpp | 済 |
| RecheckMask と make_recheck_mask | 同上 | 済 |
| run_council（周回上限・計算量の審議期限・反転記録） | 同上 | 部分（再評価は呼び出し側の関数。実評価器は未接続） |
| 反論1回（Rebuttal・apply_rebuttals。Sustained/Overruled の2種） | 同上 | 済（partially_sustained は仕様不足） |

試験は tests/matsumoto_council_test.cpp で、CMake の kadoka_matsumoto_council_test として登録します。

## 完了条件の状態（Issue #419 の v0 と v3）

| 完了条件 | 状態 | 備考 |
| --- | --- | --- |
| 1. 強い分解可能な評価器 | 未着手 | 依存先: #206 の基盤評価器。本 v1 の範囲外 |
| 2. EvaluationReport schema | 済 | validate_report で検査 |
| 3. typed Objection schema と 3〜5種 | 済 | 4種から開始 |
| 4. Objection Judge | 済 | 根拠・重大度・信頼度・重複を判定 |
| 5. RecheckMask | 済 | 対象成分と requested_recheck の和 |
| 6. targeted re-evaluation | 部分 | 再評価関数の呼び出しまで。実評価器の部分再計算は未接続 |
| 7. one rebuttal round | 部分 | 認める・退けるのみ。partially_sustained は仕様不足（#419） |
| 8. council deadline | 済 | 計算量の合計で止め、期限超過の答申は採用しない |
| 9. Base vs Full benchmark | 未着手 | 依存先: 基盤評価器と League（#419） |
| 10. failure-derived critic dataset | 未着手 | 依存先: 対局・棋譜の生成（#419） |
| 11. League registration | 未着手 | 依存先: 基盤評価器の登録（#419） |
| 12. GUI | 未着手 | 依存先: #323 |

v3 の fixture のうち、正しい反論の採択と再評価による反転は `test_council_reversal_with_reevaluation` で、誤反論の却下は `test_judge_accepts_grounded_objection` で、反論の循環は `test_repeated_objection_does_not_cycle` で、時間切れは `test_council_deadline_discards_overbudget_answer` と `test_judge_defers_without_budget` で検査します。

## 仮の値（実測後に決める）

- JudgePolicy の min_severity 0.3、min_confidence 0.5 は提案値です（#419）。
- CouncilConfig の max_rounds 1、deadline_nodes 1,000,000 は提案値です（#419）。

## 仕様不足（#419）

- partially_sustained（部分的に認める）の扱いと、再反論の回数の上限は本文に記載がありません（#419）。
- 再評価の対象成分の選び方（どの成分を部分再計算するか）は、評価器の分解が決まるまで未確定です（#419）。
- 反転の評価指標（UsefulReversalRate など）の計測方法は未定です（#419）。

## 完了確認

`kadoka_matsumoto_council_test` が通ることを確認します。終了コードが 0 であることが合格です。
