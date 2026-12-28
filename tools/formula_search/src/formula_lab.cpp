#include "kadoka/formula_search/formula_lab.hpp"

#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/best/champion_gate.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace kadoka::formula_search {
namespace {

/* {"責務": {"kBaselineExploration": "基準PUCT・UCTの探索係数"}, "フィールド": {"kBaselineExploration": "1.5（仮の値 #433）"}} */
constexpr double kBaselineExploration = 1.5; // 仮の値 #433

/* {"責務": {"text_hash": "FNV-1a 64bit"}, "処理": ["1バイトずつ畳み込む"], "引数": {"text": "文字列"},
    "戻り値": {"hash": "ハッシュ"}} */
std::uint64_t text_hash(const std::string_view text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

/* {"責務": {"strategy_for": "式を対局用の子選択にする"}, "処理": ["PUCTと同じく未訪問の特別扱いをしない"],
    "引数": {"spec": "式"}, "戻り値": {"strategy": "子選択"},
    "補足": ["未訪問の手を先に選ぶ規則は小さい予算で式の効果を消すため使わない。飢餓は未訪問率で診断する"]} */
FormulaStrategy strategy_for(const FormulaSpec& spec) {
    return FormulaStrategy(spec, kBaselineExploration, false);
}

/* {"責務": {"mate_in_one": "相手を直ちに終局させる手があるか"}, "処理": ["全合法手を調べる"],
    "引数": {"position": "局面"}, "戻り値": {"found": "あればtrue"}} */
bool mate_in_one(const shogi::Position& position) {
    for (const auto& move : shogi::generate_legal_moves(position)) {
        if (shogi::adjudicate_terminal_position(position.after_move(move)).status !=
            shogi::TerminalPositionStatus::Ongoing)
            return true;
    }
    return false;
}

/* {"責務": {"nps": "秒間局面数"}, "処理": ["経過0は0にする"], "引数": {"nodes": "局面数", "us": "マイクロ秒"},
    "戻り値": {"nps": "値"}} */
double nps(const std::uint64_t nodes, const std::uint64_t us) {
    return us == 0 ? 0.0 : static_cast<double>(nodes) * 1.0e6 / static_cast<double>(us);
}

} // namespace

std::string position_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

PositionSplit split_positions(const std::span<const shogi::Position> positions) {
    PositionSplit split;
    std::set<std::string> seen;
    for (const auto& position : positions) {
        const auto key = position_key(position);
        if (!seen.insert(key).second)
            continue;
        const auto bucket = text_hash(key) % 3;
        (bucket == 0 ? split.generation : bucket == 1 ? split.selection : split.holdout).push_back(position);
    }
    return split;
}

std::vector<shogi::Position> sample_openings(const std::size_t count, const unsigned plies, const std::uint64_t seed) {
    FormulaGenerator random(seed);
    std::vector<shogi::Position> result;
    std::set<std::string> seen;
    for (std::size_t attempt = 0; result.size() < count && attempt < count * 8; ++attempt) {
        auto position = shogi::Position::startpos();
        bool alive = true;
        for (unsigned ply = 0; alive && ply < plies; ++ply) {
            const auto moves = shogi::generate_legal_moves(position);
            alive = !moves.empty();
            if (alive)
                position = position.after_move(moves[random.index(moves.size())]);
        }
        if (alive && !shogi::generate_legal_moves(position).empty() && seen.insert(position_key(position)).second)
            result.push_back(position);
    }
    return result;
}

ScreeningScore screen(const tree_strategy::TreeSearchStrategy& strategy,
                      const std::span<const shogi::Position> positions, const Evaluator& evaluator,
                      const Budget& budget) {
    if (positions.empty())
        throw std::invalid_argument("screening needs positions");
    const tree_strategy::PuctStrategy teacher(kBaselineExploration);
    Budget teacher_budget;
    teacher_budget.simulations = std::min(budget.simulations, kMaxSimulations / 4) * 4;
    ScreeningScore score;
    std::uint64_t fallbacks = 0;
    std::uint64_t selections = 0;
    for (const auto& position : positions) {
        const std::span<const shogi::Position> history(&position, 1);
        const auto stats = search(history, strategy, evaluator, budget);
        const auto reference = search(history, teacher, evaluator, teacher_budget);
        if (stats.move && reference.move && shogi::move_to_usi(*stats.move) == shogi::move_to_usi(*reference.move))
            score.agreement += 1.0;
        if (stats.move && mate_in_one(position)) {
            ++score.mate_positions;
            if (shogi::adjudicate_terminal_position(position.after_move(*stats.move)).status ==
                shogi::TerminalPositionStatus::Ongoing)
                ++score.mate_misses;
        }
        fallbacks += stats.fallbacks;
        selections += stats.selections;
        score.mean_depth += stats.max_depth;
        score.root_entropy += stats.root_entropy;
        score.unvisited_rate += stats.unvisited_rate;
        score.prior_dependence += stats.prior_top_rate;
        score.nodes += stats.nodes;
        score.elapsed_us += stats.elapsed_us;
    }
    const auto count = static_cast<double>(positions.size());
    score.agreement /= count;
    score.mean_depth /= count;
    score.root_entropy /= count;
    score.unvisited_rate /= count;
    score.prior_dependence /= count;
    score.fallback_rate = selections == 0 ? 0.0 : static_cast<double>(fallbacks) / static_cast<double>(selections);
    return score;
}

std::string niche_of(const ScreeningScore& score) {
    // 区分の境界は仮の値 #433
    return std::string("u") + (score.unvisited_rate > 0.5 ? "1" : "0") + "-e" + (score.root_entropy > 2.0 ? "1" : "0") +
           "-d" + (score.mean_depth > 3.0 ? "1" : "0") + "-p" + (score.prior_dependence > 0.2 ? "1" : "0");
}

std::vector<std::uint64_t> successive_halving(FormulaArchive& archive, std::vector<std::uint64_t> hashes,
                                              const std::span<const shogi::Position> positions,
                                              const Evaluator& evaluator, Budget budget, const std::size_t survivors) {
    const std::size_t keep = std::max<std::size_t>(survivors, 1);
    while (!hashes.empty()) {
        std::vector<FormulaRecord*> ranked;
        for (const auto hash : hashes) {
            FormulaRecord* record = archive.find(hash);
            if (record == nullptr)
                throw std::invalid_argument("unknown formula in screening");
            const auto score = screen(strategy_for(parse_formula(record->text)), positions, evaluator, budget);
            record->niche = niche_of(score);
            record->fitness = score.agreement - score.fallback_rate;
            if (score.mate_positions > 0)
                record->fitness -= static_cast<double>(score.mate_misses) / static_cast<double>(score.mate_positions);
            record->status = score.fallback_rate > 0.5 ? FormulaStatus::Rejected : FormulaStatus::Screened;
            if (record->status != FormulaStatus::Rejected)
                ranked.push_back(record);
        }
        std::sort(ranked.begin(), ranked.end(), [](const FormulaRecord* a, const FormulaRecord* b) {
            if (a->fitness != b->fitness)
                return a->fitness > b->fitness;
            return a->cost != b->cost ? a->cost < b->cost : a->hash < b->hash;
        });
        const std::size_t next = std::min(ranked.size(), std::max(keep, (ranked.size() + 1) / 2));
        hashes.clear();
        for (std::size_t i = 0; i < next; ++i)
            hashes.push_back(ranked[i]->hash);
        if (hashes.size() <= keep)
            break;
        budget.simulations = std::min(budget.simulations, kMaxSimulations / 2) * 2;
        if (budget.time_limit)
            budget.time_limit = *budget.time_limit * 2;
    }
    return hashes;
}

double normal_quantile(const double alpha) {
    double low = 0.0;
    double high = 40.0;
    for (int i = 0; i < 100; ++i) {
        const double middle = (low + high) / 2.0;
        (std::erfc(middle / std::sqrt(2.0)) > alpha ? low : high) = middle;
    }
    return low;
}

void summarize_pairs(PairedResult& result, const double z) {
    const auto n = static_cast<double>(result.pair_diffs.size());
    result.mean_diff = 0.0;
    for (const double diff : result.pair_diffs)
        result.mean_diff += diff / n;
    if (result.pair_diffs.size() < 2) {
        result.ci_low = -0.5;
        result.ci_high = 0.5;
        return;
    }
    double variance = 0.0;
    for (const double diff : result.pair_diffs)
        variance += (diff - result.mean_diff) * (diff - result.mean_diff) / (n - 1.0);
    const double half = z * std::sqrt(variance / n);
    result.ci_low = result.mean_diff - half;
    result.ci_high = result.mean_diff + half;
}

PairedResult paired_match(const tree_strategy::TreeSearchStrategy& candidate,
                          const tree_strategy::TreeSearchStrategy& baseline,
                          const std::span<const shogi::Position> openings, const Evaluator& evaluator,
                          const Budget& budget, const unsigned max_plies, const double z) {
    PairedResult result;
    std::uint64_t fallbacks = 0;
    std::uint64_t selections = 0;
    std::uint64_t nodes[2] = {0, 0};
    std::uint64_t elapsed[2] = {0, 0};
    for (const auto& opening : openings) {
        double pair_score = 0.0;
        for (const auto candidate_color : {shogi::Color::Black, shogi::Color::White}) {
            std::vector<shogi::Position> history{opening};
            double score = 0.5;
            for (unsigned ply = 0;; ++ply) {
                const auto& position = history.back();
                const bool mine = position.side_to_move() == candidate_color;
                const auto repetition = shogi::adjudicate_repetition(history).status;
                if (repetition != shogi::RepetitionStatus::None) {
                    if (repetition != shogi::RepetitionStatus::Draw) {
                        const auto loser = repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck
                                               ? shogi::Color::Black
                                               : shogi::Color::White;
                        score = loser == candidate_color ? 0.0 : 1.0;
                    }
                    break;
                }
                if (shogi::adjudicate_terminal_position(position).status != shogi::TerminalPositionStatus::Ongoing) {
                    score = mine ? 0.0 : 1.0;
                    break;
                }
                if (ply >= max_plies)
                    break;
                const auto stats = search(history, mine ? candidate : baseline, evaluator, budget);
                nodes[mine ? 0 : 1] += stats.nodes;
                elapsed[mine ? 0 : 1] += stats.elapsed_us;
                if (mine) {
                    fallbacks += stats.fallbacks;
                    selections += stats.selections;
                }
                history.push_back(position.after_move(*stats.move));
            }
            pair_score += score;
            if (score == 1.0)
                ++result.wins;
            else if (score == 0.0)
                ++result.losses;
            else
                ++result.draws;
        }
        result.pair_diffs.push_back(pair_score / 2.0 - 0.5);
    }
    result.fallback_rate = selections == 0 ? 0.0 : static_cast<double>(fallbacks) / static_cast<double>(selections);
    result.candidate_nps = nps(nodes[0], elapsed[0]);
    result.baseline_nps = nps(nodes[1], elapsed[1]);
    summarize_pairs(result, z);
    return result;
}

HoldoutLedger::HoldoutLedger(const std::size_t max_uses) : max_uses_(std::max<std::size_t>(max_uses, 1)) {}

double HoldoutLedger::claim(const std::string& id, const std::uint64_t hash) {
    const auto uses = static_cast<std::size_t>(
        std::count_if(used_.begin(), used_.end(), [&](const auto& item) { return item.first == id; }));
    if (used_.count({id, hash}) != 0 || uses >= max_uses_)
        throw std::logic_error("holdout already used for this formula or exhausted");
    used_.emplace(id, hash);
    return normal_quantile(0.05 / static_cast<double>(max_uses_));
}

std::string HoldoutLedger::serialize() const {
    std::string text = "kadoka.formula_holdout\t1\t" + std::to_string(max_uses_) + "\n";
    for (const auto& [id, hash] : used_)
        text += id + "\t" + std::to_string(hash) + "\n";
    return text;
}

HoldoutLedger HoldoutLedger::deserialize(const std::string_view text) {
    const auto lines = split_fields(text, '\n');
    const auto header = split_fields(lines.front(), '\t');
    if (header.size() != 3 || header[0] != "kadoka.formula_holdout" || header[1] != "1")
        throw std::invalid_argument("unsupported holdout ledger");
    HoldoutLedger ledger(std::stoull(header[2]));
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty())
            continue;
        const auto fields = split_fields(lines[i], '\t');
        if (fields.size() != 2)
            throw std::invalid_argument("invalid holdout ledger line");
        ledger.used_.emplace(fields[0], std::stoull(fields[1]));
    }
    return ledger;
}

