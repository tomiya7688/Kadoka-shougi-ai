# 夕焼けガニ（カニカニ銀専門の公式AI）v1

- 目的: カニカニ銀の局面で、汎用探索より専門の判断を使う公式AI「夕焼けガニ」の v1 の仕様と、Issue #341 の完了条件の達成状況を示します。
- 状態: v1 実装（部分実装。未達の項目は本文の「完了条件ごとの状態」に記載）
- 最終確認日: 2027-01-01

> 要約: 夕焼けガニは、カニカニ銀の構造（二枚の銀、居玉、金、飛角の有無）から専門領域の所属度 `affinity` を [0,1] で求めます。所属度が低ければ汎用の αβ 探索へ fallback し、専門外でカニカニ銀の知識を使いません。所属度が十分あれば、各根手を固定深さの minimax で評価し、攻撃の効用（CrabAttackUtility）を加点した専門手を、評価損が許容値以下の時だけ選びます。合法手・終局・千日手は Core のみで扱い、時間切れやノード上限でも合法手を返します。Anti-Kani 集団、子孫データセット、#323 の画面、学習データ、League 実測は外部依存のため未実装です。

この文書の日本語版が正本です。対象は `tools/kani_kani/`、テストは `tests/kani_kani_test.cpp`、CMake の登録は `kadoka_shogi_kani_kani` と `kadoka_kani_kani_test` です。

## 1. 位置づけ

- 夕焼けガニは定石特化の公式 AI です。Issue #341 の中心問いは「専門領域内で同じ計算時間の汎用 AI を上回れるか」であり、v1 は上回ることを保証しません。
- 昇格（Specialist Promotion Gate）の判定は、実測の Elo Delta が揃ってから行います。v1 は判定の関数だけを提供します。
- 同じ探索器を専門判定なしで動かす `pure_kani_general_reference_v1` を比較用の基準として登録します。

## 2. 構成

| 要素                     | 場所                                          | 内容                                                                       |
| ------------------------ | --------------------------------------------- | -------------------------------------------------------------------------- |
| 特徴量・状態・攻撃モデル | `tools/kani_kani/src/crab_analysis.cpp`       | `extract_features`、`affinity_of`、`analyze_crab`、`promotion_gate_passes` |
| Engine                   | `tools/kani_kani/src/yuuyake_kani_engine.cpp` | `YuuyakeKaniEngine`（専門 route・汎用 fallback・結果キャッシュ）           |
| Registry 個体            | 同上                                          | `make_yuuyake_kani_participant`、`make_kani_general_reference_participant` |
| 研究の構造               | `tools/kani_kani/src/specialist_structures.cpp` | `branch_priority`、`rank_branches`、`branch_coverage`、協調攻撃グラフ（`ClawGraph`）の検査と辺の数・専門 leaderboard の順位 |
| 検査                     | `tests/kani_kani_test.cpp`                    | ctest 名 `kadoka_kani_kani_test`                                           |
| 研究の構造の検査         | `tests/kani_kani_structures_test.cpp`         | ctest 名 `kadoka_kani_structures_test`                                     |
| 協調攻撃グラフの評価・停滞予測 | `tools/kani_kani/src/claw_evaluation.cpp`、`tools/kani_kani/src/stall_forecast.cpp` | `evaluate_claw_graph`（6項の評価）、`forecast_stall`・`select_stall_response`（停滞の予測と対応） |
| 協調攻撃グラフの評価・停滞予測の検査 | `tests/kani_kani_forecast_test.cpp` | ctest 名 `kadoka_kani_forecast_test` |

## 3. 専門領域の所属度（Crab Territory）

所属度は手番側から見た次の5つの特徴量の重み付き和で、[0,1] に丸めます。相対段は手番側から見た段（先手は段、後手は 10 − 段）です。

