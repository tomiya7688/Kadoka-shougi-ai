# 諸葛亮二世（計画の一貫性）v1

- 目的: 一度立てた作戦を継続し、計画の変更にコストを課す公式AI「諸葛亮二世」（Issue #375）の純粋な計算部品を定めます。計画の状態・一貫性・継続の強さ（Commitment）・計画変更の費用・緊急時の改訂・一貫性の集計を、盤面や探索に依存しない形で提供します。
- 状態: 一部実装（計算部品、対局内の計画の状態、timeline と学習データの出力、Pure/Reference の設定、合成場面の測定をテスト付きで CMake に登録済み）。Core（#217）・Registry（#317）・学習・対局評価・GUI（#323）との接続は未接続です。状態の詳細は「完了条件の状態」に書きます。
- 最終確認日: 2026-12-28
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
  - 対局内の計画の状態（実着手だけで更新）、改訂の理由の記録、手書きテンプレートと GrandPlan、timeline、区間の学習データ、指標、Pure/Reference の6件の設定、方針固定を突く合成場面（次節以降）。
- 未接続（他 Issue の実装に繋ぐ口）:
  - 盤面と合法手から事実の集合・寄与の成分・緊急の事実を作る部分（#217）。
  - Pure/Reference の Registry への登録と FIRST_LEAGUE_ROSTER への追記（#317）。
  - 区間の学習データを使う学習（学習基盤）。
  - 実対局による Rating・固執の損失の測定（対局評価）。
  - GUI への表示（#323）。

## 構成

| 部品                                                                                           | 場所                                                                            | 役割                                                           |
| -------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------- | ------------------------------------------------------------ |
| `PlanState`・`Subgoal`                                                                        | `tools/plan_consistency/include/kadoka/plan_consistency/plan_consistency.hpp` | 計画の状態の契約。`validate_plan` で範囲を検証する                            |
| `subgoal_progress`                                                                           | 同上                                                                            | 中間目標の重み付き達成率                                                 |
| `plan_consistency`・`CandidateEffect`                                                         | 同上                                                                            | 候補手の前進成分から一貫性を求める                                            |
| `plan_switch_cost`・`SwitchCostParts`                                                         | 同上                                                                            | 放棄した準備・陣形の不適合・失った手番・継続の費用の和                                  |
| `candidate_score`・`select_plan_candidate`                                                    | 同上                                                                            | Score(a) と最大スコアの候補手の選択                                       |
| `update_commitment`・`CommitmentSignals`・`CommitmentParams`                                   | 同上                                                                            | 1手ごとの Commitment の更新                                         |
| `decide_revision`・`RevisionDecision`                                                         | 同上                                                                            | 反証の閾値・変更費用・緊急時による改訂の判定                                       |
| `revise_plan`                                                                                | 同上                                                                            | 改訂後の状態（改訂回数を増やし、証拠を0に戻す）                                     |
| `summarize_coherence`・`MoveTag`                                                              | 同上                                                                            | 着手の tag からの CoherenceScore・矛盾率・改訂率                           |
| `HierarchicalPlan`・`validate_hierarchy`                                                      | 同上                                                                            | 上位計画・計画の列・現在の計画の添字を検証する                                      |
| `replace_means`・`keeps_grand_plan`                                                           | 同上                                                                            | 下位の手段だけを入れ替え、上位計画の維持を判定する                                    |
| `EmergencyFacts`・`is_emergency`・`kReferenceMajorLossThresholdCp`                             | 同上                                                                            | 王手・詰みの脅威・大駒損から緊急局面を判定する（閾値は仮の値 #375）                         |
| `PlanSegment`・`segment_by_plan`・`average_plan_duration`                                      | 同上                                                                            | 付与済みの計画の列を区間に分け、平均の区間長を求める                                   |
| `PlanTemplate`・`PositionFacts`・`PlanCandidate`・`generate_plan_candidates`・`start_plan_state` | 同上                                                                            | 戦略テンプレートから実行可能な候補を降順に作り、採用候補から計画の状態を作る（PlanGenerator の純粋な部分） |

実装は `tools/plan_consistency/src/plan_consistency.cpp`、テストは `tests/plan_consistency_test.cpp`（CMake の `kadoka_plan_consistency_test`）です。

## 式と既定値

