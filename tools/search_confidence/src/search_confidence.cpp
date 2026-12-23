#include "kadoka/search_confidence/search_confidence.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::search_confidence {

namespace {

/* {
  "責務": {"require_finite_nonnegative": "値が有限かつ0以上であることを検証する"},
  "処理": ["有限性を確認する", "負の値でないことを確認する"],
  "引数": {"value": "検証する値", "name": "エラー文に出す引数名"},
  "戻り値": [],
  "エラー": {"std::invalid_argument": "非有限値、または負の値の場合"}
} */
void require_finite_nonnegative(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(name);
}

/* {
  "責務": {"require_finite_positive": "値が有限かつ0より大きいことを検証する"},
  "処理": ["有限性を確認する", "0より大きいことを確認する"],
  "引数": {"value": "検証する値", "name": "エラー文に出す引数名"},
  "戻り値": [],
  "エラー": {"std::invalid_argument": "非有限値、または0以下の場合"}
} */
void require_finite_positive(const double value, const char* name) {
    if (!std::isfinite(value) || value <= 0.0)
        throw std::invalid_argument(name);
}

/* {
  "責務": {"saturating_ratio": "0以上の量を、尺度で0から1未満へ飽和させる"},
  "処理": ["value / (value + scale) を計算する"],
  "引数": {"value": "0以上の量", "scale": "半減の尺度（正）"},
  "戻り値": {"ratio": "0以上1未満の値"},
  "補足": ["valueがscaleと同じ時に0.5となる"]
} */
double saturating_ratio(const double value, const double scale) {
    /* 分母はvalue >= 0 かつ scale > 0 なので正になる */
    return value / (value + scale);
}

} /* namespace */

/* {
  "責務": {"score_search_confidence": "探索の安定性観測から、同じ入力に対して常に同じconfidenceを計算する"},
  "処理": [
    "尺度と観測値の有効範囲を検証する",
    "root margin、best move安定度、score安定度、PV一致率、完了深さを0から1へ正規化する",
    "5指標の単純平均をconfidenceとして返す"
  ],
  "引数": {
    "inputs": "探索結果から得た観測値",
    "config": "正規化の尺度。省略時は既定値"
  },
  "戻り値": {"result": "各指標の正規化値とconfidence"},
  "エラー": {"std::invalid_argument": "非有限値、範囲外の値、window_sizeが0、best_move_changesがwindow_sizeを超える、尺度が正でない場合"},
  "補足": ["confidenceは追加探索でroot best moveが変わりにくさの目安であり、勝率として解釈しない"]
} */
SearchConfidenceResult score_search_confidence(const SearchConfidenceInputs& inputs,
                                               const SearchConfidenceConfig& config) {
    /* 尺度が正の有限値であることを確認する */
    require_finite_positive(config.margin_scale_cp, "margin_scale_cp");
    require_finite_positive(config.score_scale_cp, "score_scale_cp");
    require_finite_positive(config.completion_depth_scale, "completion_depth_scale");

    /* 観測値の有効範囲を確認する */
    require_finite_nonnegative(inputs.root_margin_cp, "root_margin_cp");
    require_finite_nonnegative(inputs.score_delta_cp, "score_delta_cp");
    if (inputs.window_size == 0)
        throw std::invalid_argument("window_size");
    if (inputs.best_move_changes > inputs.window_size)
        throw std::invalid_argument("best_move_changes");
    if (!std::isfinite(inputs.pv_match_ratio) || inputs.pv_match_ratio < 0.0 || inputs.pv_match_ratio > 1.0)
        throw std::invalid_argument("pv_match_ratio");

    SearchConfidenceResult result;
    /* 評価値差が大きいほど次点との差が明確なので、飽和させて0から1へ写す */
    result.root_margin = saturating_ratio(inputs.root_margin_cp, config.margin_scale_cp);
    /* 直近の窓の中で変化しなかった割合を安定度とする */
    result.best_move_stability =
        1.0 - static_cast<double>(inputs.best_move_changes) / static_cast<double>(inputs.window_size);
    /* score変動が0のとき1、変動が大きいほど0へ近づく */
    result.score_stability = 1.0 / (1.0 + inputs.score_delta_cp / config.score_scale_cp);
    /* PVの一致率は入力が既に0から1の正規化値なのでそのまま使う */
    result.pv_stability = inputs.pv_match_ratio;
    /* 完了深さが深いほど探索の裏付けが増える */
    result.completion = saturating_ratio(static_cast<double>(inputs.completed_depth), config.completion_depth_scale);
    /* 5指標を等しい重みで平均する */
    result.confidence = (result.root_margin + result.best_move_stability + result.score_stability +
                         result.pv_stability + result.completion) /
                        5.0;
    return result;
}

} /* namespace kadoka::search_confidence */
