# 賢者メリースライムの基盤監査と AB baseline 契約 v1

- 目的: 賢者メリースライム（[#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)）の実装順 1 の「既存基盤と現コードの差分監査」と、初期の単一 AB baseline の入出力契約を定めます。
- 状態: 監査と契約の文書（一部実装）。実装は、契約を確かめる試験だけです。統括頭脳・Engine 接続・取消は未実装です。
- 最終確認日: 2026-12-25
- 関連: [αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[賢者メリースライムの再設計 Meta-AI v1](../specifications/SAGE_META_AI_REDESIGN_V1.md)、[賢者メリースライムの根評価の統合 v1](../specifications/MERRY_SLIME_FUSION_V1.md)、[予算の配分 v1](../specifications/MERRY_SLIME_BUDGET_V1.md)、[専門AIの実行と着手確定 v1](../specifications/MERRY_SLIME_EXPERT_RUN_V1.md)、[#16](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/16)、[#55](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/55)、[#56](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/56)、[#73](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/73)、[#74](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/74)、[#217](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/217)、[#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498)

> 要約: 賢者メリースライムの部品（根評価の統合、予算の配分、専門AIの実行器、着手確定、登録簿）は純粋な関数と器として存在しますが、Engine・Runtime・Registry には接続されていません。αβ探索は合法手の最善手を1つ返す器で、取消の口と候補手ごとの根評価を持ちません。本書は、この差分を監査として記録します。そのうえで、AB baseline の入出力契約（入力、出力、取消、時間の扱い）を書きます。取消、時間の超過の幅、既定値、評価値の尺度の対応は、Issue 本文に仕様が無いため「仕様不足（#443）」とします。

## 1. 監査の範囲と方法

- 対象: `tools/merry_slime/`（ヘッダー・実装）、`tools/alpha_beta/`、`engine/include/kadoka/engine.hpp`、`tests/merry_slime_*_test.cpp`、`tests/alpha_beta_search_test.cpp`、`CMakeLists.txt` の該当箇所。
- 方法: Issue #443 本文の「実装順」1 と「統括頭脳 / portfolio」「予算とルーティング」「実装着手仕様 v2」「実装詳細 v3（#498）」の要求を、現コードの型・関数と照らしました。監査時点の基点は commit `2fd23d5` です。
- 対象外: 個々の公式AIの adapter（#205・#302 の一覧は未読。仕様不足（#443））、学習部品、Core の局面表現の詳細。

## 2. 現コードの構成

| 層 | 現状（ファイル） | Engine・Runtime・Registry への接続 |
|---|---|---|
| 根評価の型と統合 | `evidence_fusion.hpp/.cpp`（ExpertSpec・RootEvidence・fuse_root_evidence） | 無し。純粋関数のみ |
| 予算の配分 | `budget_plan.hpp/.cpp` | 無し |
| 局面診断 | `position_diagnosis.hpp/.cpp` | 無し |
| 専門AIの実行器 | `expert_runner.hpp/.cpp`（ExpertRunner・ExpertCall） | 無し。専門AIの adapter は未接続（ヘッダー記載どおり） |
| 着手確定 | `move_selector.hpp/.cpp`（kadoka::merry_slime::MoveSelector） | 無し |
| 登録簿 | `contribution_registry.hpp/.cpp` | 無し。未接続の成果は採用できない |
| αβ探索 | `tools/alpha_beta`（AlphaBetaSearch・Evaluator・SearchOptions・SearchResult） | `kadoka_usi_engine` など他の Engine 派生が使う。賢者メリースライム用の Engine 派生は無い |
| Engine 境界 | `engine/include/kadoka/engine.hpp`（Engine・SearchLimits・SearchRequest） | 賢者メリースライムの派生は無い |

`MerrySlimeEngine` の型は、`tools/` にも `engine/` にも存在しません。Issue の「既存の Engine/Runtime/Registry に接続する」は、未着手です。

## 3. Issue 本文との差分（実装順 1 の監査）

状態の意味: 済＝要求を満たす。部分＝型や器はあるが要求の一部が無い。仕様不足＝Issue に決める材料が無い（#443）。依存＝別 Issue の完了が前提。

| 要求（#443 本文） | 現状 | 差分 | 状態 |
|---|---|---|---|
| ExpertSpec: capability・version・supported rules/history・入出力の尺度・費用・取消契約・device/memory・provenance | `ExpertSpec` は id・family・version・provenance・supports_proof・cancellable・cost_ms を持つ（provenance は空を拒否） | supported rules/history（#217 に依存）、入出力の尺度の宣言、device/memory が無い | 部分 |
| RootEvidence: move・PV・score type・perspective・exact/lower/upper/estimate・完了深さ・nodes/time・WDL校正・不確かさ・証明の証拠・model/config version | `RootEvidence` は expert_id・move_usi・scale・kind・perspective・score・completed_depth・status・claim・check・pv・nodes・elapsed_ms を持つ（pv は先頭が手と一致することを検査） | WDL校正、不確かさ、証明の証拠が無い（#436 と校正に依存）。版は ExpertSpec 側のみ | 部分 |
| 予算・cancel・telemetry（hard deadline、緊急余白、共通時計） | `BudgetPlan` と `ExpertRunner` は、専門AIの自己申告の時間とノード数で超過を判定する。強制停止は無い | 取消の実行、共通時計、緊急余白、telemetry 記録が無い（#498 で未実装と明記） | 部分 |
| 取消可能な専門AI | `ExpertRunner::register_expert` は cancellable が偽の宣言を invalid_argument で拒否する | 既存の AlphaBetaSearch は取消の口を持たないため、登録できない | 仕様不足（#443）（取消契約の定義が無い。#56 にも詳細が無い） |
| 候補手ごとの根評価 | `RootEvidence` は候補手ごとに1件。統合は候補の列を前提にする | AlphaBetaSearch は最善手と評価値を1つだけ返す。候補ごとの評価は取れない | 仕様不足（#443） |
| 既存 Engine・Runtime・Registry への接続（MerrySlimeEngine） | 無し | Engine 派生、登録（ParticipantRegistry）との対応が無い | 依存（#16、#217） |
| 合法手・終局・履歴の正本（Core） | 合法手は `kadoka::shogi::generate_legal_moves`、履歴は `SearchRequest` で受ける | 専門AIの adapter 側の使い方は未定義 | 依存（#217） |
| 時間の既定（1手 10 秒、持ち時間、内部の打ち切り時間） | ユーザー指示（D-52、D-53）は 10 秒の期限を定める | 内部の打ち切り時間の割合と余白の値は Issue に無い | 仕様不足（#443） |

## 4. AB baseline の入出力契約

### 4.1 Issue 本文の要求（#55・#56・#73・#74）

| Issue | 本文の要求 | AB baseline との関係 |
|---|---|---|
| [#55](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/55) 評価値近似候補 Randomizer | 閾値内の候補だけにランダム性。randomizer=0、固定 seed、明確な差では不発 | 候補ごとの評価値が必要。AB は最善手だけを返すため、現状は使えない（仕様不足（#443）） |
| [#56](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/56) 停止条件の StopPolicy | time limit・convergence・inf の3モード、deadline、convergence hook、cancellation | AB は時間と深さ・ノードの上限を持つ。convergence hook と取消は無い。3モードの定義は無い（仕様不足（#443）） |
| [#73](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/73) ML・手書き評価の Score Fusion | fusion I/F、normalization、weights、confidence hook、欠損の扱い | AB の評価値（整数）を融合に渡す尺度の対応が無い（仕様不足（#443）） |
| [#74](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/74) Opening Provider | provider I/F、複数候補、confidence と weight、定跡なしの fallback | AB とは独立の候補供給源。AB 側の変更は不要（依存（#74）） |

### 4.2 契約（AB baseline の単一探索の境界）

| 項目 | 契約 | 根拠（コード） | 状態 |
|---|---|---|---|
| 入力: 局面 | `kadoka::shogi::Position`。探索は局面を変更しない | `AlphaBetaSearch::search(const Position&, ...)` | 済 |
| 入力: 深さ | `SearchOptions::max_depth` は 1 以上。0 以下は invalid_argument | `search` の処理 1、試験 `test_invalid_limits_throw` | 済 |
| 入力: ノード数 | `node_limit` は 1 以上。上限に達した深さの結果は捨てる | 同上 | 済 |
| 入力: 時間 | `time_limit_ms` は空（制限なし）か 1 以上。0 以下は invalid_argument | 同上 | 済 |
| 入力: 延長 | `root_extension` は根の手ごとの延長。例外を投げない | `SearchOptions` の補足 | 部分（延長量の算出は呼び出し側。量の決め方は仕様不足（#443）） |
| 入力: 既定値 | 本書は既定値を採用しません。コード上の既定値は、この契約の値として扱いません | 仕様不足（#443）。Issue 本文に AB の既定値が無い | 仕様不足（#443） |
| 出力: 最善手 | `best_move` は合法手の1つ。合法手が無い局面では空 | 試験 `test_root_result_is_legal_point_estimate`、`test_no_legal_move_returns_empty_best` | 済 |
| 出力: 評価値 | 手番側の視点の整数。詰みは ±`kMateScore` の番兵値で、証明ではない | `kMateScore`（alpha_beta_search.hpp）。証明の証拠は作らない | 済（番兵の扱いは仕様不足（#443）） |
| 出力: 完了の深さ | `depth_reached` は完了した最大の深さ。1 が完了しなければ 0 | 試験 `test_limit_stop_keeps_legal_fallback` | 済 |
| 出力: 上限到達時の手 | 深さ 1 が未完了でも、合法手の先頭を返す（時間・ノードの上限時） | 試験 `test_limit_stop_keeps_legal_fallback`。既存 αβ 試験も同じ | 済 |
| 評価値の尺度 | 整数の値を `ScoreScale::CentiPawn` と扱うかは未決 | 駒の価値（歩 100）と玉安全点（30）の単位が、尺度として等しいかの根拠が無い | 仕様不足（#443） |
| 取消 | 外部からの取消の口は無い。`cancellable` は偽となり、`ExpertRunner` に登録できない | `ExpertRunner::register_expert` の処理 2 | 仕様不足（#443）（#56 の取消契約を定義するまで） |
| 時間の扱い | 時間は一定のノード数ごとに確認する。上限を超える幅がある | `SearchOptions` の補足 | 部分（超過の上限幅は仕様不足（#443）） |
| 時間の内部の余白 | 10 秒の期限より短い打ち切り時間を使う（D-53） | 値は未定 | 仕様不足（#443） |
| 候補ごとの評価 | 無し。最善手と評価値の1組だけ | `SearchResult` | 仕様不足（#443） |
| 副作用 | 無し（探索器は評価関数を参照する。探索中は評価関数を変更しない） | `AlphaBetaSearch` の補足 | 済 |

### 4.3 AB baseline を専門AIとして接続する時の必要事項

1. 取消の契約（#56 の cancellation）を定め、AB 側に取消の口を入れる。それまで `cancellable` は偽で、登録は拒否されます（仕様不足（#443））。
2. 候補手ごとの評価値（root の各手の評価）を返す関数を作る。`RootEvidence` は候補手ごとに1件を要求するため、最善手だけの結果は統合に使えません（仕様不足（#443））。
3. 評価値の尺度（`ScoreScale`）と、詰みの番兵値を `ProofClaim` に変換しないことを決める（仕様不足（#443））。
4. 時間の上限の幅、時間の内部の余白、既定の深さ・ノード数を Issue で決める（仕様不足（#443））。

## 5. 試験

- 追加: `tests/merry_slime_ab_contract_test.cpp`（CMake の `kadoka_merry_slime_ab_contract_test`）。既存の `AlphaBetaSearch` を使い、次の4件を確かめます。
  - 深さ 1 の初期局面で、最善手が合法手である。完了した深さは 1 で、評価値は詰みの値ではない。
  - 合法手が無い局面で、最善手が空で、評価値は `-kMateScore` になる。
  - ノード上限 1 で、完了した深さは 0 だが、合法手の先頭が返る。
  - 深さ・ノード数・時間の上限が 0 の時、いずれも invalid_argument になる。
- この試験は、契約の確認だけです。強さ、取消、候補ごとの評価、時間の超過の幅は確かめていません。
- 実行結果は、作業の報告に書きます（終了コードのみ）。

## 6. 未解決事項（#443）

- 取消の契約（#56）と、AB への取消の口の追加。
- 候補手ごとの根評価の出力と、`RootEvidence` への変換。
- 評価値の尺度（`ScoreScale`）の対応と、詰みの番兵値の扱い。
- 時間の上限の幅、時間の内部の余白（D-53）、既定の深さ・ノード数。
- Engine 派生（MerrySlimeEngine）と、Registry への登録（#16、#217）。
- ExpertSpec と RootEvidence の不足項目（provenance、device/memory、PV、WDL校正、不確かさ、証明の証拠）。

## 7. 判断記録

- 監査の結果は、実装を変えずに本書へ記録します。実装の順番（#443 の実装順 2 以降）は、Issue 本文どおりです。
- 試験は、既存の AlphaBetaSearch を変えずに使います。取消や候補ごとの評価は、仕様が決まるまで実装しません。
