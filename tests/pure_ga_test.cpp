#include "kadoka/pure_ga/ga.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pure_ga::CrossoverType;
using kadoka::pure_ga::DecodedConfig;
using kadoka::pure_ga::GaConfig;
using kadoka::pure_ga::GaState;
using kadoka::pure_ga::Genome;
using kadoka::pure_ga::GenomeSchema;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件、message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽なら std::runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [target_fitness: 固定の目標ベクトルへの近さを適応度とする決定的な評価関数を作る（テスト用）],
//   処理: [1: 各遺伝子と目標値の差の二乗和の負値を返す関数を作る],
//   引数: [schema: GenomeV1 の定義],
//   戻り値: [評価関数],
//   エラー: []
// }
std::function<double(const Genome&)> target_fitness(const GenomeSchema& schema) {
    return [schema](const Genome& genome) {
        double sum = 0.0;
        for (std::size_t g = 0; g < genome.values.size(); ++g) {
            const double target = 0.3 * static_cast<double>(g % 5) - 0.5; // テスト用の目標値
            const double diff = genome.values[g] - target;
            sum -= diff * diff;
        }
        return sum;
    };
}

// {
//   責務: [best_fitness: 現世代の最良の適応度を返す],
//   処理: [1: 現世代の個体の適応度の最大値を求める],
//   引数: [state: GA の状態],
//   戻り値: [最良の適応度],
//   エラー: []
// }
double best_fitness(const GaState& state) {
    double best = -1e300;
    for (const std::uint64_t id : state.population) {
        best = std::max(best, *state.archive[static_cast<std::size_t>(id)].fitness);
    }
    return best;
}

// {
//   責務: [run_generations: 指定世代数だけ評価と1世代進めを繰り返す],
//   処理: [1: 世代ごとに適応度を設定して step する],
//   引数: [state: GA の状態、schema: GenomeV1 の定義、generations: 世代数],
//   戻り値: [],
//   エラー: [GA の例外をそのまま送出する]
// }
void run_generations(GaState& state, const GenomeSchema& schema, const int generations) {
    for (int i = 0; i < generations; ++i) {
        kadoka::pure_ga::assign_fitness(state, target_fitness(schema));
        kadoka::pure_ga::step(state, schema);
    }
}

// {
//   責務: [test_decode: Decoder が名前付き表を作り、遺伝子数の不一致を拒否することを検証する],
//   処理: [1: 既定 schema で16個の重みができることを確認する 2: 遺伝子数が違えば例外になることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_decode() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig config;
    GaState state = kadoka::pure_ga::initialize(schema, config);
    const DecodedConfig decoded = kadoka::pure_ga::decode(schema, state.archive.front().genome);
    require(decoded.weights.size() == schema.genes.size(), "decode: 重みの個数が遺伝子数と一致しません");
    require(decoded.weights.count("king_safety_weight") == 1, "decode: 名前付きの重みが見つかりません");

    Genome short_genome;
    short_genome.values = {0.0};
    bool rejected = false;
    try {
        (void)kadoka::pure_ga::decode(schema, short_genome);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "decode: 遺伝子数の不一致を拒否していません");
}

// {
//   責務: [test_initialization: 初期個体が範囲内に収まり、seed が同じなら同じ、違えば違うことを検証する],
//   処理: [1: 初期遺伝子の範囲を検査する 2: 同じ seed の再現性と異なる seed の差を検査する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_initialization() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig config;
    config.seed = 11;
    const GaState a = kadoka::pure_ga::initialize(schema, config);
    const GaState b = kadoka::pure_ga::initialize(schema, config);
    require(a.population.size() == config.population_size, "init: 個体数が設定と一致しません");
    for (const auto& individual : a.archive) {
        for (std::size_t g = 0; g < schema.genes.size(); ++g) {
            const double v = individual.genome.values[g];
            require(v >= schema.genes[g].min_value && v <= schema.genes[g].max_value, "init: 初期値が範囲外です");
        }
    }
    require(kadoka::pure_ga::serialize(a) == kadoka::pure_ga::serialize(b), "init: 同じ seed で結果が変わりました");

    config.seed = 12;
    const GaState c = kadoka::pure_ga::initialize(schema, config);
    require(kadoka::pure_ga::serialize(a) != kadoka::pure_ga::serialize(c), "init: 異なる seed で同じ結果になりました");
}

