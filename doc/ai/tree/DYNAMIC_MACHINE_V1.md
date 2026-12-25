# ダイナミックマシン v1

- 目的: 合法手の中から、着手前後の盤面状態変化量（BoardDelta）が最大の手を選ぶ公式AIの v1 仕様と、現時点の実装範囲を定めます。
- 状態: v1 仕様（部分実装）。実装済みと未実装の内訳は「完了条件の状態」に書きます。
- 最終確認日: 2026-12-19

## 要約

ダイナミックマシンは、局面 `s` から合法手 `a` を指した後の局面 `s'` について、盤面の変化量 `BoardDelta(s, s')` を計算し、最大の手を選びます。変化量は、占有・材料・利き・擬似合法手数・合法手数・攻撃の辺・歩の筋・脅威・玉周囲の危険度・成り駒数の10成分を、それぞれ固定のスケールで割って重み付きで足したものです。成分の差は絶対値で測るため、局面が良くなるか悪くなるかは問わず、変化の大きさだけを見ます。

v1 では、1手先読みの公式Pure（`pure_dynamic_position_v1`）と、最良の材料差から許容差以内の手に絞る強さガード変種（`pure_dynamic_position_guard_v1`）を実装しています。成分のうち `ContactGraph`・`Structure`・`ThreatMap`・`KingSafety` は Issue の定義より狭い簡略版です。残りの定義は後続単位として「完了条件の状態」に書きます。潜在空間の距離（latent-distance research preset）と multi-ply の Dynamic Cascade は未実装です（#359）。`#323` の画面表示も未実装です。

仮の値（成分のスケール `kComponentScales`、高遷移のしきい値 `kHighTransitionThreshold`、強さガードの許容差）は、実測後に決めます。この文書の数値は、実装時点の仮の値です。

## 対象読者と使い方

ダイナミックマシンの評価器と選択器を使う、または拡張する C++ 開発者向けの仕様です。評価器 `BoardDeltaEvaluator` は局面の特徴量を比べて `DynamicSignature`（成分内訳つきの変化量）を返します。選択器 `DynamicMachine` は `Engine` の実装として `search` を提供します。成分の追加や重みの変更は、この文書の成分表と既定値の表を同じ作業で更新してください。

## 境界

- 対象: 盤面（占有）、持駒、利き、擬似合法手数、合法手数、攻撃の辺、歩の筋、脅威、玉周囲の危険度、成り駒数。
- 依存: `kadoka_shogi_core`（局面・合法手・攻撃判定・`Engine`）。
- 配置: 実装は `tools/dynamic_machine/`（`include/kadoka/dynamic_machine/` と `src/`）、テストは `tests/dynamic_machine_test.cpp`、CMake の対象は `kadoka_shogi_dynamic_machine` と `dynamic_machine_test` です。
- 対象外: 多手先読み、潜在空間の距離、UI（#323）、データセット生成の本体、勝率や棋力の比較（#428 の採用条件で別に扱います）。

## 入力（Core からの adapter）

Core の `Position` から BoardDelta の入力を作る処理は、`extract_features(const Position&)` と `BoardDeltaEvaluator::evaluate(const Position&, const Position&)` です。前者は局面から両色分の特徴量（`PositionFeatures`）を作り、後者は2局面の差を計算します。テスト `adapter_matches_feature_path` で、両者の結果が一致することを確かめます。

対局の履歴（`SearchRequest` の `history`）と、千日手や入玉宣言などの終局判定は、この評価では使いません。履歴つきの入力は #217 の完了後に接続します（#217）。

## 完了条件の状態

Issue #359 本文の完了条件（20項目）ごとの状態です。達成は、Issue の定義どおりに実装し、テストの対象にしたものです。簡略化した項目は「部分」と書きます。

