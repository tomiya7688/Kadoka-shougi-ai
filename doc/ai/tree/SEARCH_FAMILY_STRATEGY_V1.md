# 探索ファミリの共通Strategy（Searcher v1）

- 目的: Alpha-Beta・MCTS・Expectimax・Beam の探索ファミリに共通の設定（方式・最大の深さ・計算量の上限）、停止理由、完了率、信頼度の契約 `Searcher` と `SearchReport` を定めます。
- 状態: 一部実装（4方式はテスト付き、CMake に登録済み。代表ゲームの baseline は将棋だけで、他のゲームは #208 の Game Adapter と #214 に依存します）
- 最終確認日: 2026-12-28
- 親ページ: [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)
- 関連: [探索戦略の交換可能な境界（UCT・PUCT）（v1）](../../training/TREE_SEARCH_STRATEGY_V1.md)、[着手選択器（Move Selector）の共通I/Fと2方式（v1）](../../training/MOVE_SELECTOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

探索ファミリは、同じ契約（設定・停止理由・報告）で比べられるようにします。全ゲームで同じ探索を使うのではなく、同じ契約と計測方法で比較・派生させます。v1 の契約は `Searcher<State, Action>` の抽象クラスです。`SearchSettings` で方式と予算を渡し、`SearchReport` で指す手、評価値、完了率、停止理由、信頼度（空可）を受け取ります。Alpha-Beta は既存の `AlphaBetaSearch` を包んだ `AlphaBetaSearcher`、MCTS・Expectimax・Beam は最小のゲーム境界 `GameModel` を使う実装です。将棋の4方式の baseline を下に記録します。

## 範囲

- 対象: 共通設定 `SearchSettings`、計算量の上限 `ComputeBudget`、停止理由 `StopReason`、報告 `SearchReport`、抽象クラス `Searcher`、設定の検査 `validate_settings`、ゲーム境界 `GameModel` と将棋の `ShogiGameModel`、`AlphaBetaSearcher`、`MctsSearcher`、`ExpectimaxSearcher`、`BeamSearcher`。
- 対象外: 共通の Game Adapter 契約と隠れ情報・乱数 seed（#208）、Policy の事前確率（#211）、confidence の校正（#212）、ゲーム横断の比較（#214）、定跡（#74）との接続。

## 仕様の選択（案の比較）

| 論点                | 案                                                         | 判定             | 理由                                                                                                                                                                                               |
| ------------------- | ---------------------------------------------------------- | ---------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 共通型の形          | (a) 状態と手の型を持つ抽象クラス `Searcher<State, Action>` | **採用**         | 共通層に将棋の型を置かない（#208 の原則）。ゲームごとに State と Action を差し替えられる。                                                                                                         |
|                     | (b) 既存の `TreeSearchStrategy` を広げる                   | 却下             | `TreeSearchStrategy` は子の選択だけの境界で、探索全体（深さ・停止・報告）を表せない。既存の利用者を壊す。                                                                                          |
|                     | (c) `std::function` で型を消す                             | 却下             | 呼び出しごとに型の消去のコストがかかり、契約の型検査が弱くなる。                                                                                                                                   |
| 信頼度 `confidence` | (a) 完了率を confidence とする                             | 却下             | 完了率は「どこまで探索したか」で、「指す手が正しい確率」ではない。誤った意味で読まれる。                                                                                                           |
|                     | (b) 校正済みの値を出す family だけ入れ、他は空にする       | **採用**         | 校正の方法は未定義で、仮の係数は手抜きにあたる（NO_SHORTCUT_RULES）。空を正直に返す。                                                                                                              |
|                     | (c) 仮の係数で埋める                                       | 却下             | 根拠がなく、比較に使うと誤った結果になる。                                                                                                                                                         |
| 停止理由            | (a) αβ探索の API に停止理由を足す                          | 却下             | 既存の `SearchResult` を変えると、既存の利用者（USI エンジン等）の範囲が広がる。v1 の範囲外。                                                                                                      |
|                     | (b) 既存の結果から推定する                                 | **採用**         | αβ探索は「ノード上限」か「時間上限」でしか止まらない（`alpha_beta_search.hpp` の規則）。結果と合法手の有無で決められる。両方に達した場合はノード上限を優先する（時間上限かどうかは区別できない）。 |
| 完了率              | depth_reached / max_depth                                  | **採用**         | 深さの進み具合を 0〜1 で表す。αβ探索の結果だけで決まる。                                                                                                                                           |
| 予算の単位          | node_limit を全 family の共通の予算とする                  | **採用（暫定）** | 既存の αβ 探索の単位と合う。方式ごとの数え方は下の表で定める。                                                                                                           |
| ゲーム境界          | (a) 探索に必要な操作だけの `GameModel`                     | **採用**         | #208 が未完了でも探索を検証できる。#208 の契約ができたら Adapter から接続する。                                                                                                                    |
|                     | (b) 方式ごとに将棋の型で直接書く                           | 却下             | chance node や1人ゲームを検証できず、横展開できない。                                                                                                                                              |
| MCTS の葉           | (a) 静的評価を使い、乱数を使わない                         | **採用**         | 結果が再現でき、seed の契約（#208）が要らない。                                                                                                                                                    |
|                     | (b) 乱数の playout                                         | 却下             | 将棋の無作為な対局は終局まで長く、値の雑音が大きい。seed の契約も未定。                                                                                                                            |
| MCTS の木           | (a) 既存の `TreeSearchStrategy`（UCT・PUCT）を使う         | **採用**         | 実装と試験を再利用できる。事前確率は一様にする。                                                                                                                                                   |
| Beam の2人ゲーム    | (a) node ごとに上位 width 手だけを読む negamax             | **採用**         | 相手の最善の応手を考えられる。                                                                                                                                                                     |
|                     | (b) 深さごとに全体の上位を残す                             | 1人ゲームだけ    | 2人ゲームでは相手が自分に協力する前提になる。1人ゲーム（Tetris 型）では本来の Beam Search なので使う。                                                                                             |

## 共通設定

| 名前                      | 種類       | 規則                                                                                                |
| ------------------------- | ---------- | --------------------------------------------------------------------------------------------------- |
| `SearchFamily`            | 列挙       | `AlphaBeta`、`Mcts`、`Expectimax`、`BeamBestFirst` の4種類です。                                    |
| `ComputeBudget`           | 構造体     | `node_limit` は 1 以上（既定 1000000）。`time_limit_ms` は空（時間制限なし）か 1 以上です。         |
| `SearchSettings`          | 構造体     | `family`（既定 AlphaBeta）、`max_depth`（1 以上、既定 3）、`budget`。                               |
| `StopReason`              | 列挙       | `Completed`（最大の深さまで完了）、`NodeLimit`、`TimeLimit`、`NoAction`（合法手が無い）。           |
| `SearchReport<Action>`    | 構造体     | `best_action`、`score`、`depth_reached`、`nodes`、`completion_ratio`、`confidence`、`stop_reason`。 |
| `Searcher<State, Action>` | 抽象クラス | `family()`、`name()`、`search(root, settings)`。                                                    |
| `validate_settings`       | 関数       | 上の値域を検査し、外れたら `std::invalid_argument` を投げます。                                     |

## 方式ごとの対応

| 方式          | 停止条件                                 | completion_ratio          | confidence   | node_limit で数えるもの        | 方式固有の設定                  |
| ------------- | ---------------------------------------- | ------------------------- | ------------ | ------------------------------ | ------------------------------- |
| AlphaBeta     | 最大の深さ、ノード上限、時間上限         | depth_reached / max_depth | 空           | αβ探索のノード数               | 評価関数                        |
| Mcts          | ノード上限、時間上限（Completed は無し） | 反復回数 / node_limit     | 空（下の注） | 反復回数                       | UCT・PUCT の戦略、`value_scale` |
| Expectimax    | 最大の深さ、ノード上限、時間上限         | depth_reached / max_depth | 空           | 生成した状態（chance の結果も） | なし                            |
| BeamBestFirst | 最大の深さ、ノード上限、時間上限         | depth_reached / max_depth | 空           | 生成した状態（切り捨て分も）   | `width`（1以上）                |

- 合法手が無い根は、どの方式も `NoAction` です。根が chance node のときは `invalid_argument` です。
- confidence は、どの方式も校正していないため空です。MCTS の訪問数の偏りは候補ですが、正しさの確率とは確かめていないため入れません（校正は #212）。
- MCTS の `score` は、`tanh(評価値 / value_scale)` の平均（-1〜1）です。他の方式の `score` は評価関数の単位です。方式をまたいで `score` を比べません。
- MCTS は訪問回数が最多の手を選びます（同数は平均価値、次に生成順）。`depth_reached` は木の最大の深さです。
- Expectimax は深さを指し手だけで数えます。chance node の連続、合計が1でない確率は `invalid_argument` です。枝刈りはしません。chance node の無い将棋では全幅の minimax になります。
- Beam と MCTS は chance node に対応せず、`invalid_argument` にします。chance のある MCTS は、乱数 seed の契約（#208）の後にします。
- Expectimax と Beam は、深さ1が完了しないときは最初の合法手を返し、`depth_reached` は 0 です。

## 規則

- 設定の値域（深さ・ノード上限・時間上限）は、探索の前に `validate_settings` で検査します。
- `Searcher::search` は、設定の `family` が自分の方式と違うとき `invalid_argument` を投げます。
- `AlphaBetaSearcher` は、深さ `d` が完了したときに `completion_ratio = d / max_depth` とします。
- 停止理由は次の順で決めます。(1) 完了した深さが最大で指す手があれば `Completed`。(2) 指す手が無く、合法手も無ければ `NoAction`。(3) それ以外は、ノード数がノード上限以上なら `NodeLimit`、そうでなければ `TimeLimit`。
- `confidence` は、校正済みの値を出す family だけが入れます。v1 の AlphaBeta は空のままにします。
- 同じ局面・同じ設定・同じ評価関数なら、結果は一致します（乱数は使いません）。

## 検査

`kadoka_search_family_test`（CTest 登録）で次を確かめます。

- 既定の設定が通り、深さ・ノード上限・時間上限の 0 が `invalid_argument` になること。
- 基底クラスのポインタ経由で、方式と名前が取れること。
- 初期局面で既定の深さが完了し、`Completed`、完了率 1、信頼度が空になること。
- ノード上限 40 で `NodeLimit` になり、完了率が 1 未満で、同じ設定なら結果が一致すること。
- 合法手が無い局面（詰み）で `NoAction` になること。
- 方式が一致しない設定と、ノード上限 0 の設定が拒否されること。

`kadoka_search_family_baseline_test`（CTest 登録）で次を確かめます。

- Expectimax が期待値の高い手を選び、ノード上限を超えず、合計が1でない確率を拒否すること。
- 1人ゲームの Beam が、幅1では目先の手、幅2では深い得の手を選ぶこと。
- 2人ゲームの Beam・UCT・PUCT が、相手に咎められる手を避けること。
- 将棋の4方式が、合法で再現できる手を返し、ノード上限を守り、詰みでは `NoAction` になること。

## 将棋の baseline

2026-12-28 の計測です。評価は `MaterialEvaluator`、`max_depth` 2、`node_limit` 5000、UCT の係数は √2、`value_scale` は 1000（飛車の価値）、Beam の幅は 8 です。`free_rook` は SFEN `4k4/9/9/9/4r4/4R4/9/9/K8 b - 1`（飛車を取れる局面）です。同じ値は baseline テストの出力で再現できます。時間は環境に依存するため記録しません。

| 局面      | 方式       | 手   | score | depth | nodes | 停止理由  |
| --------- | ---------- | ---- | ----- | ----- | ----- | --------- |
| startpos  | alpha_beta | 1g1f | 0     | 2     | 120   | Completed |
| startpos  | mcts_uct   | 1g1f | 0     | 2     | 5000  | NodeLimit |
| startpos  | expectimax | 1g1f | 0     | 2     | 960   | Completed |
| startpos  | beam       | 1g1f | 0     | 2     | 300   | Completed |
| free_rook | alpha_beta | 5f5e | 2000  | 2     | 49    | Completed |
| free_rook | mcts_uct   | 5f5e | 0.964 | 2     | 5000  | NodeLimit |
| free_rook | expectimax | 5f5e | 2000  | 2     | 280   | Completed |
| free_rook | beam       | 5f5e | 2000  | 2     | 191   | Completed |

この baseline は、探索が動くことと計算量の目安を示すだけです。棋力の比較はしていません（対局による比較は #214）。

## 未解決

- Othello・Chess・Mahjong・Tetris の代表ゲームは、このリポジトリに Game Adapter がありません。baseline は #208 の契約と #214 の後です。このため #210 の完了条件「代表ゲームで baseline を取る」は、将棋だけ満たします。
- Mahjong の belief（隠れ情報）は #208 に依存します。
- `value_scale`・UCT の係数・Beam の幅の調整は #51 の範囲です。
- 将棋の千日手と入玉宣言は `ShogiGameModel` で扱いません（局面の履歴が要ります。#208）。
- AlphaBeta で時間上限とノード上限が同時に効いた場合の区別は、既存の αβ 探索の結果だけでは決められません。
