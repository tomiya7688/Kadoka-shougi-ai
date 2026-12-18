# アリの巣 v1

- 目的: 合法手を物理世界の餌として置き、アリ集団が最も多く集まった餌の合法手を指す公式 AI「アリの巣」の v1 の仕様と、Issue #324 の項目の実装状況を定めます。
- 状態: v1 仕様（一部未達。完了条件の達成状況は「対応表」を正とする）
- 最終確認日: 2026-12-18

## 要約

アリの巣は、局面の合法手（authoritative Core が生成したもの）をそれぞれ餌（`food_id`）に 1 対 1 で対応させ、固定刻みの 2 次元の物理世界でアリを動かします。一定の tick の後、各餌の近くにいるアリの数を数え、最多の餌に対応する合法手を指します。AI の評価値は使いません。学習は勾配ではなく、巣の遺伝子に対する親子の再生産（選択・交叉・突然変異）で行います。

この文書は、コードの範囲（`tools/ant_colony/`）と、Issue #324 の項目の対応を書きます。学習の対局の実行（League への登録、GUI、AI Pool への登録）は、この版の範囲外です。

## 対象読者と使い方

- 開発者: `select_move` に局面・遺伝子・予算を渡し、`SelectionResult` の手と trace を読みます。
- 研究者: `audit_encoding_permutation`、`measure_seed_robustness`、`classify_selection_failures` で、符号化の偏りと seed への依存を測ります。
- 運用: `serialize_snapshot` で世代記録を保存し、`parse_snapshot` で版・ハッシュ・整合を確かめてから読みます。

## 境界

| 境界 | 役割 | 実装 |
| --- | --- | --- |
| 盤面と合法手 | 局面、合法手、終局を与える（ルールの正本） | `engine/`（`generate_legal_moves`、`adjudicate_terminal_position`） |
| 餌の対応 | 合法手と `food_id`、格子位置の全単射 | `food_encoding.hpp` |
| 物理世界 | 固定刻みの 2 次元の位置・速度・フェロモン・個体数 | `ant_world.hpp` |
| 遺伝子 | 巣の数値の遺伝子、範囲、突然変異、交叉、ハッシュ | `genome.hpp` |
| 着手選択 | 予算、停止、同点、Persistent、対照群 | `move_selector.hpp` |
| 進化と記録 | 親選択、次世代、殿堂、系統、世代記録 | `colony.hpp` |
| 評価 | 対局、安定性、配置検査、失敗の分類 | `evaluation.hpp` |

描画はこの層に含めません。計算だけで動く headless です（#323 の GUI は依存先で、未実装）。

## 餌と合法手

- 合法手を USI 文字列の順に並べ、`food_id` を 0 から振ります。同じ合法手の集合なら、生成順に依存しません。
- USI 文字列が重複したら `FOOD_MAPPING_ERROR`（`std::runtime_error`）で失敗します。
- 餌は正方形の格子の中心に置きます。`layout_seed` が 0 なら恒等配置、それ以外は seed から作った順列で格子位置を割り当てます。手と餌の対応は変わりません（配置だけが変わります）。
- 到達半径は格子間隔の倍率です（仮の値 #324）。

### 符号化（手の意味を何で表すか）

餌の特徴は、評価値ではなく客観的な 4 つの値だけです。

| 特徴 | 意味 |
| --- | --- |
| 0 捕獲 | 着手先に相手の駒がある（手番の色を基準） |
| 1 成り | 成る手 |
| 2 駒打ち | 駒を打つ手 |
| 3 駒種 | 動かす駒の種類を 14 で割った値 |

「飛車取りだから大きい餌にする」のような評価値の符号化は行いません。

## 物理世界

- 盤面は一辺 1 の正方形です。固定の時間刻み（1 tick）で更新し、同じ入力と seed なら同じ結果になります（同一実行環境。`std::sin` と `std::cos` の処理系差は吸収しません）。
- 各アリは、左・中央・右の 3 方向で餌の刺激とフェロモンを感じ、旋回量を決めます。旋回量は、餌と痕跡の左右差、近傍の重心、探索、雑音、直前の旋回の混合です。
- 速度は慣性（`inertia`）で滑らかにし、位置を更新します。境界と円形の障害物で跳ね返します。
- フェロモンは 2 チャネルの格子です。餌を見つけたアリは channel0、全アリは channel1 の痕跡を置きます。蒸発と 4 近傍の拡散を毎 tick 行います。
- 餌の探索は空間格子で行います（格子 16 × 16）。
- 各アリは最も近い到達範囲内の餌に 1 つだけ数えます。重複を排除するため、個体数の合計はアリ数を超えません。

