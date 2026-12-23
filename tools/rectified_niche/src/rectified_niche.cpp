#include "kadoka/niche/rectified_niche.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::niche {

namespace {

/*
{
  "責務": {
    "kProbabilityTolerance": "確率の合計と非負性を検査する許容誤差（Issue #240 では未指定。単精度の丸めを避ける余裕として 1e-9 を置いた）"
  }
}
*/
constexpr double kProbabilityTolerance = 1e-9;

/*
{
  "責務": {
    "kSimplexEpsilon": "単体法で係数の正負を判定する許容誤差（Issue #240 では未指定。既存の rating_store の 1e-12 と同じ桁にした）"
  }
}
*/
constexpr double kSimplexEpsilon = 1e-12;

/*
{
  "責務": {
    "kMaxSimplexPivots": "単体法の枢軸操作の上限。Bland 則では有限回で止まるため、超えたら不具合として例外にする（Issue #240 では未指定の安全上限）"
  }
}
*/
constexpr std::size_t kMaxSimplexPivots = 1000000;

/*
{
  "責務": {
    "check_finite_range": "値が有限かつ [-1, 1] 内か検査する"
  },
  "引数": {
    "value": "検査する利得",
    "name": "エラー文に出す位置の説明"
  },
  "エラー": {
    "std::invalid_argument": "有限でない、または範囲外のとき"
  }
}
*/
void check_finite_range(double value, const std::string& name) {
    if (!std::isfinite(value) || value < -1.0 - kAntisymmetryTolerance || value > 1.0 + kAntisymmetryTolerance) {
        throw std::invalid_argument("利得は有限で [-1, 1] の範囲にしてください: " + name);
    }
}

/*
{
  "責務": {
    "pivot_tableau": "単体法の表で指定の行と列を枢軸にして掃き出す"
  },
  "処理": [
    "枢軸行を枢軸要素で割って 1 にする",
    "他の行（目的関数行を含む）から枢軸列の係数を消す"
  ],
  "引数": {
    "tableau": "単体法の表（最後の行が目的関数行）",
    "row": "枢軸行",
    "column": "枢軸列"
  },
  "副作用": "tableau を書き換える"
}
*/
void pivot_tableau(std::vector<std::vector<double>>& tableau, std::size_t row, std::size_t column) {
    const double pivot = tableau[row][column];
    for (double& value : tableau[row]) {
        value /= pivot;
    }
    for (std::size_t r = 0; r < tableau.size(); ++r) {
        if (r == row) {
            continue;
        }
        const double factor = tableau[r][column];
        if (factor == 0.0) {
            continue;
        }
        for (std::size_t k = 0; k < tableau[r].size(); ++k) {
            tableau[r][k] -= factor * tableau[row][k];
        }
    }
}

} // namespace