| 特徴量       | 条件                                               | 重み（仮の値 #341） |
| ------------ | -------------------------------------------------- | ------------------- |
| 4六・6六の銀 | 相対段6、筋4・6の自分の銀（0〜2 枚を 0〜1 に換算） | 0.30                |
| 進出した銀   | 相対段7以下（相手陣寄り）へ進んだ自分の銀（0〜2 枚）                   | 0.15                |
| 玉の居住     | 5九（相対段9）に玉が居る                           | 0.25                |
| 金の位置     | 4九・6九の自分の金（0〜2 枚）                      | 0.15                |
| 飛角         | 盤上または持ち駒に自分の飛か角（成りを含む）       | 0.15                |

初期局面は所属度 0.55 となり、境界域（後述）に入ります。

## 4. 信頼度と fallback（Territory Confidence）

| 区分   | 条件（仮の値 #341） | 経路                                            |
| ------ | ------------------- | ----------------------------------------------- |
| 高信頼 | 所属度 ≥ 0.6        | 専門 route。加点は 1.0 倍                       |
| 境界域 | 0.3 ≤ 所属度 < 0.6  | 専門 route。加点は 0.5 倍（専門と汎用の混合）   |
| 低信頼 | 所属度 < 0.3        | 汎用 fallback（αβ）。カニカニ銀の知識を使わない |

比較用の基準（`pure_kani_general_reference_v1`）は、この判定を使わず常に汎用 fallback を使います。

## 5. 専門 route と選択

1. 合法手を Core で生成する。無ければ詰み点を返す。
2. 各根手を固定深さ（既定 2、仮の値 #341）の minimax で評価する。評価は `alpha_beta::MaterialEvaluator` に固定する。
3. 各根手の子局面で CrabAttackUtility を求め、`評価値 + 加点重み × 100cp × utility` を専門の得点とする（加点 100cp は仮の値 #341）。
4. 評価値の最善手と専門の得点の最善手の評価損 `eval_loss` を求める。`eval_loss ≤ entry_tolerance_cp`（既定 50cp、仮の値 #341）なら専門手、超えれば汎用の最善手を選ぶ。
5. 予算（ノード数・時間）が切れた時は、完了した根手だけで選ぶ。1手も完了しなければ合法手の先頭を返す（合法 fallback）。

info には状態、所属度、効用、評価損、選択、根手の完了数（coverage）、停止理由を出します。

## 6. 攻撃モデル（CrabAttackUtility）

```
CrabAttackUtility = BreakthroughProbability + Initiative + MultiFrontPressure + SpecialistKnowledge
                    - KingExposure - CounterattackRisk - AttackStallRisk
```

| 項                      | v1 の式（すべて [0,1]）                                                       |
| ----------------------- | ----------------------------------------------------------------------------- |
| DualClaw                | 0.5 × 支えの数/8 + 0.5 × 攻撃駒数/4。支えは前進した銀の周囲にある自分の駒の数 |
| MultiFrontPressure      | 3・5・7筋のうち攻撃駒がある筋の数 / 3                                         |
| Initiative              | 攻撃駒数（相対段7以下）/ 4                                                    |
| BreakthroughProbability | 0.5 × DualClaw + 0.5 × MultiFront。中央封鎖があれば 0.2 減点                  |
| SpecialistKnowledge     | 所属度                                                                        |
| KingExposure            | 居玉なら 0.5 + 玉の周囲の守備の薄さ × 0.5                                     |
| CounterattackRisk       | 相手の攻撃駒（相対段6以上）/ 4                                                |
| AttackStallRisk         | 0.5 × 相手の守備駒（相対段4〜6）/ 6 + 0.5 × (1 − 残り攻撃資源 / 6)            |

攻撃の停滞（AttackStall）は、残り資源と相手の守りの固まりから静的に推定します。手数単位の予測（moves until stall）は未実装です。

## 7. 状態（Crab State）

状態は次の順で一意に決めます。

