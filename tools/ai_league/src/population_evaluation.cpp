#include "kadoka/league/population_evaluation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::league {
namespace {

/* 単体法の既約費用の判定に使う許容誤差 */
constexpr double kSimplexTolerance = 1e-12;

/* 単体法の反復の上限。Bland の規則では有限回で終わるため、超えた場合は数値的な異常として扱う */
constexpr std::size_t kSimplexIterationLimit = 1000000;

/* 集団寄与を正とみなす下限。これ以下の正の値は数値誤差として 0 に扱う */
constexpr double kContributionTolerance = 1e-9;

/* {
  "責務": "[solve_symmetric_nash: 対称ゼロ和ゲームの利得行列から Nash 均衡の重みを単体法で求める]",
  "処理": [
    "利得に定数を足して全要素を1以上にする（均衡の重みは変わらず、値だけ定数分ずれる）",
    "max 1·w subject to B·w <= 1, w >= 0 を Bland 規則の単体法で解く",
    "w を合計で割って確率の重みに直す"
  ],
  "引数": { "payoff": "正方行列。行の個体が列の個体へ与える利得で、payoff[i][j] = -payoff[j][i] を満たす" },
  "戻り値": { "weights": "非負で合計1の Nash 均衡の重み" },
  "エラー": { "std::runtime_error": "反復上限に達した、または解が有限でない" },
  "補足": [
    "利得行列が反対称なので、列側の最適戦略は行側の最適戦略にもなる",
    "全要素が 0 の場合は均衡の重みが一意に定まらない。単体法は決まった順で基底を選ぶため、その結果を返す"
  ]
} */
std::vector<double> solve_symmetric_nash(const std::vector<std::vector<double>>& payoff) {
    const std::size_t size = payoff.size();
    if (size == 0)
        return {};
    if (size == 1)
        return {1.0};

    double minimum = std::numeric_limits<double>::infinity();
    for (const std::vector<double>& row : payoff) {
        for (const double value : row)
            minimum = std::min(minimum, value);
    }
    if (!std::isfinite(minimum))
        throw std::runtime_error("payoff matrix must contain finite values");
    /* 1 - minimum を足すと全要素が1以上になり、B·w <= 1 の許容解が原点を含む */
    const double shift = 1.0 - minimum;

    /* 列は n 個の変数と n 個の余裕変数と右辺。最後の行は目的関数の行 */
    const std::size_t columns = 2 * size + 1;
    const std::size_t rhs = 2 * size;
    std::vector<std::vector<double>> tableau(size + 1, std::vector<double>(columns, 0.0));
    std::vector<std::size_t> basis(size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t column = 0; column < size; ++column)
            tableau[row][column] = payoff[row][column] + shift;
        tableau[row][size + row] = 1.0;
        tableau[row][rhs] = 1.0;
        basis[row] = size + row;
    }
    /* 目的関数 sum w を最大化する。目的行は -c の形で保持する */
    for (std::size_t column = 0; column < size; ++column)
        tableau[size][column] = -1.0;

    for (std::size_t iteration = 0;; ++iteration) {
        if (iteration >= kSimplexIterationLimit)
            throw std::runtime_error("Nash weight solver did not converge");

        /* Bland 規則: 負の既約費用を持つ最小添字の列を入る変数にする */
        std::size_t entering = columns;
        for (std::size_t column = 0; column < rhs; ++column) {
            if (tableau[size][column] < -kSimplexTolerance) {
                entering = column;
                break;
            }
        }
        if (entering == columns)
            break;

        /* 最小比率の行を出る行にする。同率の場合は基底の添字が最小の行を選ぶ */
        std::size_t leaving = size;
        double best_ratio = std::numeric_limits<double>::infinity();
        for (std::size_t row = 0; row < size; ++row) {
            const double pivot_value = tableau[row][entering];
            if (pivot_value <= kSimplexTolerance)
                continue;
            const double ratio = tableau[row][rhs] / pivot_value;
            if (ratio < best_ratio - kSimplexTolerance ||
                (std::abs(ratio - best_ratio) <= kSimplexTolerance && leaving < size && basis[row] < basis[leaving])) {
                best_ratio = ratio;
                leaving = row;
            }
        }
        /* 有界性は B の全要素が正なので保証される。出る行が無い場合は数値的な異常 */
        if (leaving == size)
            throw std::runtime_error("Nash weight LP is unbounded");

        /* 入る変数を基底に入れ、ピボット要素で全行を掃き出す */
        const double pivot_value = tableau[leaving][entering];
        for (double& value : tableau[leaving])
            value /= pivot_value;
        for (std::size_t row = 0; row <= size; ++row) {
            if (row == leaving)
                continue;
            const double factor = tableau[row][entering];
            if (factor == 0.0)
                continue;
            for (std::size_t column = 0; column < columns; ++column)
                tableau[row][column] -= factor * tableau[leaving][column];
        }
        basis[leaving] = entering;
    }

