# 探索者 技能判定つき探索器 v1（Issue #335）

## 要約

- 目的: 将棋の合法手生成を使いながら、「何を考えるか」「どの探索機能を使うか」「最終的に指すか」を d100 の技能判定で決める探索器 `pure_skill_check_reasoner_v1` を提供する。
- 状態: 一部実装。完了条件の大半は純粋ロジックとテストで満たす。League Registry 登録と対局ハーネスは実装済み（#335）。計測（区分別の率、1 手あたりの判定数、分布のエントロピー）の集計部品も実装済み（#335）。探索者の型（構成）の技能表も実装済み（#335）。#323 の詳細表示、判定粒度、学習への接続は未実装（下の「未達」を参照）。
- 最終確認日: 2026-12-25
- 関連: Issue #335（本体）、#16（Merry Slime との関係）、#302・#317・#323（リーグと可視化）、[Engine 契約](../../engine/include/kadoka/engine.hpp)（コード）。
- 適用範囲: `tools/pure_skill_check/` 配下の純粋ロジックと探索器、League 登録と対局ハーネス、`tests/pure_skill_check_test.cpp`、`tests/pure_skill_check_league_test.cpp`。対象外: 学習、可視化、盤外の UI。

## 目的と非目標

- 目的: 同じ局面でも、ダイスの出目（seed）によって思考経路と指す手が変わる探索器を作る。成功した認知結果だけが今回の判断に入る。
- 非目標: 通常探索の置き換え。違法手の生成（合法性は Core が保証する）。学習による技能成長の自動実行（成長規則の関数だけを提供する）。

## 構成

| 層 | 場所 | 役割 |
| --- | --- | --- |
| 純粋ロジック | `tools/pure_skill_check/include/kadoka/skill_check/skill_check.hpp` と `src/skill_check.cpp` | DiceRoller、技能表、難易度、判定区分、計算量、知識状態、思考経路、成長、技能の対応付け |
| 探索器 | `tools/pure_skill_check/include/kadoka/skill_check/skill_check_engine.hpp` と `src/skill_check_engine.cpp` | `Engine` を派生した `SkillCheckReasoner`。判定の順序と手の選択 |
| League 登録と対局 | `tools/pure_skill_check/include/kadoka/skill_check/skill_check_league.hpp` と `src/skill_check_league.cpp` | 個体の作成と `ParticipantRegistry` への登録、`ai_league` 計画どおりの headless 対局（`kadoka_shogi_pure_skill_check_league`） |
| 計測 | `tools/pure_skill_check/include/kadoka/skill_check/skill_check_metrics.hpp` と `src/skill_check_metrics.cpp` | 技能別の区分件数と率、1 手あたりの判定数、同一局面の複数 seed の分布のエントロピー、失敗の種類の語彙（`FailureKind`） |
| テスト | `tests/pure_skill_check_test.cpp`、`tests/pure_skill_check_league_test.cpp`、`tests/pure_skill_check_metrics_test.cpp` | `pure_skill_check_test`、`pure_skill_check_league_test`、`pure_skill_check_metrics_test` として ctest に登録 |

CMake の対象は `kadoka_shogi_pure_skill_check`（依存: `kadoka_shogi_core`、`kadoka_shogi_alpha_beta`）。

## 判定の基本

1. 目標値は `effective_target = clamp(skill + difficulty_modifier, 0, 100)` で求める。
2. d100 を 1 回振る（`roll <= target` で成功）。
3. 区分は次の順で決める（`CheckRules`）。
   - `fumble_enabled` かつ `roll >= fumble_min_roll` なら Fumble。
   - 成功のうち、`critical_enabled` かつ `roll <= critical_max_roll` なら Critical、それ以外は Success。
   - それ以外は Failure。
4. Critical は追加計算量（`critical_bonus_nodes`）を得る。Fumble は「利用可能だが誤り」（探索器は評価を反転する）。

## 判定の段階

| 段階 | 判定する技能 | 成功時 | 失敗時 |
| --- | --- | --- | --- |
| 時間管理（`time_limit` があるときだけ） | `time_management` | 通常どおり進める | 深読みを省き、実行の試行を 1 回にする |
| 局面評価 | `evaluation`（ツール `static_evaluation`） | 素材評価を使う | 合法手の列挙順を代わりに使う |
| 深読み | `deep_read`（ツール `deep_read`、難易度は合法手数で決める） | 2 手読みの評価で置き換える | 1 手読みのまま |
| 実行 | 手の種類で決まる（駒打ち `drop`、成り `promotion`、捕獲 `capture`、それ以外 `attack`） | その手を指す | 次の候補へ（別手段） |

- 実行の全候補が失敗したときは、評価の最も高い手へ戻す（安全側の既定。#335 の設定）。
- 実行で Fumble が出たときは、最低評価の合法手を指す（違法手にはしない）。