/*
{
  "責務": {
    "validate_payoff_matrix": "利得行列が正方・有限・[-1, 1]・反対称であることを検査する"
  },
  "処理": [
    "空でないことと、各行の長さが行数と一致することを検査する",
    "各要素を check_finite_range で検査する",
    "対角は 0、[i][j] と [j][i] の和は 0 を許容誤差で検査する"
  ],
  "引数": {
    "payoff": "検査する利得行列"
  },
  "エラー": {
    "std::invalid_argument": "空・非正方・非有限・範囲外・非反対称のとき"
  }
}
*/
void validate_payoff_matrix(const PayoffMatrix& payoff) {
    if (payoff.empty()) {
        throw std::invalid_argument("利得行列は1行以上にしてください");
    }
    const std::size_t n = payoff.size();
    for (std::size_t i = 0; i < n; ++i) {
        if (payoff[i].size() != n) {
            throw std::invalid_argument("利得行列は正方にしてください: 行 " + std::to_string(i));
        }
        for (std::size_t j = 0; j < n; ++j) {
            check_finite_range(payoff[i][j], std::to_string(i) + "," + std::to_string(j));
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (std::abs(payoff[i][i]) > kAntisymmetryTolerance) {
            throw std::invalid_argument("利得行列の対角は 0 にしてください: " + std::to_string(i));
        }
        for (std::size_t j = i + 1; j < n; ++j) {
            if (std::abs(payoff[i][j] + payoff[j][i]) > kAntisymmetryTolerance) {
                throw std::invalid_argument("利得行列は反対称にしてください: " + std::to_string(i) + "," +
                                            std::to_string(j));
            }
        }
    }
}

/*
{
  "責務": {
    "solve_symmetric_nash": "対称ゼロ和ゲームの最適混合戦略を単体法（Bland 則）で求める"
  },
  "処理": [
    "validate_payoff_matrix で入力を検査する",
    "B = A + 2 を正値の行列とし、B y <= 1, y >= 0 で sum(y) を最大化する線形計画の表を作る",
    "Bland 則で枢軸を選び、最適になるまで掃き出す",
    "sum(y) で割って混合戦略にし、非負性の丸め誤差を除く",
    "最善応答の利得から exploitability を求める"
  ],
  "引数": {
    "payoff": "反対称の利得行列"
  },
  "戻り値": {
    "NashResult": "混合戦略と exploitability"
  },
  "エラー": {
    "std::invalid_argument": "利得行列が条件を満たさないとき",
    "std::runtime_error": "枢軸操作が上限を超えたとき、または解が退化したとき"
  }
}
*/
NashResult solve_symmetric_nash(const PayoffMatrix& payoff) {
    validate_payoff_matrix(payoff);
    const std::size_t n = payoff.size();
    const std::size_t columns = n + n + 1; // 変数 y、スラック、右辺

    // 表の各行は制約 i、最後の行は目的関数（sum(y) の最大化）。
    std::vector<std::vector<double>> tableau(n + 1, std::vector<double>(columns, 0.0));
    std::vector<std::size_t> basis(n);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            tableau[i][j] = payoff[i][j] + 2.0;
        }
        tableau[i][n + i] = 1.0;
        tableau[i][columns - 1] = 1.0;
        basis[i] = n + i;
    }
    for (std::size_t j = 0; j < n; ++j) {
        tableau[n][j] = -1.0;
    }

    std::size_t pivots = 0;
    while (true) {
        // Bland 則: 負の被約費用のうち添字が最小の列を選ぶ。
        std::size_t enter = columns - 1;
        for (std::size_t j = 0; j + 1 < columns; ++j) {
            if (tableau[n][j] < -kSimplexEpsilon) {
                enter = j;
                break;
            }
        }
        if (enter == columns - 1) {
            break;
        }
        // 最小比の行を選ぶ。同率は基底の添字が小さい行を選ぶ。
        std::size_t leave = n;
        double best_ratio = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            if (tableau[i][enter] <= kSimplexEpsilon) {
                continue;
            }
            const double ratio = tableau[i][columns - 1] / tableau[i][enter];
            if (leave == n || ratio < best_ratio - kSimplexEpsilon ||
                (std::abs(ratio - best_ratio) <= kSimplexEpsilon && basis[i] < basis[leave])) {
                leave = i;
                best_ratio = ratio;
            }
        }
        if (leave == n) {
            throw std::runtime_error("単体法の線形計画が非有界になりました（不具合の可能性）");
        }
        pivot_tableau(tableau, leave, enter);
        basis[leave] = enter;
        ++pivots;
        if (pivots > kMaxSimplexPivots) {
            throw std::runtime_error("単体法の枢軸操作が上限を超えました");
        }
    }

    std::vector<double> y(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        if (basis[i] < n) {
            y[basis[i]] = tableau[i][columns - 1];
        }
    }
    double total = 0.0;
    for (double value : y) {
        total += value;
    }
    if (!(total > kSimplexEpsilon)) {
        throw std::runtime_error("単体法の解が退化しました（不具合の可能性）");
    }

    NashResult result;
    result.strategy.resize(n);
    double normalized_total = 0.0;
    for (std::size_t j = 0; j < n; ++j) {
        // 丸めで生じた負の微小値は 0 に戻す。
        result.strategy[j] = std::max(0.0, y[j] / total);
        normalized_total += result.strategy[j];
    }
    for (double& value : result.strategy) {
        value /= normalized_total;
    }

    double worst = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < n; ++i) {
        double payoff_against = 0.0;
        for (std::size_t j = 0; j < n; ++j) {
            payoff_against += payoff[i][j] * result.strategy[j];
        }
        worst = std::max(worst, payoff_against);
    }
    result.exploitability = std::max(0.0, worst);
    return result;
}