// {
//   責務: [test_elitism_and_selection: elitism により最良の適応度が世代をまたいで下がらないことを検証する],
//   処理: [1: 30世代進め、各世代の最良値が前世代以上であることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_elitism_and_selection() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig config;
    config.seed = 21;
    GaState state = kadoka::pure_ga::initialize(schema, config);
    double previous = -1e300;
    for (int i = 0; i < 30; ++i) {
        kadoka::pure_ga::assign_fitness(state, target_fitness(schema));
        const double best = best_fitness(state);
        require(best >= previous, "elitism: 最良の適応度が下がりました");
        previous = best;
        kadoka::pure_ga::step(state, schema);
    }
    require(state.generation == 30, "elitism: 世代番号が一致しません");
}

// {
//   責務: [test_mutation_bounds: 突然変異と交叉の結果が範囲内に収まり、記録されることを検証する],
//   処理: [1: uniform と blend の両方で20世代進める 2: 全遺伝子が範囲内であることと突然変異の記録があることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_mutation_bounds() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    for (const CrossoverType type : {CrossoverType::kUniform, CrossoverType::kBlend}) {
        GaConfig config;
        config.seed = 31;
        config.crossover = type;
        config.mutation_rate = 0.5;
        GaState state = kadoka::pure_ga::initialize(schema, config);
        run_generations(state, schema, 20);
        std::size_t events = 0;
        for (const auto& individual : state.archive) {
            events += individual.lineage.mutations.size();
            for (std::size_t g = 0; g < schema.genes.size(); ++g) {
                const double v = individual.genome.values[g];
                require(v >= schema.genes[g].min_value && v <= schema.genes[g].max_value,
                        "mutation: 範囲外の値があります");
            }
        }
        require(events > 0, "mutation: 突然変異の記録がありません");
    }
}

// {
//   責務: [test_lineage_and_kinship: 系譜が親より後の ID を指さず、祖先と近親度が正しいことを検証する],
//   処理: [1: 系譜の親 ID が自分より小さいことを確認する 2: 祖先集合に自分が含まれることを確認する 3: 同一個体の近親度1、別の初期個体の近親度0を確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_lineage_and_kinship() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig config;
    config.seed = 41;
    GaState state = kadoka::pure_ga::initialize(schema, config);
    run_generations(state, schema, 5);
    for (std::uint64_t id = 0; id < state.archive.size(); ++id) {
        const auto& lineage = state.archive[static_cast<std::size_t>(id)].lineage;
        if (lineage.parent_a.has_value()) {
            require(*lineage.parent_a < id, "lineage: 父の ID が子より小さくありません");
        }
        if (lineage.parent_b.has_value()) {
            require(*lineage.parent_b < id, "lineage: 母の ID が子より小さくありません");
        }
    }
    const std::uint64_t last = state.population.front();
    const std::vector<std::uint64_t> ancestors = kadoka::pure_ga::ancestor_set(state, last);
    require(std::find(ancestors.begin(), ancestors.end(), last) != ancestors.end(),
            "lineage: 祖先集合に自分がありません");
    require(kadoka::pure_ga::kinship(state, last, last) == 1.0, "kinship: 同一個体の近親度が1ではありません");
    require(kadoka::pure_ga::kinship(state, 0, 1) == 0.0, "kinship: 別の初期個体の近親度が0ではありません");
}

// {
//   責務: [test_checkpoint_resume: 途中で保存して再開しても、続けて実行した場合と同じ状態になることを検証する],
//   処理: [1: 5世代を続けて実行した結果を保存する 2: 3世代後に保存し、復元して2世代進めた結果と比較する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_checkpoint_resume() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig config;
    config.seed = 51;
    GaState straight = kadoka::pure_ga::initialize(schema, config);
    run_generations(straight, schema, 5);

    GaState first = kadoka::pure_ga::initialize(schema, config);
    run_generations(first, schema, 3);
    const std::string saved = kadoka::pure_ga::serialize(first);
    GaState resumed = kadoka::pure_ga::deserialize(saved, schema);
    run_generations(resumed, schema, 2);
    require(kadoka::pure_ga::serialize(resumed) == kadoka::pure_ga::serialize(straight),
            "checkpoint: 再開後の状態が連続実行と一致しません");
}

// {
//   責務: [test_checkpoint_rejects: 版や遺伝子数が違うチェックポイントを拒否することを検証する],
//   処理: [1: 版を書き換えたものを拒否することを確認する 2: 遺伝子数が違う schema で拒否することを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_checkpoint_rejects() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig config;
    config.seed = 61;
    const GaState state = kadoka::pure_ga::initialize(schema, config);
    std::string text = kadoka::pure_ga::serialize(state);

    std::string wrong_version = text;
    wrong_version.replace(wrong_version.find(" 1\n"), 3, " 99\n");
    bool rejected = false;
    try {
        (void)kadoka::pure_ga::deserialize(wrong_version, schema);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "checkpoint: 版の違いを拒否していません");

    GenomeSchema smaller = schema;
    smaller.genes.pop_back();
    rejected = false;
    try {
        (void)kadoka::pure_ga::deserialize(text, smaller);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "checkpoint: 遺伝子数の違いを拒否していません");
}