    std::vector<double> weights(size, 0.0);
    for (std::size_t row = 0; row < size; ++row) {
        if (basis[row] < size)
            weights[basis[row]] = std::max(0.0, tableau[row][rhs]);
    }
    double total = 0.0;
    for (const double weight : weights)
        total += weight;
    if (!(total > 0.0) || !std::isfinite(total))
        throw std::runtime_error("Nash weight total must be positive and finite");
    for (double& weight : weights)
        weight /= total;
    return weights;
}

/* {
  "責務": "[score_for_black: 先手視点の結果を先手の得点（勝ち1・引分け0.5・負け0）へ変換する]",
  "引数": { "result": "先手視点で確定した対局結果" },
  "戻り値": { "score": "先手の得点" }
} */
double score_for_black(GameResult result) {
    switch (result) {
    case GameResult::black_win:
        return 1.0;
    case GameResult::draw:
        return 0.5;
    case GameResult::white_win:
        return 0.0;
    }
    throw std::runtime_error("unknown rating result");
}

} /* namespace */

/* {
  "責務": "[evaluate_population: RatingStore の全対局履歴から PopulationEvaluation を算出する]",
  "処理": [
    "participants の安定順に添字を割り当てる",
    "history の各対局を先手・後手の両方向から対戦ベクトルに集計する",
    "対局数のある組から対称ゲームの利得行列（得点率から0.5を引いた値）を作る",
    "全個体の Nash 均衡重みを求める",
    "各個体を除いた集団の Nash 混合に対する勝ち度合いを集団寄与として求める"
  ],
  "引数": { "store": "対局履歴と個体ratingを持つ RatingStore" },
  "戻り値": { "evaluation": "個体ごとの4種類の評価値" },
  "エラー": { "std::runtime_error": "Nash 均衡の LP が数値的に解けない（有限でない値や反復上限）" },
  "補足": [
    "対局が無い組は利得0（均衡計算では中立）として扱い、matchup_games で未対局を区別できる",
    "集団寄与は個体ごとに Nash 計算を1回行うため、個体数 n に対して n+1 回の LP を解く"
  ]
} */
PopulationEvaluation evaluate_population(const RatingStore& store) {
    PopulationEvaluation evaluation;
    /* RatingStore の participants は ID 順の map なので、この順序が評価の添字になる */
    std::map<std::string, std::size_t> index_of;
    for (const auto& [key, snapshot] : store.participants()) {
        index_of.emplace(key, evaluation.participants.size());
        evaluation.participants.push_back(snapshot.participant);
        evaluation.individual_ratings.push_back(snapshot.rating);
        evaluation.individual_uncertainties.push_back(snapshot.uncertainty);
    }
    const std::size_t size = evaluation.participants.size();

    /* 得点の合計と対局数を組ごとに集計する。先手後手どちらの視点でも同じ組として数える */
    std::vector<std::vector<double>> score_sum(size, std::vector<double>(size, 0.0));
    std::vector<std::vector<std::uint64_t>> games(size, std::vector<std::uint64_t>(size, 0));
    for (const RatingHistoryEntry& entry : store.history()) {
        const auto black = index_of.find(entry.black.value);
        const auto white = index_of.find(entry.white.value);
        if (black == index_of.end() || white == index_of.end())
            throw std::runtime_error("rating history references an unknown participant");
        const double black_score = score_for_black(entry.result);
        score_sum[black->second][white->second] += black_score;
        score_sum[white->second][black->second] += 1.0 - black_score;
        games[black->second][white->second] += 1;
        games[white->second][black->second] += 1;
    }

    /* 対戦ベクトルは得点率、利得は得点率から0.5を引いた反対称の値とする。対局の無い組は 0.5 と 0 */
    evaluation.matchup_vectors.assign(size, std::vector<double>(size, 0.5));
    std::vector<std::vector<double>> payoff(size, std::vector<double>(size, 0.0));
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t column = 0; column < size; ++column) {
            if (games[row][column] == 0)
                continue;
            const double rate = score_sum[row][column] / static_cast<double>(games[row][column]);
            evaluation.matchup_vectors[row][column] = rate;
            payoff[row][column] = rate - 0.5;
        }
    }
    evaluation.matchup_games = std::move(games);

    /* 全個体の Nash 均衡重み。反対称な利得なので対称ゼロ和ゲームになる */
    evaluation.nash_weights = solve_symmetric_nash(payoff);

    /* 個体 i を除いた集団の Nash 混合を求め、i がその混合に勝つ度合いを集団寄与とする */
    evaluation.population_contributions.assign(size, 0.0);
    if (size <= 1)
        return evaluation;
    for (std::size_t excluded = 0; excluded < size; ++excluded) {
        std::vector<std::size_t> others;
        others.reserve(size - 1);
        for (std::size_t member = 0; member < size; ++member) {
            if (member != excluded)
                others.push_back(member);
        }
        std::vector<std::vector<double>> reduced(others.size(), std::vector<double>(others.size(), 0.0));
        for (std::size_t row = 0; row < others.size(); ++row) {
            for (std::size_t column = 0; column < others.size(); ++column)
                reduced[row][column] = payoff[others[row]][others[column]];
        }
        const std::vector<double> mixture = solve_symmetric_nash(reduced);

        /* 除いた集団の混合に対して excluded が与える利得。正なら集団が excluded に勝てず、集団に必要 */
        double advantage = 0.0;
        for (std::size_t position = 0; position < others.size(); ++position)
            advantage += mixture[position] * payoff[excluded][others[position]];
        evaluation.population_contributions[excluded] = std::max(0.0, advantage);
    }
    return evaluation;
}