## 計算量と時間

- `ComputeLedger` は、要求（requested）、付与（granted）、拒否（denied）、致命の追加分（critical_bonus）を計上する。
- ツールは判定に成功し、かつ残量が要求分以上あるときだけ使える。残量が足りなければ利用不可として拒否計上する。
- `node_limit` があれば予算は `min(node_budget, node_limit)` になる。
- 実時間は `time_limit` を超えたかを実行前に確かめ、超えていれば重い段階を省く。

## 知識状態と思考経路

- `KnowledgeState` は判定記録、利用できなかったツール、得た根拠（成功したツール）、確信度（成功割合、0-100）、現在の計画を保持する。
- 思考経路は `format_thought_path` で「段 OUTCOME -> 段 OUTCOME」の 1 行にする（例: `局面評価 SUCCESS -> 深読み FAILURE -> 実行 CRITICAL(候補1/30)`）。
- `SearchResult::info` に思考経路と停止理由（`executed`・`fumble`・`fallback`・`no_legal_moves`）を入れる。

## 再現性（seed replay）

- `DiceRoller` は `std::mt19937_64` と棄却法を使い、処理系に依存しない。`log()` に振り番号、面数、出目を残す。
- 同じ局面・seed・設定なら、同じ手、同じ `info`、同じ出目履歴になる（テストで検証）。

## 計測（Metrics）

- `SkillCheckMetrics` は `record_check` で判定を技能別の区分件数（成功・失敗・致命・ファンブル）へ計上し、`record_move` で 1 手あたりの判定数を求める。
- 率は件数が 0 のとき値を作らず `std::nullopt` を返す。成功率は Success と Critical を成功として数える（`CheckResult::succeeded` と同じ）。
- `summarize_seed_scores` は複数 seed の得点（対局の 1・0.5・0 や計算量）から件数・平均・標本分散（件数 - 1 で割る）を求める。件数が 2 未満なら分散は求めない。
- `game_score_for_black` は対局結果名（black_win・draw・white_win）を先手側の得点（1・0.5・0）へ変換する。定義外の結果名は `std::invalid_argument` にする。
- `upset_rate` は、下位側が勝った対局数を勝敗の付いた対局数で割る。どちらが下位かは呼び出し側が決める。
- `LabelDistribution` は、同一局面を複数 seed で回したときの思考経路（`format_thought_path` の文字列）や指し手の出現件数を数え、Shannon エントロピー（自然対数）を求める。1 種類だけなら 0 になる。
- `FailureKind` は Issue の失敗の種類 14 件（BAD_LUCK_STREAK など）の語彙である。検出規則は対局結果の集計に依存するため未実装（依存: 対局評価）。

## 技能成長と credit assignment

- `SkillCredit` は技能の寄与を持つ。寄与は leave-one-tool-out（ツールを使った評価 − 使わない評価）で求める。
- `apply_growth` は、成功した使用で寄与が正のときだけ技能を上げる（増分は 1 以上 `max_step` 以下）。有害な使用（ファンブル）は `harm_penalty` だけ下げる。勝敗だけでは上げない。
- 探索器は寄与の記録（`SkillCheckReport::credits`）を出すだけで、技能表は更新しない。更新は学習の手順が行う。

## 探索者の型（Character Build Diversity）

- `make_character_build` は型の名前から技能表を作る。型は `character_build_names` の 5 件（`all_round`、`high_search_low_tactics`、`high_danger_low_planning`、`high_memory_low_insight`、`specialist_search`）。
- 型は既定の技能表（全件 50）に、高める技能（80）と下げる技能（20）を入れる。`specialist_search` は探索を 90、他の汎用技能を 10 にする。値はすべて設定値（#335）。
- 未知の型名は `std::invalid_argument` にする。型の効果（対局での強さ）は対局評価で測る。この節では測らない。

## 技能表と cross-game

- 汎用技能は `generic_skill_ids()` の 22 件（認知 12、行動 10）。既定値は全件 50（設定、#335）。
- ゲーム固有の技能名は `SkillAdapter` で汎用技能へ写す。将棋（`shogi_adapter`）、チェス（`chess_adapter`）、オセロ（`othello_adapter`）の対応表を持つ。

## 参照個体（Pure / Reference）

| 名前 | 設定 |
| --- | --- |
| `pure_skill_check_reasoner_v1` | 全判定を有効にする（既定） |
| `pure_dice_gated_search_v1` | 認知ツールだけダイスで判定し、実行は最善手をそのまま指す |
| `pure_stochastic_cognitive_access_v1` | 認知ツールだけダイスで判定し、致命を無効にする |

