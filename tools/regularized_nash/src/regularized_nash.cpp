#include "kadoka/regularized_nash/regularized_nash.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace kadoka::regularized_nash {

namespace {

/* {
  "責務": "有限でない値を入力から拒否する",
  "処理": ["値が有限かを調べ、有限でなければ例外を投げる"],
  "引数": {"value": "検査する値", "name": "エラー文に出す名前"},
  "戻り値": "なし（不正なら例外を投げる）"
} */
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限な値である必要があります");
    }
}

/* {
  "責務": "x * log(p) を、x=0 の項を0として計算する（0 log 0 の扱い）",
  "処理": ["x が0なら0を返す", "そうでなければ x * log(p) を返す"],
  "引数": {"weight": "係数 x", "probability": "対数をとる値 p（正）"},
  "戻り値": "x * log(p)、または x=0 の時0"
} */
double weighted_log(double weight, double probability) {
    if (weight == 0.0) {
        return 0.0;
    }
    return weight * std::log(probability);
}

} // namespace

/* {
  "責務": "行の二次元配列から検証付きの利得行列を作る",
  "処理": ["空でない長方形であることを確かめる", "すべての要素が有限であることを確かめる", "行優先に並べ替える"],
  "引数": {"rows": "各行の利得。全行の列数は同じであること"},
  "戻り値": "作った利得行列",
  "エラー": "空、長方形でない、非有限の値を含む場合は std::invalid_argument を投げる"
} */
PayoffMatrix PayoffMatrix::from_rows(const std::vector<std::vector<double>>& rows) {
    if (rows.empty() || rows.front().empty()) {
        throw std::invalid_argument("利得行列は1行1列以上が必要です");
    }
    PayoffMatrix matrix;
    matrix.rows = rows.size();
    matrix.cols = rows.front().size();
    matrix.values.reserve(matrix.rows * matrix.cols);
    for (const auto& row : rows) {
        if (row.size() != matrix.cols) {
            throw std::invalid_argument("利得行列の各行の列数が一致しません");
        }
        for (double value : row) {
            require_finite(value, "利得");
            matrix.values.push_back(value);
        }
    }
    return matrix;
}

/* {
  "責務": "指定した行と列の利得を返す",
  "引数": {"row": "行の添字（0始まり、rows未満）", "col": "列の添字（0始まり、cols未満）"},
  "戻り値": "利得 A[row][col]"
} */
double PayoffMatrix::at(std::size_t row, std::size_t col) const {
    if (row >= rows || col >= cols) {
        throw std::invalid_argument("利得行列の添字が範囲外です");
    }
    return values[row * cols + col];
}

/* {
  "責務": "方策が確率単体（非負で和が1）上にあるかを検査する",
  "処理": ["各要素が有限かつ0以上であることを確かめる", "和が1に近い（誤差1e-9以内）ことを確かめる"],
  "引数": {"policy": "検査する方策", "name": "エラー文に出す引数名"},
  "戻り値": "なし（不正なら例外を投げる）",
  "エラー": "不正な場合は std::invalid_argument を投げる"
} */
void require_simplex(std::span<const double> policy, const char* name) {
    if (policy.empty()) {
        throw std::invalid_argument(std::string(name) + " は空にできません");
    }
    double sum = 0.0;
    for (double value : policy) {
        require_finite(value, name);
        if (value < 0.0) {
            throw std::invalid_argument(std::string(name) + " は0以上である必要があります");
        }
        sum += value;
    }
    // 浮動小数点の丸めを許す許容誤差。
    if (std::fabs(sum - 1.0) > 1e-9) {
        throw std::invalid_argument(std::string(name) + " の和は1である必要があります");
    }
}

/* {
  "責務": "相手方策 y に対する自分の行動ごとの期待利得（行動価値）を計算する",
  "処理": ["y が列数と一致し確率単体にあることを確かめる", "q_i = sum_j A[i][j] * y[j] を計算する"],
  "引数": {"payoff": "利得行列", "opponent": "相手の方策"},
  "戻り値": "行動ごとの期待利得の列（長さは rows）",
  "エラー": "不正な入力は std::invalid_argument"
} */
std::vector<double> action_values(const PayoffMatrix& payoff, std::span<const double> opponent) {
    if (opponent.size() != payoff.cols) {
        throw std::invalid_argument("相手方策の長さが利得行列の列数と一致しません");
    }
    require_simplex(opponent, "相手方策");
    std::vector<double> values(payoff.rows, 0.0);
    for (std::size_t i = 0; i < payoff.rows; ++i) {
        double sum = 0.0;
        for (std::size_t j = 0; j < payoff.cols; ++j) {
            sum += payoff.at(i, j) * opponent[j];
        }
        values[i] = sum;
    }
    return values;
}

