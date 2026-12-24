#include "kadoka/seismic/seismic_reference.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::seismic {

namespace {

// 升の番号の上限（9x9 の添字、#390）
constexpr int kMaxSquare = 80;

/* {
  "責務": "[require_unit: 値が [0,1] の有限値かを確かめる検査補助]",
  "処理": "[1: 値が有限で 0 以上 1 以下なら何もしない] [2: 外れたら invalid_argument を投げる]",
  "引数": "[value: 確かめる値] [name: エラー文に出す名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限は invalid_argument]"
} */
void require_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は [0,1] の有限値である必要があります");
    }
}

/* {
  "責務": "[require_non_negative: 値が 0 以上の有限値かを確かめる検査補助]",
  "処理": "[1: 値が有限で 0 以上なら何もしない] [2: 外れたら invalid_argument を投げる]",
  "引数": "[value: 確かめる値] [name: エラー文に出す名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[負または非有限は invalid_argument]"
} */
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上の有限値である必要があります");
    }
}

/* {
  "責務": "[check_squares: 升の列が 0 以上 80 以下で重複しないかを確かめる検査補助]",
  "処理": "[1: 各升の範囲を確かめる] [2: 並べ替えた列に隣り合う同じ値が無いかを確かめる]",
  "引数": "[squares: 確かめる升の列]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または重複は invalid_argument]"
} */
void check_squares(std::span<const int> squares) {
    for (int square : squares) {
        if (square < 0 || square > kMaxSquare) {
            throw std::invalid_argument("升は 0 以上 80 以下である必要があります");
        }
    }
    std::vector<int> sorted(squares.begin(), squares.end());
    std::sort(sorted.begin(), sorted.end());
    if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
        throw std::invalid_argument("升の列に重複があります");
    }
}

} // namespace

double pure_structural_sensitivity_v1(double magnitude, double stability) {
    require_unit(magnitude, "magnitude");
    require_unit(stability, "stability");
    return magnitude * (1.0 - stability);
}

double pure_seismic_probe_v1(double sensitivity, double magnitude, double stability) {
    require_unit(sensitivity, "sensitivity");
    require_unit(magnitude, "magnitude");
    require_unit(stability, "stability");
    return sensitivity * magnitude * (1.0 - stability);
}

double pure_attack_seismic_v1(std::span<const double> strengths) {
    double best = 0.0;
    for (double strength : strengths) {
        require_non_negative(strength, "strength");
        best = std::max(best, strength);
    }
    return best;
}

double pure_reinforcement_seismic_v1(double amount, double stability, double intensity) {
    require_unit(amount, "amount");
    require_unit(stability, "stability");
    require_non_negative(intensity, "intensity");
    return std::min(amount, 1.0 - stability) * intensity;
}

double pure_fault_line_v1(std::span<const double> intensities) {
    if (intensities.size() < 2) {
        throw std::invalid_argument("断層線の経路は2節点以上である必要があります");
    }
    double sum = 0.0;
    for (double intensity : intensities) {
        require_non_negative(intensity, "intensity");
        sum += intensity;
    }
    return sum / static_cast<double>(intensities.size());
}

FaultDetectionScore evaluate_fault_detection(std::span<const int> predicted, std::span<const int> actual) {
    check_squares(predicted);
    check_squares(actual);

    FaultDetectionScore score;
    score.predicted_count = predicted.size();
    score.actual_count = actual.size();
    for (int square : predicted) {
        if (std::find(actual.begin(), actual.end(), square) != actual.end()) {
            ++score.true_positive;
        }
    }
    score.missed_count = score.actual_count - score.true_positive;
    if (score.predicted_count > 0) {
        score.precision = static_cast<double>(score.true_positive) / static_cast<double>(score.predicted_count);
        score.false_rate = 1.0 - score.precision;
    }
    if (score.actual_count > 0) {
        score.recall = static_cast<double>(score.true_positive) / static_cast<double>(score.actual_count);
    }
    return score;
}

} // namespace kadoka::seismic