| 項目                                             | 式・値                             | 根拠                                                     |
| ---------------------------------------------- | ------------------------------- | ------------------------------------------------------ |
| PlanConsistency                                | 達成（式と候補手の選択）。盤面からの成分は未接続（#217）  | `test_consistency_and_cost`・`test_candidate_selection` |
| PlanSwitchCost                                 | 放棄した準備 + 陣形の不適合 + 失った手番 + 継続の費用 | Issue #375 の式どおり                                       |
| lambda（`kReferenceConsistencyWeight`）          | 30（評価値の単位。センチポーン相当）             | Issue #375 の例（評価差 17 程度の桁で一貫性 0.8 を選ぶ）に合わせる            |
| mu（`kReferenceSwitchCostWeight`）               | 30（評価値の単位）                      | Issue #375 の例に合わせる。lambda と同じ桁                         |
| 改訂の閾値（`kReferenceRevisionThreshold`）           | 1.0（反証の積算）                      | Issue #375 の初期値。既存の catastrophic_threshold（1.0）と同じ桁    |
| Commitment の初期値（`kReferenceInitialCommitment`） | 0.5（0以上1以下）                     | Issue #375 の中立値                                        |
| 進捗の係数                                          | 0.2                             | Issue #375。Commitment は 0〜1 の値のため、1手の進捗増分の桁を 0.2 とする   |
| 中間目標の係数                                        | 0.1 / 達成1件                      | Issue #375                                             |
| 相手の対策の係数                                       | 0.1                             | Issue #375                                             |
| 戦術的反証の減少量                                      | 0.3                             | Issue #375。1回の反証で Commitment を大きく下げる                   |
| 評価低下の係数                                        | 0.1 / 100 センチポーン                | Issue #375。既存の評価値の桁（100 センチポーン）に合わせる                   |
| 時間経過の増分                                        | 0.01 / 手                        | Issue #375                                             |
| 大駒損の閾値（`kReferenceMajorLossThresholdCp`）       | 500（評価値の単位。仮の値 #375）            | Issue #375 に桁の指定がないため、既存の評価値の桁に合わせた暫定値                 |
| 危険の重み（`kReferenceRiskWeight`）                  | 0.5（仮の値 #375）                   | Issue #375 に桁の指定がない。候補の価値（0〜1）と同じ桁にした暫定値               |

上の数値は Issue #375 の本文に桁の指定がないため、既存の類似実装（評価値の単位、閾値の1.0）の桁に合わせた値です。調整は対局評価（後続）で行います。

## 判定の規則

- 候補手: 緊急時は `Score(a) = BoardValue(a)` とします。通常時は lambda と mu の重みで加減します。同点は添字の小さい候補を採ります（決定的）。
- 改訂: 反証の積算が閾値以下なら続けます（緊急時も同じ）。閾値を超え、緊急時なら費用を無視して改訂します。通常時は、代わりの計画の盤面の利得が `mu * PlanSwitchCost` を超える時だけ改訂します。超えなければ続けます。
- Commitment: 進捗・中間目標の達成で増え、相手の対策・戦術的反証・評価値の低下で減ります。時間経過で小さく増えます。結果は0以上1以下に切り詰めます。

## 対局内の計画の状態（PlanSession）

`PlanSession`（`plan_session.hpp`）が計画を保持します。`decide` は状態を変えないため、探索の枝は隔離されます。`commit` は直前の判断だけを受け付け、実着手の観測（達成した中間目標・証拠・相手の対策など）を反映して記録します。取消と合法手なし（終局）は停止理由として返します。

改訂は代わりの計画がある時だけ行い、次の順で理由を決めて記録します。

| 理由                   | 条件                           | 費用                   |
| -------------------- | ---------------------------- | -------------------- |
| completed（達成）        | 中間目標を全て達成                    | 放棄した準備に数えない          |
| infeasible（継続不能）     | 直前の観測が継続不能                   | 閾値と費用の判定を省く          |
| evidence / emergency | 反証が閾値を超える（`decide_revision`） | 通常は費用を上回る利得が必要、緊急は無視 |

- 改訂の閾値は `threshold * (0.5 + commitment)` です。Commitment が高いほど変えにくくなり、中立値 0.5 では元の閾値と同じです。Commitment を変更費用へ足す案は、費用の `commitment_cost` と二重に数えるため退けました。
- 改訂する手番の候補手は、新しい計画への寄与で比べ、候補ごとの変更費用は引きません（改訂の判定で考慮済みのためです）。
- 着手の tag は、緊急、改訂、矛盾が前進の和を超える、目的か中間目標の前進、陣形か準備の寄与、中立の順で決めます。

## 最初の PlanGenerator と GrandPlan

`handcrafted_templates` は Issue #375 の例の7件（玉頭攻め・右辺突破・飛車交換・歩の前進・角の封じ込め・玉の囲い・終盤への移行）を返します。事実の名前、価値、想定寿命（5・10・20 ply）は仮の値です（#375）。`build_grand_plan` は指定順の計画から階層計画を作り、`advance_grand_plan` は中間目標を全て達成した時に次の計画へ進めます。探索や学習で計画を作る案は、接続先が必要なため、手書きの方式を最初にしました。

