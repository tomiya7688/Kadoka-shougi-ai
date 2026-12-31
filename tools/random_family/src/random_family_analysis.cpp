#include "kadoka/random_family/random_family_analysis.hpp"

#include "kadoka/usi.hpp"

#include <array>
#include <set>
#include <sstream>
#include <utility>

namespace kadoka::random_family {

namespace {

/* {"責務": "quoted: 文字列を JSON の文字列にする", "処理": ["1: 引用符・逆斜線・制御文字を逃がす"], "引数": {"text": "文字列"}, "戻り値": {"json": "引用符付きの文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            constexpr char kHex[] = "0123456789abcdef";
            out += "\\u00";
            out += kHex[(ch >> 4) & 0xF];
            out += kHex[ch & 0xF];
        } else {
            out += ch;
        }
    }
    return out + '"';
}

/* {"責務": "edge_set: 辺の鍵の組の集合にする", "引数": {"records": "鍵の組の列"}, "戻り値": {"set": "集合"}, "副作用": "なし", "エラー": "なし"} */
std::set<std::pair<std::uint64_t, std::uint64_t>> edge_set(std::span<const DatasetCoverageRecord> records) {
    std::set<std::pair<std::uint64_t, std::uint64_t>> edges;
    for (const DatasetCoverageRecord& record : records)
        edges.emplace(record.position_key, record.move_key);
    return edges;
}

} // namespace

/* {"責務": "trajectory_to_json: 記録を1行の JSON にする", "引数": {"record": "記録"}, "戻り値": {"json": "1行の JSON"}, "副作用": "なし", "エラー": "なし"} */
std::string trajectory_to_json(const TrajectoryRecord& record) {
    std::ostringstream out;
    out << "{\"participant_id\":" << record.participant_id << ",\"game_id\":" << record.game_id
        << ",\"exploration\":" << trace_to_json(record.trace) << ",\"reanalysis\":";
    if (record.reanalysis)
        out << "{\"evaluator\":" << quoted(record.reanalysis->evaluator)
            << ",\"best_move\":" << quoted(shogi::move_to_usi(record.reanalysis->best_move))
            << ",\"score\":" << record.reanalysis->score << '}';
    else
        out << "null";
    out << ",\"result\":" << (record.result ? quoted(*record.result) : std::string("null")) << '}';
    return out.str();
}

/* {"責務": "count_relabel_changes: 再解析で最善手が打った手と違う件数を数える", "引数": {"records": "記録の列"}, "戻り値": {"counts": "件数"}, "副作用": "なし", "エラー": "なし"} */
RelabelCounts count_relabel_changes(std::span<const TrajectoryRecord> records) {
    RelabelCounts counts;
    for (const TrajectoryRecord& record : records) {
        if (!record.reanalysis || !record.trace.selected)
            continue;
        ++counts.relabeled;
        if (shogi::move_to_usi(record.reanalysis->best_move) != shogi::move_to_usi(*record.trace.selected))
            ++counts.changed;
    }
    return counts;
}

/* {"責務": "compare_exploration: 方式ごとの被覆の指標を求める", "引数": {"runs": "方式ごとの辺", "reference": "既にある辺", "useful": "有用な辺", "golden": "golden の辺"}, "戻り値": {"rows": "指標"}, "副作用": "なし", "エラー": "なし"} */
std::vector<ExplorationRow> compare_exploration(std::span<const ExplorationRun> runs,
                                                std::span<const DatasetCoverageRecord> reference,
                                                std::span<const DatasetCoverageRecord> useful,
                                                std::span<const DatasetCoverageRecord> golden) {
    const auto known = edge_set(reference);
    const auto useful_edges = edge_set(useful);
    const auto golden_edges = edge_set(golden);
    std::vector<ExplorationRow> rows;
    for (const ExplorationRun& run : runs) {
        std::vector<DatasetCoverageRecord> all;
        for (const auto& game : run.games)
            all.insert(all.end(), game.begin(), game.end());
        const auto found = edge_set(all);
        ExplorationRow row;
        row.method = run.method;
        std::size_t new_edges = 0;
        for (const auto& edge : found) {
            if (known.count(edge) != 0)
                continue;
            ++new_edges;
            row.useful_rare_edges += useful_edges.count(edge);
            row.golden_discoveries += golden_edges.count(edge);
        }
        if (!run.games.empty())
            row.new_edges_per_1k_games =
                1000.0 * static_cast<double>(new_edges) / static_cast<double>(run.games.size());
        row.duplicate_ratio = unit_ratio(all.size() - found.size(), all.size());
        if (run.nodes > 0)
            row.new_edges_per_million_nodes =
                1000000.0 * static_cast<double>(new_edges) / static_cast<double>(run.nodes);
        rows.push_back(row);
    }
    return rows;
}

/* {"責務": "selected_rank: 選んだ手の評価順位を返す", "引数": {"trace": "記録"}, "戻り値": {"rank": "順位"}, "副作用": "なし", "エラー": "なし"} */
std::optional<std::size_t> selected_rank(const DecisionTrace& trace) {
    if (!trace.selected_index || !trace.complete[*trace.selected_index])
        return std::nullopt;
    std::size_t rank = 1;
    for (std::size_t i = 0; i < trace.scores.size(); ++i)
        if (trace.complete[i] && trace.scores[i] > trace.scores[*trace.selected_index])
            ++rank;
    return rank;
}

/* {"責務": "dashboard_json: #323 の画面へ渡す JSON を作る", "引数": {"row": "指標の行", "traces": "決定の記録", "dataset": "DatasetValue の項目"}, "戻り値": {"json": "1行の JSON"}, "副作用": "なし", "エラー": "なし"} */
std::string dashboard_json(const FamilyBenchmarkRow& row, std::span<const DecisionTrace> traces,
                           const DatasetValueInputs& dataset) {
    RandomnessBudget budget;
    std::array<double, 3> phase_entropy{};
    std::array<std::size_t, 3> phase_count{};
    std::ostringstream decisions;
    decisions.precision(17);
    for (std::size_t i = 0; i < traces.size(); ++i) {
        const DecisionTrace& trace = traces[i];
        accumulate_budget(budget, trace);
        const double value = entropy(trace.probabilities);
        const auto phase = static_cast<std::size_t>(trace.phase);
        phase_entropy[phase] += value;
        ++phase_count[phase];
        const auto rank = selected_rank(trace);
        decisions << (i > 0 ? "," : "") << "{\"entropy\":" << value
                  << ",\"selected_rank\":" << (rank ? std::to_string(*rank) : std::string("null"))
                  << ",\"trace\":" << trace_to_json(trace) << '}';
    }
    std::ostringstream out;
    out.precision(17);
    out << "{\"family\":" << quoted(row.name) << ",\"rating\":";
    if (row.rating)
        out << *row.rating;
    else
        out << "null";
    out << ",\"move_entropy\":" << row.move_entropy << ",\"mean_regret\":" << row.mean_regret
        << ",\"coverage_gain\":" << row.coverage_gain
        << ",\"pareto_optimal\":" << (row.pareto_optimal ? "true" : "false")
        << ",\"dataset_value\":" << dataset_value(dataset) << ",\"budget\":{\"decisions\":" << budget.decisions
        << ",\"stochastic_decisions\":" << budget.stochastic_decisions << ",\"entropy_sum\":" << budget.entropy_sum
        << ",\"regret_sum\":" << budget.regret_sum << "},\"phase_entropy\":[";
    for (std::size_t i = 0; i < phase_entropy.size(); ++i)
        out << (i > 0 ? "," : "")
            << (phase_count[i] == 0 ? 0.0 : phase_entropy[i] / static_cast<double>(phase_count[i]));
    out << "],\"decisions\":[" << decisions.str() << "]}";
    return out.str();
}

} // namespace kadoka::random_family
