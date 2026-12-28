#include "kadoka/inaniwa/inaniwa_lab.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::inaniwa {
namespace {

/*
{
  "責務": { "Mean": "平均を逐次に求める" },
  "フィールド": { "sum": "和", "count": "件数" }
}
*/
struct Mean {
    double sum = 0.0;
    int count = 0;
    /*
    { "責務": { "add": "値を加える" }, "引数": { "value": "値" } }
    */
    void add(double value) {
        sum += value;
        ++count;
    }
    /*
    { "責務": { "get": "平均を返す" }, "戻り値": "件数 0 なら空" }
    */
    std::optional<double> get() const {
        return count == 0 ? std::nullopt : std::optional<double>(sum / count);
    }
};

/*
{ "責務": { "next_random": "splitmix64 で次の乱数を返す" }, "引数": { "state": "状態" }, "戻り値": "乱数" }
*/
std::uint64_t next_random(std::uint64_t& state) {
    std::uint64_t x = (state += 0x9E3779B97F4A7C15ULL);
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/*
{ "責務": { "provenance_name": "由来の保存名を返す" }, "引数": { "provenance": "由来" }, "戻り値": "名前" }
*/
std::string_view provenance_name(Provenance provenance) {
    switch (provenance) {
    case Provenance::SourceConfirmed:
        return "source-confirmed";
    case Provenance::Reconstructed:
        return "reconstructed";
    case Provenance::AiGenerated:
        return "AI-generated";
    }
    throw std::invalid_argument("unknown provenance");
}

/*
{
  "責務": { "json_number": "任意の数を JSON にする" },
  "引数": { "value": "値" },
  "戻り値": "数値。非有限は null"
}
*/
std::string json_number(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::ostringstream out;
    out << value;
    return out.str();
}

/*
{ "責務": { "json_string": "JSON 文字列へ変換する" }, "引数": { "text": "文字列" }, "戻り値": "引用符つき文字列" }
*/
std::string json_string(std::string_view text) {
    constexpr char hex[] = "0123456789abcdef";
    std::string out = "\"";
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (u < 0x20) {
            out += "\\u00";
            out += hex[u >> 4];
            out += hex[u & 0xF];
        } else {
            out += c;
        }
    }
    return out + "\"";
}

} // namespace

CropState classify_crop_state(const CropSignals& signals, const InaniwaPreference& preference) {
    const bool inside = in_inaniwa_territory(signals.affinity, preference);
    if (signals.exited) {
        return inside ? CropState::Descendant : CropState::Outside;
    }
    if (signals.exiting) {
        return CropState::EscapeField;
    }
    if (signals.counterattack) {
        return CropState::Counterharvest;
    }
    if (signals.under_forcing_attack) {
        return CropState::Storm;
    }
    if (signals.breach) {
        return CropState::CrackAppears;
    }
    if (signals.attack_fizzled) {
        return CropState::BadHarvest;
    }
    if (!inside) {
        return signals.opening ? CropState::FallowField : CropState::Outside;
    }
    if (signals.opening) {
        return CropState::FlatField;
    }
    // 打開手段の乏しさの閾値は 0.75（#347 の初期値）
    if (signals.opponent_break_scarcity >= 0.75) {
        return CropState::DrySeason;
    }
    return signals.waiting_reserve > 0 ? CropState::Waiting : CropState::FlatField;
}

double waiting_cycle_value(const WaitingCycleEffects& e) {
    for (const double value :
         {e.repetition_risk, e.structure_degradation, e.opponent_improvement, e.clock_cost, e.information_gain}) {
        if (!(value >= 0.0 && value <= 1.0)) {
            throw std::invalid_argument("WaitingCycleEffects must be within 0..1");
        }
    }
    return e.information_gain - e.repetition_risk - e.structure_degradation - e.opponent_improvement - e.clock_cost;
}

