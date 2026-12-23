#include "kadoka/search_confidence/search_confidence.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

/* {
  "責務": {"check": "条件がfalseならテストを失敗させる"},
  "処理": ["条件を確認し、偽なら例外を送出する"],
  "引数": {"condition": "検証条件", "message": "失敗理由"},
  "戻り値": []
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_invalid": "不正な入力がinvalid_argumentで拒否されることを検証する"},
  "処理": ["scoreを呼び、invalid_argumentが出ることを確認する"],
  "引数": {"inputs": "不正入力", "config": "設定"},
  "戻り値": []
} */
void expect_invalid(const kadoka::search_confidence::SearchConfidenceInputs& inputs,
                    const kadoka::search_confidence::SearchConfidenceConfig& config = {}) {
    bool rejected = false;
    try {
        (void)kadoka::search_confidence::score_search_confidence(inputs, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "不正入力が拒否されない");
}

/* {
  "責務": {"main": "探索信頼度の計算式、単調性、入力境界を検証する"},
  "処理": [
    "安定した観測で高いconfidenceになることを確認する",
    "不安定な観測で低いconfidenceになることを確認する",
    "指標が飽和し、confidenceが0から1に収まることを確認する",
    "不正入力を拒否することを確認する"
  ],
  "引数": {},
  "戻り値": {"exit_code": "成功時0"}
} */
int main() {
    using kadoka::search_confidence::score_search_confidence;
    using kadoka::search_confidence::SearchConfidenceInputs;

    /* 全指標が最良の観測ではconfidenceは1に近づく。completionだけは飽和で1未満になる */
    SearchConfidenceInputs stable;
    stable.root_margin_cp = 1.0e9;
    stable.best_move_changes = 0;
    stable.window_size = 4;
    stable.score_delta_cp = 0.0;
    stable.pv_match_ratio = 1.0;
    stable.completed_depth = 1000000;
    const auto high = score_search_confidence(stable);
    check(high.best_move_stability == 1.0, "変化0回の安定度が1でない");
    check(high.score_stability == 1.0, "score変動0の安定度が1でない");
    check(high.confidence > 0.99 && high.confidence <= 1.0, "安定観測のconfidenceが高くない");

    /* 差・変化・変動がすべて悪い観測は、最も低い値に近い */
    SearchConfidenceInputs unstable;
    unstable.root_margin_cp = 0.0;
    unstable.best_move_changes = 4;
    unstable.window_size = 4;
    unstable.score_delta_cp = 1.0e9;
    unstable.pv_match_ratio = 0.0;
    unstable.completed_depth = 0;
    const auto low = score_search_confidence(unstable);
    check(low.root_margin == 0.0, "marginが0の正規化値が0でない");
    check(low.best_move_stability == 0.0, "全回変化の安定度が0でない");
    check(low.confidence < 0.01, "不安定観測のconfidenceが低くない");

    /* 既定尺度では差100cp、深さ8plyで0.5になる */
    SearchConfidenceInputs half;
    half.root_margin_cp = 100.0;
    half.completed_depth = 8;
    half.score_delta_cp = 100.0;
    const auto mid = score_search_confidence(half);
    check(std::abs(mid.root_margin - 0.5) < 1e-12, "marginの半減点が0.5でない");
    check(std::abs(mid.completion - 0.5) < 1e-12, "深さの半減点が0.5でない");
    check(std::abs(mid.score_stability - 0.5) < 1e-12, "score安定度の半減点が0.5でない");

    /* 同じ入力は同じ結果になる（決定論） */
    const auto again = score_search_confidence(half);
    check(again.confidence == mid.confidence, "同一入力の結果が一致しない");

    /* 単調性: 差が大きいほど、変動が小さいほど、confidenceは下がらない */
    SearchConfidenceInputs smaller = half;
    smaller.root_margin_cp = 10.0;
    check(score_search_confidence(smaller).confidence < mid.confidence, "marginの単調性が崩れた");

    /* 不正入力の拒否 */
    SearchConfidenceInputs bad = half;
    bad.root_margin_cp = std::numeric_limits<double>::quiet_NaN();
    expect_invalid(bad);
    bad = half;
    bad.root_margin_cp = -1.0;
    expect_invalid(bad);
    bad = half;
    bad.score_delta_cp = std::numeric_limits<double>::infinity();
    expect_invalid(bad);
    bad = half;
    bad.pv_match_ratio = 1.5;
    expect_invalid(bad);
    bad = half;
    bad.window_size = 0;
    expect_invalid(bad);
    bad = half;
    bad.best_move_changes = 5;
    bad.window_size = 4;
    expect_invalid(bad);

    kadoka::search_confidence::SearchConfidenceConfig config;
    config.margin_scale_cp = 0.0;
    expect_invalid(half, config);

    return 0;
}
