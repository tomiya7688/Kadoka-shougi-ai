#include "kadoka/ant_colony/colony.hpp"

#include "kadoka/ant_colony/food_encoding.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace kadoka::ant_colony {

namespace {

// 責務: 世代と並びの番号から、巣の識別子を作る
// 引数: generation は世代番号, index は世代内の番号
// 戻り値: "g0003-0012" の形式の識別子
std::string make_colony_id(std::uint32_t generation, std::size_t index) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "g%04u-%04zu", static_cast<unsigned>(generation), index);
    return buffer;
}

// 責務: トーナメントで親を1つ選ぶ。pool は適応度の降順に並んでいること
// 引数: pool は並べ替え済みの巣, size は人数, rng は乱数源
// 戻り値: 選ばれた巣の添字（最も小さい添字が最良）
std::size_t tournament_index(std::size_t pool_size, std::size_t size, DeterministicRng& rng) {
    std::size_t best = pool_size;
    for (std::size_t i = 0; i < size; ++i) {
        const auto candidate = static_cast<std::size_t>(rng.next_u64() % pool_size);
        best = std::min(best, candidate);
    }
    return best;
}

// 責務: 文字列にタブと改行が無いことを確かめる（テキスト形式の区切りを壊さないため）
// 引数: value は確かめる文字列
// エラー: タブまたは改行を含むとき std::invalid_argument
void check_field(const std::string& value) {
    if (value.find_first_of("\t\n\r") != std::string::npos) {
        throw std::invalid_argument("スナップショットの文字列にタブか改行は使えません");
    }
}

// 責務: カンマ区切りの文字列を分ける。空の文字列は空の配列にする
// 引数: text は区切られた文字列
// 戻り値: 要素の配列
std::vector<std::string> split_list(const std::string& text) {
    std::vector<std::string> items;
    if (text.empty()) {
        return items;
    }
    std::string current;
    for (const char c : text) {
        if (c == ',') {
            items.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    items.push_back(current);
    return items;
}

// 責務: 数値として読めるかを classic ロケールで確かめて読む
// 引数: text は数値の文字列
// 戻り値: 読めた値
// エラー: 読めない・余分な文字があるとき std::invalid_argument
double parse_double(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    in >> value;
    if (in.fail() || !in.eof()) {
        throw std::invalid_argument("数値として読めません");
    }
    return value;
}

// 責務: 非負の整数として読む
// 引数: text は整数の文字列
// 戻り値: 読めた値
// エラー: 読めない・負・余分な文字があるとき std::invalid_argument
std::uint64_t parse_u64(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    unsigned long long value = 0;
    in >> value;
    if (in.fail() || !in.eof() || (!text.empty() && text[0] == '-')) {
        throw std::invalid_argument("非負の整数として読めません");
    }
    return static_cast<std::uint64_t>(value);
}

} // namespace

double colony_fitness(const std::vector<double>& scores, const std::vector<double>& normalized_costs,
                      const FitnessConfig& config) {
    if (scores.empty() || scores.size() != normalized_costs.size()) {
        throw std::invalid_argument("得点と費用は同じ長さで1つ以上が必要です");
    }
    double score_sum = 0.0;
    double cost_sum = 0.0;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (!std::isfinite(scores[i]) || scores[i] < 0.0 || scores[i] > 1.0) {
            throw std::invalid_argument("得点は [0,1] が必要です");
        }
        if (!std::isfinite(normalized_costs[i]) || normalized_costs[i] < 0.0 || normalized_costs[i] > 1.0) {
            throw std::invalid_argument("費用は [0,1] が必要です");
        }
        score_sum += scores[i];
        cost_sum += normalized_costs[i];
    }
    const auto n = static_cast<double>(scores.size());
    const double mean_score = score_sum / n;
    const double mean_cost = cost_sum / n;
    double variance = 0.0;
    for (const double score : scores) {
        variance += (score - mean_score) * (score - mean_score);
    }
    const double stddev = std::sqrt(variance / n);
    return mean_score - config.cost_weight * mean_cost - config.robustness_weight * stddev;
}