MatchMetrics aggregate_metrics(std::span<const MatchRecord> matches, const InaniwaPreference& preference) {
    MatchMetrics result;
    Mean affinity, pawn, low, reserve, responsibility, commitment, overextension, first, counter, exit, repeat, convert,
        wins, survive;
    for (const MatchRecord& match : matches) {
        ++result.games;
        record_game(result.time_controls, match.control, match.outcome, match.won_by_clock);
        wins.add(match.outcome == GameOutcome::Win ? 1.0 : 0.0);
        survive.add(match.outcome == GameOutcome::Loss ? 0.0 : 1.0);
        if (match.outcome == GameOutcome::Win) {
            ++(match.won_by_clock ? result.clock_wins : result.clockless_wins);
        }
        if (match.was_losing) {
            convert.add(match.outcome == GameOutcome::Draw ? 1.0 : 0.0);
        }
        bool broke = false;
        bool countered = false;
        for (const PlyRecord& ply : match.plies) {
            if (!broke && ply.irreversible) {
                broke = true;
                first.add(ply.by_inaniwa ? 1.0 : 0.0);
            }
            if (!ply.by_inaniwa) {
                continue;
            }
            affinity.add(ply.affinity);
            pawn.add(ply.pawn_line_preservation);
            low.add(in_inaniwa_territory(ply.affinity, preference) ? 1.0 : 0.0);
            reserve.add(ply.waiting_reserve);
            responsibility.add(ply.break_responsibility);
            commitment.add(ply.forced_commitment);
            overextension.add(ply.opponent_overextension);
            repeat.add(ply.repeated ? 1.0 : 0.0);
            if (!countered && ply.counterattack) {
                countered = true;
                counter.add(ply.ply);
            }
            if (ply.exit_correct) {
                exit.add(*ply.exit_correct ? 1.0 : 0.0);
            }
        }
    }
    result.mean_affinity = affinity.get();
    result.mean_pawn_line = pawn.get();
    result.low_structure_share = low.get();
    result.mean_waiting_reserve = reserve.get();
    result.mean_break_responsibility = responsibility.get();
    result.mean_forced_commitment = commitment.get();
    result.mean_overextension = overextension.get();
    result.inaniwa_broke_first = first.get();
    result.mean_counterattack_ply = counter.get();
    result.exit_correctness = exit.get();
    result.repetition_rate = repeat.get();
    result.loss_to_draw = convert.get();
    result.win_rate = wins.get();
    result.survival_rate = survive.get();
    std::optional<double> lowest, highest;
    for (std::size_t index = 0; index < kTimeControlCount; ++index) {
        if (const auto rate = win_rate(result.time_controls, static_cast<TimeControl>(index))) {
            lowest = std::min(lowest.value_or(*rate), *rate);
            highest = std::max(highest.value_or(*rate), *rate);
        }
    }
    if (lowest) {
        result.time_control_sensitivity = *highest - *lowest;
    }
    return result;
}

BenchmarkResult run_benchmark(BenchmarkKind kind, std::span<const MatchRecord> matches) {
    if (matches.empty()) {
        throw std::invalid_argument("matches must not be empty");
    }
    // 組ごとに（先手局数, 後手局数, 得点）を持つ
    std::map<std::pair<std::uint64_t, std::string>, std::array<double, 3>> pairs;
    for (const MatchRecord& match : matches) {
        auto& pair = pairs[{match.seed, match.opponent}];
        pair[match.inaniwa_is_black ? 0 : 1] += 1.0;
        pair[2] += match.outcome == GameOutcome::Win ? 1.0 : match.outcome == GameOutcome::Draw ? 0.5 : 0.0;
    }
    BenchmarkResult result;
    result.kind = kind;
    int better = 0;
    int worse = 0;
    for (const auto& [key, pair] : pairs) {
        if (pair[0] != 1.0 || pair[1] != 1.0) {
            throw std::invalid_argument("each seed and opponent needs one game per color");
        }
        ++result.pairs;
        result.score += pair[2] / 2.0;
        better += pair[2] > 1.0 ? 1 : 0;
        worse += pair[2] < 1.0 ? 1 : 0;
    }
    result.score /= result.pairs;
    if (result.score > 0.0 && result.score < 1.0) {
        result.elo_difference = -400.0 * std::log10(1.0 / result.score - 1.0);
    }
    // 片側符号検定。P(X >= better), X ~ Bin(better + worse, 0.5)
    const int decided = better + worse;
    double tail = 0.0;
    for (int k = better; k <= decided; ++k) {
        tail += std::exp(std::lgamma(decided + 1.0) - std::lgamma(k + 1.0) - std::lgamma(decided - k + 1.0) -
                         decided * std::log(2.0));
    }
    result.superior = result.score > 0.5 && tail < 0.05;
    return result;
}

bool keeps_identity(const Genome& genome) {
    const auto& w = genome.preference.feature_weights;
    return w[0] > 0.0 && w[1] > 0.0 && w[3] > 0.0 && genome.structure_weight > 0.0 && genome.break_weight > 0.0 &&
           genome.preference.territory_threshold >= 0.5;
}

