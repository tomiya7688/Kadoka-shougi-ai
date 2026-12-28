// {
//   責務: [Who is your father？(#393) の純粋GAの実装。標準ライブラリのみで、乱数・交叉・突然変異・系譜・チェックポイントを決定的に行う],
//   依存: [kadoka/pure_ga/ga.hpp]
// }

#include "kadoka/pure_ga/ga.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <iterator>
#include <limits>
#include <queue>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::pure_ga {

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

// {
//   責務: [require_finite_range: 範囲の定義が有限で min < max かを検査する],
//   処理: [1: min と max が有限で min < max なら戻る]
//   引数: [spec: 検査する遺伝子定義]
//   戻り値: []
//   エラー: [std::invalid_argument: 範囲が不正な場合]
// }
void require_finite_range(const GeneSpec& spec) {
    if (!std::isfinite(spec.min_value) || !std::isfinite(spec.max_value) || !(spec.min_value < spec.max_value)) {
        throw std::invalid_argument("遺伝子 " + spec.name + " の範囲が不正です");
    }
    if (!std::isfinite(spec.neutral_value) || spec.neutral_value < spec.min_value ||
        spec.neutral_value > spec.max_value) {
        throw std::invalid_argument("遺伝子 " + spec.name + " の中立値が範囲外です");
    }
}

// {
//   責務: [validate_schema: GenomeV1 schema が空でなく、各遺伝子の定義が正しいかを検査する],
//   処理: [1: 遺伝子数が0なら例外 2: 各遺伝子の範囲を検査する]
//   引数: [schema: 検査する schema]
//   戻り値: []
//   エラー: [std::invalid_argument: schema が不正な場合]
// }
void validate_schema(const GenomeSchema& schema) {
    if (schema.genes.empty()) {
        throw std::invalid_argument("GenomeSchema の遺伝子が空です");
    }
    for (const GeneSpec& spec : schema.genes) {
        require_finite_range(spec);
    }
}

// {
//   責務: [validate_config: GA の設定が仕様の範囲内かを検査する],
//   処理: [1: 個体数・elite・淘汰数を検査する 2: 確率・比率・alpha を検査する]
//   引数: [config: 検査する設定]
//   戻り値: []
//   エラー: [std::invalid_argument: 設定が不正な場合]
// }
void validate_config(const GaConfig& config) {
    if (config.population_size < 2) {
        throw std::invalid_argument("population_size は2以上が必要です");
    }
    if (config.elite_count >= config.population_size) {
        throw std::invalid_argument("elite_count は population_size より小さい必要があります");
    }
    if (config.tournament_size < 1) {
        throw std::invalid_argument("tournament_size は1以上が必要です");
    }
    const auto is_probability = [](double v) { return std::isfinite(v) && v >= 0.0 && v <= 1.0; };
    if (!is_probability(config.crossover_rate) || !is_probability(config.mutation_rate) ||
        !is_probability(config.blend_alpha)) {
        throw std::invalid_argument("確率・alpha は 0 以上 1 以下が必要です");
    }
    if (!std::isfinite(config.mutation_sigma_ratio) || config.mutation_sigma_ratio <= 0.0) {
        throw std::invalid_argument("mutation_sigma_ratio は正の有限値が必要です");
    }
}