std::vector<Colony> initial_population(const EvolutionConfig& config, std::uint64_t seed) {
    if (config.population == 0) {
        throw std::invalid_argument("population は1以上が必要です");
    }
    DeterministicRng rng(seed);
    std::vector<Colony> colonies;
    colonies.reserve(config.population);
    for (std::size_t i = 0; i < config.population; ++i) {
        Colony colony;
        colony.colony_id = make_colony_id(0, i);
        colony.generation = 0;
        colony.lineage_id = "lineage-" + colony.colony_id;
        colony.genome = random_genome(rng);
        colonies.push_back(std::move(colony));
    }
    return colonies;
}

std::vector<Colony> next_generation(const std::vector<Colony>& current, const EvolutionConfig& config,
                                    std::uint64_t seed) {
    if (current.empty()) {
        throw std::invalid_argument("現在の世代が空です");
    }
    if (config.elites > current.size()) {
        throw std::invalid_argument("elites は現在の世代の巣の数以下が必要です");
    }
    if (config.elites > config.population) {
        throw std::invalid_argument("elites は population 以下が必要です");
    }
    if (config.tournament_size == 0) {
        throw std::invalid_argument("tournament_size は1以上が必要です");
    }

    // 適応度の降順、同点は巣の識別子順。並びは決定的にする。
    std::vector<Colony> sorted = current;
    std::sort(sorted.begin(), sorted.end(), [](const Colony& a, const Colony& b) {
        if (a.fitness != b.fitness) {
            return a.fitness > b.fitness;
        }
        return a.colony_id < b.colony_id;
    });
    std::uint32_t max_generation = 0;
    for (const Colony& colony : sorted) {
        max_generation = std::max(max_generation, colony.generation);
    }
    const std::uint32_t next = max_generation + 1;

    DeterministicRng rng(seed);
    std::vector<Colony> children;
    children.reserve(config.population);
    for (std::size_t i = 0; i < config.elites; ++i) {
        // エリートは遺伝子を写して残す。次世代で再評価する。
        Colony elite = sorted[i];
        elite.parent_ids = {sorted[i].colony_id};
        elite.operations = "copy_elite";
        elite.colony_id = make_colony_id(next, i);
        elite.generation = next;
        elite.fitness = 0.0;
        elite.games = 0;
        children.push_back(std::move(elite));
    }
    for (std::size_t i = children.size(); i < config.population; ++i) {
        const Colony& first = sorted[tournament_index(sorted.size(), config.tournament_size, rng)];
        const Colony& second = sorted[tournament_index(sorted.size(), config.tournament_size, rng)];
        Colony child;
        child.colony_id = make_colony_id(next, i);
        child.generation = next;
        child.lineage_id = first.lineage_id; // 系統は第1親から引き継ぐ
        if (rng.next_unit() < config.crossover_rate) {
            child.genome = crossover_genomes(first.genome, second.genome, rng);
            child.parent_ids = {first.colony_id, second.colony_id};
            child.operations = "crossover";
        } else {
            child.genome = first.genome;
            child.parent_ids = {first.colony_id};
            child.operations = "copy";
        }
        child.genome = mutate_genome(child.genome, rng, config.mutation_rate, config.mutation_scale);
        child.operations += "+mutation";
        children.push_back(std::move(child));
    }
    return children;
}

void validate_lineage(const std::vector<Colony>& colonies) {
    std::unordered_map<std::string, std::uint32_t> generation_of;
    for (const Colony& colony : colonies) {
        if (!generation_of.emplace(colony.colony_id, colony.generation).second) {
            throw std::invalid_argument("巣の識別子が重複しています");
        }
    }
    for (const Colony& colony : colonies) {
        for (const std::string& parent : colony.parent_ids) {
            if (parent == colony.colony_id) {
                throw std::invalid_argument("巣が自分自身を親にしています");
            }
            const auto found = generation_of.find(parent);
            if (found == generation_of.end()) {
                throw std::invalid_argument("存在しない親を参照しています");
            }
            if (found->second >= colony.generation) {
                throw std::invalid_argument("親の世代が子以上です（系統が循環する可能性）");
            }
        }
    }
}