std::string holdout_id(const std::span<const shogi::Position> positions) {
    std::set<std::string> keys;
    for (const auto& position : positions)
        keys.insert(position_key(position));
    std::string joined;
    for (const auto& key : keys)
        joined += key + "\n";
    return std::to_string(text_hash(joined));
}

ChampionStore::ChampionStore()
    : history_{{make_puct_formula(kBaselineExploration).canonical_text(), "baseline-puct"}} {}

FormulaSpec ChampionStore::current() const {
    return parse_formula(history_.back().first);
}

std::size_t ChampionStore::size() const noexcept {
    return history_.size();
}

bool ChampionStore::promote(const FormulaSpec& candidate, const PairedResult& result,
                            const PromotionThresholds& thresholds, const std::string& evidence) {
    if (evidence.empty() || evidence.find_first_of("\t\n") != std::string::npos)
        throw std::invalid_argument("evidence reference is required");
    const std::uint64_t games = result.wins + result.draws + result.losses;
    if (games == 0 || candidate.canonical_text() == history_.back().first ||
        result.ci_low <= thresholds.min_improvement ||
        result.candidate_nps < thresholds.min_speed_ratio * result.baseline_nps)
        return false;
    best::GateInput input;
    input.champion = best::tally_match_results({"formula-" + std::to_string(current().canonical_hash()), "1"}, {},
                                               1500.0, {{"fallback_rate", 0.0}});
    input.champion.games = games;
    input.champion.wins = result.losses;
    input.champion.losses = result.wins;
    input.champion.draws = result.draws;
    input.candidate = input.champion;
    input.candidate.model = {"formula-" + std::to_string(candidate.canonical_hash()), "1"};
    input.candidate.wins = result.wins;
    input.candidate.losses = result.losses;
    input.candidate.metrics["fallback_rate"] = result.fallback_rate;
    input.thresholds.min_games_champion = std::max<std::uint64_t>(thresholds.min_games, 1);
    input.thresholds.min_games_candidate = input.thresholds.min_games_champion;
    input.thresholds.min_score_rate = 0.5;
    input.thresholds.safety_rules = {
        {"fallback_rate", best::MetricDirection::lower_is_better, thresholds.max_fallback_rate}};
    input.policy.rule = best::PromotionRule::score_rate;
    const auto evaluation = best::evaluate_champion_gate(input);
    if (!evaluation.decision || evaluation.decision->decision != best::GateDecisionKind::promote)
        return false;
    history_.emplace_back(candidate.canonical_text(), evidence);
    return true;
}

