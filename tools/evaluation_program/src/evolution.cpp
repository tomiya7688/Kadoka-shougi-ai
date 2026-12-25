#include "kadoka/evaluation_program/evolution.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <utility>

namespace kadoka::evaluation_program {

namespace {

// 定数の範囲と変異の大きさ。仮の値 #319
constexpr double kConstantLimit = 4.0; // 仮の値 #319
constexpr double kConstantSigma = 0.5; // 仮の値 #319
// 乱数で作る式の葉の中で定数を選ぶ確率。仮の値 #319
constexpr double kLeafConstantRate = 0.5; // 仮の値 #319
// 式の葉を選ぶ確率。仮の値 #319
constexpr double kLeafRate = 0.35; // 仮の値 #319
// 引き直しの上限。仮の値 #319
constexpr std::size_t kRetryLimit = 100; // 仮の値 #319

// 二項の演算子。構造変異の置換先になる。
constexpr std::array<NodeKind, 8> kBinaryOps{NodeKind::Add, NodeKind::Sub, NodeKind::Mul,  NodeKind::Div,
                                             NodeKind::Min, NodeKind::Max, NodeKind::Less, NodeKind::Greater};

// 乱数で選べる内部節の種類。
constexpr std::array<NodeKind, 11> kInternalKinds{NodeKind::Add,  NodeKind::Sub,     NodeKind::Mul, NodeKind::Div,
                                                  NodeKind::Min,  NodeKind::Max,     NodeKind::Abs, NodeKind::Clamp,
                                                  NodeKind::Less, NodeKind::Greater, NodeKind::If};

// { 責務: [pick: 0 から n-1 の一様な添字を返す], 処理: ["一様分布で引く"], 引数: {"rng": "乱数生成器", "n": "要素数（1以上）"}, 戻り値: {"index": "添字"} }
std::size_t pick(std::mt19937_64& rng, std::size_t n) {
    return std::uniform_int_distribution<std::size_t>(0, n - 1)(rng);
}

// { 責務: [is_binary: 節が二項の演算子か判定する], 処理: ["二項の表に含まれるか調べる"], 引数: {"kind": "節の種類"}, 戻り値: {"binary": "二項ならtrue"} }
bool is_binary(NodeKind kind) {
    return std::find(kBinaryOps.begin(), kBinaryOps.end(), kind) != kBinaryOps.end();
}

// { 責務: [collect: 部分木の全節を前順で集める], 処理: ["自分を追加し、子を再帰的に集める"], 引数: {"node": "起点", "out": "集める先"}, 戻り値: {}, 副作用: {"out": "節へのポインタを追加する"} }
void collect(Node& node, std::vector<Node*>& out) {
    out.push_back(&node);
    for (Node& child : node.children) {
        collect(child, out);
    }
}

// { 責務: [collect_const: 部分木の全節を前順で読み取り専用に集める], 処理: ["自分を追加し、子を再帰的に集める"], 引数: {"node": "起点", "out": "集める先"}, 戻り値: {}, 副作用: {"out": "節へのポインタを追加する"} }
void collect_const(const Node& node, std::vector<const Node*>& out) {
    out.push_back(&node);
    for (const Node& child : node.children) {
        collect_const(child, out);
    }
}

// { 責務: [random_leaf: 乱数の葉（定数または観測）を作る], 処理: ["定数か観測を選ぶ", "定数は範囲内の一様な値にする"], 引数: {"rng": "乱数生成器"}, 戻り値: {"node": "葉の節"} }
Node random_leaf(std::mt19937_64& rng) {
    Node node;
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    if (unit(rng) < kLeafConstantRate) {
        node.kind = NodeKind::Constant;
        node.constant = std::uniform_real_distribution<double>(-kConstantLimit, kConstantLimit)(rng);
    } else {
        node.kind = NodeKind::Feature;
        node.feature = pick(rng, kFeatureCount);
    }
    return node;
}

// { 責務: [random_tree: 深さの上限内の乱数の部分木を作る], 処理: ["深さの上限に達するか確率で葉を選ぶ", "内部節は種類を選び、arity 個の子を再帰的に作る"], 引数: {"rng": "乱数生成器", "max_depth": "残りの深さ"}, 戻り値: {"node": "作った節"} }
Node random_tree(std::mt19937_64& rng, std::size_t max_depth) {
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    if (max_depth <= 1 || unit(rng) < kLeafRate) {
        return random_leaf(rng);
    }
    Node node;
    node.kind = kInternalKinds[pick(rng, kInternalKinds.size())];
    for (std::size_t i = 0; i < arity_of(node.kind); ++i) {
        node.children.push_back(random_tree(rng, max_depth - 1));
    }
    return node;
}

// { 責務: [safe_fitness: 適応度を比較可能な値にする], 処理: ["NaN と Inf は最小値に置き換える"], 引数: {"value": "適応度"}, 戻り値: {"fitness": "比較可能な適応度"} }
double safe_fitness(double value) {
    return std::isfinite(value) ? value : std::numeric_limits<double>::lowest();
}

// { 責務: [make_individual: 式から個体を作る], 処理: ["正準表記のハッシュを計算する", "適応度を計算して安全な値にする"], 引数: {"program": "式", "fitness": "適応度", "generation": "世代", "operation": "生成方法", "parent_hash": "親のハッシュ"}, 戻り値: {"individual": "個体"} }
Individual make_individual(EvaluationProgram program, const FitnessFn& fitness, std::size_t generation,
                           std::string operation, std::string parent_hash) {
    Individual individual;
    individual.hash = program_hash(program);
    individual.fitness = safe_fitness(fitness(program));
    individual.program = std::move(program);
    individual.generation = generation;
    individual.operation = std::move(operation);
    individual.parent_hash = std::move(parent_hash);
    return individual;
}

// { 責務: [better: 2個体の順序を決める], 処理: ["適応度が大きい方を先にする", "同点は正準表記のハッシュの小さい方を先にする"], 引数: {"a": "個体a", "b": "個体b"}, 戻り値: {"before": "aを先にするならtrue"} }
bool better(const Individual& a, const Individual& b) {
    if (a.fitness != b.fitness) {
        return a.fitness > b.fitness;
    }
    return a.hash < b.hash;
}

// { 責務: [merge_hall: 殿堂入りに個体を加えて上位だけ残す], 処理: ["ハッシュが同じ個体は1つにする", "順序で並べ、上限まで残す"], 引数: {"hall": "殿堂入りの一覧", "candidates": "加える個体", "limit": "保持数"}, 戻り値: {}, 副作用: {"hall": "一覧を更新する"} }
void merge_hall(std::vector<Individual>& hall, const std::vector<Individual>& candidates, std::size_t limit) {
    for (const Individual& candidate : candidates) {
        const bool exists =
            std::any_of(hall.begin(), hall.end(), [&](const Individual& item) { return item.hash == candidate.hash; });
        if (!exists) {
            hall.push_back(candidate);
        }
    }
    std::sort(hall.begin(), hall.end(), better);
    if (hall.size() > limit) {
        hall.resize(limit);
    }
}

} // namespace

// { 責務: [random_program: 上限内の乱数の式を作る], 処理: ["深さの上限まで節を乱数で選ぶ", "ノード数が上限を超えたら引き直す", "引き直しが尽きたら定数 0 を返す"], 引数: {"rng": "乱数生成器", "max_depth": "深さの上限"}, 戻り値: {"program": "生成した式"} }
EvaluationProgram random_program(std::mt19937_64& rng, std::size_t max_depth) {
    const std::size_t depth = std::clamp<std::size_t>(max_depth, 1, kMaxDepth);
    for (std::size_t attempt = 0; attempt < kRetryLimit; ++attempt) {
        EvaluationProgram program{random_tree(rng, depth)};
        if (validate_program(program)) {
            return program;
        }
    }
    // 引き直しが尽きた時は、常に有効な定数 0 を返す
    EvaluationProgram fallback;
    fallback.root.kind = NodeKind::Constant;
    return fallback;
}

// { 責務: [mutate: 親の式から1つの変異を作る], 処理: ["定数があり確率が当たれば係数変異を行う", "それ以外は構造変異を行う（二項の演算子の置換、観測の付け替え、部分木の置換）", "validate_program で検査し、違反なら親を返す"], 引数: {"parent": "親の式", "rng": "乱数生成器", "record": "変異の記録の出力先（省略可）"}, 戻り値: {"child": "変異後の式。拒否時は親と同じ"}, 副作用: {"record": "変異の種類と内容を書く"} }
EvaluationProgram mutate(const EvaluationProgram& parent, std::mt19937_64& rng, MutationRecord* record) {
    EvaluationProgram child = parent;
    std::vector<Node*> nodes;
    collect(child.root, nodes);
    std::vector<Node*> constants;
    for (Node* node : nodes) {
        if (node->kind == NodeKind::Constant) {
            constants.push_back(node);
        }
    }

    MutationRecord applied;
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    if (!constants.empty() && unit(rng) < 0.5) {
        // 係数変異: 定数の値だけを変える（構造は変えない）
        Node* target = constants[pick(rng, constants.size())];
        const double noise = std::normal_distribution<double>(0.0, kConstantSigma)(rng);
        target->constant = std::clamp(target->constant + noise, -kConstantLimit, kConstantLimit);
        applied = {MutationKind::Coefficient, "定数の変異"};
    } else {
        // 構造変異: 節を選び、観測の付け替え・演算子の置換・部分木の置換のいずれかを行う
        Node* target = nodes[pick(rng, nodes.size())];
        if (target->kind == NodeKind::Feature) {
            target->feature = pick(rng, kFeatureCount);
            applied = {MutationKind::Structural, "観測の付け替え"};
        } else if (is_binary(target->kind) && unit(rng) < 0.5) {
            target->kind = kBinaryOps[pick(rng, kBinaryOps.size())];
            applied = {MutationKind::Structural, "二項演算子の置換"};
        } else {
            *target = random_tree(rng, 2);
            applied = {MutationKind::Structural, "部分木の置換"};
        }
    }

    if (!validate_program(child)) {
        // 複雑度や文法の違反は子を作らず、親を返す
        if (record != nullptr) {
            *record = {MutationKind::Structural, "上限違反のため拒否"};
        }
        return parent;
    }
    if (record != nullptr) {
        *record = applied;
    }
    return child;
}

// { 責務: [crossover: 2つの式の部分木を交換して子を作る], 処理: ["親 a の節を1つ選ぶ", "親 b の節を1つ選んで複製し、a の節と置き換える", "validate_program で検査し、違反なら a を返す"], 引数: {"a": "第1の親", "b": "第2の親（部分木の提供元）", "rng": "乱数生成器"}, 戻り値: {"child": "交叉後の式"} }
EvaluationProgram crossover(const EvaluationProgram& a, const EvaluationProgram& b, std::mt19937_64& rng) {
    EvaluationProgram child = a;
    std::vector<Node*> targets;
    collect(child.root, targets);
    std::vector<const Node*> donors;
    collect_const(b.root, donors);

    Node* target = targets[pick(rng, targets.size())];
    const Node donor = *donors[pick(rng, donors.size())];
    *target = donor;
    if (!validate_program(child)) {
        return a;
    }
    return child;
}

// { 責務: [tune_constants: 定数の値を山登りで調整する], 処理: ["定数節ごとに +刻みと -刻みを試す", "適応度が上がった時だけ採用する", "回数分繰り返す（同点・悪化は採用しない）"], 引数: {"program": "調整する式", "fitness": "適応度", "rounds": "調整の回数", "step": "初期の刻み幅"}, 戻り値: {"program": "調整後の式（改善しなければ元と同じ）"}, 副作用: {"なし": "入力を変更しない"}, 補足: ["決定的に動く（乱数を使わない）", "数値は式の明示的な parameter として残す"] }
EvaluationProgram tune_constants(const EvaluationProgram& program, const FitnessFn& fitness, std::size_t rounds,
                                 double step) {
    EvaluationProgram best = program;
    double best_fitness = safe_fitness(fitness(best));
    for (std::size_t round = 0; round < rounds; ++round) {
        bool changed = false;
        std::vector<Node*> nodes;
        collect(best.root, nodes);
        for (Node* node : nodes) {
            if (node->kind != NodeKind::Constant) {
                continue;
            }
            // 同点や悪化は採用せず、元の値へ戻す
            const double original = node->constant;
            for (const double delta : {step, -step}) {
                node->constant = std::clamp(original + delta, -kConstantLimit, kConstantLimit);
                const double candidate = safe_fitness(fitness(best));
                if (candidate > best_fitness) {
                    best_fitness = candidate;
                    changed = true;
                    break;
                }
                node->constant = original;
            }
        }
        if (!changed) {
            break;
        }
    }
    return best;
}

// { 責務: [evolve: 式の集団を世代ごとに変異・交叉・選択して最良の式を探す], 処理: ["空の個体数なら結果なしを返す", "重複しない初期集団を作って適応度順に並べる", "各世代で交叉か変異の子を作り、重複を除く", "上位の集団と殿堂入りを残す", "最後に最良の式の定数を調整する"], 引数: {"config": "探索の設定", "fitness": "適応度"}, 戻り値: {"result": "探索の結果"}, 副作用: {"なし": "外部の状態を変更しない。公式 AI の数値は変えない"}, エラー: {"empty": "population_size が 0 の時は valid を false にする"}, 補足: ["同点は正準表記のハッシュの小さい順で決める"] }
EvolutionResult evolve(const EvolutionConfig& config, const FitnessFn& fitness) {
    EvolutionResult result;
    if (config.population_size == 0) {
        // 空の候補では探索しない
        return result;
    }

    std::mt19937_64 rng(config.seed);
    // 生成済みの正準表記のハッシュ。重複の子を捨てるために使う
    std::set<std::string> seen;
    std::vector<Individual> population;

    // 重複しない初期集団を作る（引き直しには上限を設ける）
    const std::size_t init_limit = config.population_size * 20;
    for (std::size_t attempt = 0; attempt < init_limit && population.size() < config.population_size; ++attempt) {
        Individual individual = make_individual(random_program(rng, config.max_depth), fitness, 0, "init", "");
        if (seen.insert(individual.hash).second) {
            population.push_back(std::move(individual));
        }
    }
    if (population.empty()) {
        return result;
    }
    std::sort(population.begin(), population.end(), better);

    std::vector<Individual> hall;
    merge_hall(hall, population, config.hall_of_fame_size);

    for (std::size_t generation = 1; generation <= config.generations; ++generation) {
        // 親は上位半分から選ぶ。親自身は次の世代へ残す（エリート保存）
        std::vector<Individual> next = population;
        const std::size_t parents = std::max<std::size_t>(1, population.size() / 2);
        const std::size_t child_limit = population.size() * 20;
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        for (std::size_t attempt = 0; attempt < child_limit && next.size() < population.size() * 2; ++attempt) {
            const Individual& parent = population[pick(rng, parents)];
            Individual child;
            if (population.size() > 1 && unit(rng) < config.crossover_rate) {
                const Individual& other = population[pick(rng, parents)];
                child = make_individual(crossover(parent.program, other.program, rng), fitness, generation, "crossover",
                                        parent.hash);
            } else {
                MutationRecord record;
                EvaluationProgram mutated = mutate(parent.program, rng, &record);
                const std::string operation = record.kind == MutationKind::Coefficient ? "coefficient" : "structural";
                child = make_individual(std::move(mutated), fitness, generation, operation, parent.hash);
            }
            if (seen.insert(child.hash).second) {
                next.push_back(std::move(child));
            }
        }
        std::sort(next.begin(), next.end(), better);
        if (next.size() > config.population_size) {
            next.resize(config.population_size);
        }
        population = std::move(next);
        merge_hall(hall, population, config.hall_of_fame_size);
    }

    // 最良の式の定数を山登りで調整し、改善した時だけ置き換える
    Individual best = population.front();
    EvaluationProgram tuned = tune_constants(best.program, fitness, config.constant_rounds, config.constant_step);
    if (program_hash(tuned) != best.hash) {
        Individual candidate = make_individual(std::move(tuned), fitness, config.generations, "coefficient", best.hash);
        if (better(candidate, best)) {
            best = std::move(candidate);
        }
    }
    merge_hall(hall, {best}, config.hall_of_fame_size);

    result.valid = true;
    result.best = std::move(best);
    result.hall_of_fame = std::move(hall);
    return result;
}

} // namespace kadoka::evaluation_program