OptimizeResult optimize_genome(const Genome& start, const OptimizeRequest& request) {
    if (!request.evaluate || request.budget < 0 || !keeps_identity(start)) {
        throw std::invalid_argument("optimize_genome needs evaluate, budget >= 0 and an inaniwa start");
    }
    OptimizeResult result;
    result.best = start;
    result.score = request.evaluate(start);
    std::uint64_t state = request.seed;
    while (result.evaluated < request.budget) {
        if (request.is_cancelled && request.is_cancelled()) {
            result.cancelled = true;
            break;
        }
        Genome candidate = result.best;
        const std::uint64_t random = next_random(state);
        const double factor = (random & 1U) != 0U ? 1.25 : 0.8;
        const std::size_t target = (random >> 1U) % 12U;
        if (target < 8U) {
            candidate.preference.feature_weights[target] *= factor;
        } else if (target == 8U) {
            candidate.structure_weight *= factor;
        } else if (target == 9U) {
            candidate.break_weight *= factor;
        } else if (target == 10U) {
            candidate.counterattack.trigger_threshold *= factor;
        } else {
            candidate.exit.exit_margin = std::min(1.0, candidate.exit.exit_margin * factor);
        }
        ++result.evaluated;
        const double score = request.evaluate(candidate);
        if (score > result.score) {
            result.score = score;
            result.best = candidate;
        }
    }
    return result;
}

std::vector<ExploiterSpec> seed_exploiters() {
    std::vector<ExploiterSpec> population;
    for (std::size_t index = 0; index < kExploiterAttackCount; ++index) {
        const auto attack = static_cast<ExploiterAttack>(index);
        population.push_back({std::string(exploiter_attack_name(attack)), attack, Provenance::AiGenerated});
    }
    return population;
}

std::vector<ExploiterSpec> evolve_exploiters(std::span<const ExploiterSpec> population,
                                             std::span<const double> break_rates, int generation) {
    validate_exploiter_population(population);
    if (population.size() != break_rates.size() ||
        !std::all_of(break_rates.begin(), break_rates.end(), [](double v) { return v >= 0.0 && v <= 1.0; })) {
        throw std::invalid_argument("break_rates must match population and be within 0..1");
    }
    std::vector<std::size_t> order(population.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return break_rates[a] > break_rates[b]; });
    const std::size_t keep = (population.size() + 1) / 2;
    std::vector<ExploiterSpec> next;
    for (std::size_t index = 0; index < keep; ++index) {
        next.push_back(population[order[index]]);
    }
    for (std::size_t index = 0; next.size() < population.size(); ++index) {
        ExploiterSpec child = population[order[index]];
        child.id += "/g" + std::to_string(generation);
        child.provenance = Provenance::AiGenerated;
        next.push_back(std::move(child));
    }
    validate_exploiter_population(next);
    return next;
}

Genome repair_genome(const Genome& genome, FailureKind failure) {
    Genome next = genome;
    auto& w = next.preference.feature_weights;
    switch (failure) {
    case FailureKind::StructuralHole:
        w[2] *= 1.25;
        break;
    case FailureKind::WaitingReserveExhaustion:
        w[3] *= 1.25;
        break;
    case FailureKind::UnavoidableBreak:
        next.break_weight *= 1.25;
        break;
    case FailureKind::KingTrap:
        w[7] *= 1.25;
        break;
    case FailureKind::MaterialConcession:
        next.exit.tactical_safety_floor = std::min(1.0, next.exit.tactical_safety_floor + 0.05);
        break;
    case FailureKind::RepetitionLossOrDraw:
        w[4] *= 0.8;
        break;
    case FailureKind::ClockFailure:
        next.structure_weight *= 0.8;
        break;
    case FailureKind::LateCounterattack:
        next.counterattack.trigger_threshold *= 0.8;
        break;
    case FailureKind::NoEscapeRoute:
        next.exit.exit_margin *= 0.8;
        break;
    }
    return next;
}

RepairReport run_repair_loop(const Genome& start, std::span<const ExploiterSpec> population,
                             const std::function<FailureSignals(const Genome&, const ExploiterSpec&)>& probe,
                             int max_rounds) {
    validate_exploiter_population(population);
    if (!probe || max_rounds < 0) {
        throw std::invalid_argument("run_repair_loop needs probe and max_rounds >= 0");
    }
    RepairReport report;
    report.genome = start;
    while (report.rounds < max_rounds && !report.clean) {
        ++report.rounds;
        std::set<FailureKind> failures;
        for (const ExploiterSpec& exploiter : population) {
            for (const FailureKind kind : classify_failures(probe(report.genome, exploiter))) {
                failures.insert(kind);
            }
        }
        report.clean = failures.empty();
        for (const FailureKind kind : failures) {
            report.genome = repair_genome(report.genome, kind);
            report.repaired.push_back(kind);
        }
    }
    return report;
}

std::vector<HistoricalEntry> historical_lineage() {
    const auto entry = [](const char* id, HistoricalBucket bucket, const char* source) {
        return HistoricalEntry{id, bucket, Provenance::Reconstructed, source};
    };
    return {
        entry("is-vs-super-shogi-1997", HistoricalBucket::Original,
              "Issue #347: 将棋ウォーズの戦法解説が1997年の IS将棋 対 スーパー将棋に言及（原典未照合）"),
        entry("maruyama-special", HistoricalBucket::MaruyamaSpecial,
              "Issue #347: E&C の WCSC20 表彰資料が丸山スペシャルを前身とする（原典未照合）"),
        entry("inaniwa-shogi-2010", HistoricalBucket::InaniwaShogi,
              "Issue #347: E&C の WCSC20 表彰資料（時間切れ狙い、一次予選3位、独創賞。原典未照合）"),
        entry("wcsc22-description", HistoricalBucket::WaitingPatterns,
              "Issue #347: 第22回 WCSC 資料（低く隙の少ない構えで千日手と時間切れを狙う。原典未照合）"),
    };
}

