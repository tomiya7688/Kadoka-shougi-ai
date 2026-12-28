#include "kadoka/flow_lab/flow_lab.hpp"

#include "kadoka/specialty/telemetry.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::flow_lab {
namespace {

using specialty::FlowMode;

// {
//   責務: [ratio: 件数の割合を返す（分母0は0）],
//   引数: [numerator: 分子] [denominator: 分母],
//   戻り値: [ratio: 割合]
// }
double ratio(double numerator, std::size_t denominator) noexcept {
    return denominator == 0 ? 0.0 : numerator / static_cast<double>(denominator);
}

// {
//   責務: [mode_name: 行動原理の名前を返す],
//   引数: [mode: 行動原理],
//   戻り値: [name: continue・neutral・reset]
// }
const char* mode_name(FlowMode mode) noexcept {
    return mode == FlowMode::Continue ? "continue" : (mode == FlowMode::Reset ? "reset" : "neutral");
}

// {
//   責務: [write_index: 添字を JSON の数値か null で書く],
//   引数: [out: 出力先] [index: 添字],
//   戻り値: [なし]
// }
void write_index(std::ostringstream& out, const std::optional<std::size_t>& index) {
    if (index)
        out << *index;
    else
        out << "null";
}

} // namespace

// {
//   責務: [variant_name: 条件名を返す],
//   引数: [variant: 条件],
//   戻り値: [name: 識別名]
// }
const char* variant_name(FlowVariant variant) noexcept {
    switch (variant) {
    case FlowVariant::Off:
        return "flow_off";
    case FlowVariant::On:
        return "flow_on";
    case FlowVariant::Shuffled:
        return "flow_shuffled";
    case FlowVariant::Inverted:
        return "flow_inverted";
    }
    return "unknown";
}

// {
//   責務: [shuffled_records: 記録を並べ替える],
//   引数: [records: 記録] [seed: 乱数の種],
//   戻り値: [shuffled: 並べ替えた記録]
// }
std::vector<specialty::PlyRecord> shuffled_records(std::vector<specialty::PlyRecord> records, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    for (std::size_t i = records.size(); i > 1; --i)
        std::swap(records[i - 1], records[rng() % i]);
    return records;
}

// {
//   責務: [decide_variant: 条件ごとに選ぶ],
//   引数: [variant: 条件] [candidates: 候補] [records: 記録] [mover: 手番] [params: 設定] [seed: 乱数の種],
//   戻り値: [decision: 結果]
// }
specialty::FlowDecision decide_variant(FlowVariant variant, const std::vector<specialty::FlowCandidate>& candidates,
                                       const std::vector<specialty::PlyRecord>& records, shogi::Color mover,
                                       const specialty::FlowParams& params, std::uint64_t seed) {
    specialty::FlowParams used = params;
    if (variant == FlowVariant::Off) {
        used.lambda = 0.0;
        used.mu = 0.0;
    }
    const std::vector<specialty::PlyRecord> history =
        variant == FlowVariant::Shuffled ? shuffled_records(records, seed) : records;
    // 反転は相手から見た流れを自分の流れとして信じる
    const shogi::Color view = variant == FlowVariant::Inverted ? shogi::opposite(mover) : mover;
    return specialty::select_flow_move(candidates, specialty::flow_state_of(history, view, used), history, mover, used);
}

// {
//   責務: [run_ablation: 4条件を集計する],
//   引数: [cases: 局面集合] [params: 設定] [success_threshold: 成功の閾値] [seed: 乱数の種],
//   戻り値: [metrics: 4件],
//   エラー: [不正な局面は invalid_argument]
// }
std::array<VariantMetrics, 4> run_ablation(const std::vector<BenchmarkCase>& cases, const specialty::FlowParams& params,
                                           double success_threshold, std::uint64_t seed) {
    for (const BenchmarkCase& c : cases) {
        if (c.candidates.empty() || c.candidates.size() != c.realized.size())
            throw std::invalid_argument("each case needs candidates with matching realized values");
    }
    specialty::FlowParams no_superstition = params;
    no_superstition.mu = 0.0;
    std::array<VariantMetrics, 4> result{};
    for (std::size_t v = 0; v < result.size(); ++v) {
        const auto variant = static_cast<FlowVariant>(v);
        VariantMetrics& m = result[v];
        m.name = variant_name(variant);
        m.case_count = cases.size();
        double realized = 0.0;
        double without = 0.0;
        std::size_t diverged = 0;
        std::size_t continued = 0;
        std::size_t reset = 0;
        for (std::size_t i = 0; i < cases.size(); ++i) {
            const BenchmarkCase& c = cases[i];
            // 局面ごとに種をずらして混ぜる
            const auto decision = decide_variant(variant, c.candidates, c.records, c.mover, params, seed + i);
            const double value = c.realized[*decision.selected];
            realized += value;
            without += c.realized[*decide_variant(variant, c.candidates, c.records, c.mover, no_superstition, seed + i)
                                       .selected];
            diverged += decision.selected != decision.off_selected ? 1 : 0;
            if (variant != FlowVariant::Off && decision.mode == FlowMode::Continue) {
                ++m.continuation_count;
                continued += value >= success_threshold ? 1 : 0;
            }
            if (variant != FlowVariant::Off && decision.mode == FlowMode::Reset) {
                ++m.reset_count;
                reset += value >= success_threshold ? 1 : 0;
            }
        }
        m.mean_realized_value = ratio(realized, cases.size());
        m.superstition_cost = ratio(without - realized, cases.size());
        m.off_divergence_rate = ratio(static_cast<double>(diverged), cases.size());
        m.continuation_success_rate = ratio(static_cast<double>(continued), m.continuation_count);
        m.reset_success_rate = ratio(static_cast<double>(reset), m.reset_count);
    }
    return result;
}

