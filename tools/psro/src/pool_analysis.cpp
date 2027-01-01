#include "kadoka/psro/pool_analysis.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace kadoka::psro {

namespace {

/* {
  "責務": {
    "kTolerance": "勝率の相補関係・対角・境界比較に使う許容誤差"
  },
  "補足": "浮動小数の丸め誤差だけを吸収する値"
} */
constexpr double kTolerance = 1e-9;

/* {
  "責務": {
    "require": "条件が偽なら引数エラーを送出する"
  },
  "処理": [
    "条件を検査し、偽なら std::invalid_argument を投げる"
  ],
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "条件が偽なら std::invalid_argument"
  ]
} */
void require(const bool condition, const char* message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {
  "責務": {
    "is_rate": "値が0以上1以下の有限な勝率かを判定する"
  },
  "処理": [
    "有限性と範囲を確認する"
  ],
  "引数": {
    "value": "判定する値"
  },
  "戻り値": {
    "ok": "勝率として有効ならtrue"
  },
  "副作用": [],
  "エラー": []
} */
bool is_rate(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": {
    "validate_threshold": "0以上1以下の有限な閾値を検証する"
  },
  "処理": [
    "有限性と範囲を確認する"
  ],
  "引数": {
    "value": "検証する閾値",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "範囲外なら std::invalid_argument"
  ]
} */
void validate_threshold(const double value, const char* message) {
    require(is_rate(value), message);
}

} /* namespace */

WinRateMatrix::WinRateMatrix(const std::vector<std::vector<double>>& rates) : size_(rates.size()) {
    require(size_ > 0, "勝率行列は1つ以上の AI を含む必要があります");
    values_.reserve(size_ * size_);
    for (const auto& row : rates) {
        require(row.size() == size_, "勝率行列は正方でなければなりません");
        for (const double value : row) {
            require(is_rate(value), "勝率は0以上1以下の有限値でなければなりません");
            values_.push_back(value);
        }
    }
    for (std::size_t i = 0; i < size_; ++i) {
        require(std::abs(at(i, i) - 0.5) <= kTolerance, "対角の勝率は0.5でなければなりません");
        for (std::size_t j = i + 1; j < size_; ++j)
            require(std::abs(at(i, j) + at(j, i) - 1.0) <= kTolerance,
                    "勝率は rate(i, j) + rate(j, i) = 1 を満たす必要があります");
    }
}

std::size_t WinRateMatrix::size() const {
    return size_;
}

double WinRateMatrix::at(const std::size_t row, const std::size_t column) const {
    if (row >= size_ || column >= size_)
        throw std::out_of_range("勝率行列の番号が範囲外です");
    return values_[row * size_ + column];
}

MetaSolution solve_meta_strategy(const WinRateMatrix& matrix, const std::size_t iterations) {
    require(iterations > 0, "反復回数は1以上が必要です");
    const std::size_t n = matrix.size();
    /* 両者とも初手は0番とし、経験分布を1件ずつ増やす。 */
    std::vector<double> row_counts(n, 0.0);
    std::vector<double> col_counts(n, 0.0);
    row_counts[0] = 1.0;
    col_counts[0] = 1.0;
    for (std::size_t step = 0; step < iterations; ++step) {
        /* 両者は同時に、相手の経験分布への最善応手を選ぶ（同点は番号の小さい方）。 */
        std::size_t best_row = 0;
        double best_row_value = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < n; ++i) {
            double value = 0.0;
            for (std::size_t j = 0; j < n; ++j)
                value += (matrix.at(i, j) - 0.5) * col_counts[j];
            if (value > best_row_value) {
                best_row_value = value;
                best_row = i;
            }
        }
        std::size_t best_col = 0;
        double best_col_value = std::numeric_limits<double>::infinity();
        for (std::size_t j = 0; j < n; ++j) {
            double value = 0.0;
            for (std::size_t i = 0; i < n; ++i)
                value += (matrix.at(i, j) - 0.5) * row_counts[i];
            if (value < best_col_value) {
                best_col_value = value;
                best_col = j;
            }
        }
        row_counts[best_row] += 1.0;
        col_counts[best_col] += 1.0;
    }

    const double total = std::accumulate(row_counts.begin(), row_counts.end(), 0.0);
    std::vector<double> row_mix(n);
    std::vector<double> col_mix(n);
    for (std::size_t k = 0; k < n; ++k) {
        row_mix[k] = row_counts[k] / total;
        col_mix[k] = col_counts[k] / total;
    }

    /* 下界: 行の平均戦略が相手のどの純戦略に対しても保証する値の最小。 */
    double lower = std::numeric_limits<double>::infinity();
    for (std::size_t j = 0; j < n; ++j) {
        double value = 0.0;
        for (std::size_t i = 0; i < n; ++i)
            value += row_mix[i] * (matrix.at(i, j) - 0.5);
        lower = std::min(lower, value);
    }
    /* 上界: 列の平均戦略に対して行が得られる最大値。 */
    double upper = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < n; ++i) {
        double value = 0.0;
        for (std::size_t j = 0; j < n; ++j)
            value += (matrix.at(i, j) - 0.5) * col_mix[j];
        upper = std::max(upper, value);
    }

    MetaSolution solution;
    solution.weights = std::move(row_mix);
    solution.value_lower = lower;
    solution.value_upper = upper;
    solution.gap = upper - lower;
    return solution;
}

