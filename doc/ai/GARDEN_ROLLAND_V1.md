# 空中庭園ロールランド v1

- 目的: 角換わり腰掛け銀の局所最強を目指す公式 AI の v1 の実装範囲と、未達の理由を示します。
- 状態: v1 実装（仕組みは実装済み。実データ・実測と外部接続は未達）
- 最終確認日: 2026-12-31
- Issue: [#349](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/349)

## 要約

空中庭園ロールランドは、角換わり腰掛け銀の領域に入ったときだけ、領域の特徴（角交換・腰掛け銀・▲4八金・▲2九飛）と手待ち・角打ち・桂馬の突撃の式を使って手を選ぶ公式 AI の設計です。領域の信頼度が閾値を下回ると、汎用の駒得 fallback へ移り、専門外の局面へ無理に戻しません。既知の定跡の枝が確からしければ、その最善手を指し、新手に変えません。

v1 は、1 手先の評価、局面の分析、手順の取り込み、相手の集団、同 base の対局比較、表示用 JSON、専門家の意見までを実装しました。実棋譜の投入、Specialist Elo Delta の実測、#323 の画面と #16 への接続は未達です。理由は後述の「完了条件の状態」に書きます。

## 位置づけ

- 対象は、角換わり腰掛け銀の局所の強さです。定跡を捨てず、既知の最善手を優先します。
- 合法手・終局・千日手は、Core（`generate_legal_moves`、`adjudicate_terminal_position`、`adjudicate_repetition`、`is_in_check`）だけを使います。独自の合法手生成はしません。
- 時間切れや中断でも、必ず合法手を返します。

## 構成

| 層        | ファイル                                           | 責務                                                       |
| -------- | ---------------------------------------------- | -------------------------------------------------------- |
| 特徴・式     | `tools/garden_rolland/src/garden_features.cpp` | 領域特徴、信頼度、手待ちグラフ、手番の状態、角打ち・桂馬・仕掛けの式、定跡、由来、区分、昇格判定         |
| Engine   | `tools/garden_rolland/src/garden_engine.cpp`   | 定跡の優先、領域の混合と fallback、千日手の回避、中断、Pure/Reference の設定       |
| Registry | `tools/garden_rolland/src/garden_registry.cpp` | 本体 1 件と Pure/Reference 6 件の `ParticipantRegistry` 登録     |
| 分析       | `tools/garden_rolland/src/garden_analysis.cpp` | 領域の全特徴、手待ちの内訳、仕掛け口、角打ちグラフ、段階判定、枝の集計、準備の推定、時間の再配分、手順の取り込み |
| 対局・表示    | `tools/garden_rolland/src/garden_arena.cpp`    | 相手の方針、対局、同 base 比較と昇格、#323 用 JSON、#16 用の意見               |
| 試験       | `tests/garden_rolland_test.cpp`                | 上記の全項目の単体試験（CTest 名 `garden_rolland_test`）               |

CMake は `kadoka_shogi_garden_rolland` の静的ライブラリを追加し、Core と `kadoka_shogi_best_manifest` へ依存させます。

## 領域と信頼度

- 領域特徴（`TerritoryFeatures`）は、角交換（両者の持ち駒に角）、腰掛け銀の枠（先手視点の中央 4-6 筋）にある自分の銀の数（上限 2。枠は自分視点の 6 から 9 段目で、5 六の腰掛け銀を含む）、▲4八金（後手は 6二）、▲2九飛（後手は 8一）の 4 点です。
- 信頼度は、角交換 0.35、銀 0.25 の比例配分、金 0.2、飛車 0.2 の和を [0,1] に丸めたものです。
- 信頼度が `territory_threshold`（0.3、#349 の既定値）を下回ると、汎用の fallback（駒得、同点は USI の小さい方）を指します。
- 領域の機能が無い Pure/Reference では信頼度を 1 とし、fallback へ移りません。

## 評価の式

| 項目           | 関数                         | 式（v1）                                                                                                                              |
| ------------ | -------------------------- | ---------------------------------------------------------------------------------------------------------------------------------- |
| 手待ち          | `assess_waits` `best_wait` | 基本コスト（玉・端歩 1、金銀 2、飛車 2.5）＋王の安全＋飛車の働き＋戦術上の露出＋将来の選択肢＋千日手の危険                                                                          |
| 手番の状態        | `tempo_state`              | 手数の偶奇、コスト 1 以下・玉・飛車・相手の手待ちの数、王手・取りの有無、仕掛けの時機                                                                                       |
| 角打ち          | `bishop_drop_graph`        | 王手 0.5、長い斜め・中央の筋 各 0.25、飛車当たり・両取り 各 0.5、馬・自玉の守り 各 0.25、相手の打ち場の消去 0.1、取られる升は -0.5                                                   |
| 桂馬の突撃        | `knight_launch_value`      | attack_tempo + silver_pressure + bishop_synergy + rook_synergy + forced_response − knight_capture_risk − counterattack − premature |
| 仕掛け          | `gate_value`               | pwin + initiative + research_depth + tactical_forcingness + descendant_familiarity − counterattack_risk − novelty_uncertainty      |
| 研究の frontier | `research_frontier`        | 定跡が無ければ 0。あれば min(1, depth/40) + saturation + agreement − (1 − confidence)                                                         |
| 準備の非対称       | `preparation_asymmetry`    | own − opponent                                                                                                                     |
| 枝の優先度        | `branch_priority`          | 6 項の和                                                                                                                              |
| 新手           | `novelty_value`            | pwin_gain + escape + asymmetry − own_uncertainty                                                                                   |

Engine は、有効な機能の値を足して領域の評価とし、`confidence × 領域の評価 + (1 − confidence) × 駒得` で最大の手を選びます。千日手になる手は、他に手があれば避けます。

## 定跡と由来

- `TheoryBook` は SFEN をキーに、既知の最善手（USI）、枝の確からしさ、定跡の深さ、飽和度、強い Engine の一致度、由来を保存します。
- 確からしさが `book_min_confidence`（0.5、#349 の既定値）以上なら、既知の最善手を指します。新手に変える処理はありません。
- 由来（`Provenance`）は、出典の棋譜 ID、主体、日付と対局名、出典種別、正確な手順が必須です。欠けると `add` が `invalid_argument` を投げます。
- 区分（`DatasetBucket`）は Issue #349 の 19 節の 15 区分です。`bucket_counts` で偏りを確かめられます。

## 昇格判定

- `specialist_elo_delta` は専門 AI と同 base の汎用 AI のレートの差です。
- `promotion_gate_passes` は、差が正で、対局数が必要数以上なら満たします。必要数は呼び出し側が渡し、試験では 200 を使います（#349 の既定値）。
- 測定は未実施です。値の根拠はありません。

## Pure/Reference

| ID                                     | 使う機能         |
| -------------------------------------- | ------------ |
| `pure_kakugawari_koshikakegin_book_v1` | 領域判定と定跡      |
| `pure_tempo_geometry_v1`               | 手番の状態        |
| `pure_waiting_move_graph_v1`           | 手待ちグラフ       |
| `pure_bishop_drop_geometry_v1`         | 角打ち          |
| `pure_koshikakegin_attack_gate_v1`     | 仕掛け          |
| `pure_research_frontier_v1`            | 定跡（frontier） |

本体の Registry ID は `garden_rolland` です（#349 の既定値）。

## 仕様の判断

| 論点            | 比べた案                        | 採用と理由                                                             |
| ------------- | --------------------------- | ----------------------------------------------------------------- |
| 腰掛け銀の枠        | 7-9 段目のまま／6-9 段目            | 6-9 段目。7-9 段目では 5 六の銀が数えられず、完成形を判定できないため（#349）                    |
| 段階の判定         | 学習で分類／盤面と履歴の規則              | 規則。教師データが無く、決定的に試験できるため。優先順は領域外、定跡の末端、王手、空中戦、戦端、組み替え、完成形、銀、角交換、派生 |
| 外部棋譜の手        | 最頻手を正解にする／再解析の一致率を確からしさにする  | 後者。一致が無い手の確からしさは 0 とし、指し手を固定しないため                                 |
| 手順の転置         | SFEN 全体／手数を除く               | 手数を除く。同じ形を 1 つの枝として数えるため                                          |
| 同 base の汎用 AI | 別の Engine／同じ Engine の全機能を切る | 後者。評価の土台（駒得）と上限が同じになるため                                           |
| 同じ開始局面        | 繰り返す／1 回にまとめる               | 1 回。決定的な Engine では同じ棋譜になり、対局数が水増しされるため                            |
| 相手の集団         | 外部 Engine を同梱／方針の Engine    | 方針の Engine 9 種。強い汎用と外部 Engine の 2 種は呼び出し側が渡す（未接続）                 |

## 退けた案

- 腰掛け銀の枠と ▲4八金 などの升を、棋譜の統計から求める案は退けました。統計のための棋譜が無いためです。既定の升にしました（#349）。
- 手待ちの詳細な探索（rollout や深い探索）は退けました。1 手先の式で、予算の比較を公平にするための単純な基準を先に作るためです。
- 定跡を使わずに新手を探す案は退けました。Issue の「既知の最善手が良ければそれを指す」に反するためです。
- 桂馬の取られる危険と反撃を 0 のままにする案は退けました。相手の合法手を 1 回作れば判定できるためです。

## 完了条件の状態（#349）

「達成」は、仕組みと単体試験がある状態です。棋力の効果は測定していません。

| 完了条件                           | 状態           | 内容・残り                                         |
| ------------------------------ | ------------ | --------------------------------------------- |
| Floating Garden Territory      | 達成           | 特徴（`garden_territory`）、信頼度、fallback、段階の判定     |
| modern theory ingestion        | 達成（データ未投入）   | `TheoryCorpus` が手順を検査して集計し、定跡を作る。棋譜の読み込み元は未接続 |
| Tempo Geometry                 | 達成           | #349 の 7 節の 7 項目                              |
| Waiting Move Graph             | 達成           | 5 種のコストと戻せる手の印                                |
| Attack Gate                    | 達成           | 系統の分類と延期の手を含む比較                               |
| BishopDropGraph                | 達成           | 両者の打てる升の全節点と脅威                                |
| KnightLaunchValue              | 達成           | 取られる危険と反撃を含む                                  |
| Research Frontier              | 達成（時間管理は未接続） | 指標の式と `FrontierComputeBank`                   |
| PreparationAsymmetry           | 達成（観測値は未接続）  | `estimate_opponent_depth` と差                  |
| Branch Saturation              | 達成           | `branch_stats` が定跡の子を集計                       |
| anti-specialist population     | 達成（2 種は未接続）  | 9 種の Engine                                   |
| same-base benchmark            | 達成（実測なし）     | `run_same_base_benchmark`                     |
| Specialist Elo Delta promotion | 達成（実測なし）     | Elo の差、対局数、非合法手 0 の判定。昇格はまだしていない              |
| Pure/Reference                 | 達成           | 6 種を Registry に登録                             |
| #323 visualization             | 未接続          | `garden_detail_json` まで。画面は #323              |
| #16 Expert integration         | 未接続          | `expert_opinion` まで。呼び出しは #16                 |

## 既定値（#349）

Issue #349 は数値を定めていないため、以下は初期値です。実測後に見直します。

- 腰掛け銀の枠（4-6 筋・6-9 段目）、▲4八金・▲2九飛の升、信頼度の重み（0.35・0.25・0.2・0.2）（#349）
- 領域の閾値 0.3、定跡の閾値 0.5、定跡の深さの正規化 40 手、専門を優先する信頼度 0.7（#349）
- 手待ちの基本コスト（1・1・2・2.5）と加算の重み（0.5・0.1・1.0・0.05・0.5）（#349）
- 仕掛けの重み（勝率 0.5 に駒価値ごと 0.05、反撃 0.5、新手 0.1）、角打ちの重み、駒得の重み 0.1（#349）
- 相手の研究の深さの上乗せ（速い応手 8、使用回数の上限 10、専門 10、事前計算 8）（#349）
- 昇格判定の必要な対局数は呼び出し側が渡します。試験の 200 は本番の値ではありません（#349）

## 未接続（依存）

- 実棋譜と再解析の結果の投入: 取り込み元のデータ（#349）
- 対局の時間管理と `FrontierComputeBank` の接続、相手の観測値の収集（#349）
- 強い汎用 AI・外部 Engine との対局、Specialist Elo Delta の実測（#349）
- 画面表示（#323）、Merry Slime からの呼び出し（#16）

## 検証

- `garden_rolland_test`（CTest）: 先後の写し、領域の特徴と信頼度、手待ち・手番・角打ち、桂馬・仕掛けの式、定跡の由来拒否と既知の最善手の優先、領域外の fallback、中断、終局、履歴の不一致、Pure と Registry の一意性、式と昇格判定、段階と相手の名前、飽和度の比、手待ちの内訳、仕掛け口、角打ちグラフ、段階判定、取り込み、相手の集団、対局比較、JSON、専門家の意見を検査します。
- 変更ファイルは `check_json_comments.py --files` で検査します。

## 関連

- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [公式 AI とプリセット](../../official/README.md)
