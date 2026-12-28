# 探索ファミリの共通設定と停止条件（v1）

- 目的: αβ・MCTS・Expectimax・Beam の4つの探索ファミリに共通の設定（計算予算・停止条件・信頼度）と、停止判定の規則を定めます。
- 状態: 実装済み（共通設定・停止条件・信頼度・計算予算、4ファミリの反復関数、将棋の baseline。既存探索の部品への接続は未接続）
- 最終確認日: 2026-12-28
- 親ページ: [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)
- 関連: [AI手法カタログと Strategy / Trainer 共通 I/F v1](../AI_TECHNIQUE_CATALOG_V1.md)（#205）

> **この文書は日本語正本（canonical document）です。**

## 要約

探索ファミリは、同じ設定の型と同じ停止規則で比較・差し替えます。停止条件は、累計ノード数（計算予算）、探索深さ、信頼度、時間の4つです。どのファミリも同じ判定関数を通すため、ゲームごとに探索の中身を同一にする必要はありません。ファミリ固有の処理（αβ の窓、MCTS の展開、chance node の期待値、Beam の幅）は、各ファミリの反復関数の中に残します。

## 範囲

- 対象: `SearchFamily`、`FamilyConfig`、`Progress`、停止判定、`FamilyStrategy`、4ファミリの反復関数（`search_algorithms.hpp`）、将棋の baseline。
- 対象外: Game Adapter の共通契約（#208）、Technique Manifest（#209）、既存の探索部品への接続。

## 探索ファミリ

| ファミリ | 含むもの | 反復関数 | 1反復 | 未接続の口 |
| --- | --- | --- | --- | --- |
| `alpha_beta` | Minimax・NegaMax・Alpha-Beta（反復深化、前回の最善手を先に調べる順序） | `make_alpha_beta_iteration` | 深さ1つ分 | `tools/alpha_beta` の `AlphaBetaSearch`（置換表を含む） |
| `mcts` | MCTS・UCT | `make_mcts_iteration` | 1シミュレーション（1ノード） | `tools/tree_strategy` の PUCT（事前確率を返す評価器が必要） |
| `expectimax` | Expectimax・chance node | `make_expectimax_iteration` | 深さ1つ分 | 麻雀などの Game Adapter |
| `beam` | Beam Search（幅の制御） | `make_beam_iteration` | 手を1つ深くする | Tetris などの Game Adapter |

## ゲームの契約と反復関数

反復関数は `SearchGame` を満たす型だけに依存します。必要な操作は、合法手、手の適用、手番側から見た静的評価、終局の評価です。`alternates` は、手を指すと視点が相手に移るかを表します（1人ゲームは false）。偶然の分岐は `chance_outcomes`（確率と局面の列）を追加して表します。偶然の結果は手番を動かしません。#208 の Game Adapter 契約が確定したら、この型への変換を接続します。

- ノード数は、作った局面を1つ調べるごとに1です。どの反復関数も `remaining_nodes` を超えません。要求の `time_limit` がある時は、反復の途中でも打ち切ります（最初の1ノードは必ず使います）。
- αβ と Expectimax は、打ち切った反復の結果を捨てて前の深さの結果を返します。最初の深さが終わらない時は、調べ終えた根の手の最善を深さ0で返します。
- αβ は偶然の分岐があるゲームを受け付けません。窓の枝刈りが期待値を壊すためです。
- MCTS は乱数のプレイアウトを使わず、葉の値を `tanh(評価/value_scale)` にします。偶然の局面は「確率×訪問数 − 子の訪問数」が最大の結果を辿ります。
- Beam は各深さで、指した側から見た静的評価の上位 `beam_width` 個を残し、残した木を NegaMax（1人ゲームは最大値）でまとめます。偶然の分岐は扱いません。
- 置換表は持ちません。局面の同一性の定義がゲームごとに違うためで、将棋では `AlphaBetaSearch` への接続で使います。