std::vector<double> normalize_weights(const WinRateMatrix& matrix, const std::vector<double>& weights) {
    require(weights.size() == matrix.size(), "重みの数は AI の数と一致する必要があります");
    double sum = 0.0;
    for (const double weight : weights) {
        require(std::isfinite(weight) && weight >= 0.0, "重みは0以上の有限値でなければなりません");
        sum += weight;
    }
    require(sum > 0.0, "重みの合計は0より大きい必要があります");
    std::vector<double> normalized(weights.size());
    for (std::size_t i = 0; i < weights.size(); ++i)
        normalized[i] = weights[i] / sum;
    return normalized;
}

double exploitability(const WinRateMatrix& matrix, const std::vector<double>& weights) {
    const std::vector<double> mix = normalize_weights(matrix, weights);
    double worst = -std::numeric_limits<double>::infinity();
    for (std::size_t j = 0; j < matrix.size(); ++j) {
        double rate = 0.0;
        for (std::size_t i = 0; i < matrix.size(); ++i)
            rate += mix[i] * matrix.at(i, j);
        worst = std::max(worst, 0.5 - rate);
    }
    return worst;
}

std::vector<ResponseTarget> response_targets(const WinRateMatrix& matrix, const std::vector<double>& weights,
                                             const std::size_t count) {
    require(count > 0, "返す件数は1以上が必要です");
    const std::vector<double> mix = normalize_weights(matrix, weights);
    const std::size_t n = matrix.size();
    std::vector<ResponseTarget> all(n);
    for (std::size_t j = 0; j < n; ++j) {
        double rate = 0.0;
        for (std::size_t i = 0; i < n; ++i)
            rate += mix[i] * matrix.at(i, j);
        all[j] = ResponseTarget{j, rate};
    }
    std::stable_sort(all.begin(), all.end(), [](const ResponseTarget& lhs, const ResponseTarget& rhs) {
        return lhs.mixture_win_rate < rhs.mixture_win_rate;
    });
    all.resize(std::min(count, n));
    return all;
}

std::vector<std::size_t> redundancy_representatives(const WinRateMatrix& matrix, const double threshold) {
    validate_threshold(threshold, "閾値は0以上1以下の有限値でなければなりません");
    const std::size_t n = matrix.size();
    std::vector<std::size_t> representatives(n);
    for (std::size_t i = 0; i < n; ++i) {
        representatives[i] = i;
        for (std::size_t k = 0; k < i; ++k) {
            if (representatives[k] != k)
                continue;
            /* 2者を除いた相手への勝率差の最大を、プロファイルの距離とする。 */
            bool compared = false;
            double distance = 0.0;
            for (std::size_t j = 0; j < n; ++j) {
                if (j == i || j == k)
                    continue;
                compared = true;
                distance = std::max(distance, std::abs(matrix.at(i, j) - matrix.at(k, j)));
            }
            if (compared && distance <= threshold) {
                representatives[i] = k;
                break;
            }
        }
    }
    return representatives;
}