## 着手選択

- 停止の順: 取消、壁時計（`max_wall_ms` が 0 以外のとき）、固定 tick、収束。
- 収束は、窓の平均の最多占有率が `0.5 + 0.5 × decision_threshold` 以上のときです（`min_ticks` と窓の大きさの後）。
- 個体数の窓（`count_window`）は、瞬間値（1）または直近 N tick の平均にできます。
- 同点は `LowestFoodId`（既定）か `Seeded` で解消します。全餌が 0 のときは同点として扱います。
- 合法手が 1 つのときは物理を動かさずに返します（`SingleLegalMove`）。
- 合法手が 0 のときは `std::invalid_argument` です。

### Persistent World

`select_move_persistent` は、前の手の世界（アリの位置、フェロモン）を引き継ぎます。署名は餌の対応と遺伝子から作ります。署名が変われば世界を作り直し、`remapped` を立てます。

### 対照群

`select_uniform_control` は物理を使わず、合法手から一様乱数で選びます。物理の寄与は、この対照群との比較で測ります（対局の比較は #323 の League で行う）。

### Pure 基準

- `pure_ant_colony_move_selection_v1`: `pure_baseline_budget` を使います。固定 tick、瞬間個体数、同点は最小の `food_id`、早期停止なし、遺伝子だけを知識とします（外部の評価関数を使いません）。
- `pure_evolutionary_swarm_game_ai_v1`: 進化だけを使う基準の名前です（`initial_population`、`next_generation`）。

## 遺伝子

| 添字 | 名前 | 範囲 | 役割 |
| --- | --- | --- | --- |
| 0 | movement_tendency | 0〜1 | 移動の積極性 |
| 1 | speed | 0.002〜0.05 | 最大速度 |
| 2 | acceleration | 0〜1 | 餌刺激への加速 |
| 3 | turning_response | 0〜1 | 左右の刺激差への旋回 |
| 4 | sensor_angle | 0.1〜1.5 rad | 感覚の角度 |
| 5 | sensor_range | 0.02〜0.5 | 感覚の距離 |
| 6 | food_response | 0〜2 | 餌刺激の重み |
| 7 | pheromone_sensitivity | 0〜1 | フェロモンへの反応 |
| 8 | pheromone_deposit_rate | 0〜1 | フェロモンを置く量 |
| 9 | pheromone_type_preference | 0〜1 | channel1 の重み |
| 10 | neighbor_attraction | -1〜1 | 近傍への引力（負で斥力） |
| 11 | obstacle_response | 0〜1 | 跳ね返りの減衰 |
| 12 | exploration_tendency | 0〜1 | 探索的な旋回 |
| 13 | inertia | 0〜0.99 | 速度の慣性 |
| 14 | noise | 0〜1 | 雑音 |
| 15 | memory_rate | 0〜1 | 直前の旋回を残す割合 |
| 16 | decision_threshold | 0〜1 | 収束の閾値 |
| 17〜20 | food_channel_gain_0〜3 | 0〜1 | 餌の特徴ごとの重み |
| 21 | ant_count | 8〜256（整数） | アリの数 |

- 遺伝子の正規形（名前と 17 桁の値）の FNV-1a 64bit のハッシュで同一性を照合します。
- 交叉は遺伝子ごとの一様交叉です。突然変異は、3 つの一様乱数の和で作った山形の擾乱を範囲の割合で加えます。
- 数値の範囲と既定値は仮の値です（#324）。

## 進化と記録

