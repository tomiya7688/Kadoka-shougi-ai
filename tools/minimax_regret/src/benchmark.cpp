#include "kadoka/minimax_regret/benchmark.hpp"

#include "kadoka/minimax_regret/pure_registry.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <utility>

namespace kadoka::minimax_regret {
namespace {

/* {
  "責務": {
    "select_by_value": "評価値だけで候補手を選ぶ（同条件の期待値 AI、または最悪ケース AI）"
  },
  "処理": [
    "場合が無ければ選ばない",
    "最悪ケースは場合ごとの最小、期待値は確率の重み付き平均を候補手ごとに求める",
    "欠損のある候補手は除く",
    "最大の候補手を選ぶ（同点は先）"
  ],
  "引数": {
    "matrix": "評価行列（もっともらしさの絞り込み後）",
    "worst_case": "true なら最悪ケース、false なら期待値"
  },
  "戻り値": {
    "index": "選んだ候補手の添字。使える候補が無ければ nullopt"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
std::optional<std::size_t> select_by_value(const RegretMatrix& matrix, const bool worst_case) {
    if (matrix.scenario_count() == 0)
        return std::nullopt;
    double total_weight = 0.0;
    for (const Scenario& scenario : matrix.scenarios())
        total_weight += scenario.probability;
    // 期待値は確率の合計が正のときだけ定義できる。
    if (!worst_case && total_weight <= 0.0)
        return std::nullopt;

    std::optional<std::size_t> chosen;
    double chosen_score = -std::numeric_limits<double>::infinity();
    for (std::size_t c = 0; c < matrix.candidate_count(); ++c) {
        double score = worst_case ? std::numeric_limits<double>::infinity() : 0.0;
        bool complete = true;
        for (std::size_t s = 0; s < matrix.scenario_count(); ++s) {
            const auto value = matrix.value(c, s);
            // 欠損はゼロ補完せず、この候補手は選ばない。
            if (!value.has_value()) {
                complete = false;
                break;
            }
            if (worst_case)
                score = std::min(score, *value);
            else
                score += matrix.scenarios()[s].probability * (*value);
        }
        if (!complete)
            continue;
        if (!worst_case)
            score /= total_weight;
        // 厳密に大きいときだけ更新するので、同点は先の候補手が残る。
        if (!chosen.has_value() || score > chosen_score) {
            chosen = c;
            chosen_score = score;
        }
    }
    return chosen;
}

} // namespace

BenchmarkReport run_regret_benchmark(const std::vector<BenchmarkCase>& cases,
                                     const std::vector<ScenarioFactor>& evaluators,
                                     const std::vector<OpponentFactor>& opponents, const PositionEvaluator& evaluate,
                                     const BenchmarkOptions& options) {
    // 場合の一覧は局面に依らないため、最初に一度だけ作る。
    const std::vector<ScenarioCombo> combos = ScenarioGenerator(evaluators, opponents).generate();
    // 方式は Pure 登録の機械名から作り、登録と同じ定義で比べる。
    const auto minimax = make_pure_regret_criterion("pure_minimax_regret_v1");
    const auto expected = make_pure_regret_criterion("pure_expected_regret_v1");
    const auto cvar = make_pure_regret_criterion("pure_cvar_regret_v1");

    BenchmarkReport report;
    std::set<std::string> distinct_moves;
    double worst_sum = 0.0;
    double rate_sum = 0.0;
    std::size_t with_selection = 0;

    for (const BenchmarkCase& item : cases) {
        const shogi::Position root = shogi::Position::from_sfen(item.sfen);
        const CoreRegretProblem problem = build_core_regret_matrix(root, combos, evaluate, {});
        const RegretMatrix filtered = plausible_only(problem.matrix, options.plausible_min_probability);

        BenchmarkCaseResult result;
        result.name = item.name;
        result.candidate_count = problem.candidates.size();
        result.scenario_count = filtered.scenario_count();
        result.evaluation_count = problem.evaluation_count;
        result.complete = problem.complete;

        // 候補手の添字を USI の指し手へ写す。
        const auto move_at = [&](const std::optional<std::size_t> index) -> std::optional<std::string> {
            if (!index.has_value())
                return std::nullopt;
            return shogi::move_to_usi(problem.candidates[*index]);
        };
        const std::optional<std::size_t> minimax_index = select_regret(*minimax, filtered);
        result.minimax_move = move_at(minimax_index);
        result.expected_regret_move = move_at(select_regret(*expected, filtered));
        result.cvar_regret_move = move_at(select_regret(*cvar, filtered));
        result.expected_value_move = move_at(select_by_value(filtered, false));
        result.worst_case_move = move_at(select_by_value(filtered, true));

        // Minimax の選択について、最大の後悔と、閾値以上の後悔を持つ場合の割合を求める。
        if (minimax_index.has_value() && filtered.scenario_count() > 0) {
            double worst = 0.0;
            std::size_t catastrophic = 0;
            for (std::size_t s = 0; s < filtered.scenario_count(); ++s) {
                const auto cell = regret(filtered, *minimax_index, s);
                if (!cell.has_value())
                    continue;
                if (*cell > worst)
                    worst = *cell;
                if (*cell >= options.catastrophic_threshold)
                    ++catastrophic;
            }
            const double rate = static_cast<double>(catastrophic) / static_cast<double>(filtered.scenario_count());
            result.predicted_worst_regret = worst;
            result.catastrophic_regret_rate = rate;
            worst_sum += worst;
            rate_sum += rate;
            ++with_selection;
        }
        if (result.minimax_move.has_value())
            distinct_moves.insert(*result.minimax_move);
        report.cases.push_back(std::move(result));
    }

    report.distinct_minimax_moves = distinct_moves.size();
    if (with_selection > 0) {
        report.mean_predicted_worst_regret = worst_sum / static_cast<double>(with_selection);
        report.mean_catastrophic_regret_rate = rate_sum / static_cast<double>(with_selection);
    }
    return report;
}

} // namespace kadoka::minimax_regret