// {
//   責務: [uniform01: 乱数から [0, 1) の一様実数を作る（標準の分布関数を使わず、どの環境でも同じ値になるようにする）],
//   処理: [1: 64bit 乱数の上位53bitを 2^-53 倍する]
//   引数: [rng: 乱数生成器]
//   戻り値: [0 以上 1 未満の実数]
//   エラー: []
// }
double uniform01(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

// {
//   責務: [gaussian: 標準正規乱数を Box-Muller 法で作る],
//   処理: [1: 2つの一様乱数から標準正規乱数を作る]
//   引数: [rng: 乱数生成器]
//   戻り値: [平均0・分散1の実数]
//   エラー: []
// }
double gaussian(std::mt19937_64& rng) {
    const double u1 = 1.0 - uniform01(rng); // (0, 1] にして log(0) を避ける
    const double u2 = uniform01(rng);
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(kTwoPi * u2);
}

// {
//   責務: [clamp_to_range: 値を遺伝子の範囲へ収める],
//   処理: [1: min 未満なら min、max 超なら max を返す]
//   引数: [value: 値・spec: 遺伝子定義]
//   戻り値: [範囲内の値]
//   エラー: []
// }
double clamp_to_range(double value, const GeneSpec& spec) {
    return std::min(spec.max_value, std::max(spec.min_value, value));
}

// {
//   責務: [index_below: 乱数から [0, n) の添字を作る],
//   処理: [1: 一様実数に n を掛けて切り捨て、n-1 以下に収める]
//   引数: [rng: 乱数生成器・n: 個数（1以上）]
//   戻り値: [添字]
//   エラー: []
// }
std::size_t index_below(std::mt19937_64& rng, std::size_t n) {
    const auto index = static_cast<std::size_t>(uniform01(rng) * static_cast<double>(n));
    return std::min(index, n - 1);
}

// {
//   責務: [individual_at: 個体IDから archive の個体を取り出す（範囲外は例外）],
//   処理: [1: IDが archive の範囲内か検査する 2: 個体を返す]
//   引数: [state: GA の状態・id: 個体ID]
//   戻り値: [個体への参照]
//   エラー: [std::out_of_range: IDが存在しない場合]
// }
const Individual& individual_at(const GaState& state, std::uint64_t id) {
    return state.archive.at(static_cast<std::size_t>(id));
}

// {
//   責務: [tournament_select: トーナメント淘汰で親を1個選ぶ（適応度が高い方、同点は ID が小さい方）],
//   処理: [1: tournament_size 個を一様に抽出する（重複を許す） 2: 最良の個体IDを返す]
//   引数: [state: GA の状態]
//   戻り値: [選ばれた個体ID]
//   エラー: []
// }
std::uint64_t tournament_select(GaState& state) {
    std::uint64_t best = state.population[index_below(state.rng, state.population.size())];
    for (std::size_t k = 1; k < state.config.tournament_size; ++k) {
        const std::uint64_t candidate = state.population[index_below(state.rng, state.population.size())];
        const double fc = *state.archive[static_cast<std::size_t>(candidate)].fitness;
        const double fb = *state.archive[static_cast<std::size_t>(best)].fitness;
        if (fc > fb || (fc == fb && candidate < best)) {
            best = candidate;
        }
    }
    return best;
}

// {
//   責務: [write_double: 実数を読み戻しで同じ値になる桁数で書き出す],
//   処理: [1: 精度を max_digits10 にして書く]
//   引数: [os: 出力先・value: 実数]
//   戻り値: []
//   エラー: []
// }
void write_double(std::ostringstream& os, double value) {
    os << std::setprecision(std::numeric_limits<double>::max_digits10) << value << ' ';
}

// {
//   責務: [expect_token: 入力の次のトークンが期待値かを検査する],
//   処理: [1: トークンを読む 2: 期待値と違えば例外]
//   引数: [is: 入力・expected: 期待するトークン]
//   戻り値: []
//   エラー: [std::runtime_error: 期待と違う、または読めない場合]
// }
void expect_token(std::istringstream& is, const std::string& expected) {
    std::string token;
    if (!(is >> token) || token != expected) {
        throw std::runtime_error("チェックポイントの形式が不正です（期待: " + expected + "）");
    }
}

// {
//   責務: [read_value: 入力から値を1個読む],
//   処理: [1: 値を読む 2: 失敗なら例外]
//   引数: [is: 入力]
//   戻り値: [読んだ値]
//   エラー: [std::runtime_error: 読めない場合]
// }
template <typename T> T read_value(std::istringstream& is) {
    T value{};
    if (!(is >> value)) {
        throw std::runtime_error("チェックポイントの値が読めません");
    }
    return value;
}

} // namespace