`make_reasoner_config` が名前から設定を返す。未知の名前は例外にする。全判定を無効にした設定（`gate_tools=false` かつ `gate_execution=false`）が決定的な基準になる。

## 設定値（すべて #335）

| 項目 | 既定値 | 場所 |
| --- | --- | --- |
| 技能値の既定 | 50 | `SkillSheet::make_default` |
| 難易度補正 | Easy +20、Normal 0、Hard -20、Extreme -40 | `DifficultyTable` |
| 致命の閾値 | roll 5 以下 | `CheckRules::critical_max_roll` |
| ファンブルの閾値 | roll 96 以上 | `CheckRules::fumble_min_roll` |
| 1 手の計算量 | 256 | `SkillCheckReasonerConfig::node_budget` |
| 致命の追加計算量 | 32 | `SkillCheckReasonerConfig::critical_bonus_nodes` |
| 深読みの難易度境界 | 合法手 10 以下 Easy、30 以下 Normal、それ以上 Hard | `kEasyMaxLegal`、`kNormalMaxLegal` |
| 成長係数・上限・有害減点 | 2.0、2、1 | `GrowthRule` |
| 型の高い値・低い値 | 80、20（特化は 90、10） | `make_character_build` |
| 判定の粒度の既定 | Medium（局面評価・深読み・実行） | `CheckGranularity`、`check_plan_for` |
| 大敗の駒価値差の閾値 | 8.0（歩 = 1 換算、角 1 枚分の目安。仮の値、#335） | `CatastrophicRule::deficit_threshold` |

これらは実測後に定義し直す。

## 判定の粒度と大敗の判定（#335 の既定値の理由）

- 判定の粒度: Fine（段階 + 候補ごと）、Medium（段階ごと。League 標準候補）、Coarse（1 手に実行の段階で 1 回）。既定を Medium にしたのは、Issue が League 標準を Medium 候補と定めているため。Coarse は判定回数が最小だが、局面評価と深読みの失敗を表せない。Fine は判定が多く、計算時間の差を測るまで既定にしない。
- 大敗の判定: 敗者の駒価値差（歩 = 1 換算）が閾値以上の負けとする。既定 8.0 は角 1 枚分の目安。退けた案は次のとおり。
  - 手数で判定する案: 短手数の負けを大敗とみなすが、序盤の急戦と終盤の早い投了を区別できないため退けた。
  - 評価値の差で判定する案: 評価は探索と盤面特徴量（#217）に依存するため、この段階では使えないので退けた。
  - 勝敗だけで判定する案: 負けの全件が大敗になり、区別できないため退けた。
- 駒価値差そのものは盤面から求める（#217 の依存）。ここでは数値だけを受け取り、閾値を超えるかを判定する。



## 完了条件の対応

| 完了条件 | 状態 | 実装 |
| --- | --- | --- |
| Dice Roller | 実装済み | `DiceRoller`、`parse_dice_expression`（NdM+K） |
| Skill Sheet schema | 実装済み | `SkillSheet`、`generic_skill_ids` |
| Cognitive Tool Gating | 実装済み | `CognitiveTool`、`ToolGrant`、探索器の `use_tool` |
| difficulty system | 実装済み | `Difficulty`、`DifficultyTable`、`effective_target` |
| critical/fumble | 実装済み | `CheckOutcome`、`CheckRules` |
| Knowledge State / Thought Path | 実装済み | `KnowledgeState`、`ThoughtStep`、`format_thought_path` |
| skill growth/credit assignment | 実装済み（関数と記録。学習への接続は未実装） | `SkillCredit`、`leave_one_tool_out`、`apply_growth` |
| Metrics（区分別の率、判定数、分布のエントロピー、seed 間の散らばり） | 実装済み（失敗の種類の自動検出は未実装） | `SkillCheckMetrics`、`LabelDistribution`、`FailureKind` |
| compute/time integration | 実装済み | `ComputeLedger`、`time_limit` と `node_limit` の扱い |
| deterministic seed replay | 実装済み | `DiceRoller::log`、テストで同 seed の一致を確認 |
| cross-game skill mapping | 実装済み（対応表。ゲームは 3 種） | `SkillAdapter` と 3 つの対応表 |
| Pure/Reference | 実装済み（名前と設定の対応） | `make_reasoner_config` |
| Character Build Diversity（探索者の型の技能表） | 実装済み（型は 5 件。値は設定値） | `make_character_build`、`character_build_names` |
| League Registry 登録と対局ハーネス | 実装済み | `make_skill_check_participant`、`register_skill_check_participant`、`run_skill_check_league` |
| #323 integration（詳細表示） | 未達 | 下記（#323） |

## 未達（理由つき）

