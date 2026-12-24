# Adaptive Time Manager v1

- 目的: 評価関数型AIが、残り時間・局面の複雑度・探索結果の信頼度から、1手に使う soft / hard の思考時間を決め、追加の反復深化を続けるかを判断する仕様を定めます。
- 状態: v1 仕様（判断の純粋関数を実装済み。探索器への結線は未実装）。
- 最終確認日: 2026-12-24

## 要約

Adaptive Time Manager v1 は、思考時間の予算（soft と hard）を決める `begin` と、1 iteration の完了後に続けるかを決める `should_continue` の 2 つの純粋関数です。hard は絶対に超えない停止境界で、残り時間から安全余裕を引いた値を超えません。soft は十分考えたとみなす境界で、信頼度が閾値以上なら終了し、低ければ hard まで追加の iteration を行います。時計は持たず、Runtime / MatchClock が渡す残り時間と経過時間だけを使います。

## 対象と境界

- 実装は `tools/search_time_manager`（ライブラリ `kadoka_shogi_search_time_manager`）にあります。名前空間は `kadoka::search_time_manager` です。
- 残り時間の正式な判定と時間切れは Runtime / MatchClock の責務です。この部品は時計を二重管理しません。
- 局面の複雑度は呼び出し側が 0 から 1 で渡します。この版では複雑度の計算（合法手数・王手などの指標）は実装していません。
- 探索器（AlphaBetaSearch）は、この判断を呼び出していません。結線は未実装です。

## 入力と出力

| 関数 | 入力 | 出力 |
| --- | --- | --- |
| `begin` | 残り時間（ミリ秒、0以上）、複雑度（0から1）、`TimeManagerConfig` | `TimeBudget`（`soft_ms`、`hard_ms`） |
| `should_continue` | `TimeBudget`、経過時間（ミリ秒、0以上）、直近の信頼度（0から1）、`TimeManagerConfig` | `TimeDecision` |

`TimeDecision` は次の 3 値です。

- `Continue`: 追加の iteration を行う。
- `StopSoftConfident`: soft 以上で、信頼度が閾値以上なので終了する。
- `StopHardDeadline`: hard 以上なので、探索中の iteration を捨てて終了する。

## 配分の式

1. 使える時間 `usable = max(0, 残り時間 - safety_margin_ms)`。
2. 基準の時間 `base = usable / expected_moves_left`。
3. hard は `min(usable, base × hard_multiplier)`。
4. soft は `base × (1 + complexity_gain × 複雑度)` を求め、hard を超えないように hard 以下へ揃える。

小数は切り捨てて整数のミリ秒にします。残り時間が安全余裕以下なら、soft と hard は 0 になります。

## 継続判断の順序

1. 経過時間が hard 以上なら `StopHardDeadline`（信頼度に関係なく最優先）。
2. 経過時間が soft 以上で、信頼度が閾値以上なら `StopSoftConfident`。
3. それ以外は `Continue`。

## 深さ1の扱い

深さ1が完了しない限り、合法手を確保できません。そのため、呼び出し側は深さ1を hard の判定に関係なく完了させ、継続判断は深さ1の完了後にだけ呼びます。hard が 0 の時は、深さ1だけを行って終了します。

## 設定の既定値

| 項目 | 既定値 | 補足 |
| --- | --- | --- |
| `safety_margin_ms` | 50 | 仮の値（Issue #206） |
| `expected_moves_left` | 30 | 仮の値（Issue #206） |
| `hard_multiplier` | 3 | 仮の値（Issue #206） |
| `complexity_gain` | 0.5 | 仮の値（Issue #206） |
| `soft_confidence_threshold` | 0.8 | 仮の値（Issue #206） |

上記は実測前の仮の値です。Issue #206 の実測により決め、値を変える時はこの仕様と検査を同時に更新します。

## テスト

`kadoka_search_time_manager_test` は次を検査します。

- hard が残り時間から安全余裕を引いた値を超えず、soft が 0 以上 hard 以下であること。
- 残り時間が安全余裕以下なら、思考時間が 0 になること。
- 複雑度が高いほど soft が伸び、hard は変わらないこと。
- 継続判断が、soft 未満・soft 以上で信頼度が低い・soft 以上で信頼度が高い・hard 以上の各場合で正しいこと。
- 負の時間、範囲外の複雑度・信頼度・閾値、soft が hard を超える予算、範囲外の設定を `std::invalid_argument` で拒否すること。

## 未実装

- 探索器への結線（反復深化の各 iteration の後に `should_continue` を呼ぶ）。依存: 根の候補の評価値と信頼度の取得（Issue #206 の実装順 2 と 3）。
- 局面の複雑度の計算。依存: 合法手数や王手などの指標を求める手段（仕様は未確定）。
- hard の時間切れで捨てた iteration の扱いの結線。依存: 探索の deadline 確認（Issue #206 の実装順 1）。
- 時間管理の比較（fixed-time と confidence-aware の同一持ち時間比較）。依存: ベンチマーク。
