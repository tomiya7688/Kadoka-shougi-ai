#include "kadoka/foreshadow/report.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <sstream>
#include <stdexcept>

namespace kadoka::foreshadow {

namespace {

/*
{
  "責務": { "event_name": "事象の種類の名前を返す" },
  "引数": { "kind": "種類" },
  "戻り値": { "name": "英語の識別名" },
  "エラー": "範囲外なら std::invalid_argument"
}
*/
const char* event_name(const FutureEventKind kind) {
    static constexpr std::array<const char*, 12> names{
        "mate",         "material_swing",     "promotion",      "breakthrough",         "king_escape_restriction",
        "line_opening", "key_square_control", "tactical_motif", "successful_sacrifice", "entering_king",
        "draw_escape",  "evaluation_jump"};
    const auto index = static_cast<std::size_t>(kind);
    if (index >= names.size()) {
        throw std::invalid_argument("unknown event kind");
    }
    return names[index];
}

/*
{ "責務": { "quote": "文字列を JSON の文字列にする" }, "引数": { "text": "元の文字列" }, "戻り値": { "json": "引用符付きの文字列" } }
*/
std::string quote(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
            out += buffer;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

/*
{ "責務": { "optional_text": "任意の手数を JSON の値にする" }, "引数": { "value": "手数" }, "戻り値": { "json": "数値か null" } }
*/
std::string optional_text(const std::optional<std::size_t>& value) {
    return value.has_value() ? std::to_string(*value) : "null";
}

/*
{ "責務": { "ratio": "分母が 0 なら未設定の割合を返す" }, "引数": { "sum": "分子", "count": "分母" }, "戻り値": { "value": "割合" } }
*/
std::optional<double> ratio(const double sum, const std::size_t count) {
    return count == 0 ? std::nullopt : std::optional<double>(sum / static_cast<double>(count));
}

} // namespace

/*
{
  "責務": { "mark_opponent_dependent": "該当の手を負例にする" },
  "処理": [ "1: 手数が一致する手のラベルを書き換える" ],
  "引数": { "result": "結果", "ply": "手数" },
  "戻り値": { "changed": "あれば true" }
}
*/
bool mark_opponent_dependent(ReanalysisResult& result, const std::size_t ply) {
    for (MoveAnalysis& move : result.moves) {
        if (move.trace.ply == ply) {
            move.label = ExampleLabel::opponent_dependent;
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "foreshadow_ranking": "正例をスコア順に並べる" },
  "処理": [ "1: 正例の添字を集める", "2: スコアの降順に安定ソートする" ],
  "引数": { "result": "結果" },
  "戻り値": { "indices": "添字" }
}
*/
std::vector<std::size_t> foreshadow_ranking(const ReanalysisResult& result) {
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < result.moves.size(); ++i) {
        if (result.moves[i].label == ExampleLabel::positive) {
            indices.push_back(i);
        }
    }
    std::stable_sort(indices.begin(), indices.end(), [&](const std::size_t a, const std::size_t b) {
        return result.moves[a].breakdown.foreshadow_score > result.moves[b].breakdown.foreshadow_score;
    });
    return indices;
}

/*
{
  "責務": { "explain_move": "説明文を作る" },
  "処理": [ "1: 手と直後の効果を書く", "2: 回収が無ければ未回収か判定不能と書く", "3: 回収した事象ごとに反事実の価値差を書く" ],
  "引数": { "result": "結果", "index": "添字" },
  "戻り値": { "text": "説明" },
  "エラー": "範囲外なら std::out_of_range"
}
*/
std::string explain_move(const ReanalysisResult& result, const std::size_t index) {
    const MoveAnalysis& move = result.moves.at(index);
    std::ostringstream out;
    out << move.trace.ply + 1 << "手目 " << move.trace.move_id << ": 直後の効果 " << move.trace.immediate_effect
        << "。";
    if (move.status == PayoffStatus::pending) {
        out << "期限の前に終局したため、回収は判定できません。";
    } else if (move.status == PayoffStatus::unrealized) {
        out << "期限までに回収されませんでした。";
    } else {
        out << "最初の回収は " << *move.breakdown.first_effective_ply + 1 << "手目、最大は "
            << *move.breakdown.peak_effective_ply + 1 << "手目です。";
        for (const CounterfactualObservation& observation : move.trace.observations) {
            const double gap = observation.actual_value - observation.counterfactual_value;
            if (gap > 0.0 && observation.event.importance > 0.0) {
                out << observation.event.ply + 1 << "手目の " << event_name(observation.event.kind)
                    << " は、この手を代えると価値が " << gap << " 下がります。";
            }
        }
    }
    if (move.label == ExampleLabel::opponent_dependent) {
        out << "相手の特定の応手に依存しています。";
    }
    return out.str();
}

/*
{
  "責務": { "to_visualization_json": "表示用の JSON を作る" },
  "処理": [ "1: 手ごとの内訳と時系列を書く", "2: グラフの節点と辺を書く" ],
  "引数": { "result": "結果" },
  "戻り値": { "json": "JSON 文字列" }
}
*/
std::string to_visualization_json(const ReanalysisResult& result) {
    static constexpr std::array<const char*, 3> statuses{"realized", "unrealized", "pending"};
    static constexpr std::array<const char*, 6> labels{"positive",    "never_used",           "same_without",
                                                       "delayed_bad", "immediately_valuable", "opponent_dependent"};
    static constexpr std::array<const char*, 5> reasons{"completed", "budget_exhausted", "cancelled",
                                                        "terminal_position", "no_candidates"};
    std::ostringstream out;
    out.precision(17);
    out << "{\"game_id\":" << quote(result.game_id)
        << ",\"stop_reason\":" << quote(reasons.at(static_cast<std::size_t>(result.stop_reason))) << ",\"moves\":[";
    const char* separator = "";
    for (const MoveAnalysis& move : result.moves) {
        const ForeshadowBreakdown& b = move.breakdown;
        out << separator << "{\"ply\":" << move.trace.ply << ",\"move\":" << quote(move.trace.move_id)
            << ",\"immediate\":" << move.trace.immediate_effect << ",\"delayed\":" << b.delayed_contribution
            << ",\"score\":" << b.foreshadow_score << ",\"counterfactual_gap\":" << b.counterfactual_gap
            << ",\"first_effective_ply\":" << optional_text(b.first_effective_ply)
            << ",\"peak_effective_ply\":" << optional_text(b.peak_effective_ply)
            << ",\"status\":" << quote(statuses.at(static_cast<std::size_t>(move.status)))
            << ",\"label\":" << quote(labels.at(static_cast<std::size_t>(move.label))) << ",\"timeline\":[";
        const char* inner = "";
        for (const CounterfactualObservation& observation : move.trace.observations) {
            out << inner << "{\"ply\":" << observation.event.ply
                << ",\"event\":" << quote(event_name(observation.event.kind))
                << ",\"gap\":" << observation.actual_value - observation.counterfactual_value << "}";
            inner = ",";
        }
        out << "]}";
        separator = ",";
    }
    out << "],\"events\":[";
    separator = "";
    for (const FutureEvent& event : result.graph.events) {
        out << separator << "{\"ply\":" << event.ply << ",\"event\":" << quote(event_name(event.kind))
            << ",\"importance\":" << event.importance << "}";
        separator = ",";
    }
    out << "],\"edges\":[";
    separator = "";
    for (const ForeshadowGraphEdge& edge : result.graph.edges) {
        out << separator << "{\"move\":" << edge.move_index << ",\"event\":" << edge.event_index
            << ",\"contribution\":" << edge.contribution << "}";
        separator = ",";
    }
    out << "],\"chain_edges\":[";
    separator = "";
    for (const ForeshadowChainEdge& edge : result.graph.chain_edges) {
        out << separator << "{\"from\":" << edge.from_index << ",\"to\":" << edge.to_index
            << ",\"dependency\":" << edge.dependency << "}";
        separator = ",";
    }
    out << "]}";
    return out.str();
}

/*
{
  "責務": { "run_benchmark": "固有指標を集計する" },
  "処理": [ "1: 全ての手を数える", "2: 分母ごとに割合を作る" ],
  "引数": { "results": "結果の列", "truths": "正解", "long_delay": "長期の下限" },
  "戻り値": { "report": "指標" }
}
*/
BenchmarkReport run_benchmark(std::span<const ReanalysisResult> results, std::span<const GroundTruth> truths,
                              const std::size_t long_delay) {
    BenchmarkReport report;
    double score = 0.0;
    double delay = 0.0;
    std::size_t positives = 0;
    std::size_t realized = 0;
    std::size_t unrealized = 0;
    std::size_t false_count = 0;
    std::size_t dependent = 0;
    std::size_t quiet = 0;
    std::size_t labelled = 0;
    std::size_t correct = 0;
    for (const ReanalysisResult& result : results) {
        report.replays += result.replays;
        const auto truth = std::find_if(truths.begin(), truths.end(),
                                        [&](const GroundTruth& t) { return t.game_id == result.game_id; });
        for (const MoveAnalysis& move : result.moves) {
            ++report.moves;
            quiet += move.quiet ? 1U : 0U;
            unrealized += move.status == PayoffStatus::unrealized ? 1U : 0U;
            if (move.status == PayoffStatus::realized) {
                ++realized;
                delay += static_cast<double>(*move.breakdown.first_effective_ply - move.trace.ply);
                false_count += move.label != ExampleLabel::positive ? 1U : 0U;
                dependent += move.label == ExampleLabel::opponent_dependent ? 1U : 0U;
            }
            if (move.label == ExampleLabel::positive) {
                ++positives;
                score += move.breakdown.foreshadow_score;
                if (move.breakdown.peak_effective_ply.has_value() &&
                    *move.breakdown.peak_effective_ply - move.trace.ply >= long_delay) {
                    ++report.long_horizon_discoveries;
                }
                if (truth != truths.end()) {
                    ++labelled;
                    correct += std::count(truth->plies.begin(), truth->plies.end(), move.trace.ply) > 0 ? 1U : 0U;
                }
            }
        }
    }
    report.mean_foreshadow_score = ratio(score, positives);
    report.mean_first_effective_delay = ratio(delay, realized);
    report.payoff_realized_rate = ratio(static_cast<double>(realized), realized + unrealized);
    report.false_foreshadow_rate = ratio(static_cast<double>(false_count), realized);
    report.robust_rate = ratio(static_cast<double>(realized - dependent), realized);
    report.quiet_move_rate = ratio(static_cast<double>(quiet), report.moves);
    report.causal_precision = ratio(static_cast<double>(correct), labelled);
    return report;
}

} // namespace kadoka::foreshadow