/* {
  "責務": "自分の方策 x と相手の方策 y の組に対する期待利得を計算する",
  "処理": ["x と y を検査する", "sum_i sum_j x[i] * A[i][j] * y[j] を計算する"],
  "引数": {"payoff": "利得行列", "policy": "自分の方策", "opponent": "相手の方策"},
  "戻り値": "期待利得 x^T A y",
  "エラー": "不正な入力は std::invalid_argument"
} */
double expected_payoff(const PayoffMatrix& payoff, std::span<const double> policy, std::span<const double> opponent) {
    if (policy.size() != payoff.rows) {
        throw std::invalid_argument("方策の長さが利得行列の行数と一致しません");
    }
    require_simplex(policy, "方策");
    const std::vector<double> values = action_values(payoff, opponent);
    double total = 0.0;
    for (std::size_t i = 0; i < payoff.rows; ++i) {
        total += policy[i] * values[i];
    }
    return total;
}

/* {
  "責務": "相手方策 y に対して自分が取れる最善（最良応答）の利得を返す",
  "処理": ["action_values で行動価値を求める", "その最大値を返す"],
  "引数": {"payoff": "利得行列", "opponent": "相手の方策"},
  "戻り値": "max_i sum_j A[i][j] * y[j]"
} */
double best_response_value(const PayoffMatrix& payoff, std::span<const double> opponent) {
    const std::vector<double> values = action_values(payoff, opponent);
    return *std::max_element(values.begin(), values.end());
}

/* {
  "責務": "相手の戦略 y に対する方策 x の搾取されやすさ（最良応答との差）を返す。y を既知の相手と見なした局所的な評価",
  "処理": ["最良応答の利得から x の期待利得を引く", "負になる丸め誤差は0に切り上げる"],
  "引数": {"payoff": "利得行列", "policy": "評価する方策 x", "opponent": "相手の方策 y"},
  "戻り値": "best_response_value(y) - x^T A y（0以上）"
} */
double exploitability_against(const PayoffMatrix& payoff, std::span<const double> policy,
                              std::span<const double> opponent) {
    const double gap = best_response_value(payoff, opponent) - expected_payoff(payoff, policy, opponent);
    return std::max(gap, 0.0);
}

/* {
  "責務": "方策 x の搾取可能性（相手が最良応答した時の損失）を返す。全相手方策の中での最悪",
  "処理": ["相手の純粋戦略ごとの利得 sum_i x[i] * A[i][j] を求める", "その最小値（相手の最良応答）を取り、ゲームの価値との差を返す"],
  "引数": {"payoff": "利得行列", "policy": "評価する方策 x", "game_value": "ゲームの価値（対称な零和ゲームは0）"},
  "戻り値": "game_value - min_j sum_i x[i] * A[i][j]。0に近いほど搾取されにくい",
  "補足": "負になる丸め誤差は0に切り上げる"
} */
double exploitability(const PayoffMatrix& payoff, std::span<const double> policy, double game_value) {
    if (policy.size() != payoff.rows) {
        throw std::invalid_argument("方策の長さが利得行列の行数と一致しません");
    }
    require_simplex(policy, "方策");
    require_finite(game_value, "ゲームの価値");
    double worst = std::numeric_limits<double>::infinity();
    for (std::size_t j = 0; j < payoff.cols; ++j) {
        double column = 0.0;
        for (std::size_t i = 0; i < payoff.rows; ++i) {
            column += policy[i] * payoff.at(i, j);
        }
        worst = std::min(worst, column);
    }
    return std::max(game_value - worst, 0.0);
}