/* {
  "責務": "[find_rating_hidden_members: Elo（Glicko rating）の中央値より低いのに集団寄与が正の個体を返す。Eloだけなら捨てられるが集団には必要な個体を検出する]",
  "引数": { "evaluation": "evaluate_population の結果" },
  "戻り値": { "members": "条件を満たす個体ID（participants の安定順）" },
  "補足": [
    "中央値は個体数が偶数の時は中央2値の平均。rating が中央値より厳密に低い個体だけを対象にする",
    "集団寄与は 1e-9 を超えた場合に正とみなす"
  ]
} */
std::vector<best::ParticipantId> find_rating_hidden_members(const PopulationEvaluation& evaluation) {
    std::vector<best::ParticipantId> members;
    const std::size_t size = evaluation.participants.size();
    if (size == 0)
        return members;

    /* 中央値を求めるため rating の並びをコピーして並べ替える */
    std::vector<double> sorted = evaluation.individual_ratings;
    std::sort(sorted.begin(), sorted.end());
    const double median = size % 2 == 1 ? sorted[size / 2] : (sorted[size / 2 - 1] + sorted[size / 2]) / 2.0;

    for (std::size_t index = 0; index < size; ++index) {
        if (evaluation.individual_ratings[index] < median &&
            evaluation.population_contributions[index] > kContributionTolerance)
            members.push_back(evaluation.participants[index]);
    }
    return members;
}

} /* namespace kadoka::league */
