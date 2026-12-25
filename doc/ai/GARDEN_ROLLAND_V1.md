# 空中庭園ロールランド v1

- 目的: 角換わり腰掛け銀の局所最強を目指す公式 AI の v1 の実装範囲と、未達の理由を示します。
- 状態: v1 実装（一部。完了条件は未達を含む）
- 最終確認日: 2026-12-24
- Issue: [#349](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/349)

## 要約

空中庭園ロールランドは、角換わり腰掛け銀の領域に入ったときだけ、領域の特徴（角交換・腰掛け銀・▲4八金・▲2九飛）と手待ち・角打ち・桂馬の突撃の式を使って手を選ぶ公式 AI の設計です。領域の信頼度が閾値を下回ると、汎用の駒得 fallback へ移り、専門外の局面へ無理に戻しません。既知の定跡の枝が確からしければ、その最善手を指し、新手に変えません。

v1 は、1 手先の評価・Core 由来の合法手・終局・千日手判定による仕組みまでを実装しました。プロ棋譜の取り込み、同 base の汎用 AI との対局による Specialist Elo Delta の測定、#323 の表示と #16 の統合は未達です。理由は後述の「完了条件の状態」に書きます。

## 位置づけ

- 対象は、角換わり腰掛け銀の局所の強さです。定跡を捨てず、既知の最善手を優先します。
- 合法手・終局・千日手は、Core（`generate_legal_moves`、`adjudicate_terminal_position`、`adjudicate_repetition`、`is_in_check`）だけを使います。独自の合法手生成はしません。
- 時間切れや中断でも、必ず合法手を返します。

## 構成

| 層 | ファイル | 責務 |
| --- | --- | --- |
| 特徴・式 | `tools/garden_rolland/src/garden_features.cpp` | 領域特徴、信頼度、手待ちグラフ、手番の状態、角打ち・桂馬・仕掛けの式、定跡、由来、区分、昇格判定 |
| Engine | `tools/garden_rolland/src/garden_engine.cpp` | 定跡の優先、領域の混合と fallback、千日手の回避、中断、Pure/Reference の設定 |
| Registry | `tools/garden_rolland/src/garden_registry.cpp` | 本体 1 件と Pure/Reference 6 件の `ParticipantRegistry` 登録 |
| 試験 | `tests/garden_rolland_test.cpp` | 上記の全項目の単体試験（CTest 名 `garden_rolland_test`） |

CMake は `kadoka_shogi_garden_rolland` の静的ライブラリを追加し、Core と `kadoka_shogi_best_manifest` へ依存させます。

## 領域と信頼度

- 領域特徴（`TerritoryFeatures`）は、角交換（両者の持ち駒に角）、腰掛け銀の枠（先手視点の中央 4-6 筋・自陣 3 段）にある自分の銀の数（上限 2）、▲4八金（後手は 6二）、▲2九飛（後手は 8一）の 4 点です。
- 信頼度は、角交換 0.35、銀 0.25 の比例配分、金 0.2、飛車 0.2 の和を [0,1] に丸めたものです。
- 信頼度が `territory_threshold`（0.3、#349 の既定値）を下回ると、汎用の fallback（駒得、同点は USI の小さい方）を指します。
- 領域の機能が無い Pure/Reference では信頼度を 1 とし、fallback へ移りません。

## 評価の式

| 項目 | 関数 | 式（v1） |
| --- | --- | --- |
| 手待ち | `waiting_move_graph` `best_wait` | 玉・端歩のコスト 1、金銀 2、飛車 2.5（#349 の既定値）。最小コストを BestWait とする |
| 手番の状態 | `tempo_state` | 手数の偶奇、コスト 1 以下の手待ちの数、王手・取りの有無、仕掛けの時機 |
| 角打ち | `bishop_drop_score` | 王手 0.5、長い斜め 0.25、中央の筋 0.25 の和 |
| 桂馬の突撃 | `knight_launch_value` | attack_tempo + silver_pressure + bishop_synergy + rook_synergy + forced_response − knight_capture_risk − counterattack − premature |
| 仕掛け | `gate_value` | pwin + initiative + research_depth + tactical_forcingness + descendant_familiarity − counterattack_risk − novelty_uncertainty |
| 研究の frontier | `research_frontier` | 定跡が無ければ 0。あれば min(1, depth/40) + saturation + agreement − (1 − confidence) |
| 準備の非対称 | `preparation_asymmetry` | own − opponent |
| 枝の優先度 | `branch_priority` | 6 項の和 |
| 新手 | `novelty_value` | pwin_gain + escape + asymmetry − own_uncertainty |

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

| ID | 使う機能 |
| --- | --- |
| `pure_kakugawari_koshikakegin_book_v1` | 領域判定と定跡 |
| `pure_tempo_geometry_v1` | 手番の状態 |
| `pure_waiting_move_graph_v1` | 手待ちグラフ |
| `pure_bishop_drop_geometry_v1` | 角打ち |
| `pure_koshikakegin_attack_gate_v1` | 仕掛け |
| `pure_research_frontier_v1` | 定跡（frontier） |

本体の Registry ID は `garden_rolland` です（#349 の既定値）。

## 退けた案

- 腰掛け銀の枠と ▲4八金 などの升を、棋譜の統計から求める案は退けました。統計のための棋譜が無いためです。既定の升にしました（#349）。
- 手待ちの詳細な探索（rollout や深い探索）は退けました。1 手先の式で、予算の比較を公平にするための単純な基準を先に作るためです。
- 定跡を使わずに新手を探す案は退けました。Issue の「既知の最善手が良ければそれを指す」に反するためです。
- 桂馬の突撃の反撃は 1 手先では計算しません（0 とする）。計算には 2 手以上の読みが要るためです。取られる危険は、移動先の利きを見るだけで 1 手先で求まるため計算します。取り合いの交換を読む案は退けました（2 手以上の読みが要るため）。

## 完了条件の状態（#349）

| 完了条件 | 状態 | 理由・内容 |
| --- | --- | --- |
| Floating Garden Territory | 一部 | 特徴と信頼度と fallback を実装。枠・升・重みは既定の定義（#349） |
| modern theory ingestion | 未達 | 取り込み元の棋譜がリポジトリに無いため。定跡の受け口（`TheoryBook`）のみ |
| Tempo Geometry | 一部 | 状態の作成と、手待ちの減点。手番の順番の深い評価は未実装 |
| Waiting Move Graph | 一部 | 分類・コスト・BestWait を実装。手待ちの構造コストは既定値（#349） |
| Attack Gate | 一部 | GateValue と候補判定を実装。pwin は 1 手先の近似 |
| BishopDropGraph | 一部 | 1 手先の角打ちの値のみ。盤上の潜在配置の全体グラフは未実装 |
| KnightLaunchValue | 一部 | 式を実装。取られる危険は 1 手先の利きで計算（`knight_capture_risk_1ply`。守られると 0.5）。反撃は 1 手先で未計算（0）|
| Research Frontier | 一部 | 定跡の指標の式のみ。定跡の本体が無い |
| PreparationAsymmetry | 一部 | 式のみ。相手の研究の深さの推定の入力元が無い |
| Branch Saturation | 一部 | 優先度の式と `branch_saturation` の受け口、研究済みの子と合法な子の比 `branch_saturation_ratio` と、合法な子の SFEN から定跡に登録された数を数える `branch_saturation_from_book` を実装（直下の子のみ。定跡木の深い走査と、定跡の本体の取り込みは未実装） |
| Garden State（4 節） | 一部 | 12 状態の値と名前を実装。領域の特徴だけで判定できる FOUNDATION・TERRACE・FLOATING_GARDEN を `static_garden_state` で判定します（角交換が無い局面は判定しない。#349 に定義が無いため仕様不足）。他の 9 状態は手順の履歴と合法手の分類が要るため未実装（依存: 手順の履歴と合法手の分類） |
| anti-specialist population | 一部 | 相手の 11 種の値と名前を実装。相手群との対局は未実装（依存: 同 compute の対局） |
| same-base benchmark | 未達 | 同 base の汎用 AI との同 compute 対局が未実施 |
| Specialist Elo Delta promotion | 未達 | 式と判定関数のみ。測定が未実施 |
| Pure/Reference | 実装済み | 6 種の個体を作り、Registry に登録。性能の評価は未実施 |
| #323 visualization | 未達 | #323（GUI）に依存。外部依存のため未実装 |
| #16 Expert integration | 未達 | #16 に依存。外部依存のため未実装 |

## 既定値（#349）

Issue #349 は数値を定めていないため、以下は既定値です。設定で変えられる初期値として扱い、実測後に見直します。

- 腰掛け銀の枠（4-6 筋・自陣 3 段）、▲4八金・▲2九飛の升、信頼度の重み（0.35・0.25・0.2・0.2）（#349）
- 領域の閾値 0.3、定跡の閾値 0.5、定跡の深さの正規化 40 手（#349）
- 手待ちのコスト（1・1・2・2.5）、角打ちの重み（0.5・0.25・0.25）、駒得の重み 0.1（#349）
- 桂が味方の利きで守られる時の取られる危険 0.5（相手の利きだけなら 1）。取り合いの交換を表す仮の値（#349）
- 昇格判定の必要な対局数 200（#349。試験で使う値であり、本番の値は測定後に定める）

## 仕様不足（#349）

Issue #349 に次の定義が無いため、v1 では以下の既定値または扱いを採り、実測後に見直します。

- 角交換が無い局面の段階: 静的な段階（FOUNDATION・TERRACE・FLOATING_GARDEN）は角交換が前提です。角交換が無い局面は判定せず、値を返しません。
- 腰掛け銀の枠・▲4八金・▲2九飛の升と、信頼度の重み: 数値も升も未定義のため、既定値（上の「既定値（#349）」）を使います。
- 桂の取られる危険の交換値（守られる時 0.5）: 取り合いの読みを定義していないため、仮の値です（#349）。
- 相手群（anti-specialist population）の構成と、same-base 対局の同 compute の定義: 対局の基盤と予算の定義が無いため、未実施です。
- 段階の残り 9 状態（TEMPO_DANCE から DESCENDANT・OUTSIDE）の判定条件: 手順の履歴と合法手の分類の定義が無いため、未実装です。

## 未実装（依存）

- 取り込み: プロ棋譜・強い Engine による再解析の定跡の投入（未実装（依存: 取り込み元の棋譜データと再解析の手順。#349 の modern theory ingestion））
- 定跡木の集計: 枝の飽和度の直下の子の集計は実装済み。深い木の走査と frontier の本体は未実装（依存: 定跡の取り込み）
- 局面の段階の判定: 静的な 3 段階以外（TEMPO_DANCE から DESCENDANT まで・OUTSIDE）の判定（未実装（依存: 手順の履歴と合法手の分類。#217 の Core 履歴））
- 相手群: anti-specialist population と same-base benchmark の対局（未実装（依存: 同 compute の対局の実行基盤））
- 昇格の測定: Specialist Elo Delta の実測（未実装（依存: 上記の対局））
- 表示: #323 visualization（未実装（依存: #323））
- 統合: #16 Expert integration（未実装（依存: #16））

## 検証

- `garden_rolland_test`（CTest）: 静的な段階の判定、先後の写し、領域の特徴と信頼度、手待ち・手番・角打ち、桂馬・仕掛けの式（桂の取られる危険 1・0.5・0 を含む）、定跡の由来拒否と既知の最善手の優先、領域外の fallback、中断、終局、履歴の不一致、Pure と Registry の一意性、式と昇格判定、段階と相手の名前、飽和度の比を検査します。
- 変更ファイルは `check_json_comments.py --files` で検査します。

## 関連

- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [公式 AI とプリセット](../../official/README.md)