## timeline・学習データ・指標

- `render_timeline` は区間ごとに1行の `=` を出し、改訂の理由と緊急の手数を添えます。
- `plan_segment_dataset` は1手1行の JSON Lines（game_id・ply・segment・plan_id・move・tag・revision）を返します。
- `measure_trajectory` は CoherenceScore、区間の平均手数、達成率、理由のある改訂の割合、2区間前の計画へ戻る割合（不要な切り替え）、放棄した準備の合計を返します。

## Pure/Reference と方針固定を突く場面

| 機械名                           | 設定                               |
| ----------------------------- | -------------------------------- |
| `pure_plan_consistency_v1`    | 一貫性だけ。改訂なし                       |
| `pure_plan_commitment_v1`     | 一貫性だけ。改訂も緊急の保護もなし（固執の極端）         |
| `pure_plan_switch_cost_v1`    | 変更費用だけ。閾値は固定                     |
| `pure_hierarchical_plan_v1`   | GrandPlan を使い、反証の改訂はなし（達成で次の計画へ） |
| `pure_plan_revision_v1`       | 既定の重みで、閾値を固定して改訂                 |
| `pure_strategic_coherence_v1` | 盤面だけで選び、一貫性は集計だけ（計画 OFF の比較）     |

`run_anti_commitment` は、途中の手番から相手が計画を対策する決定的な合成場面です。計画の手と最善の手の2候補を与え、対策後に計画の手を指した回数と失った値を測ります。場面の値は仮の値です（#375）。実対局の強さを示すものではありません。試験は `tests/plan_session_test.cpp`（`kadoka_plan_session_test`）です。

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

| 完了条件（Issue #375）          | 状態                                                                                                       | テスト                                                    |
| ------------------------- | -------------------------------------------------------------------------------------------------------- | ------------------------------------------------------ |
| PlanState contract        | 実装済み（検証・初期値・中間目標の達成率）                                                                                    | `test_plan_contract`・`test_subgoal_progress`           |
| first PlanGenerator       | 達成（手書きテンプレート7件と候補の生成）。局面の事実を作る接続は未接続（#217）                                                               | `test_plan_generator`・`test_library`                   |
| PlanConsistency           | 達成（式と候補手の選択）。盤面からの成分は未接続（#217）                                                                           | `test_consistency_and_cost`・`test_candidate_selection` |
| Commitment controller     | 実装済み（1手の更新と切り詰め）                                                                                         | `test_commitment`                                      |
| PlanSwitchCost            | 実装済み（4成分の和）                                                                                              | `test_consistency_and_cost`                            |
| Plan Revision             | 実装済み（閾値・費用・改訂後の状態）                                                                                       | `test_revision`                                        |
| Emergency Revision        | 実装済み（判定と候補手の重みの無効化）。緊急局面の判定は純粋関数として実装済み（`test_emergency`）。盤面からの王手・詰み・大駒損の算出は未実装（依存: Core の王手・詰み判定（#217）） | `test_revision`・`test_candidate_selection`             |
| hierarchical plan         | 達成（契約・手段の入れ替え・GrandPlan の作成と進行）。局面の事実は未接続（#217）                                                          | `test_hierarchy`・`test_library`                        |
| CoherenceScore            | 達成（寄与からの tag の付与と集計）                                                                                     | `test_coherence`・`test_session`                        |
| plan segmentation dataset | 達成（区間分割と JSON Lines 出力）。学習への利用は未接続（学習基盤）                                                                 | `test_segmentation`・`test_session`                     |
| anti-commitment benchmark | 達成（合成場面）。実対局は未接続（対局評価）                                                                                   | `test_references`                                      |
| Pure/Reference            | 達成（6件の設定）。Registry 登録は未接続（#317）                                                                          | `test_references`                                      |
| #323 Plan timeline        | 一部達成（timeline のデータと文字表示）。GUI は未接続（#323）                                                                  | `test_session`                                         |
| benchmark                 | 一部達成（指標と合成場面）。Rating など実対局の測定は未接続（対局評価）                                                                  | `test_session`・`test_references`                       |

## 検証

- `kadoka_plan_consistency_test` を ctest で実行します。Issue #375 の例（評価値 34 と 51、一貫性 0.82 と -0.31、変更費用 0.44）で計画に沿う手が選ばれること、緊急時に盤面の評価値だけで選ばれることを確かめます。
- PlanGenerator: 阻害の事実が成り立つテンプレートと、必要な事実が1つも成り立たないテンプレートを除くこと、同点は添字の小さい方を先にすることを確かめます（`test_plan_generator`）。
- 範囲外の値、空の識別子、負の費用、空の候補手は `invalid_argument` で拒否します。