bool ChampionStore::rollback() {
    if (history_.size() <= 1)
        return false;
    history_.pop_back();
    return true;
}

std::string ChampionStore::serialize() const {
    std::string text = "kadoka.formula_champion\t1\n";
    for (const auto& [formula, evidence] : history_)
        text += formula + "\t" + evidence + "\n";
    return text;
}

ChampionStore ChampionStore::deserialize(const std::string_view text) {
    const auto lines = split_fields(text, '\n');
    if (lines.front() != "kadoka.formula_champion\t1")
        throw std::invalid_argument("unsupported champion document");
    ChampionStore store;
    store.history_.clear();
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty())
            continue;
        const auto fields = split_fields(lines[i], '\t');
        if (fields.size() != 2)
            throw std::invalid_argument("invalid champion line");
        static_cast<void>(parse_formula(fields[0]));
        store.history_.emplace_back(fields[0], fields[1]);
    }
    if (store.history_.empty())
        throw std::invalid_argument("champion document has no champion");
    return store;
}

std::string run_ablation(const FormulaSpec& candidate, const AblationConfig& config) {
    if (config.budgets.empty() || config.capture_weights.empty() || config.openings.empty() || config.positions.empty())
        throw std::invalid_argument("ablation needs budgets, evaluators, openings and positions");
    const FormulaSpec baseline = make_puct_formula(kBaselineExploration);
    const auto baseline_strategy = strategy_for(baseline);
    FormulaGenerator random(config.seed);
    const FormulaSpec random_spec = random.random_formula().spec;
    std::ostringstream json;
    std::ostringstream timing;
    json.precision(17);
    json << "{\"format\":\"kadoka.formula_ablation\",\"version\":1,\"semantics_version\":" << kSemanticsVersion
         << ",\"seed\":" << config.seed << ",\"max_plies\":" << config.max_plies << ",\"openings\":\""
         << holdout_id(config.openings) << "\",\"positions\":\"" << holdout_id(config.positions) << "\",\"runs\":[";
    bool first = true;
    for (const auto& budget : config.budgets) {
        for (const double weight : config.capture_weights) {
            const MaterialPolicyEvaluator evaluator(weight);
            // 定数だけの調整は構造探索と別の予算で行う（回数は仮の値 #433）
            const FormulaSpec tuned =
                optimize_constants(
                    baseline,
                    [&](const FormulaSpec& spec) {
                        return screen(strategy_for(spec), config.positions, evaluator, budget).agreement;
                    },
                    5)
                    .spec;
            const std::pair<const char*, const FormulaSpec*> arms[] = {
                {"puct", &baseline}, {"puct_tuned", &tuned}, {"random", &random_spec}, {"candidate", &candidate}};
            const auto report = [&](const char* name, const std::string& formula, const std::size_t nodes,
                                    const tree_strategy::TreeSearchStrategy& strategy) {
                const auto score = screen(strategy, config.positions, evaluator, budget);
                const auto match =
                    paired_match(strategy, baseline_strategy, config.openings, evaluator, budget, config.max_plies);
                json << (first ? "" : ",") << "{\"arm\":\"" << name << "\",\"formula\":\"" << formula
                     << "\",\"complexity\":" << nodes << ",\"evaluator\":\"" << evaluator.name()
                     << "\",\"simulations\":" << budget.simulations
                     << ",\"time_limit_ms\":" << (budget.time_limit ? budget.time_limit->count() : 0)
                     << ",\"wins\":" << match.wins << ",\"draws\":" << match.draws << ",\"losses\":" << match.losses
                     << ",\"paired_diff\":" << match.mean_diff << ",\"ci_low\":" << match.ci_low
                     << ",\"ci_high\":" << match.ci_high << ",\"agreement\":" << score.agreement
                     << ",\"mate_misses\":" << score.mate_misses << ",\"mate_positions\":" << score.mate_positions
                     << ",\"mean_depth\":" << score.mean_depth << ",\"root_entropy\":" << score.root_entropy
                     << ",\"fallback_rate\":" << match.fallback_rate << "}";
                timing << (first ? "" : ",") << nps(score.nodes, score.elapsed_us);
                first = false;
            };
            const tree_strategy::UctStrategy uct(kBaselineExploration);
            report("uct", "UctStrategy", 0, uct);
            for (const auto& [name, spec] : arms)
                report(name, spec->canonical_text(), spec->node_count(), strategy_for(*spec));
        }
    }
    json << "],\"timing\":{\"nodes_per_second\":[" << timing.str() << "]}}";
    return json.str();
}

