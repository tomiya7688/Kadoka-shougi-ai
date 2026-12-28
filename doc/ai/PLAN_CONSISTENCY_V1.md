# 諸葛亮二世（計画の一貫性）v1

- 目的: 一度立てた作戦を継続し、計画の変更にコストを課す公式AI「諸葛亮二世」（Issue #375）の純粋な計算部品を定めます。計画の状態・一貫性・継続の強さ（Commitment）・計画変更の費用・緊急時の改訂・一貫性の集計を、盤面や探索に依存しない形で提供します。
- 状態: 一部実装（純粋な計算部品と、テンプレートからの候補の生成をテスト付きで CMake に登録済み）。局面からの計画の生成、Core（#217）への接続、学習データ、対局による比較、#323 の表示は未実装です。状態の詳細は「完了条件の状態」に書きます。
- 最終確認日: 2026-12-25
- 関連: [後悔を最小化する選択（Minimax Regret）（v1）](../training/MINIMAX_REGRET_V1.md)（#374。同じ構成の「場合ごとの差」を扱う別の方式）、[ノットマイナス v1](tree/NOT_MINUS_V1.md)（候補手を評価値で選ぶ既存の方式）

> **この文書は日本語正本（canonical document）です。**

## 要約

通常のAIは局面ごとに最善手を選び直します。諸葛亮二世は、計画を立てて保持し、計画に沿う手を選びます。候補手のスコアは次の式で求めます。

```
Score(a) = BoardValue(a) + lambda * PlanConsistency(a) - mu * PlanSwitchCost(a)
```

計画を変えるかどうかは、反証（evidence against）の積算が閾値を超えたうえで、代わりの計画の利得が変更費用を上回る時だけ決めます。変更は可能ですが無料ではありません。緊急時（王手・詰み・大駒損など）は、一貫性と変更費用の重みを0にして盤面の評価値だけで選びます（Emergency Revision）。

## 範囲

- 対象（実装済み）:
  - PlanState の契約（識別子・目的・対象の領域・対象の駒または構造・計画に沿う手の型・避ける手の型・中間目標・進捗・確信度・Commitment・証拠の積算・改訂回数）と検証。手の型の要素は空文字を不可とする。
  - 中間目標の重み付き達成率（subgoal progress）。
  - 階層計画（GrandPlan → Plan → 中間目標）の状態と検証、下位の手段（中間目標）だけを入れ替える操作。上位計画と現在の計画は変わらず、改訂回数も増えない。
  - PlanConsistency（前進の和から矛盾を引く）と PlanSwitchCost（費用の4成分の和）。
  - 候補手スコア Score(a) と、同点を添字で決める選択（緊急時の無効化を含む）。
  - Commitment の更新（進捗・中間目標の達成・相手の対策・戦術的反証・評価値の低下・時間経過）。
  - 改訂の判定（Continue・Revise・EmergencyRevise）と、改訂後の状態（改訂回数の増加・証拠の初期化）。
  - CoherenceScore の集計（着手ごとの tag の列から、一貫性・矛盾率・改訂率を求める）。
  - PlanGenerator の純粋な部分（戦略テンプレートと局面の事実の集合から、実現度・危険度・スコアを求めて候補を降順に並べる）と、採用した候補から計画の状態（PlanState）を作る関数。局面の事実は呼び出し側が渡す。
  - 緊急局面の判定（王手・詰みの脅威・大駒損の閾値）。事実は呼び出し側が渡す純粋関数。
  - 計画の区間分割（付与済みの手ごとの計画の識別子から、連続する区間と平均の区間長を求める）。