調整値 `SearchOptions` は、`beam_width` = 16（#210 仮）、`exploration` = 1.4（#210 仮）、`value_scale` = 600（#210 仮）です。

## 信頼度の定義

| ファミリ | 定義 |
| --- | --- |
| `mcts` | 最善の子の訪問数 ÷ 根の子の訪問数の合計。全ての根の手を1回以上訪問するまでは0 |
| `alpha_beta`・`expectimax`・`beam` | 同じ最善手が続いた反復の数 s に対して 1 − 1/s（打ち切った反復は数えない） |

- 根の手の評価差を使う案は退けました。αβ では最善以外の値が上限しか分からず、全幅の探索が追加で必要になり、評価の尺度にも依存するためです。
- MCTS で全手の訪問前を0にするのは、1回目の訪問割合が 1.0 になり、閾値 0.9 で即停止するためです。
- 信頼度は勝率ではありません。ファミリ間の値の比較には使いません。

## 代表ゲームの baseline

代表ゲームは将棋です（合法手の生成が `kadoka_shogi_core` にあるため）。評価は駒得だけです。`kadoka_search_family_baseline 20000` で、1手 20,000 ノード、αβ・Expectimax・Beam の深さ上限8、1コア（`taskset -c 0`）、Release ビルドで計測しました。

| 局面 | ファミリ | 手 | 正解 | ノード数 | 深さ | 信頼度 | 時間 ms | 停止理由 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| startpos | alpha_beta | 7g7f | - | 20000 | 4 | 0.5 | 635 | node_budget_exhausted partial_iteration_discarded |
| startpos | mcts | 7g7f | - | 20000 | 3 | 0.04905 | 5242 | node_budget_exhausted |
| startpos | expectimax | 1g1f | - | 20000 | 2 | 0.5 | 257 | node_budget_exhausted partial_iteration_discarded |
| startpos | beam | 1g1f | - | 3476 | 8 | 0.875 | 1135 | depth_limit_reached |
| mate_in_1 | alpha_beta | G*1b | o | 20000 | 4 | 0.666667 | 507 | node_budget_exhausted partial_iteration_discarded |
| mate_in_1 | mcts | G*1b | o | 20000 | 6 | 0.1051 | 3115 | node_budget_exhausted |
| mate_in_1 | expectimax | G*1b | o | 20000 | 3 | 0.5 | 201 | node_budget_exhausted partial_iteration_discarded |
| mate_in_1 | beam | G*1b | o | 5111 | 8 | 0.875 | 1741 | depth_limit_reached |
| free_rook | alpha_beta | 5e5d | o | 20000 | 5 | 0.8 | 913 | node_budget_exhausted partial_iteration_discarded |
| free_rook | mcts | 5e5d | o | 20000 | 5 | 0.9985 | 2911 | node_budget_exhausted |
| free_rook | expectimax | 5e5d | o | 20000 | 4 | 0.75 | 220 | node_budget_exhausted partial_iteration_discarded |
| free_rook | beam | 5e5d | o | 1068 | 8 | 0.875 | 341 | depth_limit_reached |

停止理由の `partial_iteration_discarded` は、予算切れで終わらなかった深さの結果を捨てたことを表します。正解を決めた2局面（詰み1手と駒取り）では、4ファミリとも正解手を選びました。

- 固定局面の初期値であり、棋力の比較ではありません。時間は他の処理が動く共有環境の値です。
- Tetris と麻雀は Game Adapter がまだ無いため、計測していません。偶然の分岐の動作は試験の小さなゲームで確かめています。

## 設定の契約

`FamilyConfig` は、どのファミリでも同じ項目を持ちます。

| 項目             | 意味                                             | 既定値 |
| -------------- | ---------------------------------------------- | --- |
| `family`       | 探索ファミリ                                         | `alpha_beta` |
| `max_nodes`    | 計算予算（累計ノード数）。1以上が必要                           | なし（必ず指定） |
| `max_depth`    | 深さの上限。未指定（nullopt）なら深さでは止めない。指定時は1以上         | 未指定 |
| `min_confidence` | 信頼度の閾値。未指定なら信頼度では止めない。指定時は0以上1以下の有限値 | 未指定 |

