# ダイナミックマシン v1

- 目的: 合法手の中から、着手前後の盤面状態変化量（BoardDelta）が最大の手を選ぶ公式AIの v1 仕様と、現時点の実装範囲を定めます。
- 状態: v1 仕様（部分実装）
- 最終確認日: 2026-12-18

## 要約

ダイナミックマシンは、局面 `s` から合法手 `a` を指した後の局面 `s'` について、盤面の変化量 `BoardDelta(s, s')` を計算し、最大の手を選びます。変化量は、占有・材料・利き・可動域・合法手数・接触・成り・脅威・玉の安全度・歩の筋の10成分を、それぞれ固定のスケールで割って重み付きで足したものです。成分の差は絶対値で測るため、局面が良くなるか悪くなるかは問わず、変化の大きさだけを見ます。

v1 では、1手先読みの公式Pure（`pure_dynamic_position_v1`）と、最良の材料差から許容差以内の手に絞る強さガード変種（`pure_dynamic_position_guard_v1`）を実装しています。成分の多くは簡略化されており、`ContactGraph`・`Structure`・`ThreatMap`・`KingSafety` は Issue の定義より狭い計算です。潜在空間の距離（latent-distance research preset）と multi-ply の Dynamic Cascade は未実装です。`#323` の画面表示も未実装です。

仮の値（スケール・高遷移のしきい値・強さガードの許容差）は、同一条件の未学習評価で実測してから定めます。この文書の数値は、実装時点の仮の値です。

## 対象読者と使い方

ダイナミックマシンの評価器と選択器を使う、または拡張する C++ 開発者向けの仕様です。評価器 `BoardDeltaEvaluator` は局面の特徴量を比べて `DynamicSignature`（成分内訳つきの変化量）を返します。選択器 `DynamicMachine` は `Engine` の実装として `search` を提供します。成分の追加や重みの変更は、この文書の成分表と既定値の表を同じ作業で更新してください。

## 境界

- 対象: 盤面（占有）、持駒、利き、擬似合法手数、合法手数、接触、歩の筋、脅威、玉周囲の危険度、成り駒数。
- 依存: `kadoka_shogi_core`（局面・合法手・攻撃判定・`Engine`）。
- 配置: 実装は `tools/dynamic_machine/`（`include/kadoka/dynamic_machine/` と `src/`）、テストは `tests/dynamic_machine_test.cpp`、CMake の対象は `kadoka_shogi_dynamic_machine` と `dynamic_machine_test` です。
- 対象外: 多手先読み、潜在空間の距離、UI、データセット生成の本体、勝率や棋力の比較、置換表や静止探索。

## 完了条件の状態

Issue #359 本文の完了条件（20項目）ごとの状態です。達成は、Issue の定義どおりに実装し、テストの対象にしたものだけです。簡略化した項目は「部分」と書きます。