// {
//   責務: [default_schema: 既定の GenomeV1（評価重み16個の仮の範囲（#393））を返す],
//   処理: [1: 評価・選好・探索の各重みを仮の範囲（#393）で並べて返す]
//   引数: []
//   戻り値: [GenomeV1 schema]
//   エラー: []
// }
GenomeSchema default_schema() {
    GenomeSchema schema;
    // 範囲と中立値は仮の値（Issue #393）
    const std::vector<std::string> names = {"material_pawn",
                                            "material_lance",
                                            "material_knight",
                                            "material_silver",
                                            "material_gold",
                                            "material_bishop",
                                            "material_rook",
                                            "king_safety_weight",
                                            "mobility_weight",
                                            "control_weight",
                                            "promotion_weight",
                                            "hand_piece_weight",
                                            "aggression",
                                            "simplification",
                                            "risk",
                                            "tempo"};
    for (const std::string& name : names) {
        schema.genes.push_back(GeneSpec{name, -2.0, 2.0, 0.0}); // 仮の値 #393
    }
    return schema;
}

// {
//   責務: [decode: Genome を表現型（名前付きの評価重み）へ変換する。Genotype と Phenotype を分離する],
//   処理: [1: schema と遺伝子数を検査する 2: 各遺伝子を範囲内に収めて名前付き表へ写す],
//   引数: [schema: GenomeV1 の定義・genome: 遺伝子型],
//   戻り値: [表現型],
//   エラー: [std::invalid_argument: 遺伝子数が一致しない、または schema が不正な場合]
// }
DecodedConfig decode(const GenomeSchema& schema, const Genome& genome) {
    validate_schema(schema);
    if (genome.values.size() != schema.genes.size()) {
        throw std::invalid_argument("遺伝子数が schema と一致しません");
    }
    DecodedConfig config;
    for (std::size_t i = 0; i < schema.genes.size(); ++i) {
        config.weights[schema.genes[i].name] = clamp_to_range(genome.values[i], schema.genes[i]);
    }
    return config;
}

// {
//   責務: [initialize: 乱数で範囲内に一様に初期化した第0世代を作る（mostly random）],
//   処理: [1: 設定と schema を検査する 2: 個体数分の Genome を一様乱数で作り archive へ登録する],
//   引数: [schema: GenomeV1 の定義・config: GA の設定],
//   戻り値: [第0世代の状態],
//   エラー: [std::invalid_argument: 設定または schema が不正な場合]
// }
GaState initialize(const GenomeSchema& schema, const GaConfig& config) {
    validate_schema(schema);
    validate_config(config);
    GaState state;
    state.config = config;
    state.generation = 0;
    state.rng.seed(config.seed);
    for (std::size_t p = 0; p < config.population_size; ++p) {
        Individual individual;
        individual.lineage.generation = 0;
        individual.genome.values.reserve(schema.genes.size());
        for (const GeneSpec& spec : schema.genes) {
            individual.genome.values.push_back(spec.min_value +
                                               (spec.max_value - spec.min_value) * uniform01(state.rng));
        }
        state.population.push_back(state.archive.size());
        state.archive.push_back(std::move(individual));
    }
    return state;
}

// {
//   責務: [assign_fitness: 現世代の全個体に適応度を設定する（評価は呼び出し側の関数で行う）],
//   処理: [1: 現世代の各個体の Genome を評価関数へ渡す 2: 結果が有限なら archive の個体へ書き込む],
//   引数: [state: GA の状態・evaluate: Genome から適応度を返す決定的な関数（大きいほど良い）],
//   戻り値: [],
//   エラー: [std::invalid_argument: 評価関数が有限でない値を返した場合]
// }
void assign_fitness(GaState& state, const std::function<double(const Genome&)>& evaluate) {
    for (const std::uint64_t id : state.population) {
        Individual& individual = state.archive[static_cast<std::size_t>(id)];
        const double value = evaluate(individual.genome);
        if (!std::isfinite(value)) {
            throw std::invalid_argument("適応度が有限ではありません");
        }
        individual.fitness = value;
    }
}