`FamilyConfig` 自体には既定値を置きません。ファミリごとの仮の既定値は、次の `default_family_config` が返します。

## 既定値（仮。#210）

`default_family_config(family)` が返す値です。すべて仮の値です（#210）。下の baseline は固定予算の初期値で、値を選び直すには対局による比較が必要なため、変更していません。

| ファミリ | `max_nodes` | `max_depth` | `min_confidence` | 理由 |
| --- | --- | --- | --- | --- |
| `alpha_beta` | 2,000,000（#210 仮） | 6（#210 仮） | 未指定 | 反復深化の深さの目安。αβ は確信度を持たないため止めない |
| `mcts` | 20,000（#210 仮） | 未指定 | 0.9（#210 仮） | 最善の子が訪問の9割を占めたら止める。深さの概念が木の展開と揃わないため未指定 |
| `expectimax` | 500,000（#210 仮） | 4（#210 仮） | 未指定 | chance node は分岐が多いため、深さを浅くする |
| `beam` | 100,000（#210 仮） | 8（#210 仮） | 未指定 | 幅は `SearchOptions` で決め、深さで止める |

退けた案:

- 4ファミリで同じ既定値にする案。ファミリごとに1手あたりの探索量が桁違いなので退けます。
- `min_confidence` を 0.5 程度に下げる案。訪問割合が半分程度で止まると最善手が揺れるため退けます（未計測の判断。対局で確かめます）。
- 既定の `max_nodes` を置かず、呼び出し側に必ず指定させる案（前版の方針）。Strategy として既定で呼べないため、仮の値を置いて #210 で置き換える方を採りました。

## Strategy への接続（#205 の契約）

`FamilyStrategy<State, Move>`（`kadoka/search_family/family_strategy.hpp`）は、#205 の `StrategyLike` を満たします。

- `name()` は `family_technique_id` の結果（例: `search.alpha_beta@1`）を返します。版は呼び出し側が渡します。
- 反復関数（`IterationFunction`）は、1反復分の最善手・評価・信頼度・使ったノード数・深さを返します。ファミリ固有の中身は反復関数の中に残します。反復関数は `remaining_nodes` を超えて使ってはいけません。超えた場合は `logic_error` にします。
- `decide` は、要求の `node_limit` と `depth_limit` を設定に取り込みます（短い方を採ります）。停止は `run_until_stop` に任せます。
- `time_limit` は `max_time` の上限として取り込みます（短い方を採ります）。1ms 未満は `invalid_argument` です（#210）。
- `seed` は使いません。同じ設定と同じ反復関数なら同じ結果になります。
- `min_confidence` が 0 の設定は、最初の反復の前に止まるため拒否します。

## 作業の経緯（#210 の継続）

- 土台にした枝: `claude/ai-issue-210-w209n-1798025435`（3d71e3c、2026-12-23 11:34 UTC）。同じ Issue の枝のうち最新で、main の直後に1コミット進んでいたため採りました。もう一方の `claude/ai-issue-210-w126-1798022416`（2026-12-23 10:43 UTC）は古いため退けました（内容の比較はしていません）。
- #205 の契約: main には `tools/ai_technique` が無いため、`claude/ai-issue-205-cont-1798200000`（04f6cf6）を取り込みました。`FamilyStrategy` はこの契約に載せるため、依存の先に当たります。

## 停止条件と信頼度