std::vector<std::size_t> hall_of_fame(const WinRateMatrix& matrix, const std::size_t size) {
    require(size > 0, "選ぶ件数は1以上が必要です");
    const std::size_t n = matrix.size();
    std::vector<bool> covered(n, false);
    std::vector<bool> chosen(n, false);
    std::vector<std::size_t> members;
    while (members.size() < std::min(size, n)) {
        std::size_t best = n;
        std::size_t best_gain = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (chosen[i])
                continue;
            std::size_t gain = 0;
            for (std::size_t j = 0; j < n; ++j)
                if (!covered[j] && matrix.at(i, j) > 0.5)
                    ++gain;
            if (gain > best_gain) {
                best_gain = gain;
                best = i;
            }
        }
        /* 新たに負かせる相手がいなければ、選ぶ件数に満たなくても止める。 */
        if (best == n)
            break;
        chosen[best] = true;
        members.push_back(best);
        for (std::size_t j = 0; j < n; ++j)
            if (matrix.at(best, j) > 0.5)
                covered[j] = true;
    }
    return members;
}

std::vector<SpecialistCandidate> specialist_candidates(const WinRateMatrix& matrix, const std::vector<double>& weights,
                                                       const double margin) {
    require(std::isfinite(margin) && margin >= 0.0 && margin <= 0.5,
            "margin は0以上0.5以下の有限値でなければなりません");
    const std::vector<double> mix = normalize_weights(matrix, weights);
    const std::size_t n = matrix.size();
    /* 混合戦略が勝ち越せない相手（苦手な相手）を求める。 */
    std::vector<bool> hard(n, false);
    std::size_t hard_count = 0;
    for (std::size_t j = 0; j < n; ++j) {
        double rate = 0.0;
        for (std::size_t i = 0; i < n; ++i)
            rate += mix[i] * matrix.at(i, j);
        hard[j] = rate < 0.5 - kTolerance;
        if (hard[j])
            ++hard_count;
    }
    std::vector<SpecialistCandidate> candidates;
    for (std::size_t i = 0; i < n; ++i) {
        double total = 0.0;
        std::size_t niche = 0;
        for (std::size_t j = 0; j < n; ++j) {
            total += matrix.at(i, j);
            if (hard[j] && matrix.at(i, j) >= 0.5 + margin - kTolerance)
                ++niche;
        }
        const double overall = total / static_cast<double>(n);
        if (niche > 0 && overall < 0.5 - kTolerance)
            candidates.push_back(SpecialistCandidate{i, niche, hard_count, overall});
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const SpecialistCandidate& lhs, const SpecialistCandidate& rhs) {
                         if (lhs.niche_size != rhs.niche_size)
                             return lhs.niche_size > rhs.niche_size;
                         return lhs.overall_win_rate < rhs.overall_win_rate;
                     });
    return candidates;
}