std::string serialize_dataset(std::span<const HistoricalEntry> entries) {
    static_cast<void>(split_by_provenance(entries));
    std::set<std::string> ids;
    std::string out;
    for (const HistoricalEntry& entry : entries) {
        if (!ids.insert(entry.id).second || (entry.id + entry.source).find_first_of("\t\r\n") != std::string::npos) {
            throw std::invalid_argument("dataset id must be unique and fields must not contain tabs or newlines");
        }
        out += entry.id + '\t' + std::string(historical_bucket_name(entry.bucket)) + '\t' +
               std::string(provenance_name(entry.provenance)) + '\t' + entry.source + '\n';
    }
    return out;
}

std::vector<HistoricalEntry> parse_dataset(std::string_view text) {
    std::vector<HistoricalEntry> entries;
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        const auto a = line.find('\t');
        const auto b = a == std::string::npos ? a : line.find('\t', a + 1);
        const auto c = b == std::string::npos ? b : line.find('\t', b + 1);
        if (c == std::string::npos) {
            throw std::invalid_argument("dataset line needs four columns");
        }
        HistoricalEntry entry;
        entry.id = line.substr(0, a);
        const std::string bucket = line.substr(a + 1, b - a - 1);
        const std::string provenance = line.substr(b + 1, c - b - 1);
        entry.source = line.substr(c + 1);
        std::size_t index = 0;
        while (index < kHistoricalBucketCount &&
               historical_bucket_name(static_cast<HistoricalBucket>(index)) != bucket) {
            ++index;
        }
        if (index == kHistoricalBucketCount) {
            throw std::invalid_argument("unknown bucket");
        }
        entry.bucket = static_cast<HistoricalBucket>(index);
        if (provenance == "source-confirmed") {
            entry.provenance = Provenance::SourceConfirmed;
        } else if (provenance == "reconstructed") {
            entry.provenance = Provenance::Reconstructed;
        } else if (provenance == "AI-generated") {
            entry.provenance = Provenance::AiGenerated;
        } else {
            throw std::invalid_argument("unknown provenance");
        }
        entries.push_back(std::move(entry));
    }
    static_cast<void>(serialize_dataset(entries));
    return entries;
}

std::string visualization_json(const MatchRecord& match, const InaniwaPreference& preference) {
    std::string out = "{\"opponent\":" + json_string(match.opponent) +
                      ",\"time_control\":" + std::to_string(static_cast<int>(match.control)) +
                      ",\"won_by_clock\":" + (match.won_by_clock ? "true" : "false") + ",\"plies\":[";
    bool comma = false;
    for (const PlyRecord& p : match.plies) {
        out += comma ? "," : "";
        comma = true;
        out += "{\"ply\":" + std::to_string(p.ply) + ",\"by_inaniwa\":" + (p.by_inaniwa ? "true" : "false") +
               ",\"affinity\":" + json_number(p.affinity) +
               ",\"territory\":" + (in_inaniwa_territory(p.affinity, preference) ? "true" : "false") +
               ",\"pawn_line\":" + json_number(p.pawn_line_preservation) +
               ",\"waiting_reserve\":" + std::to_string(p.waiting_reserve) +
               ",\"break_responsibility\":" + json_number(p.break_responsibility) +
               ",\"forced_commitment\":" + json_number(p.forced_commitment) +
               ",\"irreversible\":" + (p.irreversible ? "true" : "false") +
               ",\"counterattack\":" + (p.counterattack ? "true" : "false") +
               ",\"exit\":" + (p.exited ? "true" : "false") + "}";
    }
    return out + "]}";
}

std::vector<StressScenario> stress_scenarios() {
    // 手数の上限は #347 の初期値
    return {
        {"anti-search-pathology", ExploiterAttack::RepetitionControl, TimeControl::FixedPerMove, 256},
        {"long-horizon-break", ExploiterAttack::SlowImprovement, TimeControl::LongTime, 320},
        {"waiting-position-evaluator", ExploiterAttack::WaitingMoveSuperiority, TimeControl::Infinite, 256},
        {"time-management", ExploiterAttack::ClocklessBreak, TimeControl::Byoyomi, 320},
        {"quiet-position", ExploiterAttack::ZugzwangPressure, TimeControl::Increment, 256},
    };
}

} // namespace kadoka::inaniwa