- 未実装（依存を明記）:
  - PlanGenerator の局面からの入力作り（盤面から事実の集合を作り、戦略テンプレートの内容を定める）: 依存は Core の局面情報（#217）と、探索で得た主要計画の定義。候補の生成と採用は実装済み。
  - 局面からの PlanConsistency の入力作り（候補手ごとの前進の成分を盤面から求める部分）: 依存は Core（#217）の盤面と合法手。
  - 階層計画の上位計画を生成する部分（GrandPlan の作成と、局面からの手段の列の作成）: 依存は PlanGenerator（上位計画の生成）と Core（#217）。
  - 実着手のみで PlanState を更新する対局内の接続（探索枝の隔離を含む）: 依存は対局の制御（#217 の履歴と終局判定）。
  - plan segmentation dataset（棋譜へ計画を付与し、学習データを生成する部分）: 依存は学習基盤（学習データの生成と learning 系の部品）。区間分割の純粋な部分は実装済み。
  - anti-commitment benchmark（方針固定を突く対策型の相手）と対局による比較: 依存は対局評価（League）。
  - Pure/Reference 登録（`pure_plan_consistency_v1` などの6件）と FIRST_LEAGUE_ROSTER への追記: 依存は Pure 登録の仕組みと対局評価。
  - #323 のタイムライン表示（Plan A/B の区間、revision、EMERGENCY の tag）: 依存は GUI（#323）。

## 構成

| 部品                                                         | 場所                                                                            | 役割                                 |
| ---------------------------------------------------------- | ----------------------------------------------------------------------------- | ---------------------------------- |
| `PlanState`・`Subgoal`                                      | `tools/plan_consistency/include/kadoka/plan_consistency/plan_consistency.hpp` | 計画の状態の契約。`validate_plan` で範囲を検証する  |
| `subgoal_progress`                                         | 同上                                                                            | 中間目標の重み付き達成率                       |
| `plan_consistency`・`CandidateEffect`                       | 同上                                                                            | 候補手の前進成分から一貫性を求める                  |
| `plan_switch_cost`・`SwitchCostParts`                       | 同上                                                                            | 放棄した準備・陣形の不適合・失った手番・継続の費用の和        |
| `candidate_score`・`select_plan_candidate`                  | 同上                                                                            | Score(a) と最大スコアの候補手の選択             |
| `update_commitment`・`CommitmentSignals`・`CommitmentParams` | 同上                                                                            | 1手ごとの Commitment の更新               |
| `decide_revision`・`RevisionDecision`                       | 同上                                                                            | 反証の閾値・変更費用・緊急時による改訂の判定             |
| `revise_plan`                                              | 同上                                                                            | 改訂後の状態（改訂回数を増やし、証拠を0に戻す）           |
| `summarize_coherence`・`MoveTag`                            | 同上                                                                            | 着手の tag からの CoherenceScore・矛盾率・改訂率 |
| `HierarchicalPlan`・`validate_hierarchy`                   | 同上                                                                            | 上位計画・計画の列・現在の計画の添字を検証する       |
| `replace_means`・`keeps_grand_plan`                        | 同上                                                                            | 下位の手段だけを入れ替え、上位計画の維持を判定する   |
| `EmergencyFacts`・`is_emergency`・`kReferenceMajorLossThresholdCp` | 同上 | 王手・詰みの脅威・大駒損から緊急局面を判定する（閾値は仮の値 #375） |
| `PlanSegment`・`segment_by_plan`・`average_plan_duration` | 同上 | 付与済みの計画の列を区間に分け、平均の区間長を求める |
| `PlanTemplate`・`PositionFacts`・`PlanCandidate`・`generate_plan_candidates`・`start_plan_state` | 同上 | 戦略テンプレートから実行可能な候補を降順に作り、採用候補から計画の状態を作る（PlanGenerator の純粋な部分） |

実装は `tools/plan_consistency/src/plan_consistency.cpp`、テストは `tests/plan_consistency_test.cpp`（CMake の `kadoka_plan_consistency_test`）です。

## 式と既定値