/* {
  "責務": {
    "build_win_rate_matrix": "組ごとの対局集計から総当たり勝率行列を作る"
  },
  "処理": [
    "AI 数が1以上かを検証する",
    "各集計の番号が範囲内かつ同一でないか、組が重複していないかを検証する",
    "各組の対局数が1以上かを検証し、勝率を (勝ち + 0.5 * 引き分け) / 合計 で求める",
    "集計されなかった組があれば拒否する",
    "対角0.5を入れ、WinRateMatrix の検証を通して返す"
  ],
  "引数": {
    "size": "Pool の AI の数",
    "tallies": "組ごとの対局集計"
  },
  "戻り値": {
    "matrix": "作成した総当たり勝率行列"
  },
  "副作用": [],
  "エラー": [
    "条件を満たさなければ std::invalid_argument"
  ],
  "補足": "未対局の組は仕様未定のため拒否する（仕様不足）"
} */
WinRateMatrix build_win_rate_matrix(const std::size_t size, const std::vector<PairTally>& tallies) {
    require(size >= 1, "AI の数は1以上");

    // 組（番号の小さい方, 大きい方）ごとに集計済みかを記録する
    std::vector<std::vector<bool>> seen(size, std::vector<bool>(size, false));
    std::vector<std::vector<double>> rates(size, std::vector<double>(size, 0.5));

    for (const PairTally& tally : tallies) {
        require(tally.first < size && tally.second < size, "対局集計の番号が範囲外");
        require(tally.first != tally.second, "同一AI同士の対局集計は不可");

        const std::size_t low = std::min(tally.first, tally.second);
        const std::size_t high = std::max(tally.first, tally.second);
        require(!seen[low][high], "同じ組の対局集計が重複");
        seen[low][high] = true;

        const std::size_t total = tally.first_wins + tally.draws + tally.second_wins;
        require(total >= 1, "対局数0の組は拒否する（仕様不足）");

        const double denominator = static_cast<double>(total);
        const double first_rate =
            (static_cast<double>(tally.first_wins) + 0.5 * static_cast<double>(tally.draws)) / denominator;
        const double second_rate =
            (static_cast<double>(tally.second_wins) + 0.5 * static_cast<double>(tally.draws)) / denominator;

        rates[tally.first][tally.second] = first_rate;
        rates[tally.second][tally.first] = second_rate;
    }

    for (std::size_t low = 0; low < size; ++low) {
        for (std::size_t high = low + 1; high < size; ++high) {
            require(seen[low][high], "集計されていない組がある（未対局は仕様不足）");
        }
    }

    return WinRateMatrix(rates);
}

/* {
  "責務": {
    "assign_match_pairs": "混合戦略の重みと対局数から、次に対局させる組の優先順位を決める"
  },
  "処理": [
    "重みを normalize_weights で検証して正規化する",
    "集計を無順序の組に写し、範囲・同一AI・重複を検証する。載っていない組は対局数0とする",
    "全ての組（i < j）の優先度を w_i × w_j ÷ (対局数 + 1) で計算する",
    "優先度の降順、同点は first、second の昇順で並べ、先頭 count 件を返す"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "weights": "混合戦略の重み",
    "tallies": "対局済みの組の集計",
    "count": "返す件数（1以上）"
  },
  "戻り値": {
    "assignments": "優先順位の高い順の組の一覧"
  },
  "副作用": [],
  "エラー": [
    "count が0、集計の番号が範囲外・同一AI同士・重複なら std::invalid_argument"
  ],
  "補足": "結果は決定的。勝率行列は AI の数の確認と重みの検証に使う"
} */
std::vector<MatchAssignment> assign_match_pairs(const WinRateMatrix& matrix, const std::vector<double>& weights,
                                                const std::vector<PairTally>& tallies, std::size_t count) {
    require(count > 0, "count は1以上でなければなりません");
    const std::vector<double> mix = normalize_weights(matrix, weights);
    const std::size_t n = matrix.size();
    /* 組ごとの対局数（first < second の無順序の組）を保持する。 */
    std::vector<std::size_t> games(n * n, 0);
    std::vector<bool> seen(n * n, false);
    for (const PairTally& tally : tallies) {
        require(tally.first < n && tally.second < n, "集計の AI の番号が範囲外です");
        require(tally.first != tally.second, "集計は同一 AI 同士を含めません");
        const std::size_t lo = std::min(tally.first, tally.second);
        const std::size_t hi = std::max(tally.first, tally.second);
        require(!seen[lo * n + hi], "同じ組が2回以上集計されています");
        seen[lo * n + hi] = true;
        games[lo * n + hi] = tally.first_wins + tally.draws + tally.second_wins;
    }
    std::vector<MatchAssignment> pairs;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            const double priority = mix[i] * mix[j] / (static_cast<double>(games[i * n + j]) + 1.0);
            pairs.push_back(MatchAssignment{i, j, priority});
        }
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const MatchAssignment& lhs, const MatchAssignment& rhs) {
        if (lhs.priority != rhs.priority)
            return lhs.priority > rhs.priority;
        if (lhs.first != rhs.first)
            return lhs.first < rhs.first;
        return lhs.second < rhs.second;
    });
    if (pairs.size() > count)
        pairs.resize(count);
    return pairs;
}

} /* namespace kadoka::psro */