ExportBundle export_formula(const FormulaRecord& record, const std::string& license, const std::string& source) {
    for (const auto* value : {&license, &source}) {
        if (value->empty() || value->find_first_of("\t\n") != std::string::npos)
            throw std::invalid_argument("license and source are required single-line values");
    }
    std::string parents;
    for (const auto parent : record.parents)
        parents += (parents.empty() ? "" : ",") + std::to_string(parent);
    std::string refs;
    for (const auto& ref : record.evaluations)
        refs += (refs.empty() ? "" : ",") + ref;
    const std::string provenance = "license\t" + license + "\nsource\t" + source + "\nhash\t" +
                                   std::to_string(record.hash) + "\nparents\t" + parents + "\nmutation\t" +
                                   record.mutation + "\nseed\t" + std::to_string(record.seed) +
                                   "\ngenerator_version\t" + std::to_string(record.generator_version) +
                                   "\nsemantics_version\t" + std::to_string(kSemanticsVersion) + "\nfeature_schema\t" +
                                   record.feature_schema + "\nevaluations\t" + refs + "\n";
    return {{{"formula.txt", record.text},
             {"provenance.tsv", provenance},
             {"manifest_permissions.json",
              shogi::ai_package::serialize_manifest_permissions(shogi::ai_package::ManifestPermissions{})}}};
}

Candidate import_formula(const ExportBundle& bundle) {
    const auto find = [&](const std::string_view name) -> const std::string& {
        for (const auto& [file, content] : bundle.files) {
            if (file == name)
                return content;
        }
        throw std::invalid_argument("export bundle is missing a file");
    };
    const FormulaSpec spec = parse_formula(find("formula.txt"));
    const std::string& provenance = find("provenance.tsv");
    static_cast<void>(shogi::ai_package::deserialize_manifest_permissions(find("manifest_permissions.json")));
    if (provenance.find("\nhash\t" + std::to_string(spec.canonical_hash()) + "\n") == std::string::npos ||
        provenance.find("\nsemantics_version\t" + std::to_string(kSemanticsVersion) + "\n") == std::string::npos ||
        provenance.rfind("license\t", 0) != 0)
        throw std::invalid_argument("export bundle provenance does not match the formula");
    return {spec, {}, "import"};
}

} // namespace kadoka::formula_search