/*
{
  "責務": {
    "detect_cycles": "勝ち負けの有向グラフの強連結成分から非推移的な循環を検出する"
  },
  "処理": [
    "margin の有効性と利得行列を検査する",
    "利得が margin を超える向きに辺を張る",
    "Warshall 法で到達可能性の閉包を作る",
    "相互に到達できる戦略を1つの成分にまとめ、2 体以上の成分を循環として報告する"
  ],
  "引数": {
    "payoff": "反対称の利得行列",
    "margin": "勝ちとみなす利得の下限。0 以上の有限値"
  },
  "戻り値": {
    "CycleReport": "循環の成分と有無"
  },
  "エラー": {
    "std::invalid_argument": "利得行列が不正、または margin が負・非有限のとき"
  }
}
*/
CycleReport detect_cycles(const PayoffMatrix& payoff, double margin) {
    validate_payoff_matrix(payoff);
    if (!std::isfinite(margin) || margin < 0.0) {
        throw std::invalid_argument("margin は 0 以上の有限値にしてください");
    }
    const std::size_t n = payoff.size();
    std::vector<std::vector<bool>> reach(n, std::vector<bool>(n, false));
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            reach[i][j] = payoff[i][j] > margin;
        }
    }
    // Warshall 法。中継点 k を経由して到達できる組を加える。
    for (std::size_t k = 0; k < n; ++k) {
        for (std::size_t i = 0; i < n; ++i) {
            if (!reach[i][k]) {
                continue;
            }
            for (std::size_t j = 0; j < n; ++j) {
                if (reach[k][j]) {
                    reach[i][j] = true;
                }
            }
        }
    }

    CycleReport report;
    std::vector<bool> assigned(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        if (assigned[i]) {
            continue;
        }
        // i と相互に到達できる戦略を1つの強連結成分にする。
        std::vector<std::size_t> group;
        for (std::size_t j = 0; j < n; ++j) {
            if (j == i || (reach[i][j] && reach[j][i])) {
                group.push_back(j);
                assigned[j] = true;
            }
        }
        if (group.size() >= 2) {
            report.cyclic_groups.push_back(std::move(group));
        }
    }
    report.has_non_transitive_cycle = !report.cyclic_groups.empty();
    return report;
}

/*
{
  "責務": {
    "rectified_niche_weights": "対象戦略を負かす population 戦略の Nash 重みを正規化した rectified 分布を作る"
  },
  "処理": [
    "nash の大きさ、非負性、合計 1 を検査する",
    "target の範囲を検査する",
    "各戦略 j について nash[j] * max(0, payoff[j][target]) を計算する",
    "合計で割って確率分布にする。合計が 0 なら nullopt を返す"
  ],
  "引数": {
    "nash": "population 上の混合戦略（合計 1）",
    "payoff": "反対称の利得行列",
    "target": "ニッチを作る対象の戦略 index"
  },
  "戻り値": {
    "std::optional<std::vector<double>>": "rectified 分布。対象を負かす Nash 支持が無いとき nullopt"
  },
  "エラー": {
    "std::invalid_argument": "nash が行列と大きさ違い、負・非有限・合計が 1 でない、または target が範囲外のとき"
  },
  "補足": [
    "Balduzzi ら（2019）の Rectified Nash の考え方を、本文の要求に合わせて単純化した定義である"
  ]
}
*/
std::optional<std::vector<double>> rectified_niche_weights(const std::vector<double>& nash, const PayoffMatrix& payoff,
                                                           std::size_t target) {
    validate_payoff_matrix(payoff);
    const std::size_t n = payoff.size();
    if (nash.size() != n) {
        throw std::invalid_argument("nash の大きさは利得行列と同じにしてください");
    }
    if (target >= n) {
        throw std::invalid_argument("target が範囲外です");
    }
    double nash_total = 0.0;
    for (double value : nash) {
        if (!std::isfinite(value) || value < 0.0) {
            throw std::invalid_argument("nash は非負の有限値にしてください");
        }
        nash_total += value;
    }
    if (std::abs(nash_total - 1.0) > kProbabilityTolerance) {
        throw std::invalid_argument("nash の合計は 1 にしてください");
    }

    std::vector<double> weights(n, 0.0);
    double total = 0.0;
    for (std::size_t j = 0; j < n; ++j) {
        // j が target に勝つ（利得が正）場合だけ、その Nash 重みを残す。
        weights[j] = nash[j] * std::max(0.0, payoff[j][target]);
        total += weights[j];
    }
    if (!(total > 0.0)) {
        return std::nullopt;
    }
    for (double& value : weights) {
        value /= total;
    }
    return weights;
}