| 項目                                             | 式・値                                             | 根拠                                                   |
| ---------------------------------------------- | ----------------------------------------------- | ---------------------------------------------------- |
| PlanConsistency                                | 目的の前進 + 中間目標の前進 + 陣形の整合 + 後の準備 - 矛盾（各成分は0以上1以下） | Issue #375 の式どおり                                     |
| PlanSwitchCost                                 | 放棄した準備 + 陣形の不適合 + 失った手番 + 継続の費用                 | Issue #375 の式どおり                                     |
| lambda（`kReferenceConsistencyWeight`）          | 30（評価値の単位。センチポーン相当）                             | Issue #375 の例（評価差 17 程度の桁で一貫性 0.8 を選ぶ）に合わせる          |
| mu（`kReferenceSwitchCostWeight`）               | 30（評価値の単位）                                      | Issue #375 の例に合わせる。lambda と同じ桁                       |
| 改訂の閾値（`kReferenceRevisionThreshold`）           | 1.0（反証の積算）                                      | Issue #375 の初期値。既存の catastrophic_threshold（1.0）と同じ桁  |
| Commitment の初期値（`kReferenceInitialCommitment`） | 0.5（0以上1以下）                                     | Issue #375 の中立値                                      |
| 進捗の係数                                          | 0.2                                             | Issue #375。Commitment は 0〜1 の値のため、1手の進捗増分の桁を 0.2 とする |
| 中間目標の係数                                        | 0.1 / 達成1件                                      | Issue #375                                           |
| 相手の対策の係数                                       | 0.1                                             | Issue #375                                           |
| 戦術的反証の減少量                                      | 0.3                                             | Issue #375。1回の反証で Commitment を大きく下げる                 |
| 評価低下の係数                                        | 0.1 / 100 センチポーン                                | Issue #375。既存の評価値の桁（100 センチポーン）に合わせる                 |
| 時間経過の増分                                        | 0.01 / 手                                        | Issue #375                                           |
| 大駒損の閾値（`kReferenceMajorLossThresholdCp`） | 500（評価値の単位。仮の値 #375） | Issue #375 に桁の指定がないため、既存の評価値の桁に合わせた暫定値 |
| 危険の重み（`kReferenceRiskWeight`） | 0.5（仮の値 #375） | Issue #375 に桁の指定がない。候補の価値（0〜1）と同じ桁にした暫定値 |

上の数値は Issue #375 の本文に桁の指定がないため、既存の類似実装（評価値の単位、閾値の1.0）の桁に合わせた値です。調整は対局評価（後続）で行います。

## 判定の規則

- 候補手: 緊急時は `Score(a) = BoardValue(a)` とします。通常時は lambda と mu の重みで加減します。同点は添字の小さい候補を採ります（決定的）。
- 改訂: 反証の積算が閾値以下なら続けます（緊急時も同じ）。閾値を超え、緊急時なら費用を無視して改訂します。通常時は、代わりの計画の盤面の利得が `mu * PlanSwitchCost` を超える時だけ改訂します。超えなければ続けます。
- Commitment: 進捗・中間目標の達成で増え、相手の対策・戦術的反証・評価値の低下で減ります。時間経過で小さく増えます。結果は0以上1以下に切り詰めます。

## PlanGenerator の既定値（Issue #375 の仕様不足の項目）

Issue #375 は PlanGenerator の評価式（実現度・価値・危険の結び方）と、戦略テンプレートの内容を定めていません。次の既定値で進めます。

- 実現度: 必要な事実（required_features）のうち成り立つ割合。阻害の事実（blocking_features）が1つでも成り立つ時は候補から除く。実現度が0の候補は除く。
- 危険度: 危険の事実（risk_features）のうち成り立つ割合。危険の事実が無い時は0。
- スコア: `実現度 * 価値 - kReferenceRiskWeight * 危険度`（kReferenceRiskWeight = 0.5、仮の値 #375）。
- 並び: スコアの降順。同点は添字の小さい方を先にする（決定的）。
- 想定寿命（horizon_plies）: 候補の情報として持ち、スコアには入れない。Plan Horizon 別の評価は対局評価（後続）で行う。
- 計画の状態: 確信度を実現度、Commitment を初期値、進捗を0として作る。

退けた案:
- 事実の重みを一律でなく個別に付ける案: 重みの根拠が無く、既定値を決められないため退けた。必要な事実の割合で代替する。
- 危険の重みを価値と掛け合わせる案: 危険の大きい計画ほど候補から強く落ちる式になるが、危険の大小の桁が定まらず、加減算の方が説明しやすいため退けた。
- 戦略テンプレートを本モジュールに内蔵する案: 内容の定義は Core（#217）と主要計画の定義に依存するため退けた。呼び出し側が渡す形にした。

## 仕様不足（#375）

Issue #375 の本文に次の点は定まっていません。推測で決めず、本文の既定値は仮の値として「式と既定値」に置き、対局評価で定めます。