OUTSIDE（低信頼）→ BREAKTHROUGH（攻撃駒が相手陣段3以内）→ RETREAT_OR_CONVERT（停滞リスクが閾値以上かつ銀が進出）→ BLOCKED・SIDE_ATTACK（5筋が相手の金銀歩で封鎖、前線2筋以上で SIDE_ATTACK）→ PINCHING（前線2筋以上）→ CENTERING（二枚銀の揃いと飛角）→ TWO_CLAWS → CLAW_FORMING（銀が1枚以上進出）→ DESCENDANT（系譜フラグあり）→ SPAWNING。

## 8. 退けた案

- **学習された埋め込み類似度（learned embedding）を所属度に使う案**: 学習データが無い段階では根拠がないため退けました。所属度は手で定義した特徴量の式に限ります。
- **専門手を汎用の最善手より常に優先する案**: 評価損の上限なしでは専門手への誘導で大きく弱くなるため退けました。許容値を超える時は汎用手を選びます。
- **専門外でもカニカニ銀の加点を続ける案**: 専門外の誤用を防ぐため、低信頼では加点を使わず汎用 fallback にしました。
- **キャッシュを時間制限のある探索にも使う案**: 時間で結果が変わるため、時間制限がある時はキャッシュしません。
- **協調攻撃グラフの評価を学習した重みで行う案**: 学習データが無いため、6項の重みは仮の値 #341 の手で決めた値にしました。League の結果で調整します。
- **停滞を探索で数手先まで読んで予測する案**: 探索と盤面の特徴量（#217）に依存するため v1 では退けました。入力の数値（資源・相手の固め・反撃までの手数）から式で予測します。
- **停滞時の対応を重み付き得点で選ぶ案**: 玉の安全を最優先にする規則を単純に保つため、優先順の規則にしました。
- **相対段の定義を盤の向きで別々に書く案**: 先後の対称性を保つため、一つの関数（相対段）に集めました。

## 9. 完了条件ごとの状態（Issue #341）

| 完了条件                                          | 状態            | 内容・理由                                                                             |
| ------------------------------------------------- | --------------- | -------------------------------------------------------------------------------------- |
| Crab Territory                                    | 達成（v1 の式） | 所属度と特徴量。埋め込み類似度と手順距離は未実装                                       |
| Dual-Claw Attack Graph                            | 部分            | 支えの数と攻撃駒数の式。協調攻撃グラフの型と検査、6項の評価（`evaluate_claw_graph`。仮の重み #341）を実装。盤面からグラフを作る部分（#217 の特徴量に依存）は未実装 |
| Multi-Front Attack                                | 部分            | 前線数、中央封鎖、SIDE_ATTACK の状態。交換列と遅延突破の探索は未実装                   |
| King Exposure/Stall Model                         | 部分            | 静的な式に加え、手数単位の停滞予測（`forecast_stall`）と停滞時の対応の選択（`select_stall_response`）を実装。入力の盤面からの取得（#217 に依存）と、対応の実測は未実装 |
| Anti-Kani population                              | 未達            | 対策集団の生成と hard dataset は学習基盤と棋譜データが必要（外部依存）                 |
| branch saturation                                 | 部分            | 根手の完了数（coverage）、BranchPriority の式（`branch_priority`）と優先順（`rank_branches`）、網羅率（`branch_coverage`）を実装。各入力項への対応付けと深い枝の探索は未実装 |
| specialist precompute/cache                       | 部分            | 局面の結果キャッシュ（時間制限が無い時のみ）。定石グラフと置換表は未実装               |
| territory confidence/fallback                     | 達成            | 高・境界・低の経路と汎用 fallback                                                      |
| descendant dataset                                | 部分            | DESCENDANT 状態と系譜フラグまで。データセット化は未実装                                |
| Specialist Promotion Gate                         | 部分            | Elo Delta の式と昇格条件の判定関数。実測の対局は League（#323 の画面と実測基盤）が必要 |
| Pure/Reference                                    | 部分            | `pure_kani_general_reference_v1` を登録。Issue に挙がる他の pure\_\* 系 ID は未実装（学習・対局の比較の設定が必要）    |
| #323 specialist leaderboard                       | 部分            | 専門 leaderboard の順位（Specialist Elo Delta の降順・同点は添字順）を `rank_specialist_leaderboard` で実装。画面と territory 別の実測対局は #323（GUI）と League に依存するため未実装 |
| 既存の定石系公式AIへの Supremacy Requirement 反映 | 未達            | 対象の #337〜#340 の公式AI実装がリポジトリに無く、反映先が無い                         |

