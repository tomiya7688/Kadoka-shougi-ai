// {
//   責務: [純粋GAの世代運用の実装。適応度の集約、昇格判定、系譜指標、HallOfFathers、保存と書き出し],
//   依存: [kadoka/pure_ga/evolution.hpp]
// }

#include "kadoka/pure_ga/evolution.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::pure_ga {

// {
//   責務: [reference_preset_names: preset 名の一覧を返す]
// }
std::vector<std::string> reference_preset_names() {
    return {"pure_ga_tournament_v1",
            "pure_ga_roulette_v1",
            "pure_ga_uniform_crossover_v1",
            "pure_ga_blend_crossover_v1",
            "pure_ga_gaussian_mutation_v1",
            "pure_ga_elitism_v1",
            "pure_ga_rank_v1",
            "pure_ga_truncation_v1",
            "pure_ga_inbreeding_allowed_v1"};
}

// {
//   責務: [reference_preset: preset 名から GA 設定を作る],
//   エラー: [std::invalid_argument: 未知の名前]
// }
GaConfig reference_preset(std::string_view name) {
    const auto names = reference_preset_names();
    if (std::find(names.begin(), names.end(), name) == names.end()) {
        throw std::invalid_argument("未知の reference preset です");
    }
    GaConfig config; // tournament・uniform・gaussian・elitism の各 preset は既定値と同じ
    if (name == "pure_ga_roulette_v1") {
        config.selection = SelectionType::kRoulette;
    } else if (name == "pure_ga_rank_v1") {
        config.selection = SelectionType::kRank;
    } else if (name == "pure_ga_truncation_v1") {
        config.selection = SelectionType::kTruncation;
    } else if (name == "pure_ga_blend_crossover_v1") {
        config.crossover = CrossoverType::kBlend;
    } else if (name == "pure_ga_inbreeding_allowed_v1") {
        config.max_parent_kinship = 1.0;
    }
    return config;
}

// {
//   責務: [aggregate_fitness: 対局結果を適応度へ集約する]
// }
FitnessSummary aggregate_fitness(const std::vector<MatchTally>& tallies, const FitnessWeights& weights) {
    FitnessSummary summary;
    double sum = 0.0;
    double squares = 0.0;
    double points = 0.0;
    double penalty = 0.0;
    double nodes = 0.0;
    for (const MatchTally& t : tallies) {
        const double expected = 1.0 / (1.0 + std::pow(10.0, (t.opponent_rating - weights.base_rating) / 400.0));
        const auto add = [&](std::uint32_t count, double result) {
            summary.games += count;
            points += result * count;
            sum += (result - expected) * count;
            squares += (result - expected) * (result - expected) * count;
        };
        add(t.wins, 1.0);
        add(t.draws, 0.5);
        add(t.losses, 0.0);
        summary.faults += t.illegal_outputs + t.crashes;
        penalty += weights.illegal_penalty * t.illegal_outputs + weights.crash_penalty * t.crashes;
        nodes += static_cast<double>(t.nodes);
    }
    if (summary.games == 0) {
        throw std::invalid_argument("適応度の集約には1局以上が必要です");
    }
    const double n = summary.games;
    const double mean = sum / n;
    // 不偏分散。1局だけの場合は最大のばらつき（0.25）とみなし、過大評価を避ける
    const double variance = summary.games > 1 ? std::max(0.0, (squares - n * mean * mean) / (n - 1.0)) : 0.25;
    summary.score = points / n;
    summary.standard_error = std::sqrt(variance / n);
    summary.fitness = mean - weights.uncertainty_z * summary.standard_error - penalty / n -
                      weights.cost_per_mega_node * nodes / n / 1.0e6;
    return summary;
}

// {
//   責務: [decide_promotion: 固定基準で昇格を判定する]
// }
std::string decide_promotion(const FitnessSummary& candidate, const std::optional<FitnessSummary>& champion,
                             double head_to_head, const PromotionCriteria& criteria) {
    if (candidate.faults != 0) {
        return "rejected_fault";
    }
    if (candidate.score < criteria.min_score) {
        return "rejected_validation_score";
    }
    if (champion.has_value()) {
        if (candidate.fitness < champion->fitness + criteria.margin) {
            return "rejected_below_champion";
        }
        if (head_to_head < criteria.min_head_to_head) {
            return "rejected_head_to_head";
        }
    }
    return "promoted";
}

