# 探索ファミリの共通Strategy（Searcher v1）

- 目的: Alpha-Beta・MCTS・Expectimax・Beam の探索ファミリに共通の設定（方式・最大の深さ・計算量の上限）、停止理由、完了率、信頼度の契約 `Searcher` と `SearchReport` を定めます。
- 状態: 一部実装（契約と Alpha-Beta の実装はテスト付き、CMake に登録済み。MCTS・Expectimax・Beam は未実装で、#210 の残件です）
- 最終確認日: 2026-12-28
- 親ページ: [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)
- 関連: [探索戦略の交換可能な境界（UCT・PUCT）（v1）](../../training/TREE_SEARCH_STRATEGY_V1.md)、[着手選択器（Move Selector）の共通I/Fと2方式（v1）](../../training/MOVE_SELECTOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

探索ファミリは、同じ契約（設定・停止理由・報告）で比べられるようにします。全ゲームで同じ探索を使うのではなく、同じ契約と計測方法で比較・派生させます。v1 の契約は `Searcher<State, Action>` の抽象クラスです。`SearchSettings` で方式と予算を渡し、`SearchReport` で指す手、評価値、完了率、停止理由、信頼度（空可）を受け取ります。Alpha-Beta だけは既存の `AlphaBetaSearch` を包んだ `AlphaBetaSearcher` として実装済みです。MCTS・Expectimax・Beam は、方式の値と停止理由の方針だけを定め、実装は後続（#210 の残件）にします。

## 範囲

- 対象: 共通設定 `SearchSettings`、計算量の上限 `ComputeBudget`、停止理由 `StopReason`、報告 `SearchReport`、抽象クラス `Searcher`、設定の検査 `validate_settings`、Alpha-Beta の実装 `AlphaBetaSearcher`。
- 対象外: MCTS・Expectimax・Beam の実装、代表ゲームでの baseline（#210 の残りの完了条件）、学習による confidence の校正、定跡（#74）との接続。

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
| 予算の単位          | node_limit を全 family の共通の予算とする                  | **採用（暫定）** | 既存の αβ 探索の単位と合う。MCTS の反復回数や Beam の幅への対応は、#210 の残件で決める。                                                                                                           |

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

| 方式                                 | 停止条件                         | confidence                                   | 予算の対応                                                         | v1 の状態                       |
| ------------------------------------ | -------------------------------- | -------------------------------------------- | ------------------------------------------------------------------ | ------------------------------- |
| AlphaBeta（Minimax・NegaMax を含む） | 最大の深さ、ノード上限、時間上限 | 空（未定義）                                 | node_limit と time_limit_ms を `SearchOptions` に写す              | 実装済み（`AlphaBetaSearcher`） |
| Mcts（UCT・PUCT）                    | 未定。反復回数の上限を想定       | 未定。訪問数の偏りは候補であり、校正は未実施 | 未定。node_limit を反復回数に流用するかを #210 で決める            | 方式の値だけ予約。実装なし      |
| Expectimax（chance-node）            | 未定。最大の深さを想定           | 未定                                         | 未定。chance-node の展開数を node_limit に数えるかを #210 で決める | 方式の値だけ予約。実装なし      |
| BeamBestFirst                        | 未定。幅と深さを想定             | 未定                                         | 未定。幅の上限を #210 で決める                                     | 方式の値だけ予約。実装なし      |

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

## 未解決（#210 の残り）

- 代表ゲームでの baseline（完了条件の2つ目）は未実施です。Shogi の初期局面と詰み局面だけを検査しています。
- MCTS・Expectimax・Beam の実装と、それぞれの予算・信頼度の定義（上の表の「未定」）は後続です。
- `doc/ai/SEARCH_HISTORY_CONTRACT_V1.md` は main に存在しません。依頼文はこの文書を参照としていますが、探索履歴の契約はこの文書の範囲外です。
- 時間上限とノード上限が同時に効いた場合の区別は、既存の αβ 探索の結果だけでは決められません。