- 各係数（lambda・mu・進捗・中間目標・相手の対策・戦術的反証・評価低下・時間経過）の桁と値（#375）。
- 緊急局面の閾値（大駒損の評価値の閾値、王手・詰みの扱い）と、緊急時の一貫性・費用の重みを0にする範囲（#375）。
- 戦略テンプレートの内容と、局面から事実の集合を作る規則（#375。依存: Core（#217）と探索で得た主要計画）。
- GrandPlan（上位計画）の生成規則と、Plan Horizon（5・10・20 ply 以上）ごとの扱い（#375）。
- anti-commitment 相手（方針固定を突く対策型）の定義と、対局で測る指標の閾値（#375。依存: 対局評価）。
- Pure/Reference の6件の設定値と FIRST_LEAGUE_ROSTER への登録方法（#375）。
- 計画の区間分割の規則（同じ計画の識別子が途切れた時の扱い）と、学習データの形式（#375。依存: 学習基盤）。
- 棋譜の各着手への tag（PLAN_PROGRESS など）を付ける判定の基準（#375。依存: 対局の記録）。

## 完了条件の状態

| 完了条件（Issue #375）          | 状態                                                       | テスト                                                    |
| ------------------------- | -------------------------------------------------------- | ------------------------------------------------------ |
| PlanState contract        | 実装済み（検証・初期値・中間目標の達成率）                                    | `test_plan_contract`・`test_subgoal_progress`           |
| first PlanGenerator       | 一部実装（テンプレートと事実からの候補の生成・スコア・降順、計画の状態の作成）。局面からの事実の作成と計画テンプレートの内容は未実装（依存: Core（#217）と探索で得た主要計画） | `test_plan_generator`                                  |
| PlanConsistency           | 実装済み（式と候補手の選択）。盤面からの成分の算出は未実装（依存: Core（#217））            | `test_consistency_and_cost`・`test_candidate_selection` |
| Commitment controller     | 実装済み（1手の更新と切り詰め）                                         | `test_commitment`                                      |
| PlanSwitchCost            | 実装済み（4成分の和）                                              | `test_consistency_and_cost`                            |
| Plan Revision             | 実装済み（閾値・費用・改訂後の状態）                                       | `test_revision`                                        |
| Emergency Revision        | 実装済み（判定と候補手の重みの無効化）。緊急局面の判定は純粋関数として実装済み（`test_emergency`）。盤面からの王手・詰み・大駒損の算出は未実装（依存: Core の王手・詰み判定（#217）） | `test_revision`・`test_candidate_selection`             |
| hierarchical plan         | 一部実装（階層の契約・手段の入れ替え・上位計画の維持の判定）。GrandPlan の生成は未実装（依存: PlanGenerator） | `test_hierarchy`                                       |
| CoherenceScore            | 実装済み（tag からの集計）。棋譜からの tag の付与は未実装（依存: 対局の記録）             | `test_coherence`                                       |
| plan segmentation dataset | 一部実装（付与済みの計画の列の区間分割と平均の区間長、`test_segmentation`）。棋譜への計画の付与と学習データ生成は未実装（依存: 学習基盤）                                    | `test_segmentation`                                      |
| anti-commitment benchmark | 未実装（依存: 対局評価）                                            | なし                                                     |
| Pure/Reference            | 未実装（依存: Pure 登録と対局評価）                                    | なし                                                     |
| #323 Plan timeline        | 未実装（依存: GUI（#323））                                       | なし                                                     |
| benchmark                 | 未実装（依存: 対局評価）                                            | なし                                                     |

## 検証

- `kadoka_plan_consistency_test` を ctest で実行します。Issue #375 の例（評価値 34 と 51、一貫性 0.82 と -0.31、変更費用 0.44）で計画に沿う手が選ばれること、緊急時に盤面の評価値だけで選ばれることを確かめます。
- PlanGenerator: 阻害の事実が成り立つテンプレートと、必要な事実が1つも成り立たないテンプレートを除くこと、同点は添字の小さい方を先にすることを確かめます（`test_plan_generator`）。
- 範囲外の値、空の識別子、負の費用、空の候補手は `invalid_argument` で拒否します。