| 完了条件                            | 状態  | 根拠（実装箇所）                                                                    | 理由・後続                                                                               |
| ------------------------------- | --- | --------------------------------------------------------------------------- | ----------------------------------------------------------------------------------- |
| BoardDelta definition           | 達成  | `board_delta.hpp` の `DeltaComponent`（10成分）と `BoardDeltaEvaluator::evaluate` | 10成分の重み付き和です。                                                                       |
| component normalization         | 達成  | `kComponentScales`、`evaluate` の `raw / scale`                               | 線形正規化で飽和させません。スケールは仮の値で、実測後に決めます（#359）。                                             |
| PiecePlacementDelta             | 達成  | 占有が変わった升数                                                                   | 移動距離は使わず、変わった升の数で測ります。                                                              |
| MaterialStateDelta              | 達成  | 盤上と持駒の駒価値の差の絶対値                                                             | 駒価値の表は仮の値です（既定値の表を参照）。                                                              |
| ControlMapDelta                 | 達成  | 81升×2色の利きの有無の変化数                                                            | 利きの有無の二値で測ります（利きの数は使いません）。                                                          |
| MobilityDelta                   | 達成  | 両色の擬似合法手数の差の絶対値の合計                                                          | 擬似合法手で数えます。                                                                         |
| ContactGraphDelta               | 部分  | 攻撃の辺（敵駒を取れる擬似合法手の移動元と行先の組）の数の差                                              | 攻撃の辺だけを数えます。防御の辺・pin・skewer・開き王手・交換関係は未実装です（#359）。玉への攻撃は辺に含めます。                     |
| StructureDelta                  | 部分  | 歩の無い筋数の差                                                                    | 歩形・玉囲い・守りの連結・ブロックは未実装です（#359）。                                                      |
| ThreatMapDelta                  | 部分  | 敵の利きに入る非玉駒数の差                                                               | 取られる脅威だけを数えます。王手・詰みの脅威・成りの脅威・戦術目標は未実装です（#359）。                                      |
| KingSafetyDelta                 | 部分  | 玉周囲8升のうち敵の利きに入る升数と王手の有無（両色の差の絶対値の合計）                                        | Issue は玉の安全度の式を定めていないため、隣接升の利きと王手で定義しました。玉囲いの評価は未実装です（#359）。                        |
| PromotionDelta reuse            | 部分  | 成り駒数の差（本モジュール内の成分）                                                          | #357 の PromotionDelta と PromotedActivity は、作業場に無く未接続です（#357）。                       |
| DynamicSignature                | 達成  | `DynamicSignature`（raw・normalized・weighted・total）                           | 成分内訳を保存します。                                                                         |
| 1-ply official selector         | 達成  | `DynamicMachine::choose`（argmax と手の鍵による同点処理）                                | 1手先読みだけを行います。同点は手の鍵が小さい方を選びます。                                                      |
| strength-guard variant          | 部分  | `strength_guard_epsilon` による絞り込み（`pure_dynamic_position_guard_v1`）          | 評価は材料差で代用しています。Issue の `Eval(a) >= BestEval - epsilon` の評価関数は作業場に接続先が無く未実装です（#359）。 |
| latent-distance research preset | 未実装 | なし                                                                          | 潜在表現モデルの仕様が Issue に無いため、後続単位にします（#359）。                                             |
| multi-ply Dynamic Cascade       | 未実装 | なし                                                                          | 相手応手のモデルが Issue に未定義のため、後続単位にします（#359）。v1 の Pure は1手のみです。                           |
| dataset tags                    | 部分  | `dataset_tags`（`high_transition`、`dominant:<成分名>`）                          | タグを付ける関数のみです。データセット生成への組み込みは未実装です（#359）。                                            |
| Pure/Reference                  | 部分  | `kPureName`、`kStrengthGuardName`、`kReferenceNames`（Issue の6識別名）             | 識別名は6つそろえました。実装があるのは公式Pureだけで、残り5つは識別名の予約です（#359）。                                  |
| #323 visualization              | 未実装 | なし                                                                          | 表示（UI）は #323 の範囲で、後続単位です（#323）。本モジュールは表示に必要な内訳（`DynamicSignature`）を保存します。           |
| AI creation component           | 部分  | `BoardDeltaEvaluator` の重み差し替え、`DynamicMachineOptions`、`Engine` の実装          | 成分の登録簿（Registry）の入口は作業場に無く、登録は後続単位です（#317）。固定条件での対局も未実装です（#359）。                    |

集計: 達成 8項目、部分 9項目、未実装 3項目です。未達（部分と未実装の合計）は 12項目です。

## Pure/Reference の識別名

Issue #359 の一覧にある6識別名を `kReferenceNames` に定めます。順序は次のとおりです。