| 完了条件 | 状態 | 根拠（実装箇所） | 理由・後続 |
| --- | --- | --- | --- |
| BoardDelta definition | 達成 | `board_delta.hpp` の `DeltaComponent`（10成分）と `BoardDeltaEvaluator::evaluate` | 10成分の重み付き和。 |
| component normalization | 達成 | `kComponentScales`、`evaluate` の `raw / scale` | 線形正規化で飽和させない。スケールは仮の値で、実測後に決めます。 |
| PiecePlacementDelta | 達成 | 占有が変わった升数 | 移動距離は使わず、変わった升の数で測ります。 |
| MaterialStateDelta | 達成 | 盤上と持駒の駒価値の差の絶対値 | 駒価値の表は固定の仮の値です（既定値の表を参照）。 |
| ControlMapDelta | 達成 | 81升×2色の利きの有無の変化数 | 利きの数は使わず、有無の二値で測ります。 |
| MobilityDelta | 達成 | 両色の擬似合法手数の差の絶対値の合計 | 擬似合法手で数えます。 |
| ContactGraphDelta | 部分 | 隣接する敵味方の組数の差 | 攻撃・利き・pin・skewer・開き王手などのグラフは未実装です。後続は未割当（起票が必要）。 |
| StructureDelta | 部分 | 歩の無い筋数の差 | 歩形・玉囲い・連結・ブロックなどは未実装です。後続は未割当（起票が必要）。 |
| ThreatMapDelta | 部分 | 敵の利きに入る非玉駒数の差 | 王手・詰み・成りの脅威・戦術目標は未実装です。後続は未割当（起票が必要）。 |
| KingSafetyDelta | 部分 | 玉周囲8升のうち敵の利きに入る升数と王手の有無の差 | 玉の安全度の定義は簡略です。後続は未割当（起票が必要）。 |
| PromotionDelta reuse | 部分 | 成り駒数の差（本モジュール内の成分） | #357 の PromotionDelta・PromotedActivity は再利用していません。後続は #357 との統合（Issue番号は #357 に関連）。 |
| DynamicSignature | 達成 | `DynamicSignature`（raw・normalized・weighted・total） | 成分内訳を保存します。 |
| 1-ply official selector | 達成 | `DynamicMachine::choose`（argmax と手の鍵による同点処理） | 1手先読みだけを行います。同点は手の鍵が小さい方を選びます。 |
| strength-guard variant | 部分 | `strength_guard_epsilon` による絞り込み（`pure_dynamic_position_guard_v1`） | 評価は材料差で代用しています。探索の評価値は使いません。`Eval(a) >= BestEval - epsilon` の評価値は未実装です。 |
| latent-distance research preset | 未実装 | なし | 潜在表現の距離（研究用の preset）は未着手です。後続は未割当（起票が必要）。 |
| multi-ply Dynamic Cascade | 未実装 | なし | 多手先読みは未着手です。v1 の Pure は1手のみです。後続は未割当（起票が必要）。 |
| dataset tags | 部分 | `dataset_tags`（`high_transition`、`dominant:<成分名>`） | タグを付ける関数のみです。データセット生成への組み込みは未実装です。後続は未割当（起票が必要）。 |
| Pure/Reference | 部分 | `kPureName`、`kStrengthGuardName` | Issue の参照名（`pure_board_state_delta_v1` など）は未実装です。後続は未割当（起票が必要）。 |
| #323 visualization | 未実装 | なし | 表示（UI）は #323 の範囲です。本モジュールは表示に必要な内訳（`DynamicSignature`）を保存するだけです。 |
| AI creation component | 部分 | `BoardDeltaEvaluator` の重み差し替え、`DynamicMachineOptions`、`Engine` の実装 | 成分の登録簿（Registry）と、固定条件での対局は未実装です。Core 側は #217 の履歴・合法手・終局判定を使います。後続は未割当（起票が必要）。 |

集計: 達成 8項目、部分 9項目、未実装 3項目。未達（部分と未実装の合計）は 12項目です。

## BoardDelta の成分と単純化

成分の差は絶対値で測ります（方向を問いません）。以下の成分は、Issue の定義に対して次の差があります。

- PiecePlacement: 占有や駒種・色が変わった升の数です。移動距離は使いません。
- Material: 両色について、盤上の駒価値と持駒の価値の差の絶対値を足します。玉は価値0です。取られた駒は、相手の盤上の減少と自分の持駒の増加の両方として数えます。
- Control: 81升×2色の利きの有無が変わった数です。利きの数（攻撃の多さ）は使いません。
- Mobility: 両色の擬似合法手数の差の絶対値です。玉取りを含みます。
- LegalMoveSet: 両色の合法手数の差の絶対値です。相手玉を取れる局面では、玉取りを除いた擬似合法手数で近似します。Issue の「side-normalized な特徴量比較」ではありません。
- Contact: 黒の駒から見て隣接する白の駒の組数の差です。Issue の攻撃・利き・pin などのグラフではありません。
- Structure: 歩の無い筋（1〜9筋）の数の差です。Issue の歩形・玉囲い・ブロックなどは含みません。
- Threat: 敵の利きに入る非玉駒の数の差です。王手・詰み・成りの脅威は含みません。
- KingSafety: 玉の周囲8升のうち敵の利きに入る升数に、王手の有無（1または0）を足した値の差です。玉の安全度の一般的な定義ではありません。
- Promotion: 成り駒（と金から竜まで）の数の差です。#357 の成分は共有していません。
- 正規化: 成分ごとに `raw / scale` とし、重みを掛けて足します。飽和は使いません。そのため、スケールの設定が成分間の寄与の大きさを決めます。