// {
//   責務: [history_divergence_rate: 履歴だけが違う組の分岐率を求める],
//   引数: [pairs: 組] [params: 設定],
//   戻り値: [rate: 割合]
// }
double history_divergence_rate(const std::vector<std::pair<BenchmarkCase, BenchmarkCase>>& pairs,
                               const specialty::FlowParams& params) {
    std::size_t diverged = 0;
    for (const auto& [a, b] : pairs) {
        const auto first = decide_variant(FlowVariant::On, a.candidates, a.records, a.mover, params, 0);
        const auto second = decide_variant(FlowVariant::On, b.candidates, b.records, b.mover, params, 0);
        diverged += first.selected != second.selected ? 1 : 0;
    }
    return ratio(static_cast<double>(diverged), pairs.size());
}

// {
//   責務: [game_metrics: 対局を集計する],
//   引数: [games: 対局] [advantage: 優劣の閾値],
//   戻り値: [metrics: 集計]
// }
GameMetrics game_metrics(const std::vector<GameTrace>& games, double advantage) {
    std::size_t behind = 0;
    std::size_t ahead = 0;
    std::size_t comeback = 0;
    std::size_t converted = 0;
    std::size_t collapsed = 0;
    std::set<std::string> distinct;
    for (const GameTrace& g : games) {
        distinct.insert(g.moves);
        if (std::any_of(g.values.begin(), g.values.end(), [advantage](double v) { return v <= -advantage; })) {
            ++behind;
            comeback += g.result > 0 ? 1 : 0;
        }
        if (std::any_of(g.values.begin(), g.values.end(), [advantage](double v) { return v >= advantage; })) {
            ++ahead;
            converted += g.result > 0 ? 1 : 0;
            collapsed += g.result < 0 ? 1 : 0;
        }
    }
    return {ratio(static_cast<double>(comeback), behind), ratio(static_cast<double>(converted), ahead),
            ratio(static_cast<double>(collapsed), ahead), ratio(static_cast<double>(distinct.size()), games.size())};
}

// {
//   責務: [turning_prediction: 転換点の検出を採点する],
//   引数: [detected: 検出] [truth: 正解] [tolerance: 許容差],
//   戻り値: [prediction: 適合率と再現率]
// }
TurningPrediction turning_prediction(const std::vector<std::uint32_t>& detected,
                                     const std::vector<std::uint32_t>& truth, std::uint32_t tolerance) {
    std::vector<bool> used(truth.size(), false);
    std::size_t hits = 0;
    for (const std::uint32_t d : detected) {
        for (std::size_t i = 0; i < truth.size(); ++i) {
            if (!used[i] && (d > truth[i] ? d - truth[i] : truth[i] - d) <= tolerance) {
                used[i] = true;
                ++hits;
                break;
            }
        }
    }
    return {ratio(static_cast<double>(hits), detected.size()), ratio(static_cast<double>(hits), truth.size())};
}

// {
//   責務: [pure_flow_meter_v1: 流れの参照実装],
//   引数: [signed_contributions: 寄与] [alpha: 減衰],
//   戻り値: [value: 流れ]
// }
double pure_flow_meter_v1(const std::vector<double>& signed_contributions, double alpha) {
    double value = 0.0;
    for (const double c : signed_contributions)
        value = std::max(-1.0, std::min(1.0, alpha * value + c));
    return value;
}

// {
//   責務: [pure_flow_continuation_v1: 追い風の参照実装],
//   引数: [magnitude: 強さ] [check: 王手] [capture: 駒取り] [promote: 成り],
//   戻り値: [fit: 適合度]
// }
double pure_flow_continuation_v1(double magnitude, bool check, bool capture, bool promote) {
    const int quarters = std::min(4, (check ? 2 : 0) + (capture ? 2 : 0) + (promote ? 1 : 0));
    return magnitude * (quarters - 2) / 2.0;
}

// {
//   責務: [pure_flow_reset_v1: 向かい風の参照実装],
//   引数: [magnitude: 強さ] [check: 王手] [capture: 駒取り] [promote: 成り],
//   戻り値: [fit: 適合度]
// }
double pure_flow_reset_v1(double magnitude, bool check, bool capture, bool promote) {
    if (capture)
        return magnitude;
    return (check || promote) ? -magnitude : 0.0;
}