| 定数                           | 識別名                           | 実装           |
| ---------------------------- | ----------------------------- | ------------ |
| `kPureBoardStateDeltaName`   | `pure_board_state_delta_v1`   | 予約のみ（#359）   |
| `kPureControlMapDeltaName`   | `pure_control_map_delta_v1`   | 予約のみ（#359）   |
| `kPureContactGraphDeltaName` | `pure_contact_graph_delta_v1` | 予約のみ（#359）   |
| `kPureName`                  | `pure_dynamic_position_v1`    | 公式Pure（実装済み） |
| `kPureLatentStateDeltaName`  | `pure_latent_state_delta_v1`  | 予約のみ（#359）   |
| `kPureDynamicCascadeName`    | `pure_dynamic_cascade_v1`     | 予約のみ（#359）   |

強さガード変種の `pure_dynamic_position_guard_v1`（`kStrengthGuardName`）は、Issue の一覧にない別の識別子です。公式Pureと別の識別子として扱います。テスト `reference_names` は、6識別名の順序と重複の無さを確かめます。

## BoardDelta の成分と単純化

成分の差は絶対値で測ります（方向を問いません）。以下の成分は、Issue の定義に対して次の差があります。

- PiecePlacement: 占有や駒種・色が変わった升の数です。移動距離は使いません。
- Material: 両色について、盤上の駒価値と持駒の価値の差の絶対値を足します。玉は価値0です。取られた駒は、相手の盤上の減少と自分の持駒の増加の両方として数えます。駒価値の定義は `piece_value` の1箇所だけです。強さガードの材料差も、`extract_features` が保存した `material_on_board` と `material_in_hand` から求めます（盤面を別に数え直しません）。
- Control: 81升×2色の利きの有無が変わった数です。利きの数（攻撃の多さ）は使いません。
- Mobility: 両色の擬似合法手数の差の絶対値です。玉取りを含みます。
- LegalMoveSet: 両色の合法手数の差の絶対値です。相手玉を取れる局面では、玉取りを除いた擬似合法手数で近似します。Issue の「side-normalized な特徴量比較」ではありません。
- Contact: 両色について、敵駒を取れる擬似合法手の（移動元, 行先）の組を重複なく数え、その合計の差の絶対値です。防御・pin・skewer は含みません。
- Structure: 歩の無い筋（1〜9筋）の数の差です。Issue の歩形・玉囲い・ブロックなどは含みません。
- Threat: 敵の利きに入る非玉駒の数の差です。王手・詰み・成りの脅威は含みません。
- KingSafety: 玉の周囲8升のうち敵の利きに入る升数に、王手の有無（1または0）を足した値の差です。玉の安全度の一般的な定義ではありません。
- Promotion: 成り駒（と金から竜まで）の数の差です。#357 の成分は共有していません。
- 正規化: 成分ごとに `raw / scale` とし、重みを掛けて足します。飽和は使いません。そのため、スケールの設定が成分間の寄与の大きさを決めます。

## 既定値

仮の値は、実測後に決めます。実測の条件は、同一条件の未学習評価で固有目的が改善することです（Issue #428 の採用条件）。

- `kComponentScales`（PiecePlacement=81, Material=40, Control=162, Mobility=100, LegalMoveSet=100, Contact=40, Structure=18, Threat=40, KingSafety=18, Promotion=4）: 仮の値です。実測後に決めます（#359）。
- `BoardDeltaEvaluator` の既定の重み（`default_weights`）: 全成分1.0です。実測後に決めます（#359）。
- `kHighTransitionThreshold` = 1.0: 高遷移とみなす BoardDelta の仮のしきい値です。実測後に決めます（#359）。
- `dataset_tags` の支配的成分の閾値: 重み付き合計の0.5（コード内の定数で、設定にしていません）。
- 駒価値（`piece_value`）: 歩1、香3、桂3、銀5、金6、角8、飛10、成り駒（と・成香・成桂・成銀）6、馬10、竜12、玉0です。仮の値です（#359）。
- `DynamicMachineOptions::strength_guard_epsilon`: 既定は空（公式Pure）です。値を指定すると、0以上の有限値であることを検証します。許容差の値は実測後に決めます（#359）。
- 探索の既定: 深さ1です。`nodes` は着手後に評価した局面数（候補数と同じ）で、根の特徴量は数えません。
- `score_cp` は着手後の材料差に100を掛けた値で、探索の評価値ではなく材料差ベースの値です（1駒を100cpとする換算は仮の値です）。USI の info へ接続する前に、値の意味と尺度を確認します（#359）。
- 合法手が無い局面: `search` は例外を送出せず、最善手を空にし `EngineAction::Resign` を返します（AlphaBeta が空の最善手を返し、USI で投了にするのと同じ扱いです）。`choose` は `std::invalid_argument` を送出します。
- 同点の処理: 手の鍵（移動元の有無・筋・段・行先・打つ駒・成り）が小さい方を選びます。手の鍵は正規化せず、移動元の有無・移動元の筋・段・行先の筋・段・打つ駒・成りの生の値を、この順に比べます。
- 重みの検証: 負または非有限の重みは `std::invalid_argument` で拒否します。