HallOfFame::HallOfFame(std::size_t capacity) : capacity_(capacity) {
    if (capacity == 0) {
        throw std::invalid_argument("殿堂の上限は1以上が必要です");
    }
}

void HallOfFame::offer(const Colony& colony) {
    for (const Entry& entry : entries_) {
        if (entry.colony_id == colony.colony_id) {
            return; // 同じ巣は二重に入れない
        }
    }
    entries_.push_back(Entry{colony.colony_id, colony.generation, colony.fitness, colony.genome});
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        if (a.fitness != b.fitness) {
            return a.fitness > b.fitness;
        }
        return a.colony_id < b.colony_id;
    });
    if (entries_.size() > capacity_) {
        entries_.resize(capacity_);
    }
}

bool HallOfFame::challenge(const Genome& candidate,
                           const std::function<double(const Genome&, const Genome&)>& head_to_head) const {
    if (entries_.empty()) {
        return true;
    }
    double total = 0.0;
    for (const Entry& entry : entries_) {
        const double score = head_to_head(candidate, entry.genome);
        if (!std::isfinite(score) || score < 0.0 || score > 1.0) {
            throw std::invalid_argument("対局の得点は [0,1] が必要です");
        }
        total += score;
    }
    return total / static_cast<double>(entries_.size()) >= 0.5;
}

GenerationSnapshot make_snapshot(const Colony& colony, std::size_t population_size,
                                 const std::vector<std::string>& opponents, const std::vector<std::uint64_t>& seeds) {
    GenerationSnapshot snapshot;
    snapshot.colony_id = colony.colony_id;
    snapshot.generation = colony.generation;
    snapshot.parent_ids = colony.parent_ids;
    snapshot.lineage_id = colony.lineage_id;
    snapshot.operations = colony.operations;
    snapshot.genome_version = std::string(kGenomeSchemaVersion);
    snapshot.genome_hash = genome_hash(colony.genome);
    snapshot.physics_engine_version = std::string(kAntWorldEngineVersion);
    snapshot.environment_encoder_version = std::string(kFoodEncodingVersion);
    snapshot.population_size = population_size;
    snapshot.ant_count = static_cast<std::size_t>(colony.genome.values[gene::kAntCount]);
    snapshot.training_opponents = opponents;
    snapshot.fitness = colony.fitness;
    snapshot.seed_set = seeds;
    snapshot.genome = colony.genome;
    return snapshot;
}

std::string serialize_snapshot(const GenerationSnapshot& snapshot) {
    check_field(snapshot.colony_id);
    check_field(snapshot.lineage_id);
    check_field(snapshot.operations);
    for (const std::string& parent : snapshot.parent_ids) {
        check_field(parent);
    }
    for (const std::string& opponent : snapshot.training_opponents) {
        check_field(opponent);
    }
    auto join = [](const std::vector<std::string>& items) {
        std::string out;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (i > 0) {
                out += ',';
            }
            out += items[i];
        }
        return out;
    };
    char number[64];
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kSnapshotFormatVersion << "\t1\n";
    out << "colony_id\t" << snapshot.colony_id << "\n";
    out << "generation\t" << snapshot.generation << "\n";
    out << "parent_ids\t" << join(snapshot.parent_ids) << "\n";
    out << "lineage_id\t" << snapshot.lineage_id << "\n";
    out << "operations\t" << snapshot.operations << "\n";
    out << "genome_version\t" << snapshot.genome_version << "\n";
    out << "genome_hash\t" << snapshot.genome_hash << "\n";
    out << "physics_engine_version\t" << snapshot.physics_engine_version << "\n";
    out << "environment_encoder_version\t" << snapshot.environment_encoder_version << "\n";
    out << "population_size\t" << snapshot.population_size << "\n";
    out << "ant_count\t" << snapshot.ant_count << "\n";
    out << "training_opponents\t" << join(snapshot.training_opponents) << "\n";
    std::snprintf(number, sizeof(number), "%.17g", snapshot.fitness);
    out << "fitness\t" << number << "\n";
    out << "seed_set\t";
    for (std::size_t i = 0; i < snapshot.seed_set.size(); ++i) {
        if (i > 0) {
            out << ',';
        }
        out << snapshot.seed_set[i];
    }
    out << "\n";
    out << "genome\t";
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        if (i > 0) {
            out << ',';
        }
        std::snprintf(number, sizeof(number), "%.17g", snapshot.genome.values[i]);
        out << number;
    }
    out << "\n";
    return out.str();
}