/* {
  "責務": "正則化Nash更新の1ステップを計算する。現在の方策を参照方策へ引き寄せつつ、行動価値の高い行動へ確率を移す",
  "処理": [
    "τ = step_size * regularization を求め、0以上1以下を確かめる",
    "各行動 a について log w[a] = (1-τ) log x[a] + τ log ref[a] + step_size * q[a] を計算する（x[a]=0 の項は (1-τ)>0 の時に確率0になる）",
    "最大値を引いて指数をとり、和で割って正規化する"
  ],
  "引数": {
    "current": "現在の方策 x（確率単体）",
    "reference": "参照方策 ref（すべて正。確率単体）",
    "values": "行動価値 q（有限）",
    "step_size": "学習率（0より大きい）",
    "regularization": "正則化の強さ（0以上）"
  },
  "戻り値": "更新後の方策（確率単体）",
  "補足": "x' ∝ x^(1-τ) ref^τ exp(step_size * q) と同値。τ = 0 なら通常の乗法更新（mirror descent）、τ = 1 なら参照方策そのもの",
  "エラー": "不正な入力は std::invalid_argument"
} */
std::vector<double> regularized_nash_update(std::span<const double> current, std::span<const double> reference,
                                            std::span<const double> values, double step_size, double regularization) {
    if (current.size() != reference.size() || current.size() != values.size()) {
        throw std::invalid_argument("現在の方策・参照方策・行動価値の長さが一致しません");
    }
    require_simplex(current, "現在の方策");
    require_simplex(reference, "参照方策");
    for (double value : reference) {
        if (value <= 0.0) {
            throw std::invalid_argument("参照方策のすべての要素は正である必要があります");
        }
    }
    for (double value : values) {
        require_finite(value, "行動価値");
    }
    require_finite(step_size, "学習率");
    require_finite(regularization, "正則化の強さ");
    if (step_size <= 0.0) {
        throw std::invalid_argument("学習率は0より大きい必要があります");
    }
    if (regularization < 0.0) {
        throw std::invalid_argument("正則化の強さは0以上である必要があります");
    }
    const double tau = step_size * regularization;
    if (tau > 1.0) {
        throw std::invalid_argument("step_size * regularization は1以下である必要があります");
    }

    std::vector<double> logits(current.size(), 0.0);
    double max_logit = -std::numeric_limits<double>::infinity();
    for (std::size_t a = 0; a < current.size(); ++a) {
        const double logit =
            weighted_log(1.0 - tau, current[a]) + weighted_log(tau, reference[a]) + step_size * values[a];
        logits[a] = logit;
        max_logit = std::max(max_logit, logit);
    }
    std::vector<double> next(current.size(), 0.0);
    double sum = 0.0;
    for (std::size_t a = 0; a < current.size(); ++a) {
        next[a] = std::exp(logits[a] - max_logit);
        sum += next[a];
    }
    for (double& value : next) {
        value /= sum;
    }
    return next;
}

/* {
  "責務": "自己対戦（相手も同じ方策 x）で正則化Nash更新を反復し、搾取可能性が tolerance 以下になるか反復上限まで続ける",
  "処理": [
    "オプションと入力を検査する",
    "初期方策の搾取可能性を履歴に入れる。tolerance 以下なら即収束とする",
    "各反復で q = A x を求め、regularized_nash_update で方策を更新し、搾取可能性を履歴に追加する",
    "収束した時点または反復上限で止める"
  ],
  "引数": {
    "payoff": "利得行列（行と列は同じ行動集合の対称ゲームを想定）",
    "reference": "参照方策 ref（すべて正）",
    "initial": "初期方策",
    "options": "学習率・正則化・反復上限・収束判定・ゲームの価値"
  },
  "戻り値": "RegularizedNashResult",
  "補足": "相手を別の方策に固定して学習する場合は regularized_nash_update を呼び出し側で繰り返す",
  "エラー": "不正な入力・オプションは std::invalid_argument"
} */
RegularizedNashResult run_self_play(const PayoffMatrix& payoff, std::span<const double> reference,
                                    std::span<const double> initial, const RegularizedNashOptions& options) {
    if (payoff.rows != payoff.cols) {
        throw std::invalid_argument("自己対戦は行と列が同じ行動集合の正方行列が必要です");
    }
    if (reference.size() != payoff.rows || initial.size() != payoff.rows) {
        throw std::invalid_argument("参照方策と初期方策の長さは利得行列の大きさと一致する必要があります");
    }
    require_finite(options.tolerance, "収束判定");
    require_finite(options.game_value, "ゲームの価値");
    require_finite(options.step_size, "学習率");
    require_finite(options.regularization, "正則化の強さ");
    if (options.tolerance < 0.0) {
        throw std::invalid_argument("収束判定は0以上である必要があります");
    }
    // 初期方策が収束済みでも不正なオプションを通さないため、ループの前にも検査する。
    if (options.step_size <= 0.0 || options.regularization < 0.0 || options.step_size * options.regularization > 1.0) {
        throw std::invalid_argument("学習率・正則化の組み合わせが不正です");
    }
    require_simplex(initial, "初期方策");
    require_simplex(reference, "参照方策");

    RegularizedNashResult result;
    result.policy.assign(initial.begin(), initial.end());
    result.exploitability = exploitability(payoff, result.policy, options.game_value);
    result.history.push_back(result.exploitability);
    result.converged = result.exploitability <= options.tolerance;

    while (!result.converged && result.iterations < options.max_iterations) {
        // 自己対戦なので相手の方策は現在の方策そのもの。
        const std::vector<double> values = action_values(payoff, result.policy);
        result.policy =
            regularized_nash_update(result.policy, reference, values, options.step_size, options.regularization);
        ++result.iterations;
        result.exploitability = exploitability(payoff, result.policy, options.game_value);
        result.history.push_back(result.exploitability);
        result.converged = result.exploitability <= options.tolerance;
    }
    return result;
}

} // namespace kadoka::regularized_nash
