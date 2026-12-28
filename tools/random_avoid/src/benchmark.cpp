#include "kadoka/random_avoid/benchmark.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <set>
#include <stdexcept>

namespace kadoka::random_avoid {
namespace {

/*
{
  "責務": "board_key: 手数を除いた局面の識別文字列を返す",
  "引数": { "position": "局面" },
  "戻り値": { "key": "sfen の盤・手番・持ち駒" }
}
*/
std::string board_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

/*
{
  "責務": "score_rate: 引き分けを0.5とした得点率を返す",
  "引数": { "report": "比較結果" },
  "戻り値": { "rate": "[0, 1]" }
}
*/
double score_rate(const VariantReport& report) {
    if (report.games == 0)
        return 0.0;
    return (static_cast<double>(report.wins) + 0.5 * static_cast<double>(report.draws)) /
           static_cast<double>(report.games);
}

/*
{
  "責務": "mean_entropy: 1手あたりのエントロピーを返す",
  "引数": { "report": "比較結果" },
  "戻り値": { "entropy": "nats" }
}
*/
double mean_entropy(const VariantReport& report) {
    return report.budget.decisions == 0 ? 0.0
                                        : report.budget.entropy_sum / static_cast<double>(report.budget.decisions);
}

} /* namespace */

/* { "責務": "uniform_policy: 一様乱数の相手を返す（引数・戻り値・エラーは宣言を参照）" } */
Policy uniform_policy() {
    return
        [](const shogi::Position&, std::span<const Move> legal, const RandomSeedKey& key, const std::uint64_t game_id,
           const std::uint64_t ply) { return *choose_uniform(key, game_id, ply, legal).selected; };
}

/* { "責務": "run_comparison: 同じ条件で個体を対局させる（引数・戻り値・エラーは宣言を参照）" } */
std::vector<VariantReport> run_comparison(std::span<const RandomFamilyConfig> configs, const Policy& opponent,
                                          const ComparisonOptions& options) {
    if (!opponent)
        throw std::invalid_argument("run_comparison: opponent must not be empty");
    std::vector<VariantReport> reports;
    for (const RandomFamilyConfig& config : configs) {
        const auto start = std::chrono::steady_clock::now();
        VariantReport report;
        report.label = std::string(mode_name(config.mode)) + "." + std::string(variant_name(config.variant)) + "@" +
                       std::to_string(config.threshold);
        std::set<std::string> positions;
        std::set<std::string> edges;
        std::set<std::string> openings;
        std::set<std::string> responses;
        std::uint64_t edge_total = 0;
        const VariantWeights weights = variant_weights(config.variant);
        for (const std::uint64_t seed : options.seeds) {
            for (int side = 0; side < 2; ++side) {
                const std::uint64_t game_id = static_cast<std::uint64_t>(side);
                /* seed と game_id は全個体で同じにし、相手側の乱数条件をそろえる。 */
                const RandomSeedKey key{seed, 1, 0};
                const RandomSeedKey opponent_key{seed, 2, 0};
                shogi::Position position = shogi::Position::startpos();
                std::string opening;
                bool finished = false;
                for (std::uint64_t ply = 0; ply < options.max_plies; ++ply) {
                    const std::vector<Move> legal = shogi::generate_legal_moves(position);
                    const bool mine = static_cast<int>(ply % 2) == side;
                    if (legal.empty()) {
                        report.wins += mine ? 0 : 1;
                        report.early_collapses += mine && ply < options.early_collapse_ply ? 1 : 0;
                        finished = true;
                        break;
                    }
                    const std::string board = board_key(position);
                    positions.insert(board);
                    ++report.positions;
                    Move move;
                    if (mine) {
                        const FamilyDecision decision =
                            sample_family(config, key, game_id, ply, position,
                                          default_candidates(position, legal, weights), report.games);
                        move = *decision.selected;
                        report.budget.add(decision);
                        report.records.push_back(provenance_json(config, key, game_id, ply, position, decision));
                        if (combined_badness(compute_features(position, move),
                                             variant_weights(EvaluatorVariant::balanced)) >=
                            options.catastrophic_badness)
                            ++report.catastrophic_moves;
                    } else {
                        move = opponent(position, legal, opponent_key, game_id, ply);
                        if (std::none_of(legal.begin(), legal.end(),
                                         [&](const Move& candidate) { return bad_move::same_move(candidate, move); }))
                            throw std::invalid_argument("run_comparison: opponent returned an illegal move");
                    }
                    const std::string edge = board + " " + shogi::move_to_usi(move);
                    edges.insert(edge);
                    ++edge_total;
                    if (!mine)
                        responses.insert(edge);
                    if (ply < 8)
                        opening += shogi::move_to_usi(move) + " ";
                    position = position.after_move(move);
                }
                ++report.games;
                report.draws += finished ? 0 : 1;
                openings.insert(opening);
            }
        }
        report.unique_positions = positions.size();
        report.unique_edges = edges.size();
        report.unique_openings = openings.size();
        report.opponent_responses = responses.size();
        report.duplicate_edges = edge_total - edges.size();
        report.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        reports.push_back(std::move(report));
    }
    return reports;
}

/* { "責務": "pareto_front: Pareto最適な個体を返す（引数・戻り値・エラーは宣言を参照）" } */
std::vector<std::size_t> pareto_front(std::span<const VariantReport> reports) {
    std::vector<std::size_t> front;
    for (std::size_t i = 0; i < reports.size(); ++i) {
        const bool dominated = std::any_of(reports.begin(), reports.end(), [&](const VariantReport& other) {
            const double strength = score_rate(other) - score_rate(reports[i]);
            const double diversity = mean_entropy(other) - mean_entropy(reports[i]);
            return strength >= 0.0 && diversity >= 0.0 && (strength > 0.0 || diversity > 0.0);
        });
        if (!dominated)
            front.push_back(i);
    }
    return front;
}

/* { "責務": "reports_json: 比較結果をJSONにする（引数・戻り値・エラーは宣言を参照）" } */
std::string reports_json(std::span<const VariantReport> reports) {
    std::string json = "[";
    for (const VariantReport& report : reports) {
        if (json.size() > 1)
            json += ',';
        json += "{\"label\":\"" + report.label + "\"";
        const std::pair<const char*, std::uint64_t> counts[] = {
            {"games", report.games},
            {"wins", report.wins},
            {"draws", report.draws},
            {"unique_positions", report.unique_positions},
            {"unique_edges", report.unique_edges},
            {"unique_openings", report.unique_openings},
            {"opponent_responses", report.opponent_responses},
            {"duplicate_edges", report.duplicate_edges},
            {"positions", report.positions},
            {"early_collapses", report.early_collapses},
            {"catastrophic_moves", report.catastrophic_moves},
            {"stochastic_decisions", report.budget.stochastic_decisions},
            {"deviations", report.budget.deviations}};
        for (const auto& [name, value] : counts)
            json += std::string(",\"") + name + "\":" + std::to_string(value);
        json += ",\"score_rate\":" + std::to_string(score_rate(report));
        json += ",\"mean_entropy\":" + std::to_string(mean_entropy(report));
        json += ",\"cumulative_regret\":" + std::to_string(report.budget.cumulative_regret);
        json += ",\"seconds\":" + std::to_string(report.seconds) + "}";
    }
    return json + "]";
}

/* { "責務": "run_ablation: 個体ごとの寄与を求める（引数・戻り値・エラーは宣言を参照）" } */
std::vector<std::pair<std::string, double>>
run_ablation(std::span<const VariantReport> reports,
             const std::function<double(std::span<const std::string>)>& train_and_evaluate) {
    if (!train_and_evaluate)
        throw std::invalid_argument("run_ablation: trainer must not be empty");
    const auto collect = [&](const std::size_t skip) {
        std::vector<std::string> records;
        for (std::size_t i = 0; i < reports.size(); ++i) {
            if (i != skip)
                records.insert(records.end(), reports[i].records.begin(), reports[i].records.end());
        }
        return records;
    };
    const double all = train_and_evaluate(collect(reports.size()));
    std::vector<std::pair<std::string, double>> result;
    for (std::size_t i = 0; i < reports.size(); ++i)
        result.emplace_back(reports[i].label, all - train_and_evaluate(collect(i)));
    return result;
}

} /* namespace kadoka::random_avoid */