// {
//   責務: [step: 1世代進める（elitism・トーナメント淘汰・交叉・突然変異・次世代の生成）],
//   処理: [
//     "全個体の適応度が設定済みか検査する",
//     "適応度の高い順（同点は ID の小さい方）に elite_count 個を次世代へ残す",
//     "残りはトーナメント淘汰で父母を選び、交叉と突然変異で子を作り、系譜つきで archive に登録する",
//     "世代番号を1増やす"
//   ],
//   引数: [state: GA の状態・schema: GenomeV1 の定義],
//   戻り値: [],
//   エラー: [std::logic_error: 未評価の個体がある場合]
// }
void step(GaState& state, const GenomeSchema& schema) {
    validate_schema(schema);
    validate_config(state.config);
    for (const std::uint64_t id : state.population) {
        if (!individual_at(state, id).fitness.has_value()) {
            throw std::logic_error("未評価の個体があります");
        }
    }

    std::vector<std::uint64_t> ranked = state.population;
    std::stable_sort(ranked.begin(), ranked.end(), [&state](std::uint64_t x, std::uint64_t y) {
        const double fx = *individual_at(state, x).fitness;
        const double fy = *individual_at(state, y).fitness;
        return fx > fy || (fx == fy && x < y);
    });

    std::vector<std::uint64_t> next(ranked.begin(),
                                    ranked.begin() + static_cast<std::ptrdiff_t>(state.config.elite_count));
    const std::size_t gene_count = schema.genes.size();
    while (next.size() < state.config.population_size) {
        const std::uint64_t parent_a = tournament_select(state);
        const std::uint64_t parent_b = tournament_select(state);
        const std::vector<double>& genes_a = individual_at(state, parent_a).genome.values;
        const std::vector<double>& genes_b = individual_at(state, parent_b).genome.values;

        Individual child;
        child.lineage.generation = state.generation + 1;
        child.lineage.parent_a = parent_a;
        child.lineage.parent_b = parent_b;
        child.lineage.crossover = state.config.crossover;
        child.genome.values.resize(gene_count);

        const bool crossed = uniform01(state.rng) < state.config.crossover_rate;
        for (std::size_t g = 0; g < gene_count; ++g) {
            if (!crossed) {
                child.genome.values[g] = genes_a[g];
            } else if (state.config.crossover == CrossoverType::kUniform) {
                child.genome.values[g] = uniform01(state.rng) < 0.5 ? genes_a[g] : genes_b[g];
            } else {
                const double alpha = state.config.blend_alpha;
                child.genome.values[g] = alpha * genes_a[g] + (1.0 - alpha) * genes_b[g];
            }
        }

        for (std::size_t g = 0; g < gene_count; ++g) {
            if (uniform01(state.rng) >= state.config.mutation_rate) {
                continue;
            }
            const GeneSpec& spec = schema.genes[g];
            const double sigma = state.config.mutation_sigma_ratio * (spec.max_value - spec.min_value);
            const double before = child.genome.values[g];
            const double after = clamp_to_range(before + sigma * gaussian(state.rng), spec);
            child.genome.values[g] = after;
            child.lineage.mutations.push_back(MutationEvent{g, before, after});
        }

        next.push_back(state.archive.size());
        state.archive.push_back(std::move(child));
    }

    state.population = std::move(next);
    state.generation += 1;
}

// {
//   責務: [ancestor_set: 個体の祖先（自分を含む）の ID 集合を返す（系譜 DAG の走査）],
//   処理: [1: 自分から親を幅優先で辿る 2: 訪問済みの ID を集める],
//   引数: [state: GA の状態・id: 個体ID],
//   戻り値: [祖先の ID 集合（昇順）],
//   エラー: [std::out_of_range: IDが存在しない場合]
// }
std::vector<std::uint64_t> ancestor_set(const GaState& state, std::uint64_t id) {
    std::set<std::uint64_t> visited;
    std::queue<std::uint64_t> pending;
    individual_at(state, id); // 存在検査
    pending.push(id);
    while (!pending.empty()) {
        const std::uint64_t current = pending.front();
        pending.pop();
        if (!visited.insert(current).second) {
            continue;
        }
        const LineageRecord& lineage = individual_at(state, current).lineage;
        if (lineage.parent_a.has_value()) {
            pending.push(*lineage.parent_a);
        }
        if (lineage.parent_b.has_value()) {
            pending.push(*lineage.parent_b);
        }
    }
    return std::vector<std::uint64_t>(visited.begin(), visited.end());
}