## 既定値

仮の値は、実測後に決めます。実測の条件は、同一条件の未学習評価で固有目的が改善することです（Issue #428 の採用条件）。

- `kComponentScales`（PiecePlacement=81, Material=40, Control=162, Mobility=100, LegalMoveSet=100, Contact=40, Structure=18, Threat=40, KingSafety=18, Promotion=4）: 仮の値です。実測後に決めます。
- `BoardDeltaEvaluator` の既定の重み（`default_weights`）: 全成分1.0です。実測後に決めます。
- `kHighTransitionThreshold` = 1.0: 高遷移とみなす BoardDelta の仮のしきい値です。実測後に決めます。
- `dataset_tags` の支配的成分の閾値: 重み付き合計の0.5（コード内の定数で、設定にしていません）。
- 駒価値（`piece_value`）: 歩1、香3、桂3、銀5、金6、角8、飛10、成り駒（と・成香・成桂・成銀）6、馬10、竜12、玉0です。仮の値です。
- `DynamicMachineOptions::strength_guard_epsilon`: 既定は空（公式Pure）です。値を指定すると、0以上の有限値であることを検証します。許容差の値は実測後に決めます。
- `kPureName` = `pure_dynamic_position_v1`、`kStrengthGuardName` = `pure_dynamic_position_guard_v1` です。
- 探索の既定: 深さ1、`nodes` は候補数です。`score_cp` は着手後の材料差に100を掛けた値で、評価値ではありません（1駒を100cpとする換算は仮の値です）。
- 同点の処理: 手の鍵（移動元の有無・筋・段、行先の筋・段、打つ駒、成り）が小さい方を選びます。
- 重みの検証: 負または非有限の重みは `std::invalid_argument` で拒否します。

## テストと検証

テストは `tests/dynamic_machine_test.cpp` にあり、次の11関数を実行します。

- `start_position_features`、`side_flip_has_no_delta`（手番反転だけでは変化量が増えないこと）、`capture_components`、`promotion_component`、`choice_is_argmax_and_deterministic`、`search_result_matches_choice`、`empty_candidates_throw`、`strength_guard_restricts_candidates`、`invalid_options_throw`、`dataset_tags`、`component_helpers`。

本書の作成時点では、ビルドとテストの実行は行っていません。テストの確認は次のコマンドで行います。

1. `cmake --build build --target dynamic_machine_test`
2. `ctest --test-dir build -R dynamic_machine_test --output-on-failure`

## 未解決事項

- latent-distance research preset（潜在表現の距離）: 後続の設計が必要です。Issue番号は未割当です。
- multi-ply Dynamic Cascade（多手先読み）: v1 の対象外です。後続は未割当です。
- #323 の画面表示（BoardDelta の内訳、候補のランキング、接触グラフの前後比較、Dynamic Cascade の時系列）: #323 の範囲です。
- 成分の簡略化（ContactGraph・Structure・ThreatMap・KingSafety・LegalMoveSet）: Issue の定義に合わせるかは未決定です。
- PromotionDelta の再利用: #357 の成分との統合は未実施です。
- 成分の登録簿（Registry）と固定条件の対局: 未実装です。#217 の Core 側の仕様を使います。
- 仮の値（スケール・しきい値・許容差・駒価値）: 実測後に決めます。
- データセットへのタグ付け: タグ関数はありますが、データセット生成への組み込みは未実施です。
- 評価指標と採用条件: 「同一条件の未学習評価で固有目的が改善すること」を満たすかの実測は未実施です。

## 関連

- [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md): 評価関数を差し替える探索の仕様です（同じ `tree` 系の仕様）。
- [Pure Tree v1 永続形式](PURE_TREE_V1.md): 探索木の保存形式です。
- 目次: [doc/README.md](../../README.md)
- Issue #359（ダイナミックマシン）、#323（GUI）、#357（鳴）、#428（改善判定）、#217（Core）。