// {
//   責務: [genealogy: 現世代の系譜指標を計算する],
//   処理: [1: 現個体ごとの祖先集合を数える 2: 祖先の和集合から founder・深さ・寄与を数える 3: 全組の Jaccard 係数を平均する]
// }
GenealogyMetrics genealogy(const GaState& state) {
    std::vector<std::vector<std::uint64_t>> sets;
    std::map<std::uint64_t, std::size_t> counts;
    for (const std::uint64_t id : state.population) {
        sets.push_back(ancestor_set(state, id));
        for (const std::uint64_t ancestor : sets.back()) {
            ++counts[ancestor];
        }
    }
    GenealogyMetrics m;
    m.ancestor_count = counts.size();
    std::size_t dominant_count = 0;
    std::size_t mutated = 0;
    std::size_t crossed = 0;
    for (const auto& [id, count] : counts) {
        const LineageRecord& l = state.archive.at(static_cast<std::size_t>(id)).lineage;
        m.surviving_founders += l.parent_a.has_value() ? 0 : 1;
        m.lineage_depth = std::max(m.lineage_depth, l.generation);
        mutated += l.mutations.empty() ? 0 : 1;
        crossed += l.parent_a != l.parent_b ? 1 : 0;
        if (count > dominant_count) {
            dominant_count = count;
            m.dominant_ancestor = id;
        }
    }
    if (!counts.empty()) {
        m.mutation_contribution = static_cast<double>(mutated) / counts.size();
        m.crossover_contribution = static_cast<double>(crossed) / counts.size();
        m.dominant_share = static_cast<double>(dominant_count) / state.population.size();
    }
    std::size_t pairs = 0;
    for (std::size_t i = 0; i < sets.size(); ++i) {
        for (std::size_t j = i + 1; j < sets.size(); ++j) {
            std::vector<std::uint64_t> common;
            std::set_intersection(sets[i].begin(), sets[i].end(), sets[j].begin(), sets[j].end(),
                                  std::back_inserter(common));
            m.mean_kinship += static_cast<double>(common.size()) / (sets[i].size() + sets[j].size() - common.size());
            ++pairs;
        }
    }
    if (pairs != 0) {
        m.mean_kinship /= pairs;
    }
    return m;
}

// {
//   責務: [allele_bin_occupancy: 使われている allele 区間の割合を返す]
// }
double allele_bin_occupancy(const GaState& state, const GenomeSchema& schema) {
    constexpr int kBins = 8;
    double total = 0.0;
    for (std::size_t g = 0; g < schema.genes.size(); ++g) {
        const GeneSpec& spec = schema.genes[g];
        std::set<int> used;
        for (const std::uint64_t id : state.population) {
            const double value = state.archive.at(static_cast<std::size_t>(id)).genome.values.at(g);
            const int bin = static_cast<int>((value - spec.min_value) / (spec.max_value - spec.min_value) * kBins);
            used.insert(std::clamp(bin, 0, kBins - 1));
        }
        total += static_cast<double>(used.size()) / kBins;
    }
    return schema.genes.empty() ? 0.0 : total / schema.genes.size();
}