GenerationSnapshot parse_snapshot(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
    }
    // 項目は固定の順（ヘッダーの次の15行）。
    const std::vector<std::string> keys = {"colony_id",
                                           "generation",
                                           "parent_ids",
                                           "lineage_id",
                                           "operations",
                                           "genome_version",
                                           "genome_hash",
                                           "physics_engine_version",
                                           "environment_encoder_version",
                                           "population_size",
                                           "ant_count",
                                           "training_opponents",
                                           "fitness",
                                           "seed_set",
                                           "genome"};
    if (lines.size() != keys.size() + 1) {
        throw std::invalid_argument("スナップショットの行数が不正です");
    }
    const std::string header = std::string(kSnapshotFormatVersion) + "\t1";
    if (lines[0] != header) {
        throw std::invalid_argument("形式名または版が未対応です");
    }

    std::unordered_map<std::string, std::string> values;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const std::string& line = lines[i + 1];
        const std::string prefix = keys[i] + "\t";
        if (line.compare(0, prefix.size(), prefix) != 0) {
            throw std::invalid_argument("項目の順が不正です");
        }
        values[keys[i]] = line.substr(prefix.size());
    }

    GenerationSnapshot snapshot;
    snapshot.colony_id = values["colony_id"];
    snapshot.generation = static_cast<std::uint32_t>(parse_u64(values["generation"]));
    snapshot.parent_ids = split_list(values["parent_ids"]);
    snapshot.lineage_id = values["lineage_id"];
    snapshot.operations = values["operations"];
    snapshot.genome_version = values["genome_version"];
    snapshot.genome_hash = values["genome_hash"];
    snapshot.physics_engine_version = values["physics_engine_version"];
    snapshot.environment_encoder_version = values["environment_encoder_version"];
    snapshot.population_size = static_cast<std::size_t>(parse_u64(values["population_size"]));
    snapshot.ant_count = static_cast<std::size_t>(parse_u64(values["ant_count"]));
    snapshot.training_opponents = split_list(values["training_opponents"]);
    snapshot.fitness = parse_double(values["fitness"]);
    for (const std::string& item : split_list(values["seed_set"])) {
        snapshot.seed_set.push_back(parse_u64(item));
    }
    const std::vector<std::string> genes = split_list(values["genome"]);
    if (genes.size() != kGeneCount) {
        throw std::invalid_argument("遺伝子の数が不正です");
    }
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        snapshot.genome.values[i] = parse_double(genes[i]);
    }

    // 版・ハッシュ・範囲・整合を確かめる。改ざんされた記録はここで拒否する。
    if (snapshot.genome_version != kGenomeSchemaVersion) {
        throw std::invalid_argument("遺伝子の形式の版が未対応です");
    }
    if (snapshot.physics_engine_version != kAntWorldEngineVersion ||
        snapshot.environment_encoder_version != kFoodEncodingVersion) {
        throw std::invalid_argument("物理または環境符号化の版が一致しません");
    }
    validate_genome(snapshot.genome);
    if (genome_hash(snapshot.genome) != snapshot.genome_hash) {
        throw std::invalid_argument("遺伝子のハッシュが一致しません（改ざんの可能性）");
    }
    if (snapshot.ant_count != static_cast<std::size_t>(snapshot.genome.values[gene::kAntCount])) {
        throw std::invalid_argument("ant_count が遺伝子と一致しません");
    }
    for (const std::string& parent : snapshot.parent_ids) {
        if (parent == snapshot.colony_id) {
            throw std::invalid_argument("巣が自分自身を親にしています");
        }
    }
    return snapshot;
}

} // namespace kadoka::ant_colony