- 親選択はトーナメントです。次世代は、上位 `elites` をそのまま残し（`copy_elite`）、残りを交叉（`crossover`）または複製（`copy`）と突然変異（`+mutation`）で作ります。
- 子の系統は第 1 親から引き継ぎます。`validate_lineage` は、重複、存在しない親、世代の逆転、自己参照を拒否します。
- 殿堂（`HallOfFame`）は適応度の高い巣を上限まで保存し、候補が殿堂の巣に平均で負けないかを確かめます。
- 適応度は `colony_fitness` で、得点の平均から費用と得点の標準偏差を引いて作ります。補助的な手作りの将棋評価は使いません。
- 世代記録（`GenerationSnapshot`）は、巣の識別子、世代、親、系統、操作、版、遺伝子のハッシュ、個体数、アリ数、対戦相手、適応度、seed、遺伝子を持ちます。テキストは `KADOKA_ANT_COLONY_SNAPSHOT` の版 1 です。`parse_snapshot` は版、ハッシュ、範囲、`ant_count` の整合、自己参照を検査します。

## 検証

| 検査 | 結果 |
| --- | --- |
| `ctest` の `ant_colony_test` | 通過（乱数、遺伝子、全単射、特徴、物理の決定性と境界、選択、取消、同点、適応度、進化と系統、殿堂、記録の改ざん、対局の手数上限、安定性と配置検査、失敗の分類、対照群、Persistent、Pure 基準） |
| 計測 `ant_colony_bench`（平手、遺伝子は既定値、固定 300 tick、CPU 実行） | アリ 64 匹で 1 手あたり約 192 ms（約 1,565 tick/秒）。アリ 256 匹で約 1,481 ms（約 203 tick/秒）。実行環境の性能に依存する |
| 平手の seed 依存（既定値、アリ 64 匹、固定 300 tick、seed 1〜8） | 8 seed で 7 種類の手。最多の餌の占有率は約 0.06〜0.12。既定値は未調整のため、一致率は低い（仮の値 #324 の実測対象） |

GPU は使いません。勾配学習を行わないため、`claude/learning-core`（勾配学習の訓練器）は使いません。

## 対応表（Issue #324 の完了条件）

| 完了条件 | 状態 | 実装箇所 | 備考 |
| --- | --- | --- | --- |
| 公式 AI manifest「アリの巣」 | 未達 | 本書の変種・名前 | ai_package の manifest 形式への登録は未実施。依存: 公式 AI の区分（`official/`）の決定 |
| Physics Ant World | 達成 | `ant_world.hpp`、`ant_world.cpp` | 2 次元、速度、境界、障害物、減衰、餌の到達、フェロモン、拡散、蒸発 |
| headless mode | 達成 | `tools/ant_colony/` 全体 | 描画を含まない計算だけ。描画は #323 |
| deterministic seed/replay | 達成 | `DeterministicRng`、`select_move`、`play_game` | 同一実行環境で再現。処理系を跨ぐ一致は保証しない（三角関数）。壁時計を使うと非決定的 |
| legal move food mapping | 達成 | `food_encoding.hpp`、`build_food_mapping` | 全単射を検査。重複は `FOOD_MAPPING_ERROR` |
| ant controller | 達成 | `ant_world.cpp`（`step`） | v1 の局所制御。盤面全体や合法手の評価表は与えない |
| swarm population decision | 達成 | `select_move`、`choose_food` | 窓の平均で argmax、同点規則、収束、取消、壁時計 |
| genome schema | 達成 | `genome.hpp` | 22 遺伝子。範囲、検査、ハッシュ |
| parent-child reproduction | 達成 | `colony.hpp`（`next_generation`） | トーナメント、エリート、交叉、突然変異 |
| mutation/crossover | 達成 | `genome.cpp`、`colony.cpp` | 一様交叉、山形の擾乱。操作は `operations` に記録 |
| generation snapshot | 達成 | `colony.hpp`（`GenerationSnapshot`） | テキスト形式、版、ハッシュ、整合の検査 |
| lineage provenance | 達成 | `colony.cpp`（`validate_lineage`） | 系統、親、操作、循環の検査 |
| League fitness | 未達 | `evaluation.hpp`（`play_game`）、`colony.hpp`（`colony_fitness`） | 対局と適応度の部品は実装。AI Pool の League への登録と評価の実行は未実装。依存: #317、#323 |
| Hall of Fame | 達成（部品） | `colony.hpp`（`HallOfFame`） | 保存と判定は実装。進化ループへの自動組込みは未実装 |
| seed robustness benchmark | 達成 | `evaluation.hpp`（`measure_seed_robustness`） | 一致率、個体数の分散。ベンチの値は仮の値の実測対象（#324） |
| encoding permutation test | 達成 | `evaluation.hpp`（`audit_encoding_permutation`） | 配置の順列での一致率、格子位置の偏り |
| performance benchmark | 達成 | `tests/ant_colony_bench.cpp` | 上の計測を参照。最適化（SoA、マルチスレッド、GPU）は未実施 |
| AI Pool registration | 未達 | 本書の変種名 | AI Pool の登録の実体は #317 に依存 |
| #323 integration | 未達 | 世代記録（`GenerationSnapshot`）が入力 | GUI と League の表示は #323 の実装後 |
| Pure/Reference variants | 達成 | `pure_baseline_budget`、`kPureMoveSelectionVariant`、`kPureEvolutionaryVariant` | 名前と予算。#317 の一覧への登録は未実施 |