// {
//   責務: [kinship: 2個体の近親度を、祖先集合（自分を含む）の Jaccard 係数で近似する（Kinship の仮実装（#393））],
//   処理: [1: 2個体の祖先集合を求める 2: 積集合の大きさを和集合の大きさで割る],
//   引数: [state: GA の状態・a: 個体ID・b: 個体ID],
//   戻り値: [0 以上 1 以下の近親度],
//   エラー: [std::out_of_range: IDが存在しない場合]
// }
double kinship(const GaState& state, std::uint64_t a, std::uint64_t b) {
    const std::vector<std::uint64_t> sa = ancestor_set(state, a);
    const std::vector<std::uint64_t> sb = ancestor_set(state, b);
    std::vector<std::uint64_t> common;
    std::vector<std::uint64_t> merged;
    std::set_intersection(sa.begin(), sa.end(), sb.begin(), sb.end(), std::back_inserter(common));
    std::set_union(sa.begin(), sa.end(), sb.begin(), sb.end(), std::back_inserter(merged));
    return merged.empty() ? 0.0 : static_cast<double>(common.size()) / static_cast<double>(merged.size());
}

// {
//   責務: [diversity: 現世代の遺伝的多様性（遺伝子ごとの分散・個体間距離）を計算する],
//   処理: [
//     "schema と遺伝子数を検査する",
//     "遺伝子ごとの分散を範囲の幅の二乗で割る",
//     "個体間の範囲正規化ユークリッド距離の平均を求める"
//   ],
//   引数: [state: GA の状態・schema: GenomeV1 の定義],
//   戻り値: [多様性指標],
//   エラー: [std::invalid_argument: 遺伝子数が schema と一致しない場合]
// }
DiversityMetrics diversity(const GaState& state, const GenomeSchema& schema) {
    validate_schema(schema);
    const std::size_t gene_count = schema.genes.size();
    const std::size_t n = state.population.size();
    std::vector<const std::vector<double>*> rows;
    for (const std::uint64_t id : state.population) {
        const std::vector<double>& values = individual_at(state, id).genome.values;
        if (values.size() != gene_count) {
            throw std::invalid_argument("遺伝子数が schema と一致しません");
        }
        rows.push_back(&values);
    }

    DiversityMetrics metrics;
    metrics.per_gene_variance.assign(gene_count, 0.0);
    for (std::size_t g = 0; g < gene_count; ++g) {
        const double width = schema.genes[g].max_value - schema.genes[g].min_value;
        double mean = 0.0;
        for (const auto* row : rows) {
            mean += (*row)[g];
        }
        mean /= static_cast<double>(n);
        double variance = 0.0;
        for (const auto* row : rows) {
            variance += ((*row)[g] - mean) * ((*row)[g] - mean);
        }
        variance /= static_cast<double>(n);
        metrics.per_gene_variance[g] = variance / (width * width);
    }

    double distance_sum = 0.0;
    std::size_t pairs = 0;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            double squared = 0.0;
            for (std::size_t g = 0; g < gene_count; ++g) {
                const double width = schema.genes[g].max_value - schema.genes[g].min_value;
                const double diff = ((*rows[i])[g] - (*rows[j])[g]) / width;
                squared += diff * diff;
            }
            distance_sum += std::sqrt(squared);
            ++pairs;
        }
    }
    metrics.mean_pairwise_distance = pairs == 0 ? 0.0 : distance_sum / static_cast<double>(pairs);
    return metrics;
}

