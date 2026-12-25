#include "kadoka/uncertainty/abstention.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

/* {
  "責務": "check: 条件がfalseならテストを失敗させる",
  "処理": "条件を満たさない場合に runtime_error を送出する",
  "引数": [
    "condition: 検証条件",
    "message: 失敗理由"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件がfalseなら std::runtime_error",
  "補足": "なし"
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_invalid_threshold: 閾値の組が拒否されることを検証する",
  "処理": "AbstentionThresholds を生成し、std::invalid_argument が出ることを確認する",
  "引数": [
    "abstain: 棄権閾値",
    "escalate: 上位閾値"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されない場合は std::runtime_error",
  "補足": "なし"
} */
void expect_invalid_threshold(const double abstain, const double escalate) {
    try {
        const kadoka::uncertainty::AbstentionThresholds thresholds(abstain, escalate);
        (void)thresholds;
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid thresholds should be rejected");
}

/* {
  "責務": "expect_invalid_uncertainty: 不確かさが拒否されることを検証する",
  "処理": "decide_route を呼び、std::invalid_argument が出ることを確認する",
  "引数": [
    "uncertainty: 不確かさ",
    "thresholds: 検証に使う閾値の組"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されない場合は std::runtime_error",
  "補足": "なし"
} */
void expect_invalid_uncertainty(const double uncertainty, const kadoka::uncertainty::AbstentionThresholds& thresholds) {
    try {
        (void)kadoka::uncertainty::decide_route(uncertainty, thresholds);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid uncertainty should be rejected");
}

/* {
  "責務": "main: 3択の境界、閾値の検査、不確かさの検査を検証する",
  "処理": [
    "1: 棄権閾値0.3・上位閾値0.6で、各帯と境界値の行き先を確認する",
    "2: 両閾値が等しい場合に棄権の帯が空になることを確認する",
    "3: 無効な閾値の組と無効な不確かさが拒否されることを確認する",
    "4: 同じ入力から同じ結果が返ることを確認する"
  ],
  "引数": "なし",
  "戻り値": "成功時は0",
  "副作用": "失敗時に標準エラーへ例外内容を出す",
  "エラー": "検証に失敗すると終了コード1",
  "補足": "なし"
} */
int main() {
    try {
        const kadoka::uncertainty::AbstentionThresholds thresholds(0.3, 0.6);
        using kadoka::uncertainty::decide_route;
        using kadoka::uncertainty::Route;

        // 帯の内側と境界値（棄権閾値ちょうどは Abstain、上位閾値ちょうどは Escalate）。
        check(decide_route(0.0, thresholds) == Route::Act, "0 should act");
        check(decide_route(0.29, thresholds) == Route::Act, "below abstain threshold should act");
        check(decide_route(0.3, thresholds) == Route::Abstain, "abstain threshold boundary should abstain");
        check(decide_route(0.45, thresholds) == Route::Abstain, "middle band should abstain");
        check(decide_route(0.6, thresholds) == Route::Escalate, "escalate threshold boundary should escalate");
        check(decide_route(1.0, thresholds) == Route::Escalate, "1 should escalate");

        // 両閾値が等しい場合は棄権の帯が空になる。
        const kadoka::uncertainty::AbstentionThresholds equal(0.5, 0.5);
        check(decide_route(0.49, equal) == Route::Act, "equal thresholds: below should act");
        check(decide_route(0.5, equal) == Route::Escalate, "equal thresholds: boundary should escalate");

        // 閾値の検査: 範囲外・非有限・順序違反を拒否する。
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        expect_invalid_threshold(-0.1, 0.5);
        expect_invalid_threshold(0.2, 1.1);
        expect_invalid_threshold(nan, 0.5);
        expect_invalid_threshold(0.2, inf);
        expect_invalid_threshold(0.6, 0.3);

        // 不確かさの検査: 範囲外・非有限を拒否する。
        expect_invalid_uncertainty(-0.01, thresholds);
        expect_invalid_uncertainty(1.01, thresholds);
        expect_invalid_uncertainty(nan, thresholds);
        expect_invalid_uncertainty(-inf, thresholds);

        // 同じ入力には同じ結果を返す。
        for (int i = 0; i < 3; ++i)
            check(decide_route(0.4, thresholds) == Route::Abstain, "decision should be deterministic");

        check(thresholds.abstain_threshold() == 0.3, "abstain threshold should be kept");
        check(thresholds.escalate_threshold() == 0.6, "escalate threshold should be kept");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