// {
//   責務: [hall_of_fathers: 重要個体を導出する],
//   処理: [1: 在位世代数が最長の Champion を求める 2: 子から親へ祖先を数え、子孫が最多の個体を求める]
// }
HallOfFathers hall_of_fathers(const EvolutionRun& run) {
    HallOfFathers hall;
    for (std::size_t i = 0; i < run.champions.size(); ++i) {
        const std::uint32_t until =
            i + 1 < run.champions.size() ? run.champions[i + 1].since_generation : run.ga.generation;
        const std::uint32_t reign = until - run.champions[i].since_generation;
        if (!hall.longest_champion.has_value() || reign > hall.longest_reign) {
            hall.longest_champion = run.champions[i].id;
            hall.longest_reign = reign;
        }
    }
    if (!run.champions.empty()) {
        hall.first_champion = run.champions.front().id;
        hall.current_champion = run.champions.back().id;
    }
    std::vector<std::size_t> descendants(run.ga.archive.size(), 0);
    for (std::uint64_t id = 0; id < run.ga.archive.size(); ++id) {
        for (const std::uint64_t ancestor : ancestor_set(run.ga, id)) {
            descendants[static_cast<std::size_t>(ancestor)] += ancestor != id ? 1 : 0;
        }
    }
    for (std::size_t id = 0; id < descendants.size(); ++id) {
        if (descendants[id] > hall.descendant_count) {
            hall.most_descendants = id;
            hall.descendant_count = descendants[id];
        }
    }
    hall.largest_beneficial_mutation = run.mutation_id;
    return hall;
}

// {
//   責務: [stable_hash: FNV-1a 64bit を16進にする]
// }
std::string stable_hash(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : text) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    }
    std::ostringstream os;
    os << std::hex << std::setw(16) << std::setfill('0') << hash;
    return os.str();
}

// {
//   責務: [serialize_run: 世代運用の状態を書き、末尾に GA のチェックポイントを続ける],
//   補足: [空の文字列は - と書く]
// }
std::string serialize_run(const EvolutionRun& run) {
    std::ostringstream os;
    os << std::setprecision(std::numeric_limits<double>::max_digits10);
    const auto text = [](const std::string& s) { return s.empty() ? std::string("-") : s; };
    os << "kadoka_pure_ga_run 1\n" << text(run.config_hash) << ' ' << text(run.opponent_manifest) << '\n';
    os << run.champions.size();
    for (const ChampionReign& c : run.champions) {
        os << ' ' << c.id << ' ' << c.since_generation;
    }
    os << '\n' << run.mutation_id.has_value() << ' ' << run.mutation_id.value_or(0) << ' ' << run.mutation_gain << '\n';
    os << run.records.size() << '\n';
    for (const GenerationRecord& r : run.records) {
        os << r.generation << ' ' << r.best_id << ' ' << r.best << ' ' << r.mean << ' ' << r.worst << ' '
           << r.mean_distance << ' ' << r.bin_occupancy << ' ' << r.gene_variance.size();
        for (const double v : r.gene_variance) {
            os << ' ' << v;
        }
        os << ' ' << r.surviving_founders << ' ' << r.mean_kinship << ' ' << r.collapsed << ' ' << text(r.decision)
           << ' ' << text(r.opponents) << '\n';
    }
    os << serialize(run.ga);
    return os.str();
}

// {
//   責務: [deserialize_run: serialize_run の本文を復元する],
//   エラー: [std::runtime_error: 読めない、版が違う、ID が範囲外]
// }
EvolutionRun deserialize_run(const std::string& text, const GenomeSchema& schema) {
    std::istringstream is(text);
    const auto check = [&is]() {
        if (!is) {
            throw std::runtime_error("進化チェックポイントが読めません");
        }
    };
    const auto word = [&is, &check]() {
        std::string s;
        is >> s;
        check();
        return s == "-" ? std::string() : s;
    };
    if (word() != "kadoka_pure_ga_run" || word() != "1") {
        throw std::runtime_error("進化チェックポイントの版が一致しません");
    }
    EvolutionRun run;
    run.config_hash = word();
    run.opponent_manifest = word();
    std::size_t count = 0;
    is >> count;
    check();
    for (std::size_t i = 0; i < count; ++i) {
        ChampionReign c;
        is >> c.id >> c.since_generation;
        check();
        run.champions.push_back(c);
    }
    bool has_mutation = false;
    std::uint64_t mutation_id = 0;
    is >> has_mutation >> mutation_id >> run.mutation_gain >> count;
    check();
    if (has_mutation) {
        run.mutation_id = mutation_id;
    }
    for (std::size_t i = 0; i < count; ++i) {
        GenerationRecord r;
        std::size_t genes = 0;
        is >> r.generation >> r.best_id >> r.best >> r.mean >> r.worst >> r.mean_distance >> r.bin_occupancy >> genes;
        check();
        if (genes != schema.genes.size()) {
            throw std::runtime_error("世代記録の遺伝子数が一致しません");
        }
        r.gene_variance.resize(genes);
        for (double& v : r.gene_variance) {
            is >> v;
        }
        is >> r.surviving_founders >> r.mean_kinship >> r.collapsed;
        r.decision = word();
        r.opponents = word();
        run.records.push_back(std::move(r));
    }
    std::string rest;
    std::getline(is >> std::ws, rest, '\0');
    run.ga = deserialize(rest, schema);
    for (const ChampionReign& c : run.champions) {
        if (c.id >= run.ga.archive.size()) {
            throw std::runtime_error("Champion の ID が不正です");
        }
    }
    return run;
}