// {
//   責務: [serialize: GA の状態をテキストのチェックポイントへ書き出す（乱数状態を含む）],
//   処理: [1: 版・設定・世代・乱数状態・archive・現世代を固定の順で書く 2: 実数は読み戻しで同じ値になる桁数で書く],
//   引数: [state: GA の状態],
//   戻り値: [チェックポイントの本文],
//   エラー: []
// }
std::string serialize(const GaState& state) {
    std::ostringstream os;
    const GaConfig& c = state.config;
    const std::size_t gene_count = state.archive.empty() ? 0 : state.archive.front().genome.values.size();
    os << "kadoka_pure_ga_checkpoint " << kGaSchemaVersion << '\n';
    os << "gene_count " << gene_count << '\n';
    os << "config " << c.population_size << ' ' << c.elite_count << ' ' << c.tournament_size << ' ';
    write_double(os, c.crossover_rate);
    os << static_cast<int>(c.crossover) << ' ';
    write_double(os, c.blend_alpha);
    write_double(os, c.mutation_rate);
    write_double(os, c.mutation_sigma_ratio);
    os << c.seed << '\n';
    os << "generation " << state.generation << '\n';
    os << "rng " << state.rng << '\n';
    os << "archive " << state.archive.size() << '\n';
    for (const Individual& individual : state.archive) {
        const LineageRecord& l = individual.lineage;
        os << "individual " << l.generation << ' ' << (l.parent_a.has_value() ? 1 : 0) << ' ' << l.parent_a.value_or(0)
           << ' ' << (l.parent_b.has_value() ? 1 : 0) << ' ' << l.parent_b.value_or(0) << ' '
           << static_cast<int>(l.crossover) << ' ' << l.mutations.size() << ' ';
        for (const MutationEvent& event : l.mutations) {
            os << event.gene_index << ' ';
            write_double(os, event.before);
            write_double(os, event.after);
        }
        os << (individual.fitness.has_value() ? 1 : 0) << ' ';
        write_double(os, individual.fitness.value_or(0.0));
        for (const double value : individual.genome.values) {
            write_double(os, value);
        }
        os << '\n';
    }
    os << "population " << state.population.size();
    for (const std::uint64_t id : state.population) {
        os << ' ' << id;
    }
    os << '\n';
    return os.str();
}

// {
//   責務: [deserialize: serialize の出力から GA の状態を復元する（中断からの再開に使う）],
//   処理: [1: 版と遺伝子数を検査する 2: 設定・世代・乱数状態・archive・現世代を読む 3: ID の参照先を検査する],
//   引数: [text: チェックポイントの本文・schema: GenomeV1 の定義（遺伝子数の検査に使う）],
//   戻り値: [復元した GA の状態],
//   エラー: [std::runtime_error: 版・形式・遺伝子数が一致しない、または読めない場合]
// }
GaState deserialize(const std::string& text, const GenomeSchema& schema) {
    std::istringstream is(text);
    expect_token(is, "kadoka_pure_ga_checkpoint");
    if (read_value<std::uint32_t>(is) != kGaSchemaVersion) {
        throw std::runtime_error("チェックポイントの版が一致しません");
    }
    expect_token(is, "gene_count");
    const auto gene_count = read_value<std::size_t>(is);
    if (gene_count != schema.genes.size()) {
        throw std::runtime_error("チェックポイントの遺伝子数が schema と一致しません");
    }

    GaState state;
    expect_token(is, "config");
    state.config.population_size = read_value<std::size_t>(is);
    state.config.elite_count = read_value<std::size_t>(is);
    state.config.tournament_size = read_value<std::size_t>(is);
    state.config.crossover_rate = read_value<double>(is);
    const int crossover = read_value<int>(is);
    if (crossover != 0 && crossover != 1) {
        throw std::runtime_error("交叉の種類が不正です");
    }
    state.config.crossover = static_cast<CrossoverType>(crossover);
    state.config.blend_alpha = read_value<double>(is);
    state.config.mutation_rate = read_value<double>(is);
    state.config.mutation_sigma_ratio = read_value<double>(is);
    state.config.seed = read_value<std::uint64_t>(is);

    expect_token(is, "generation");
    state.generation = read_value<std::uint32_t>(is);
    expect_token(is, "rng");
    is >> state.rng;
    if (is.fail()) {
        throw std::runtime_error("乱数状態が読めません");
    }

    expect_token(is, "archive");
    const auto archive_size = read_value<std::size_t>(is);
    for (std::size_t i = 0; i < archive_size; ++i) {
        expect_token(is, "individual");
        Individual individual;
        LineageRecord& l = individual.lineage;
        l.generation = read_value<std::uint32_t>(is);
        const bool has_a = read_value<int>(is) != 0;
        const auto parent_a = read_value<std::uint64_t>(is);
        const bool has_b = read_value<int>(is) != 0;
        const auto parent_b = read_value<std::uint64_t>(is);
        if (has_a) {
            if (parent_a >= i) {
                throw std::runtime_error("親の ID が不正です");
            }
            l.parent_a = parent_a;
        }
        if (has_b) {
            if (parent_b >= i) {
                throw std::runtime_error("親の ID が不正です");
            }
            l.parent_b = parent_b;
        }
        l.crossover = static_cast<CrossoverType>(read_value<int>(is));
        const auto mutation_count = read_value<std::size_t>(is);
        for (std::size_t m = 0; m < mutation_count; ++m) {
            MutationEvent event;
            event.gene_index = read_value<std::size_t>(is);
            event.before = read_value<double>(is);
            event.after = read_value<double>(is);
            l.mutations.push_back(event);
        }
        const bool has_fitness = read_value<int>(is) != 0;
        const double fitness = read_value<double>(is);
        if (has_fitness) {
            individual.fitness = fitness;
        }
        individual.genome.values.resize(gene_count);
        for (std::size_t g = 0; g < gene_count; ++g) {
            individual.genome.values[g] = read_value<double>(is);
        }
        state.archive.push_back(std::move(individual));
    }

    expect_token(is, "population");
    const auto population_size = read_value<std::size_t>(is);
    for (std::size_t p = 0; p < population_size; ++p) {
        const auto id = read_value<std::uint64_t>(is);
        if (id >= state.archive.size()) {
            throw std::runtime_error("現世代の個体IDが不正です");
        }
        state.population.push_back(id);
    }
    validate_config(state.config);
    return state;
}