// {
//   責務: [test_invalid_usage: 不正な設定と未評価での step を拒否することを検証する],
//   処理: [1: elite_count が個体数以上の設定を拒否することを確認する 2: 未評価の step を拒否することを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_invalid_usage() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig bad;
    bad.elite_count = bad.population_size;
    bool rejected = false;
    try {
        (void)kadoka::pure_ga::initialize(schema, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "invalid: elite_count の不正を拒否していません");

    GaState state = kadoka::pure_ga::initialize(schema, GaConfig{});
    rejected = false;
    try {
        kadoka::pure_ga::step(state, schema);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected, "invalid: 未評価の step を拒否していません");
}

// {
//   責務: [test_diversity: 多様性指標が有限で0以上になり、初期集団が散らばっていることを検証する],
//   処理: [1: 初期集団の多様性を計算する 2: 遺伝子数分の分散と正の平均距離があることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [検証に失敗した場合 std::runtime_error]
// }
void test_diversity() {
    const GenomeSchema schema = kadoka::pure_ga::default_schema();
    GaConfig config;
    config.seed = 71;
    const GaState state = kadoka::pure_ga::initialize(schema, config);
    const auto metrics = kadoka::pure_ga::diversity(state, schema);
    require(metrics.per_gene_variance.size() == schema.genes.size(), "diversity: 分散の個数が遺伝子数と一致しません");
    for (const double v : metrics.per_gene_variance) {
        require(v >= 0.0, "diversity: 分散が負です");
    }
    require(metrics.mean_pairwise_distance > 0.0, "diversity: 初期集団の距離が0です");
}

// {
//   責務: [test_fitness_aggregation: 対局結果の集約（平均得点と減点）と不正入力の拒否を検証する],
//   処理: [1: 既知の結果列の適応度を期待値と比べる 2: 不正な入力が invalid_argument になることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と異なる場合は std::runtime_error]
// }
void test_fitness_aggregation() {
    using kadoka::pure_ga::FitnessPenalty;
    using kadoka::pure_ga::MatchRecord;
    const std::vector<MatchRecord> records = {
        {1.0, 0, false},
        {0.0, 2, false},
        {0.5, 0, true},
    };
    const FitnessPenalty penalty{0.01, 0.5};
    const double expected = 0.5 - 0.01 * 2.0 / 3.0 - 0.5 / 3.0;
    const double actual = kadoka::pure_ga::aggregate_fitness(records, penalty);
    require(std::abs(actual - expected) < 1e-12, "aggregate_fitness: 集約の値が期待と一致しません");

    const auto rejects = [&](const std::vector<MatchRecord>& r, const FitnessPenalty& p) {
        try {
            static_cast<void>(kadoka::pure_ga::aggregate_fitness(r, p));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects({}, penalty), "aggregate_fitness: 空の結果を拒否していません");
    require(rejects({{1.5, 0, false}}, penalty), "aggregate_fitness: 範囲外の得点を拒否していません");
    require(rejects(records, FitnessPenalty{-0.1, 0.5}), "aggregate_fitness: 負の減点を拒否していません");
}

// {
//   責務: [test_collapse: 遺伝的崩壊の判定（平均距離と閾値の比較）と不正な閾値の拒否を検証する],
//   処理: [1: 距離が閾値未満なら崩壊とみなす 2: 負の閾値を拒否する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と異なる場合は std::runtime_error]
// }
void test_collapse() {
    kadoka::pure_ga::DiversityMetrics metrics;
    metrics.mean_pairwise_distance = 0.01;
    require(kadoka::pure_ga::is_genetic_collapse(metrics, 0.05),
            "is_genetic_collapse: 距離が閾値未満なのに崩壊と判定しません");
    require(!kadoka::pure_ga::is_genetic_collapse(metrics, 0.0),
            "is_genetic_collapse: 距離が閾値以上なのに崩壊と判定しました");
    bool rejected = false;
    try {
        static_cast<void>(kadoka::pure_ga::is_genetic_collapse(metrics, -1.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "is_genetic_collapse: 負の閾値を拒否していません");
}

} // namespace

int main() {
    try {
        test_decode();
        test_initialization();
        test_elitism_and_selection();
        test_mutation_bounds();
        test_lineage_and_kinship();
        test_checkpoint_resume();
        test_checkpoint_rejects();
        test_invalid_usage();
        test_diversity();
        test_fitness_aggregation();
        test_collapse();
    } catch (const std::exception& e) {
        std::cerr << "pure_ga_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "pure_ga_test passed\n";
    return 0;
}