- 失敗の種類（`FailureKind`）の自動検出: 未実装（依存: 対局評価。検出規則は対局結果の集計が決めてから定義する）。
- 判定粒度（Fine・Medium・Coarse）の探索器への組み込み: 未実装（依存: 探索器の判定点の配線と、対局評価による粒度ごとの比較）。判定点の定義（`CheckGranularity`、`check_plan_for`、`checkpoint_count`）は実装済みで、現在の探索器は Medium 相当の判定点（局面評価・深読み・実行）だけを持つ。
- 学習型の難易度推定（learned estimator、teacher-derived）: 未実装（依存: 学習。固定の難易度表だけを使う）。
- 技能表の学習型（learned skills）と A/B 比較の自動実行: 未実装（依存: 学習と対局評価）。既存の設定フラグ（`gate_tools`、`gate_execution`、`critical_enabled`、`fumble_enabled`）で、固定条件の A/B は組める。
- 対局結果の多様性（Rating の分散、upset 率、compute の分散）: 集計部品（`summarize_seed_scores`、`upset_rate`、`game_score_for_black`）は実装済み。対局結果から Rating の期待値と下位側の判定を求めて接続する処理は未実装（依存: 対局評価と #323）。
- 破滅的敗北率（catastrophic loss rate）: 判定規則（仮の値）は実装済み。敗者の駒価値差が閾値以上の負けを大敗とし、その割合を求める（`is_catastrophic_loss`、`catastrophic_loss_rate`）。閾値は仮の値（#335）で、対局評価で実測後に定義し直す。駒価値差の計算は盤面特徴量（#217）に依存するため、呼び出し側が渡す。

- #323 の詳細表示（技能シート、判定の分布、思考経路のタイムライン、同一局面の seed 探索）: 表示の実装は #323 の担当（依存先 #323、未実装）。対局ハーネスは結果と手数だけを残す。本探索器は `SkillCheckReport`（思考経路、判定、計算量、出目履歴）を出力するだけである。
- 技能成長の学習への接続: 成長規則は関数として提供したが、対局結果から技能表を更新する処理はない（依存先 #335 の学習接続。専用 Issue 番号は未確定）。
- 2 手読みの計算量: 深読みの計算量は合法手数で近似している（実際の応手数の合計ではない）。計算量の定義は「仕様不足（#335）」を参照。

## 仕様不足（#335）

次の項目は、既存の Issue・設計書から一意に決められないため推測で実装しない。現行コードは下記の「現状」の動作のまま残す。決定は対局評価（依存先）の前に行う。

1. 判定粒度（Fine・Medium・Coarse）の探索器への組み込み
   - 現状: 探索器は Medium 相当（局面評価・深読み・実行）だけを持つ。実行は候補を順に判定する既存の loop で、`per_candidate` の扱いは決まっていない。
   - 未決: (a) Coarse で局面評価・深読みの判定点を外したとき、そのツールを「ダイスなしで利用可能」にするか「利用不可」にするか。(b) その場合の計算量の計上（要求・拒否のどちらか）。(c) Fine の「候補ごと」が現行の実行 loop と同じか、局面評価・深読みにも候補ごとの判定を足すか。
   - 退けた案: (a) を「利用不可」にする案は、Coarse で既定の探索がほぼ止まり、粒度の比較が成立しないため採らない方向だが、最終決定は未定。
2. 2 手読みの計算量
   - 現状: 深読みの計算量は合法手数（`legal`）で近似する。
   - 未決: 応手数の合計を計算量とするか。合計にすると、`node_budget` 256 との関係（深読みが予算を超える局面の扱い）を決める必要がある。
3. 失敗の種類（FailureKind）の検出規則
   - 現状: 語彙（14 件）だけを定義する。
   - 未決: BAD_LUCK_STREAK・CHECK_SPAM など各語の検出条件（連続回数、閾値、対象の指標）。依存: 対局評価。
4. 大敗の判定に使う駒価値差
   - 現状: 呼び出し側が数値を渡す。閾値 8.0 は仮の値（#335）。
   - 未決: 駒価値差を盤面からどう求めるか（持ち駒の扱い、成駒の価値）。依存: #217 の盤面特徴量。
5. 技能成長の学習への接続
   - 現状: `apply_growth` の関数と寄与の記録だけがある。技能表の更新は行わない。
   - 未決: 更新の単位（対局ごとか、バッチごとか）、保存先、更新の対象 Issue 番号（未確定）。

## 検証

- ビルド: `cmake -S . -B <build> -DBUILD_TESTING=ON` の後、`cmake --build <build> --target pure_skill_check_test pure_skill_check_league_test pure_skill_check_metrics_test`。
- テスト: `ctest -R pure_skill_check`（`pure_skill_check_test`、`pure_skill_check_league_test`、`pure_skill_check_metrics_test`）。
- JSON 風コメント: `python3 tools/check_json_comments.py --files <変更ファイル>`。