// {
//   責務: [aggregate_fitness: 対局結果の列を1個体の適応度へ集約する],
//   処理: [
//     "結果が1件以上あり、得点が0以上1以下、減点の重みが0以上の有限値か検査する",
//     "得点の平均を求める",
//     "反則減点と異常終了減点の1局あたりの平均を、得点の平均から引く"
//   ],
//   引数: [records: 対局結果の列・penalty: 減点の重み],
//   戻り値: [適応度（大きいほど良い）],
//   エラー: [std::invalid_argument: 結果が空、得点が範囲外、または減点の重みが不正な場合]
// }
double aggregate_fitness(const std::vector<MatchRecord>& records, const FitnessPenalty& penalty) {
    if (records.empty()) {
        throw std::invalid_argument("対局結果が空です");
    }
    if (!std::isfinite(penalty.per_illegal_move) || !std::isfinite(penalty.per_crash) ||
        penalty.per_illegal_move < 0.0 || penalty.per_crash < 0.0) {
        throw std::invalid_argument("減点の重みが不正です");
    }
    double score_sum = 0.0;
    double illegal_sum = 0.0;
    double crash_count = 0.0;
    for (const MatchRecord& record : records) {
        if (!std::isfinite(record.score) || record.score < 0.0 || record.score > 1.0) {
            throw std::invalid_argument("得点は0以上1以下である必要があります");
        }
        score_sum += record.score;
        illegal_sum += static_cast<double>(record.illegal_moves);
        if (record.crashed) {
            crash_count += 1.0;
        }
    }
    const auto n = static_cast<double>(records.size());
    const double mean_score = score_sum / n;
    const double illegal_penalty = penalty.per_illegal_move * illegal_sum / n;
    const double crash_penalty = penalty.per_crash * crash_count / n;
    return mean_score - illegal_penalty - crash_penalty;
}

// {
//   責務: [is_genetic_collapse: 現世代の多様性が閾値を下回ったか（遺伝的崩壊の疑い）を判定する],
//   処理: ["平均の個体間距離が min_mean_distance 未満なら true を返す"],
//   引数: [metrics: 多様性指標・min_mean_distance: 許容する最小の平均個体間距離],
//   戻り値: [崩壊の疑いがあれば true],
//   エラー: [std::invalid_argument: 閾値が負または有限でない場合]
// }
bool is_genetic_collapse(const DiversityMetrics& metrics, double min_mean_distance) {
    if (!std::isfinite(min_mean_distance) || min_mean_distance < 0.0) {
        throw std::invalid_argument("閾値は0以上の有限値である必要があります");
    }
    return metrics.mean_pairwise_distance < min_mean_distance;
}

