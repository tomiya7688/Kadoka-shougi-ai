#include "kadoka/opponent/exploitability_router.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

/* {
  "責務": "check: 条件がfalseならテストを失敗させる",
  "処理": "条件が偽なら失敗理由を例外で通知する",
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": "なし",
  "エラー": "条件が偽なら std::runtime_error"
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの実数が許容誤差内で等しいことを検証する",
  "処理": "差の絶対値を許容誤差と比較する",
  "引数": { "actual": "実測値", "expected": "期待値" },
  "戻り値": "なし",
  "エラー": "差が1e-9を超えると std::runtime_error"
} */
void near(const double actual, const double expected) {
    check(std::fabs(actual - expected) < 1e-9, "value is not near the expected value");
}

/* {
  "責務": "test_estimator_basics: 空の推定と信頼度の式を検証する",
  "処理": "空の推定器、件数32での信頼度0.5、単一分類への偏り1を確認する",
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "期待と異なる場合は std::runtime_error"
} */
void test_estimator_basics() {
    kadoka::opponent::TendencyEstimator estimator(3, 256);
    const auto empty = estimator.estimate(32);
    check(empty.samples == 0, "empty estimator must have no samples");
    near(empty.confidence, 0.0);
    near(empty.deviation, 0.0);

    for (int i = 0; i < 32; ++i)
        estimator.observe(1);
    const auto single = estimator.estimate(32);
    check(single.samples == 32, "samples must count observations");
    near(single.confidence, 0.5);
    near(single.deviation, 1.0);
}

/* {
  "責務": "test_uniform_has_zero_deviation: 一様な分類履歴の偏りが0になることを検証する",
  "処理": "3分類を巡回させた履歴の偏りを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "期待と異なる場合は std::runtime_error"
} */
void test_uniform_has_zero_deviation() {
    kadoka::opponent::TendencyEstimator estimator(3, 256);
    for (int i = 0; i < 30; ++i)
        estimator.observe(static_cast<std::size_t>(i % 3));
    near(estimator.estimate(32).deviation, 0.0);
}

/* {
  "責務": "test_window_drops_oldest: 窓を超えた古い観測が件数から外れることを検証する",
  "処理": "窓4の推定器へ8件を入れ、最後の4件だけが偏りに反映されることを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "期待と異なる場合は std::runtime_error"
} */
void test_window_drops_oldest() {
    kadoka::opponent::TendencyEstimator estimator(2, 4);
    for (int i = 0; i < 4; ++i)
        estimator.observe(0);
    for (int i = 0; i < 4; ++i)
        estimator.observe(1);
    const auto result = estimator.estimate(1);
    check(result.samples == 4, "window must cap the sample count");
    // 古い0は除かれ、窓内の1だけが残るので偏りは1になる。
    near(result.deviation, 1.0);
}

/* {
  "責務": "test_estimator_rejects_invalid: 不正な分類と設定を拒否することを検証する",
  "処理": "範囲外の分類、分類数1、窓0、prior0の各例外を確認する",
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "例外が出ない場合は std::runtime_error"
} */
void test_estimator_rejects_invalid() {
    kadoka::opponent::TendencyEstimator estimator(2, 4);
    bool out_of_range = false;
    try {
        estimator.observe(2);
    } catch (const std::out_of_range&) {
        out_of_range = true;
    }
    check(out_of_range, "category out of range must throw std::out_of_range");

    bool invalid_config = false;
    try {
        kadoka::opponent::TendencyEstimator bad_categories(1, 4);
    } catch (const std::invalid_argument&) {
        invalid_config = true;
    }
    check(invalid_config, "category_count below 2 must throw");

    invalid_config = false;
    try {
        kadoka::opponent::TendencyEstimator bad_window(2, 0);
    } catch (const std::invalid_argument&) {
        invalid_config = true;
    }
    check(invalid_config, "window_size 0 must throw");

    invalid_config = false;
    try {
        (void)estimator.estimate(0);
    } catch (const std::invalid_argument&) {
        invalid_config = true;
    }
    check(invalid_config, "confidence_prior 0 must throw");
}