## 10. 仮の値

以下はすべて Issue #341 の仮の値です。League の結果で自動調整するまでの初期値で、変えた時は設定の hash も変えます。

| 値                         | 既定         | 場所                                      |
| -------------------------- | ------------ | ----------------------------------------- |
| 高信頼・低信頼の境界       | 0.6 / 0.3    | `TerritoryThresholds`                     |
| 停滞で変形する閾値         | 0.6          | `TerritoryThresholds::stall_high`         |
| 専門手を選ぶ評価損の上限   | 50cp         | `TerritoryThresholds::entry_tolerance_cp` |
| 専門の加点の重み           | 100cp / 単位 | `YuuyakeKaniOptions::crab_weight_cp`      |
| 根手の探索深さ・ノード上限 | 2 / 20000    | `YuuyakeKaniOptions`                      |
| キャッシュの上限件数       | 4096         | `YuuyakeKaniOptions::cache_capacity`      |
| 昇格の枝検査の割合         | 0.9          | `kMinBranchCoverage`                      |
| 協調攻撃グラフの6項の重み  | 0.25 / 0.20 / 0.20 / 0.20 / 0.15 / 減点 0.10 | `ClawWeights`                             |
| 協調攻撃グラフの各項の飽和基準 | 2 / 2 / 2 / 2 / 3 / 2 個（個数で 1.0 に達する） | `claw_evaluation.cpp` の定数              |
| 停滞予測: 資源1つの支える手数 | 2 手         | `kMovesPerAttackResource`                 |
| 停滞予測: 停滞の地平        | 10 手        | `kStallHorizonMoves`                      |
| 停滞時の緊急の玉の安全（反撃までの手数） | 2 手 | `kEmergencyArrivalMoves`                  |
| 攻撃点の種類の上限          | 4            | `kMaxAttackFronts`                        |

## 11. 検証

- `kadoka_kani_structures_test`（ctest）: BranchPriority の和、範囲外・非有限の拒否、同点の添字順、網羅率、協調攻撃グラフの端点検査・自己ループの拒否・支えと辺の数、専門 leaderboard の降順・同点の添字順・空 id と非有限値の拒否を検証します。
- `kadoka_kani_forecast_test`（ctest）: 協調攻撃グラフの6項（相互の支え・過負荷・交換列・突破・第二波・捨て駒）の飽和と合計、捨て駒の減点、不正な辺・重みの拒否、停滞の予測手数とリスク、停滞時の対応の優先順（玉の安全 → 攻撃点の変更 → 構えの変更 → 単純化）、不正な入力の拒否を検証します。
- `kadoka_kani_kani_test`（ctest）: 所属度と状態、突破と停滞の優先順、系譜の DESCENDANT、低信頼の fallback、専門 route、許容値による選択、ノード上限での合法 fallback、先後反転（盤の180度回転と色の入れ替えで所属度と状態が同じになること）、詰み（合法手が無い時の詰み点と説明）、キャッシュ、比較基準、昇格条件、Registry 登録、不正な設定の拒否を検証します。
- 専門 route が汎用の最善手より強いことは、固定 compute と固定 time control の対局でのみ判定できます。v1 では対局の検証は行っていません（未達）。

## 12. 協調攻撃グラフの評価と停滞予測（v1 の追加）

盤面に依存しない純粋な関数として、次を提供します。