// {
//   責務: [pure_momentum_policy_v1: 選択の参照実装],
//   引数: [board_values: 評価] [fits: 適合度] [lambda: 重み],
//   戻り値: [index: 添字],
//   エラー: [空か長さ違いは invalid_argument]
// }
std::size_t pure_momentum_policy_v1(const std::vector<double>& board_values, const std::vector<double>& fits,
                                    double lambda) {
    if (board_values.empty() || board_values.size() != fits.size())
        throw std::invalid_argument("board_values and fits must be non-empty and aligned");
    std::size_t best = 0;
    for (std::size_t i = 1; i < board_values.size(); ++i) {
        if (board_values[i] + lambda * fits[i] > board_values[best] + lambda * fits[best])
            best = i;
    }
    return best;
}

// {
//   責務: [pure_turning_point_detector_v1: 転換点の参照実装],
//   引数: [values: 流れ] [band: 無風の幅] [surge: 急変量],
//   戻り値: [plies: 手数]
// }
std::vector<std::uint32_t> pure_turning_point_detector_v1(const std::vector<double>& values, double band,
                                                          double surge) {
    std::vector<std::uint32_t> plies;
    int side = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const int now = values[i] > band ? 1 : (values[i] < -band ? -1 : 0);
        if (now * side < 0 || std::abs(values[i] - (i == 0 ? 0.0 : values[i - 1])) >= surge)
            plies.push_back(static_cast<std::uint32_t>(i));
        if (now != 0)
            side = now;
    }
    return plies;
}

// {
//   責務: [pure_superstition_bias_v1: 迷信の参照実装],
//   引数: [beliefs: 成否],
//   戻り値: [score: 割合]
// }
double pure_superstition_bias_v1(const std::array<bool, 4>& beliefs) {
    return static_cast<double>(std::count(beliefs.begin(), beliefs.end(), true)) / 4.0;
}

// {
//   責務: [pure_manifest_names: 参照実装の機械名を返す],
//   引数: [なし],
//   戻り値: [names: 6件]
// }
std::array<const char*, 6> pure_manifest_names() noexcept {
    return {"pure_flow_meter_v1", "pure_momentum_policy_v1",        "pure_flow_continuation_v1",
            "pure_flow_reset_v1", "pure_turning_point_detector_v1", "pure_superstition_bias_v1"};
}

// {
//   責務: [flow_meter_json: Flow Meter のデータを JSON にする],
//   引数: [records: 記録] [candidates: 候補] [decision: 結果] [params: 設定],
//   戻り値: [json: 1行]
// }
std::string flow_meter_json(const std::vector<specialty::PlyRecord>& records,
                            const std::vector<specialty::FlowCandidate>& candidates,
                            const specialty::FlowDecision& decision, const specialty::FlowParams& params) {
    std::ostringstream out;
    out << "{\"schema_version\":1,\"timeline_black\":[";
    const std::vector<double> timeline = specialty::flow_timeline(records, params);
    for (std::size_t i = 0; i < timeline.size(); ++i)
        out << (i ? "," : "") << timeline[i];
    out << "],\"turning_points\":[";
    const auto points = specialty::detect_turning_points(records, params);
    for (std::size_t i = 0; i < points.size(); ++i)
        out << (i ? "," : "") << "{\"ply\":" << points[i].ply << ",\"cause\":" << specialty::json_quote(points[i].cause)
            << ",\"before\":" << points[i].before_flow << ",\"after\":" << points[i].after_flow
            << ",\"magnitude\":" << points[i].magnitude << "}";
    const specialty::FlowState& s = decision.state;
    out << "],\"state\":{\"value\":" << s.value << ",\"magnitude\":" << s.magnitude
        << ",\"confidence\":" << s.confidence << ",\"persistence\":" << s.persistence
        << ",\"volatility\":" << s.volatility << ",\"streak_length\":" << s.streak_length
        << ",\"initiative\":" << s.initiative << ",\"comeback_pressure\":" << s.comeback_pressure
        << ",\"collapse_risk\":" << s.collapse_risk << ",\"tags\":[";
    for (std::size_t i = 0; i < s.narrative_tags.size(); ++i)
        out << (i ? "," : "") << specialty::json_quote(s.narrative_tags[i]);
    out << "]},\"mode\":\"" << mode_name(decision.mode) << "\",\"selected\":";
    write_index(out, decision.selected);
    out << ",\"off_selected\":";
    write_index(out, decision.off_selected);
    out << ",\"candidates\":[";
    for (std::size_t i = 0; i < decision.scores.size() && i < candidates.size(); ++i) {
        const auto& score = decision.scores[i];
        out << (i ? "," : "") << "{\"board_value\":" << candidates[i].board_value
            << ",\"compatibility\":" << score.compatibility << ",\"superstition\":" << score.superstition.score
            << ",\"reasons\":[";
        for (std::size_t j = 0; j < score.superstition.reasons.size(); ++j)
            out << (j ? "," : "") << specialty::json_quote(score.superstition.reasons[j]);
        out << "],\"total\":" << score.total << "}";
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::flow_lab