## 設計項目の実装状況

| 設計項目 | 状況 |
| --- | --- |
| 個体の遺伝 vs 巣の遺伝 | 巣の遺伝（Colony Genetics）のみ。個体別の遺伝は未実装 |
| Mixed（巣＋個体の変動） | 未実装 |
| 遺伝子への controller 構造の突然変異 | 未実装（将来候補） |
| 物理: 障害物、フェロモンの種類、拡散、蒸発 | 実装。地形、運搬、アリ同士の衝突は未実装 |
| Count definition（瞬間、窓の平均） | 実装。重み付き近接は未実装 |
| Simulation Stop（収束、固定 tick、壁時計） | 実装。信頼度の差による停止は未実装 |
| Stateful Colony（Reset、Persistent） | 両方実装 |
| Fitness（対局結果、安定性、費用） | 実装。ラダー、持将棋、千日手の扱いは未実装 |
| Multi-objective（Pareto） | 未実装 |
| Evolution（トーナメント、エリート、交叉、突然変異） | 実装。ランク選択、novelty、MAP-Elites、island は未実装 |
| Credit Assignment | 未実装 |
| Emergent specialization（役割の観測） | 未実装 |
| Computational cost の最適化（空間格子） | 餌の探索の空間格子のみ。SoA、マルチスレッド、GPU は未実装 |
| Visualization | 未実装（#323） |
| 失敗分類 | 12 種のうち 10 種を判定。`PHEROMONE_LOCK_IN` と `LINEAGE_OVERFIT` は未判定 |
| AI Pool / Dataset 出力（TrainingRecord） | 未実装 |
| 他 AI との連携（Hard positions など） | 未実装 |

## 仮の値（#324）

既定の値は次のとおりです。すべて実測後に決めます。

| 値 | 既定 | 場所 |
| --- | --- | --- |
| 最大 tick、最小 tick、確認間隔、窓 | 300、30、10、20 | `SelectionBudget` (#324) |
| 餌の到達半径の倍率 | 0.4 | `WorldSpec` (#324) |
| 旋回量の上限、雑音、探索、蒸発、拡散、フェロモン上限、痕跡の比 | 0.3、0.25、0.5、0.98、0.2、10、0.1 | `ant_world.cpp` (#324) |
| 配置検査の偏り倍率 | 2 | `evaluation.cpp` (#324) |
| 一致率の下限、収束の下限 | 0.6、0.5 | `evaluation.cpp` (#324) |
| 進化: 人数、エリート、トーナメント、交叉率、突然変異率、擾乱、殿堂 | 16、2、3、0.5、0.1、0.1、8 | `EvolutionConfig` (#324) |
| 適応度の重み | 0.1、0.2 | `FitnessConfig` (#324) |
| 遺伝子の範囲 | 表「遺伝子」 | `genome.hpp` (#324) |

## 範囲外

- 将棋の千日手、持将棋、入玉宣言の扱い（#217 の履歴判定に依存）。
- AI Pool への登録（#317）、League の実行（#323）、GUI（#323）。
- 公式 AI manifest の形式と `official/` の区分の決定。

## 関連

- [αβ探索 v1](../tree/ALPHA_BETA_SEARCH_V1.md)（比較対象の AI の形式）
- [Pure Tree v1 永続形式](../tree/PURE_TREE_V1.md)（探索木の保存形式の参考）
