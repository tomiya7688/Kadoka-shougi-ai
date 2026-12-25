# 私だけの王子様（Check-Avoidance 公式AI）v1

- 目的: 王手をかけられる未来そのものを避けるため、候補手ごとの王手経路・抑止数・一様方策による P(Check≤H) と CheckAversion を算出し、プリセットに従って着手を選ぶ入口の設計を定めます。
- 状態: v1 実装中（診断層と選択規則の第1単位。完了条件の残りは後続単位）
- 最終確認日: 2026-12-25
- 関連: [Issue #410](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/410)（親 #205）、[Core 盤面と合法手](../../engine/include/kadoka/movegen.hpp)、[鳴 v1](MEI_PROMOTION_V1.md)、[リスク探索戦略](../training/RISK_SEARCH_STRATEGY_V1.md)

## 要約

私だけの王子様は、王手を受けること自体に大きな負効用を与える守備AIです。この文書は、王手経路の列挙（canonical な王手判定を再利用）、CheckabilityMap、CheckRouteCount と抑止数、一様方策の P(Check≤1)・P(Check≤3)、CheckAversion、4つのプリセットの選択規則、1行 JSON の診断記録を定めます。

純粋な選択規則と係数は `tools/prince_check_avoidance/src/prince_objective.cpp` に、王手経路と確率は `check_routes.cpp`・`check_horizon.cpp` にあります。係数は暫定値であり、league 実測の後に定義し直します（Issue #410 を各行に記載）。

## 範囲と対象外

- 対象: 即時の王手手の列挙、王手経路の分類（直接・打ち・成り）、CheckabilityMap、CheckRouteCount と CheckRouteSuppression、P(Check≤1)・P(Check≤3)（一様方策）、CheckAversion、PRINCE_SANE・STRICT・NEVER_CHECK_ME・PURE_CHECK_AVOIDANCE の選択規則、telemetry（schema `prince_check_telemetry_v1`）。
- 対象外（完了条件の残り）: 発見王手・遠隔王手の分類、CheckChainRisk（式は仕様不足）、CheckRouteGraph（構造は仕様不足）、CheckRouteGraph、H=2・H=4・H=8 の確率、league benchmark、counterfactual reanalysis labels、学習による multi-horizon head、GUI（#323）。理由は「完了条件と後続単位」に書きます。

## 構成

| ファイル                                                                                      | 役割                                               | 依存                                    |
| ----------------------------------------------------------------------------------------- | ------------------------------------------------ | ------------------------------------- |
| `tools/prince_check_avoidance/include/kadoka/prince_check_avoidance/check_routes.hpp`     | 王手経路 CheckRoute・CheckScan・CheckabilityMap と走査の宣言 | `kadoka_shogi_core`                   |
| `tools/prince_check_avoidance/src/check_routes.cpp`                                       | 上の実装（王手判定は `is_in_check` の再利用）                   | `kadoka_shogi_core`                   |
| `tools/prince_check_avoidance/include/kadoka/prince_check_avoidance/check_horizon.hpp`    | CandidateCheckProfile、P(Check≤H)、候補手の診断          | `check_routes`                        |
| `tools/prince_check_avoidance/src/check_horizon.cpp`                                      | 上の実装                                             | `kadoka_shogi_core`                   |
| `tools/prince_check_avoidance/include/kadoka/prince_check_avoidance/prince_objective.hpp` | プリセット・CheckAversion・選択規則の宣言                      | `check_horizon`                       |
| `tools/prince_check_avoidance/src/prince_objective.cpp`                                   | 上の実装（純粋関数）                                       | 標準ライブラリ                               |
| `tools/prince_check_avoidance/include/kadoka/prince_check_avoidance/prince_telemetry.hpp` | 診断記録と1行 JSON                                     | `check_horizon`・`prince_objective`    |
| `tools/prince_check_avoidance/src/prince_telemetry.cpp`                                   | 上の実装                                             | 標準ライブラリ                               |
| `tests/prince_check_avoidance_test.cpp`                                                   | 王手経路・抑止数・確率・プリセット・選択・telemetry の検査               | `kadoka_shogi_prince_check_avoidance` |

CMake は `CMakeLists.txt` に `kadoka_shogi_prince_check_avoidance` と `kadoka_prince_check_avoidance_test`（BUILD_TESTING 時のみ）を追加しました。

## 王手経路（immediate opponent-check enumeration）

相手（非手番側）に王手を掛ける手を、手番側の合法手から列挙します。王手の判定は Core の `is_in_check` だけを使い、分類器は合法性や王手判定を再実装しません。

| 分類        | 条件             |
| --------- | -------------- |
| Drop      | 持駒を打つ王手        |
| Promotion | 成りを伴う王手        |
| Direct    | 上記以外の盤上の手による王手 |

王手の印（分類と独立）:

| 印       | 条件                                                 |
| ------- | -------------------------------------------------- |
| mate    | 王手の後に相手の合法手が1つも無い（MateCheck）。`generate_legal_moves` の空判定 |
| contact | 着地点が相手玉の周囲8マスの中（ContactCheck）                     |

詰み王手は、王手の手だけで合法手を1回列挙して判定します。

発見王手は、攻撃線の解析が必要なため未実装です（`check_routes.hpp` の補足に残します）。Core の `is_square_attacked` は駒種ごとの攻撃を分けて返さないため、駒単位の攻撃の問い合わせが Core に入るまで判定できません（Issue #410 の残り）。

## 王手の解消手（list_evasions）#410

王手されている側（手番側）の解消手を、Core の合法手生成（`generate_legal_moves`）だけで列挙します。自玉を王手に晒す手は合法手に含まれないため、王手中の合法手はすべて解消手です。王手されていない局面では空の一覧を返します。

- 玉の移動（`king_move`）は、移動元が玉の位置と一致するかで決めます。
- 合駒と駒取りの区別は、相手の攻撃線の解析（駒単位の攻撃の問い合わせ）を要するため未実装です（#410 の残り）。そのため、`king_move` 以外の解消手は分類しません。
- 検証: `test_evasions`（黒玉 5i が白飛車 5a に王手される局面で、玉の移動 3 手・合駒 2 手の計 5 手、王手されていない局面で空）。

## CheckabilityMap と抑止数

- CheckabilityMap は、王手手の着地点ごとの数を 81 マスの配列で保持します（index は `(段-1)*9+(筋-1)`）。
- CheckRouteCount（`route_count_after`）は、候補手の後に相手が王手できる手の数です。
- 抑止数（`route_suppression`）は、候補手を指さず相手が手番だった局面の経路数（`route_count_before`）から `route_count_after` を引いた値です。候補手が王手経路を増やす場合は負になります。
- 「候補手を指さず相手が手番だった局面」は、手番だけを入れ替えた近似（ヌルムーブ）です。

検証例（テストで確認）: 黒が金 6h→5h と指すと 5a の王手が塞がり抑止数は 1、黒金が 5h にいる局面で 5h→6h と指すと 5a の王手が戻り抑止数は -1、黒玉 5i→4i は 4a からの王手を増やし抑止数は 0 です。

## P(Check≤H)（一様方策の浅い推定）

相手と自分の合法手を一様に選ぶ仮定の下での確率です。推定であり、探索の評価ではありません。

- H=1: 相手の王手手の数 ÷ 相手の合法手の数。
- H=3: H=1 に、相手の非王手手ごとの「自分の一様な応手の後に相手が王手を指す平均確率」を、相手の合法手数で割って加えた値（上限 1）。
- H=2 は、王手が相手の手番（奇数手目）にしか起きないため H=1 と同じです。そのため H=2 は拒否します。
- 相手の合法手が無い場合は 0 を返します。詰みは呼び出し側の Outcome Floor で扱います。

## CheckAversion とプリセット

```
CheckAversion(a) = w1 * P(Check≤1) + w3 * P(Check≤3) + w_route * CheckRouteCount(a)
Score(a)         = base_weight * BaseCp(a) - lambda_check * CheckAversion(a)
```

| プリセット                | 方針                                         | Outcome Floor | Strength Guard     |
| -------------------- | ------------------------------------------ | ------------- | ------------------ |
| PRINCE_SANE          | 詰み・敗勢の回避を優先し、その範囲で王手回避を重視する                | 適用            | 基準評価の最大から 300cp まで |
| PRINCE_STRICT        | 王手イベントへの負担を大きくし、通常評価の損失を 100cp までに限る       | 適用            | 基準評価の最大から 100cp まで |
| NEVER_CHECK_ME       | 王手経路数を第一に、CheckAversion・基準評価・添字の順に決める（辞書式） | 適用            | 無し                 |
| PURE_CHECK_AVOIDANCE | 基準評価の係数を 0 にし、王手回避だけを観察する                  | 適用しない         | 無し                 |

係数の値はすべて暫定値であり、`prince_objective.cpp` の各行に `#410` を書きます。league 実測の後に定義し直します。

選択規則の順序は次のとおりです。

1. 係数と候補の値が有限で、係数が負でないことを確かめる（違反は `invalid_argument`）。
2. Outcome Floor を適用するプリセットでは、違反しない候補があればそれだけに絞る。全候補が違反なら絞らない。
3. Strength Guard があれば、基準評価の最大から許す損失の内に残す。
4. 辞書式なら、経路数・CheckAversion の昇順、基準評価の降順、添字の昇順で選ぶ。そうでなければスコアの最大を選ぶ（同点は添字の小さい方）。

## Telemetry

1手分の診断を1行の JSON（schema `prince_check_telemetry_v1`、改行なし）にします。含む項目は次のとおりです。

- 局面（sfen）、候補手（move_usi）、基準評価（base_cp）、CheckAversion
- 経路数（after・before）、抑止数、相手の合法手数、P(Check≤1)、P(Check≤3)
- 分類ごとの数（direct・drop・promotion）、経路の一覧（usi・kind）、CheckabilityMap の非零の着地点

確率は小数6桁の固定表記にし、出力を決定的にします。文字列は JSON の引用符と円記号をエスケープします。

## 完了条件と後続単位

| 完了条件                                                | 状態                      | 検査                                                                                         |
| --------------------------------------------------- | ----------------------- | ------------------------------------------------------------------------------------------ |
| canonical check event telemetry                     | 実装済み（1行 JSON）           | `test_telemetry`                                                                           |
| MateCheck・ContactCheck の印                          | 実装済み（mate・contact の印）      | `test_mate_and_contact`                                                                    |
| immediate opponent-check enumeration                | 実装済み（直接・打ち・成り）          | `test_rook_checks_and_suppression`・`test_drop_checks`                                      |
| CheckabilityMap と CheckRouteCount / suppression     | 実装済み（負の抑止数を含む）          | `test_rook_checks_and_suppression`・`test_negative_suppression`・`test_king_move_adds_route` |
| shallow P(Check≤H)（H=1・H=3）                         | 実装済み（H=2 は拒否、H=4 以上は後続） | `test_rook_checks_and_suppression`・`test_no_check_possible`                                |
| PRINCE_SANE / STRICT / NEVER_CHECK_ME / PURE のプリセット | 実装済み（係数は暫定値）            | `test_presets_and_aversion`・`test_selection`・`test_tie_breaking`                          |
| 王手の解消手の列挙（玉の移動の判定を含む） | 実装済み（合駒・駒取りの区別は後続 #410） | `test_evasions` |
| 終局（手番側に合法手なし）と先後反転の不変性（実装着手仕様 v2） | 実装済み（終局の経路 0、鏡像の本数・分類は同じ） | `test_terminal_side_has_no_moves`・`test_side_flip_symmetry` |
| league benchmark と counterfactual reanalysis labels | 未実装（後続単位）               | なし                                                                                         |

league benchmark と counterfactual reanalysis labels は、リーグの対局の実行と探索によるラベル生成を要します。この作業は、学習を行わない単位の範囲外のため後続とします。発見王手（攻撃線の解析）と CheckChainRisk も後続です。

## 検証

- `kadoka_prince_check_avoidance_test`（CTest 登録）: 王手経路・抑止数（正・負・0）・確率の範囲・プリセット・選択規則・telemetry を検査します。
- 検査の実行には、Release ビルドの `kadoka_prince_check_avoidance_test` を使います。

## 未解決の事項

- 係数（lambda_check・重み・Strength Guard の cp 値）の根拠は、league 実測まで暫定です（#410）。
- P(Check≤H) は一様方策の仮定に基づき、実際の相手の選好を反映しません。
- ヌルムーブによる `route_count_before` は近似です。