/*
{
  "責務": {
    "select_niche_champion": "ニッチの分布に対して期待利得が最大の候補を選ぶ"
  },
  "処理": [
    "候補が空でないこと、行の長さ、重みの非負性と合計 1 を検査する",
    "候補ごとに sum_j w_j * candidate_payoffs[c][j] を計算する",
    "最大値の候補を選ぶ。同点なら候補 index が小さい方を選ぶ"
  ],
  "引数": {
    "niche_target": "ニッチを作った戦略 index（結果に写すだけで計算には使わない）",
    "weights": "rectified 分布（合計 1、非負）",
    "candidate_payoffs": "候補 x population の利得。各行は population の長さと同じ"
  },
  "戻り値": {
    "NicheChampion": "選ばれた候補と期待利得"
  },
  "エラー": {
    "std::invalid_argument": "候補が空、行の長さが不一致、重みが不正、または利得が不正なとき"
  }
}
*/
NicheChampion select_niche_champion(std::size_t niche_target, const std::vector<double>& weights,
                                    const PayoffMatrix& candidate_payoffs) {
    if (candidate_payoffs.empty()) {
        throw std::invalid_argument("候補は1体以上にしてください");
    }
    if (weights.empty()) {
        throw std::invalid_argument("重みは1つ以上にしてください");
    }
    double weight_total = 0.0;
    for (double value : weights) {
        if (!std::isfinite(value) || value < 0.0) {
            throw std::invalid_argument("重みは非負の有限値にしてください");
        }
        weight_total += value;
    }
    if (std::abs(weight_total - 1.0) > kProbabilityTolerance) {
        throw std::invalid_argument("重みの合計は 1 にしてください");
    }

    NicheChampion champion;
    champion.niche_target = niche_target;
    for (std::size_t c = 0; c < candidate_payoffs.size(); ++c) {
        if (candidate_payoffs[c].size() != weights.size()) {
            throw std::invalid_argument("候補の利得の長さは重みと同じにしてください: 候補 " + std::to_string(c));
        }
        double expected = 0.0;
        for (std::size_t j = 0; j < weights.size(); ++j) {
            check_finite_range(candidate_payoffs[c][j], std::to_string(c) + "," + std::to_string(j));
            expected += weights[j] * candidate_payoffs[c][j];
        }
        // 厳密な大小だけで更新するため、同点では先に見た（index の小さい）候補が残る。
        if (c == 0 || expected > champion.expected_payoff) {
            champion.candidate = c;
            champion.expected_payoff = expected;
        }
    }
    return champion;
}

/*
{
  "責務": {
    "add_to_hall_of_fame": "ニッチの champion を殿堂（Hall of Fame）へ重複なく追加する"
  },
  "処理": [
    "既存の殿堂の順序を保つ",
    "champions を順に見て、殿堂に無い index だけを末尾へ追加する"
  ],
  "引数": {
    "hall": "既存の殿堂の戦略 index",
    "champions": "追加候補の戦略 index"
  },
  "戻り値": {
    "std::vector<std::size_t>": "追加後の殿堂。重複は含まない"
  }
}
*/
std::vector<std::size_t> add_to_hall_of_fame(std::vector<std::size_t> hall, const std::vector<std::size_t>& champions) {
    for (std::size_t champion : champions) {
        if (std::find(hall.begin(), hall.end(), champion) == hall.end()) {
            hall.push_back(champion);
        }
    }
    return hall;
}

} // namespace kadoka::niche