- `evaluate_claw_graph`（`claw_evaluation.hpp`）: 二枚銀の協調攻撃グラフを6項で評価します。各項は [0,1] に飽和させます（基準は §10）。
  - two-claw coordination: 両端が攻撃する銀の支えの辺の数。
  - central overload: 入力辺が2本以上ある守備駒の数。
  - defender removal: 守備駒を端点に含む交換列の辺の数。
  - attack continuity: 突破への依存の辺の数。
  - second wave: 飛・角・桂のうち辺に関わる駒の数。
  - sacrifice dependency: 捨て駒への依存の辺の数（減点に使う）。
  - 合計は正の項の重み付き和から捨て駒の減点を引いた値です。既定の重みでは正の項の和が1.0になります。
- `forecast_stall` と `select_stall_response`（`stall_forecast.hpp`）: 攻めが止まるまでの手数と停滞リスクを式で求め、停滞リスクが閾値以上の時に対応を選びます。
  - 式: 攻めが止まる手数 = min(攻撃資源の数 × 2, 相手が固めるのに要する手数)。停滞リスク = clamp(1 − 手数 / 10, 0, 1)。
  - 対応の優先順: 反撃までの手数が2以下なら玉の安全（EmergencyKingSafety）、攻撃点が2以上なら攻撃点の変更、攻撃資源が1以上なら構えの変換、それ以外は単純化。
  - 閾値の既定は 0.6（`TerritoryThresholds::stall_high` と同じ仮の値 #341）。

**未達:** 盤面からグラフを作る処理と、停滞の入力（資源・相手の固め・反撃までの手数）を盤面から得る処理は #217（特徴量）に依存するため未実装です。これらの式は入力の数値だけを扱い、学習や探索を使いません。

## 13. 仕様不足（#341）

Issue #341 の本文から実装の仕様を決められなかった項目です。推測で決めず、未実装または未検証として残します。

- **取消（cancellation）**: 試験項目に「取消」がありますが、取消の定義（外部からの中断要求か、時間切れと同じ扱いか）が本文にありません。v1 の `SearchLimits` は時間とノード上限だけを使い、外部の取消は実装していません。
- **空候補**: 合法手が無い時は §5 のとおり詰み点を返し、`test_no_legal_move_terminal` で検証します（試験の局面は後手の飛と金で先手玉が詰む局面。本文に指定が無いため、試験用に定めた局面です）。
- **終局・千日手**: 詰み（合法手が無い局面）は `test_no_legal_move_terminal` で検証し、詰み点と説明を確かめます。千日手・引き分けの局面は本文が指定しないため未検証です。
- **seed**: 入力に「seed」がありますが、v1 の探索は決定的で乱数を使いません。seed の意味（どの処理に使うか）が未定です。
- **固定条件の対局**: 「単体 fixture → Core adapter → Registry → 固定条件対局」の最後の段は、対局の実行を伴うため未実施です。
- **Anti-Kani population**: 対策集団の生成方法・規模・更新の規則が未定です。
- **Specialist Promotion Gate の閾値**: 「十分な margin」と branch coverage の閾値は、本文の採用条件が「実測後に定義する」としているため未定です。v1 の `kMinBranchCoverage` は仮の値です。
- **pure 系の参照 ID**（`pure_kani_kani_book_v1`・`pure_dual_claw_attack_v1`・`pure_kani_kani_territory_v1`・`pure_opening_branch_saturation_v1`）: 各 ID が何を比べる基準か（定石の使い方・探索の設定）が本文に無く、登録していません。
- **Multi-Front の交換列と遅延突破の探索**: 探索の範囲と深さが未定です。
- **既存の定石系公式AI（#337〜#340）への Supremacy Requirement の反映**: 反映先の実装がリポジトリに無いため、反映できません。
- **盤面からの協調攻撃グラフと停滞入力の取得**: #217 の特徴量の定義に依存します。