/* {
  "責務": "make_config: 切替規則の検査用設定を作る",
  "処理": "分類数3と初期閾値を持つ RouterConfig を返す",
  "引数": "なし",
  "戻り値": "RouterConfig",
  "エラー": "なし"
} */
kadoka::opponent::RouterConfig make_config() {
    kadoka::opponent::RouterConfig config;
    config.category_count = 3;
    return config;
}

/* {
  "責務": "test_router_hysteresis: 搾取への切替と戻りの閾値が分かれていることを検証する",
  "処理": "高信頼・高偏りで搾取へ入り、中間帯では維持し、exit 未満で安全へ戻ることを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "期待と異なる場合は std::runtime_error"
} */
void test_router_hysteresis() {
    using kadoka::opponent::ExploitabilityRouter;
    using kadoka::opponent::Strategy;
    using kadoka::opponent::TendencyEstimate;

    ExploitabilityRouter router(make_config());
    check(router.current() == Strategy::Safe, "router must start in Safe");

    // enter 閾値（信頼度0.6、偏り0.2）の両方を超えると搾取へ移る。
    check(router.update(TendencyEstimate{100, 0.5, 0.7}) == Strategy::Exploit, "must enter Exploit");
    // 中間帯（exit 以上 enter 未満）では搾取を維持する。
    check(router.update(TendencyEstimate{100, 0.15, 0.5}) == Strategy::Exploit, "hysteresis must keep Exploit");
    // 偏りが exit 閾値 0.1 を下回ると安全へ戻る。
    check(router.update(TendencyEstimate{100, 0.05, 0.9}) == Strategy::Safe, "low deviation must return to Safe");
    // 安全中は中間帯では搾取へ入らない。
    check(router.update(TendencyEstimate{100, 0.15, 0.5}) == Strategy::Safe, "Safe must not enter in the band");
}

/* {
  "責務": "test_router_low_confidence_is_safe: 件数不足の相手が安全策へ戻ることを検証する",
  "処理": "搾取中に信頼度が exit 閾値を下回ると安全へ戻ることを確認する",
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "期待と異なる場合は std::runtime_error"
} */
void test_router_low_confidence_is_safe() {
    using kadoka::opponent::ExploitabilityRouter;
    using kadoka::opponent::Strategy;
    using kadoka::opponent::TendencyEstimate;

    ExploitabilityRouter router(make_config());
    (void)router.update(TendencyEstimate{100, 0.9, 0.9});
    check(router.current() == Strategy::Exploit, "must enter Exploit");
    check(router.update(TendencyEstimate{5, 0.9, 0.1}) == Strategy::Safe, "low confidence must return to Safe");
}

/* {
  "責務": "test_router_rejects_invalid_config: 不正な閾値の設定を拒否することを検証する",
  "処理": "範囲外の閾値と exit が enter を超える設定の例外を確認する",
  "引数": "なし",
  "戻り値": "なし",
  "エラー": "例外が出ない場合は std::runtime_error"
} */
void test_router_rejects_invalid_config() {
    using kadoka::opponent::ExploitabilityRouter;
    using kadoka::opponent::RouterConfig;

    RouterConfig out_of_range = make_config();
    out_of_range.enter_confidence = 1.5;
    bool rejected = false;
    try {
        ExploitabilityRouter router(out_of_range);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "threshold above 1 must throw");

    RouterConfig inverted = make_config();
    inverted.exit_confidence = 0.7;
    inverted.enter_confidence = 0.6;
    rejected = false;
    try {
        ExploitabilityRouter router(inverted);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "exit above enter must throw");
}

int main() {
    try {
        test_estimator_basics();
        test_uniform_has_zero_deviation();
        test_window_drops_oldest();
        test_estimator_rejects_invalid();
        test_router_hysteresis();
        test_router_low_confidence_is_safe();
        test_router_rejects_invalid_config();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_opponent_router_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_opponent_router_test passed\n";
    return 0;
}