// {
//   責務: [family_tree_json: 系譜と世代記録を JSON にする]
// }
std::string family_tree_json(const EvolutionRun& run, const GenomeSchema& schema) {
    std::ostringstream os;
    os << std::setprecision(std::numeric_limits<double>::max_digits10);
    const auto id_or_null = [](const std::optional<std::uint64_t>& id) {
        return id.has_value() ? std::to_string(*id) : std::string("null");
    };
    os << "{\"format\":\"kadoka.pure_ga.family_tree.v1\",\"genes\":[";
    for (std::size_t g = 0; g < schema.genes.size(); ++g) {
        os << (g ? "," : "") << '"' << schema.genes[g].name << '"';
    }
    os << "],\"population\":[";
    for (std::size_t i = 0; i < run.ga.population.size(); ++i) {
        os << (i ? "," : "") << run.ga.population[i];
    }
    os << "],\"individuals\":[";
    for (std::size_t id = 0; id < run.ga.archive.size(); ++id) {
        const Individual& x = run.ga.archive[id];
        const LineageRecord& l = x.lineage;
        os << (id ? "," : "") << "{\"id\":" << id << ",\"generation\":" << l.generation
           << ",\"parent_a\":" << id_or_null(l.parent_a) << ",\"parent_b\":" << id_or_null(l.parent_b)
           << ",\"kinship\":";
        if (l.parent_a && l.parent_b) {
            os << kinship(run.ga, *l.parent_a, *l.parent_b);
        } else {
            os << "null";
        }
        os << ",\"fitness\":";
        if (x.fitness) {
            os << *x.fitness;
        } else {
            os << "null";
        }
        os << ",\"mutations\":[";
        for (std::size_t m = 0; m < l.mutations.size(); ++m) {
            const MutationEvent& e = l.mutations[m];
            os << (m ? "," : "") << "{\"gene\":" << e.gene_index << ",\"before\":" << e.before
               << ",\"after\":" << e.after << '}';
        }
        os << "]}";
    }
    os << "],\"generations\":[";
    for (std::size_t i = 0; i < run.records.size(); ++i) {
        const GenerationRecord& r = run.records[i];
        os << (i ? "," : "") << "{\"generation\":" << r.generation << ",\"best_id\":" << r.best_id
           << ",\"best\":" << r.best << ",\"mean\":" << r.mean << ",\"worst\":" << r.worst
           << ",\"diversity\":" << r.mean_distance << ",\"bin_occupancy\":" << r.bin_occupancy
           << ",\"founders\":" << r.surviving_founders << ",\"kinship\":" << r.mean_kinship
           << ",\"collapsed\":" << (r.collapsed ? "true" : "false") << ",\"decision\":\"" << r.decision << "\"}";
    }
    const HallOfFathers hall = hall_of_fathers(run);
    os << "],\"hall_of_fathers\":{\"first_champion\":" << id_or_null(hall.first_champion)
       << ",\"current_champion\":" << id_or_null(hall.current_champion)
       << ",\"longest_champion\":" << id_or_null(hall.longest_champion)
       << ",\"most_descendants\":" << id_or_null(hall.most_descendants)
       << ",\"largest_beneficial_mutation\":" << id_or_null(hall.largest_beneficial_mutation) << "}}";
    return os.str();
}

} // namespace kadoka::pure_ga
