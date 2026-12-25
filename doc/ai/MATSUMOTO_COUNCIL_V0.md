# 松本陽菜生徒会長 v0（異議申立てと再評価）

- 目的: 強い評価関数の答申に型付きの異議を申し立て、成立した異議の成分だけを評価器自身に再評価させる手続きの仕様と、v0 で実装した部品を示します。
- 状態: v0 部品の実装（Issue #419、未完了）。強い評価器・反例PVの再探索・再評価関数の実体・Engine 登録は未着です（後述の依存先）。
- 最終確認日: 2026-12-25
- 関連: 親 #205、関連 #206 #204 #333 #418 #308 #317 #323 #382 #16

## 要約

松本陽菜生徒会長は、評価関数（Primary Evaluator）が出した答申（EvaluationReport）に対し、Critic が型付きの異議（Objection）を出し、Objection Judge が採否を決め、成立した異議の成分だけを評価器が出し直す非対称な手続きです。Critic は評価値を決めません。値は必ず評価器の再評価が返します。

v0 では、評価器に依存しない純粋な型と関数を `tools/matsumoto_council` に置きました。強い評価器や探索には依存しません。再評価は呼び出し側が渡す関数（`ReevaluationFn`）で行います。

## 対象読者と使い方

評価器を組み込む開発者と、審議の結果を表示する開発者向けです。主な入口は次のとおりです。

- `ObjectionJudge::judge` と `ObjectionJudge::judge_within_budget`: 異議を1件ずつ判定し、既出の異議を登録します（周回をまたぐ循環の防止）。
- `decide_objection_rules`: 根拠・反例PV・基準だけで判定する状態のない関数です。Judge の規則部分と同じ結果になります。
- `run_council`: 初期答申・異議の列・再評価関数・採択基準・上限から審議の結果（`CouncilResult`）を得ます。
- `apply_rebuttals`: 評価器の反論（1異議につき1回まで）を当て、退けられた異議を除きます。
- `make_objection_record`: 異議1件の経過（周回・判定・反論・反論前後の首位手・計算量）を `ObjectionRecord` にします。#323 の表示元です。

## 境界

| 境界 | 役割 | v0 の実装 |
| --- | --- | --- |
| 強い評価器（Primary Evaluator） | 答申（総合値・候補の順位・成分別の内訳・信頼度）を出す | 未着（依存先） |
| Critic（異議側） | 型付きの異議を返す。評価値は返さない | 型だけ（`Objection` に評価値の欄が無い） |
| Objection Judge | 根拠・重大度・信頼度・重複で採否を決める | `ObjectionJudge` と `decide_objection_rules` |
| 再評価 | 成立した異議の成分マスクで答申を出し直す | `run_council` の呼び出し規約だけ。実体は未着 |
| 審議の記録 | 周回ごとの判定と反論を残す | `ObjectionRecord`。`run_council` からの出力は未接続 |

## 型と規則（v0）

- `EvaluationReport`: 総合値・候補手の列・成分別の内訳・信頼度を持ちます。成分は8種（`EvalComponent`）です。
- `Objection`: 型（`ObjectionType`）・対象成分・対象手・重大度・信頼度・根拠の識別子・要求する再検査・反例PV・評価版を持ちます。評価値の欄はありません。
- 異議の型は #419 の「3〜5種から開始」に従い、4種（Overvalued・Undervalued・DoubleCount・Counterexample）だけを使います。残りの型（MISSING_FACTOR・FALSE_ASSUMPTION など）は未採用です。
- 採否の規則は次の順です（#419）。
  1. 既出（型・成分・対象手、または hash）なら MergeDuplicate。
  2. 根拠の識別子か評価版が空、または Counterexample で反例PVが無ければ RequestMoreEvidence。
  3. 重大度または信頼度が基準未満なら RejectObjection。
  4. 残りは AcceptObjection。
- 審議期限の残りが無い時は、判定せず DeferDeadline にします（`judge_within_budget`）。次回へ回すため既出には登録しません。
- `RecheckMask` は成分のビットで、成立した異議の対象成分と要求成分をまとめます。
- `run_council` は周回上限（既定 1 周）と計算量の期限（既定 1000000 ノード）で止めます。期限を超えた再評価の答申は採用せず、直前の答申を保持します。
- 反転（`reversal`）は、初期の首位手から変わったかだけを記録します。反転の数を増やすことは目的にしません。

## 初期値（提案。実測後に決める）

| 項目 | 既定値 | 根拠 |
| --- | --- | --- |
| 最小重大度 `min_severity` | 0.3 | #419 の初期値（提案）。実測前のため確定ではありません。 |
| 最小信頼度 `min_confidence` | 0.5 | #419 の初期値（提案）。実測前のため確定ではありません。 |
| 周回上限 `max_rounds` | 1 | #419 の「反論は1回、周回は1〜2回が標準」に従う。 |
| 計算量の期限 `deadline_nodes` | 1000000 | #419 の初期値（提案）。実測前のため確定ではありません。 |

## 依存先（main に無いもの）

次の部分は v0 では実装しません。依存しない部分（型・判定規則・記録・審議の手続き・試験）だけを実装しました。

- 強い評価器（#206 を基盤にした成分分解の答申）: `EvaluationReport` を作る評価器が無いため、Base の強さは未測定です。
- 反例PVの独立再探索: `Objection` の `evidence_id` と `counter_pv` を作る検証器が無いため、根拠の生成規則は未定義です。
- 再評価関数の実体: `ReevaluationFn` の中身（成分の選択的再計算か全再計算か）は未定義です。
- Engine / Registry への登録（#217 の契約）と、学習・対局の実行: runner が未着のため実行していません。
- GUI（#323）: `ObjectionRecord` の表示だけが対象で、画面は未実装です。

## 仕様不足（推測で決めず、未解決として残す）

- `partially_sustained`（部分的に認める反論）: #419 にあるが、結論の定義が無いため未実装です。v0 は Sustained と Overruled の2種だけです。
- 反論の上限: 1 回までは #419 に明記されています。`until_convergence` の収束条件（値の変化量の閾値）は数値が無いため未定義です。
- ObjectionValue の式: `RecheckCost` の単位が未定義のため、コストに基づく選別は未実装です。
- `run_council` の記録出力: `CouncilResult` は `ObjectionRecord` の列を持ちません。周回ごとの記録をどこで作るかは未定義です。
- 循環の判定: 同一反論の hash と既出キーで止めます。A→B→A の ping-pong を周回上限と合わせて止める条件の詳細は未定義です。

## 試験

`tests/matsumoto_council_test.cpp` が次を確かめます（実行: `taskset -c 0 nice -n 19` で1コア）。

- 根拠あり異議の採択、根拠なし・基準未満・重複の判定。
- 不正な入力（基準の範囲外、重大度の NaN、空の候補手、成分の重複）の拒否。
- 再評価マスクが採択された異議だけを対象にすること。
- 再評価による反転、採択なしの維持、期限超過の答申の破棄、周回上限と不正な再評価の拒否。
- 同じ異議の循環の防止、反論の1件だけの無効化。
- 反例PVと評価版の hash、審議期限による延期。
- 純粋な判定規則と `ObjectionJudge` の初回判定の一致、`ObjectionRecord` の内容と不正な入力の拒否。

## 変更の記録

- 2026-12-25: 純粋な判定規則 `decide_objection_rules` と記録 `ObjectionRecord` / `make_objection_record` を追加しました（#419）。`ObjectionJudge::judge` は規則部分を `decide_objection_rules` に委ねます。判定の結果は変えていません。
