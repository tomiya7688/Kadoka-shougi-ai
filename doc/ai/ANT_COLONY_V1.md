# アリの巣 v1 設計（Issue #324）

- 目的: 合法手を物理世界の餌として表し、アリ集団が最も多く集まった餌の合法手を指す公式 AI「アリの巣」の v1 契約を定めます。
- 状態: 一部実装済み（Issue #324）。合法手と餌IDの全単射、アリ数による餌の選択（同点規則つき）、遺伝子スキーマの範囲検査とハッシュを実装済みです。物理世界、アリの制御、対局への組み込み、遺伝の繁殖、Hall of Fame、公式 AI の登録は未達です。
- 最終確認日: 2026-12-28
- 関連: [Pure / Reference AI 設計](../development/PURE_REFERENCE_AI_DESIGN.md)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)

> 要約: 餌IDは合法手一覧の添字で決まり、アリは盤面ルールを知らずに餌IDだけを見ます。選択は物理世界で数えたアリ数の最大値で決まり、同点は最小の餌IDまたは seed で決めます。遺伝子は数値のみの v1 スキーマで、値の範囲を検査し、ハッシュで同一性を確かめます。

この文書の日本語版が正本です。

## 境界

| 層 | 責務 | 実装 | 状態 |
| --- | --- | --- | --- |
| 餌の対応（FoodMap） | 合法手キーと餌IDの1対1の対応 | `tools/pure_ant_colony/src/food_map.cpp` | 実装済み |
| 選択（select_food） | 餌ごとのアリ数から argmax と同点規則で1つ選ぶ | `tools/pure_ant_colony/src/swarm_decision.cpp` | 実装済み |
| 遺伝子（AntGenome） | 数値の遺伝子、範囲検査、ハッシュ | `tools/pure_ant_colony/src/genome.cpp` | 実装済み |
| Core adapter | Core の合法手を合法手キーにし、対局の局面を渡す | 未実装 | #383 の担当 |
| 物理世界 | 固定刻みの2D世界、アリの移動、フェロモン、餌の到達判定 | 未実装 | 本 Issue の後続（#324 の残り） |
| 第2の物理 AI の証明 | 別の物理 AI による同じ枠組みの確認 | 未実装 | #384 の担当 |

盤面ルールは FoodMap より上に置きません。FoodMap は文字列の合法手キーだけを扱い、Core の型に依存しません。

## 餌と合法手の対応

1. 呼び出し側が Core の合法手の一覧から合法手キーを作り、その順序で `FoodMap` を作ります。
2. 餌IDは一覧の添字（0 から `food_count()-1`）です。同じ一覧からは同じ対応になります。
3. 空の一覧と同じ合法手キーの重複は、`std::invalid_argument` で拒否します。
4. 餌の数は合法手の数と同じです。合法手が無い局面（終局）は、このAIを呼ぶ前に呼び出し側が扱います。

## 選択規則

1. 各餌の周囲にいたアリ数を、呼び出し側（物理世界）が数えて `std::vector<std::uint64_t>` で渡します。添字は餌IDです。
2. `select_food` は最大のアリ数を持つ餌を選びます。
3. 同点の時は `TieBreak` で決めます。
   - `LowestFoodId`: 最も小さい餌IDを選びます（seed を使いません）。
   - `Seeded`: 同点の中から、seed で決まる1つを選びます（splitmix64 で添字を決めます）。
4. 全ての餌のアリ数が0の時も、同じ規則で選びます。`ant_count` が0であることで、呼び出し側が「集まらなかった」と判定できます。
5. 空の入力は拒否します。

アリ数の数え方（半径内の瞬間個体数、直近N刻みの平均、滞在時間の積分など）と、同じアリの重複排除は物理世界の層で決めます。本 v1 の選択器は数え方に依存しません。

### 置換不変性

合法手の並べ替えで選ばれる合法手が変わらないことを試験します（`selection_is_permutation_invariant`）。これは餌の位置への暗記を防ぐ検査の入口です。物理世界を入れた後の、餌配置の置換試験は #324 の残りの作業です。

## 遺伝子スキーマ v1

| 項目 | 範囲 | 意味 |
| --- | --- | --- |
| sensor_radius | 0 より大きい有限値 | 餌と仲間を感知する半径 |
| turn_rate | 0 以上 1 以下 | 1刻みで向きを変える割合 |
| max_speed | 0 より大きい有限値 | 最高速度 |
| pheromone_deposit | 0 以上 1 以下 | フェロモンを置く割合 |
| persistence | 0 以上 1 以下 | 直前の進行方向を保つ割合 |
| noise | 0 以上 1 以下 | 進行方向に加える乱雑さの割合 |

- 既定値は持ちません。呼び出し側が明示的に設定します。
- 範囲は v1 の検査範囲で、性能の目標ではありません。
- `genome_hash` は各値の IEEE 754 のビット列を FNV-1a で混ぜます。`-0.0` と `0.0` は別の値として扱います。

## 未達の項目（#324 の完了条件）

| 完了条件 | 判定 | 理由 |
| --- | --- | --- |
| 公式 AI manifest 「アリの巣」 | 未達 | 物理世界と対局の組み込みの後に登録します |
| Physics Ant World / headless / deterministic seed | 未達 | 物理世界は本 v1 の対象外です（後続） |
| legal move food mapping | 達成（契約と試験） | Core adapter は #383 の担当 |
| ant controller / swarm population decision | 一部（選択規則のみ） | controller は後続です |
| genome schema / generation snapshot / lineage | 一部（スキーマとハッシュ） | 繁殖と系譜は後続です |
| その他（繁殖、突然変異、League、Hall of Fame、性能、GUI、Pure variant） | 未達 | 後続の作業です |

## 検証

- `kadoka_pure_ant_colony_test`（`tests/pure_ant_colony_test.cpp`）が、全単射、拒否規則、argmax、同点規則、空入力、置換不変性、遺伝子の範囲とハッシュを検査します。
- 実行: `ctest -R kadoka_pure_ant_colony_test`