## テストと検証

テストは `tests/dynamic_machine_test.cpp` にあり、次の15関数を実行します。

- `start_position_features`、`side_flip_has_no_delta`（手番反転だけでは変化量が増えないこと）、`capture_components`、`attack_edges_fixture`（攻撃の辺の手計算との一致）、`promotion_component`、`adapter_matches_feature_path`（Core 入力の接続）、`choice_is_argmax_and_deterministic`、`search_result_matches_choice`、`empty_candidates_throw`（`choose` の例外）、`search_without_legal_moves`（`search` が例外なしで投了を返すこと）、`strength_guard_restricts_candidates`、`reference_names`、`invalid_options_throw`、`dataset_tags`、`component_helpers`。

確認の手順は次のとおりです。

1. `cmake --build build --target dynamic_machine_test`
2. `ctest --test-dir build -R dynamic_machine_test --output-on-failure`

確認結果: 15件すべて成功（`15/15 passed`）。JSON風コメントの検査（`tools/check_json_comments.py`）は件数62、無効0です。

## 退けた案

- `material_after` の視点を手番側（着手後の手番）に変える案は退けました。候補の比較とガードは着手した側の材料差で行うため、説明を着手した側（mover）に揃えました（#359）。
- 同点の鍵を正規化した手の順序（盤上の座標を変換した値）で比べる案は退けました。実装の鍵は生の値のままで、結果を変えないため説明を実装に合わせました（#359）。
- `search` で合法手の空判定だけを行い、`choose` で合法手を再生成する案は退けました。`search` で1回生成し、`choose_among` に渡して二重生成を避けます（#359）。
- 候補ごとの着手後特徴量を使い回す案は退けました。合法手数の成分は候補ごとの着手後局面で定まるため、結果が変わります（#359）。
- `with_side_to_move` の SFEN 往復をやめる案は、`board_delta.cpp` の別の関数の変更になるため今回の範囲外として退けました（#359）。

## 未解決事項

- 1手の計算量: 候補ごとに着手後の特徴量（両色の合法手生成と SFEN 往復を含む）を作るため、候補数×合法手生成のままです。BoardDelta の定義上必要な計算で、高速化は後続の作業です（#359）。
- latent-distance research preset（潜在表現の距離）: 潜在表現モデルの仕様が Issue に無いため後続単位です（#359）。
- multi-ply Dynamic Cascade（多手先読み）: 相手応手のモデルが未定義のため後続単位です（#359）。
- #323 の画面表示（BoardDelta の内訳、候補のランキング、接触グラフの前後比較、Dynamic Cascade の時系列）: 後続単位です（#323）。
- 成分の簡略化（ContactGraph・Structure・ThreatMap・KingSafety）: 上の完了条件の表に理由と後続を書きました（#359）。
- PromotionDelta の再利用: #357 の成分は作業場に無く未接続です（#357）。
- 成分の登録簿（Registry）: #317 の登録の入口が作業場に無いため後続単位です（#317）。
- 履歴つき入力と終局判定: #217 の完了後に接続します（#217）。
- 仮の値（スケール・しきい値・許容差・駒価値）: 実測後に決めます（#359）。
- データセットへのタグ付け: タグ関数はありますが、データセット生成への組み込みは未実施です（#359）。
- 評価指標と採用条件: 「同一条件の未学習評価で固有目的が改善すること」を満たすかの実測は未実施です（#428）。

## 関連

- [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md): 評価関数を差し替える探索の仕様です（同じ `tree` 系の仕様）。
- [Pure Tree v1 永続形式](PURE_TREE_V1.md): 探索木の保存形式です。
- 目次: [doc/README.md](../../README.md)
- Issue #359（ダイナミックマシン）、#323（GUI）、#357（鳴）、#428（改善判定）、#217（Core）、#317（Registry）。