/*
{
  "責務": { "build_hall_of_fathers": "Champion の昇格記録と系譜・適応度から、歴代の重要な祖先を求める" },
  "処理": [
    "Champion の列を検査する（個体IDが存在する、世代が現世代以下、昇格順に世代が減らない）",
    "初代と現在の Champion を列の先頭と末尾から取る",
    "各 Champion の在位世代数を求め、最長を選ぶ（同点は先）",
    "全個体の祖先を辿って子孫数を数え、最多の個体を選ぶ（同点は ID の小さい方）",
    "突然変異を持ち適応度が未設定でない個体について、両親の高い方からの上昇が最大の個体を選ぶ（正の上昇のみ）"
  ],
  "引数": { "state": "GA の状態", "champions": "Champion の昇格記録の列（昇格順）" },
  "戻り値": { "halls": "歴代の記録" },
  "エラー": { "std::invalid_argument": "Champion の個体IDが存在しない、世代が現世代を超える、または昇格世代が減る場合" }
}
*/
HallOfFathers build_hall_of_fathers(const GaState& state, const std::vector<ChampionRecord>& champions) {
    for (std::size_t i = 0; i < champions.size(); ++i) {
        const ChampionRecord& record = champions[i];
        if (record.id >= state.archive.size()) {
            throw std::invalid_argument("Champion の個体IDが存在しません");
        }
        if (record.generation > state.generation) {
            throw std::invalid_argument("Champion の世代が現世代を超えています");
        }
        if (i > 0 && record.generation < champions[i - 1].generation) {
            throw std::invalid_argument("Champion の昇格世代が減っています");
        }
    }

    HallOfFathers halls;
    if (champions.empty()) {
        return halls;
    }
    halls.first_champion = champions.front().id;
    halls.current_champion = champions.back().id;

    // 在位世代数。次の昇格までの世代数で、最後の Champion は現世代まで在位したとみなす。
    for (std::size_t i = 0; i < champions.size(); ++i) {
        const std::uint32_t reign_end = (i + 1 < champions.size()) ? champions[i + 1].generation : state.generation;
        const std::uint32_t reign = reign_end - champions[i].generation;
        if (!halls.longest_champion.has_value() || reign > halls.longest_reign) {
            halls.longest_champion = champions[i].id;
            halls.longest_reign = reign;
        }
    }

    // 子孫数。各個体の祖先（自分を除く）へ1ずつ加える。
    std::vector<std::size_t> descendants(state.archive.size(), 0);
    for (std::uint64_t id = 0; id < state.archive.size(); ++id) {
        for (const std::uint64_t ancestor : ancestor_set(state, id)) {
            if (ancestor != id) {
                ++descendants[static_cast<std::size_t>(ancestor)];
            }
        }
    }
    for (std::uint64_t id = 0; id < descendants.size(); ++id) {
        if (descendants[static_cast<std::size_t>(id)] > halls.descendant_count) {
            halls.descendant_count = descendants[static_cast<std::size_t>(id)];
            halls.most_descendants_ancestor = id;
        }
    }

    // 最大の有益な突然変異。突然変異を持つ個体で、両親の高い方より適応度が上がったものの最大値。
    for (std::uint64_t id = 0; id < state.archive.size(); ++id) {
        const Individual& individual = state.archive[static_cast<std::size_t>(id)];
        if (!individual.fitness.has_value() || individual.lineage.mutations.empty()) {
            continue;
        }
        std::optional<double> best_parent{};
        for (const std::optional<std::uint64_t>& parent : {individual.lineage.parent_a, individual.lineage.parent_b}) {
            if (!parent.has_value()) {
                continue;
            }
            const std::optional<double>& parent_fitness = individual_at(state, *parent).fitness;
            if (parent_fitness.has_value() && (!best_parent.has_value() || *parent_fitness > *best_parent)) {
                best_parent = parent_fitness;
            }
        }
        if (!best_parent.has_value()) {
            continue;
        }
        const double gain = *individual.fitness - *best_parent;
        if (gain > 0.0 && (!halls.largest_beneficial_mutation.has_value() || gain > halls.mutation_gain)) {
            halls.largest_beneficial_mutation = id;
            halls.mutation_gain = gain;
        }
    }
    return halls;
}

} // namespace kadoka::pure_ga