- `Progress` は、累計ノード数、到達深さ、信頼度を持ちます。
- 判定の順序は、計算予算、深さ、信頼度です。予算に達した探索は、他の条件を見ずに止めます。
- 信頼度は 0 以上 1 以下の有限値です。ファミリごとの定義は「信頼度の定義」の節にあります。
- `run_until_stop` は、判定、step の実行、経過の検査を繰り返します。step の累計ノード数は必ず増える必要があります。増えない step は無限ループになるため拒否します。
- 予算は反復の前に判定するため、最後の反復で上限を超えることがあります。
- 時間の上限（`max_time`、ミリ秒、1ms 以上）は、停止条件の中で最後に判定します。経過時間（`Progress::elapsed`、0 以上）は呼び出し側が計測して渡します。判定関数の中では時計を読みません。経過時間は減らないことが必要で、減る step は `invalid_argument` です（#210）。
- 時間の判定を最後にするのは、ノード数・深さ・信頼度だけで決まる停止が、時計の値に依らず同じ結果になるためです。時間の上限を先に判定する案は、同じ設定でも実行速度で止まる理由が変わるため退けました。
- `FamilyStrategy::decide` の `time_limit` は、decide の開始から `steady_clock` で測り、各反復の後に `Progress::elapsed` へ入れます。時計を読むのは `decide` だけで、判定関数は読みません（#210）。
- `FamilyStrategy` 自体は反復の途中で止めません。`search_algorithms.hpp` の反復関数は、要求の `time_limit` で途中でも打ち切ります。`FamilyConfig::max_time` だけを指定した場合は、反復の境界で止まります。

## 規則

- 同じ設定と同じ経過なら、同じ停止理由と反復回数になります。乱数は使いません。
- 不正な設定（予算0、深さ0、信頼度の範囲外・非有限、未知のファミリ）は `invalid_argument` です。
- 経過の信頼度が範囲外なら `invalid_argument` です。
- step が空、深さが減る、ノード数が増えない場合は `invalid_argument` です。

## 未接続（依存先）

次は、他の Issue の実装に繋ぐ口だけを残しています。

- #208 の Game Adapter 共通契約から `SearchGame` への変換（Chess・Othello・麻雀・Tetris を含む）。
- 既存の `AlphaBetaSearch` と `tree_strategy` の PUCT への接続（#208 の evaluator 契約）。

対局の勝敗による比較と、仮の値（#210）の選び直しは、この baseline の後続の作業です。

## 検査

`kadoka_search_family_test`（CTest 登録）で次を確かめます。

- 4つのファミリの識別名と、未知の値の拒否。
- 設定の不正値（予算0、深さ0、NaN や 1 超の信頼度、未知のファミリ）が拒否されること。
- 予算・深さ・信頼度の判定と、予算の優先。
- 時間の上限の判定、時間が最後に判定されること、0ms・負の経過・減る経過時間の拒否。
- 訪問割合の信頼度の計算と不正入力の拒否。

`kadoka_search_family_strategy_test`（CTest 登録）で次を確かめます。

- 識別子が `is_valid_technique_id` を満たすこと、不正な版の拒否。
- 4ファミリの既定値が契約を満たすこと。
- 計算予算での停止（累計ノード数・深さ・停止理由）。
- 要求の `node_limit` と `depth_limit` が設定より厳しい時に優先されること。
- 信頼度の閾値での停止。
- 要求の `time_limit` での停止（反復の境界で計測した経過時間による `time_limit_reached`、反復1回分のノード数）。
- 合法手が空、`time_limit` が 0ms、`min_confidence` が 0、0ノードの反復、合法手外の手の拒否。
- 同じ予算の設定を4つのファミリで回すと、同じ反復回数で止まること。
- MCTS の信頼度閾値、αβ の深さ上限で止まること。
- ノード数が増えない step、深さが減る step、空の step の拒否。

`kadoka_search_family_algorithms_test`（CTest 登録）で次を確かめます。

- 取り合いゲーム（Nim）で4ファミリが必勝手を選ぶこと、枝刈りが全幅よりノードを増やさないこと。
- 偶然の分岐で Expectimax と MCTS が期待値の高い手を選ぶこと。
- 予算1、Strategy の再利用、信頼度の更新、反復の途中の時間打ち切り、不正な調整値の拒否。
