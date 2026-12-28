#include "kadoka/formula_search/formula_evolution.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::formula_search {
namespace {

/* {"責務": {"Token": "正規形の演算子名と演算子・個数の対応"}, "フィールド": {"name": "名前", "op": "演算子", "arity": "子の数"}} */
struct Token {
    std::string_view name;
    Op op;
    std::size_t arity;
};

/* {"責務": {"kTokens": "演算ノードの対応表"}, "フィールド": {"kTokens": "canonical_textの演算子名"}} */
constexpr Token kTokens[] = {
    {"+", Op::Add, 2},          {"-", Op::Sub, 2},     {"*", Op::Mul, 2},   {"pdiv", Op::ProtectedDiv, 2},
    {"min", Op::Min, 2},        {"max", Op::Max, 2},   {"abs", Op::Abs, 1}, {"log1p", Op::Log1p, 1},
    {"ssqrt", Op::SafeSqrt, 1}, {"clip", Op::Clip, 3}, {"<", Op::Less, 2},  {"if", Op::Conditional, 3}};

/* {"責務": {"parse_number": "文字列全体を数値として読む"}, "処理": ["from_charsで読み残しを拒否する"],
    "引数": {"text": "文字列"}, "戻り値": {"value": "値"}, "エラー": {"std::invalid_argument": "数値でない"}} */
template <typename T> T parse_number(const std::string_view text) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        throw std::invalid_argument("invalid number in formula document");
    return value;
}

/* {"責務": {"parse_node": "1ノードを読む"}, "処理": ["葉か括弧式かを判定し、子を再帰的に読む"],
    "引数": {"text": "残りの文字列（読んだ分を進める）", "depth": "深さ"}, "戻り値": {"node": "ノード"},
    "エラー": {"std::invalid_argument": "形式違反"}} */
Node parse_node(std::string_view& text, const std::size_t depth) {
    if (depth > kMaxDepth || text.empty())
        throw std::invalid_argument("formula text is too deep or truncated");
    Node node;
    if (text.front() != '(') {
        const auto end = std::min(text.find_first_of(" )"), text.size());
        const auto word = text.substr(0, end);
        text.remove_prefix(end);
        node.op = Op::Feature;
        if (word == "Q")
            node.feature = Feature::Q;
        else if (word == "P")
            node.feature = Feature::P;
        else if (word == "N_parent")
            node.feature = Feature::NParent;
        else if (word == "N_child")
            node.feature = Feature::NChild;
        else if (!word.empty() && word.front() == 'c') {
            node.op = Op::Constant;
            node.constant = parse_number<double>(word.substr(1));
        } else {
            throw std::invalid_argument("unknown leaf in formula text");
        }
        return node;
    }
    text.remove_prefix(1);
    const auto name = text.substr(0, std::min(text.find(' '), text.size()));
    const auto token =
        std::find_if(std::begin(kTokens), std::end(kTokens), [&](const Token& item) { return item.name == name; });
    if (token == std::end(kTokens))
        throw std::invalid_argument("unknown operator in formula text");
    text.remove_prefix(name.size());
    node.op = token->op;
    for (std::size_t i = 0; i < token->arity; ++i) {
        if (text.empty() || text.front() != ' ')
            throw std::invalid_argument("missing operand in formula text");
        text.remove_prefix(1);
        node.children.push_back(parse_node(text, depth + 1));
    }
    if (text.empty() || text.front() != ')')
        throw std::invalid_argument("unclosed formula text");
    text.remove_prefix(1);
    return node;
}

/* {"責務": {"fold_node": "部分木の定数を畳み込む"}, "処理": ["子を先に畳み、全て定数なら評価して葉にする"],
    "引数": {"node": "書き換える節"}, "戻り値": [], "副作用": {"node": "定数の葉に置き換わることがある"}} */
void fold_node(Node& node) {
    for (auto& child : node.children)
        fold_node(child);
    const bool constant_children = !node.children.empty() && node.op != Op::Less &&
                                   std::all_of(node.children.begin(), node.children.end(),
                                               [](const Node& child) { return child.op == Op::Constant; });
    if (!constant_children || node.op == Op::Conditional)
        return;
    const auto value = FormulaSpec(node).evaluate({});
    if (value && std::abs(*value) <= kMaxConstantAbs) {
        Node leaf;
        leaf.constant = *value;
        node = std::move(leaf);
    }
}

/* {"責務": {"collect_real": "実数型の部分木を集める"}, "処理": ["Less以外の節を前順に集める"],
    "引数": {"node": "根", "out": "出力"}, "戻り値": [], "副作用": {"out": "節を追加する"}} */
void collect_real(Node& node, std::vector<Node*>& out) {
    if (node.op != Op::Less)
        out.push_back(&node);
    for (auto& child : node.children)
        collect_real(child, out);
}

/* {"責務": {"try_candidate": "検証と畳み込みを通った候補を作る"}, "処理": ["上限違反は捨てる"],
    "引数": {"root": "根", "parents": "親", "mutation": "操作"}, "戻り値": {"candidate": "候補。違反ならnullopt"}} */
std::optional<Candidate> try_candidate(Node root, std::vector<std::uint64_t> parents, std::string mutation) {
    try {
        return Candidate{fold_constants(FormulaSpec(std::move(root))), std::move(parents), std::move(mutation)};
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
}

/* {"責務": {"random_leaf": "特徴量か小さな定数の葉"}, "処理": ["4分の3で特徴量"], "引数": {"g": "生成器"},
    "戻り値": {"node": "葉"}} */
Node random_leaf(FormulaGenerator& g) {
    static constexpr double constants[] = {-1.0, 0.0, 0.25, 0.5, 1.0, 1.5, 2.0, 4.0};
    Node node;
    if (g.index(4) != 0) {
        node.op = Op::Feature;
        node.feature = static_cast<Feature>(g.index(4));
    } else {
        node.constant = constants[g.index(std::size(constants))];
    }
    return node;
}

/* {"責務": {"random_tree": "実数型のランダムな小さな木"}, "処理": ["深さが尽きるか3分の1で葉、他は演算子を選ぶ"],
    "引数": {"g": "生成器", "depth": "残りの深さ"}, "戻り値": {"node": "木"}} */
Node random_tree(FormulaGenerator& g, const std::size_t depth) {
    if (depth <= 1 || g.index(3) == 0)
        return random_leaf(g);
    const Token& token = kTokens[g.index(std::size(kTokens))];
    if (token.op == Op::Less)
        return random_leaf(g);
    Node node;
    node.op = token.op;
    for (std::size_t i = 0; i < token.arity; ++i) {
        if (node.op == Op::Conditional && i == 0) {
            Node less;
            less.op = Op::Less;
            less.children = {random_leaf(g), random_leaf(g)};
            node.children.push_back(std::move(less));
        } else {
            node.children.push_back(random_tree(g, depth - 1));
        }
    }
    return node;
}

/* {"責務": {"join_hashes": "数値の列をカンマ区切りにする"}, "処理": [], "引数": {"values": "列"},
    "戻り値": {"text": "文字列"}} */
std::string join_hashes(const std::vector<std::uint64_t>& values) {
    std::string text;
    for (const auto value : values)
        text += (text.empty() ? "" : ",") + std::to_string(value);
    return text;
}

} // namespace

std::vector<std::string> split_fields(std::string_view line, const char separator) {
    std::vector<std::string> fields;
    while (true) {
        const auto end = line.find(separator);
        fields.emplace_back(line.substr(0, end));
        if (end == std::string_view::npos)
            return fields;
        line.remove_prefix(end + 1);
    }
}

FormulaSpec parse_formula(std::string_view text) {
    Node root = parse_node(text, 1);
    if (!text.empty())
        throw std::invalid_argument("trailing characters in formula text");
    return FormulaSpec(std::move(root));
}

FormulaSpec fold_constants(const FormulaSpec& spec) {
    Node root = spec.root();
    fold_node(root);
    return FormulaSpec(std::move(root));
}

FormulaGenerator::FormulaGenerator(const std::uint64_t seed) : rng_(seed) {}

std::size_t FormulaGenerator::index(const std::size_t bound) {
    return static_cast<std::size_t>(rng_() % bound);
}

Candidate FormulaGenerator::random_formula() {
    while (true) {
        if (auto candidate = try_candidate(random_tree(*this, 4), {}, "random"))
            return *candidate;
    }
}

std::vector<Candidate> FormulaGenerator::initial_population(const std::size_t size) {
    std::vector<Candidate> population{{make_uct_formula(1.0), {}, "uct"}, {make_puct_formula(1.5), {}, "puct"}};
    std::set<std::uint64_t> seen{population[0].spec.canonical_hash(), population[1].spec.canonical_hash()};
    for (std::size_t attempt = 0; population.size() < size && attempt < size * 16; ++attempt) {
        const double c = 0.25 * static_cast<double>(1 + index(16));
        Candidate candidate =
            attempt % 2 == 0 ? Candidate{index(2) == 0 ? make_puct_formula(c) : make_uct_formula(c), {}, "constant"}
                             : random_formula();
        if (seen.insert(candidate.spec.canonical_hash()).second)
            population.push_back(std::move(candidate));
    }
    return population;
}

Candidate FormulaGenerator::mutate(const FormulaSpec& parent) {
    const auto parent_hash = parent.canonical_hash();
    for (int attempt = 0; attempt < 64; ++attempt) {
        Node root = parent.root();
        std::vector<Node*> nodes;
        collect_real(root, nodes);
        Node& target = *nodes[index(nodes.size())];
        std::string mutation;
        const std::size_t kind = index(5);
        if (kind == 0) {
            mutation = "subtree";
            target = random_tree(*this, 3);
        } else if (kind == 1 && target.children.size() == 2) {
            mutation = "operator";
            static constexpr Op binary[] = {Op::Add, Op::Sub, Op::Mul, Op::ProtectedDiv, Op::Min, Op::Max};
            target.op = binary[index(std::size(binary))];
        } else if (kind == 2 && target.op == Op::Constant) {
            mutation = "constant";
            static constexpr double factors[] = {0.5, 0.8, 1.25, 2.0, -1.0};
            target.constant = target.constant == 0.0 ? 0.25 : target.constant * factors[index(std::size(factors))];
        } else if (kind == 3) {
            // 特徴量の追加: 部分木に特徴量の項を足す
            mutation = "add_feature";
            Node leaf;
            leaf.op = Op::Feature;
            leaf.feature = static_cast<Feature>(index(4));
            Node sum;
            sum.op = index(2) == 0 ? Op::Add : Op::Mul;
            sum.children = {target, leaf};
            target = std::move(sum);
        } else if (kind == 4 && target.children.size() == 2 && target.op != Op::Less) {
            // 特徴量や項の削除: 二項演算を片方の子にする
            mutation = "remove_term";
            Node kept = target.children[index(2)];
            target = std::move(kept);
        } else {
            continue;
        }
        auto candidate = try_candidate(std::move(root), {parent_hash}, mutation);
        if (candidate && candidate->spec.canonical_hash() != parent_hash)
            return *candidate;
    }
    return random_formula();
}

Candidate FormulaGenerator::crossover(const FormulaSpec& first, const FormulaSpec& second) {
    const std::vector<std::uint64_t> parents{first.canonical_hash(), second.canonical_hash()};
    for (int attempt = 0; attempt < 64; ++attempt) {
        Node root = first.root();
        Node donor = second.root();
        std::vector<Node*> targets;
        std::vector<Node*> donors;
        collect_real(root, targets);
        collect_real(donor, donors);
        *targets[index(targets.size())] = *donors[index(donors.size())];
        auto candidate = try_candidate(std::move(root), parents, "crossover");
        if (candidate && candidate->spec.canonical_hash() != parents[0])
            return *candidate;
    }
    return mutate(first);
}

Candidate optimize_constants(const FormulaSpec& spec, const std::function<double(const FormulaSpec&)>& fitness,
                             const std::size_t budget) {
    FormulaSpec best = spec;
    std::size_t used = budget > 0 ? 1 : 0;
    double best_fitness = budget > 0 ? fitness(spec) : 0.0;
    bool improved = true;
    while (improved && used < budget) {
        improved = false;
        std::vector<Node*> nodes;
        Node probe = best.root();
        collect_real(probe, nodes);
        for (std::size_t i = 0; i < nodes.size() && used < budget; ++i) {
            if (nodes[i]->op != Op::Constant)
                continue;
            for (const double factor : {2.0, 0.5, 1.25, 0.8}) {
                if (used >= budget)
                    break;
                Node root = best.root();
                std::vector<Node*> targets;
                collect_real(root, targets);
                targets[i]->constant *= factor;
                if (std::abs(targets[i]->constant) > kMaxConstantAbs)
                    continue;
                FormulaSpec trial(std::move(root));
                ++used;
                const double score = fitness(trial);
                if (score > best_fitness) {
                    best = std::move(trial);
                    best_fitness = score;
                    improved = true;
                }
            }
        }
    }
    return {std::move(best), {spec.canonical_hash()}, "constopt:" + std::to_string(used)};
}

FormulaArchive::FormulaArchive(const std::size_t capacity) : capacity_(capacity) {
    if (capacity == 0)
        throw std::invalid_argument("archive capacity must be positive");
}

bool FormulaArchive::add(const Candidate& candidate, const std::uint64_t seed) {
    const auto hash = candidate.spec.canonical_hash();
    if (records_.size() >= capacity_ || records_.count(hash) != 0)
        return false;
    FormulaRecord record;
    record.text = candidate.spec.canonical_text();
    record.hash = hash;
    record.parents = candidate.parents;
    record.mutation = candidate.mutation;
    record.seed = seed;
    record.cost = candidate.spec.node_count();
    records_.emplace(hash, std::move(record));
    return true;
}

FormulaRecord* FormulaArchive::find(const std::uint64_t hash) {
    const auto it = records_.find(hash);
    return it == records_.end() ? nullptr : &it->second;
}

const std::map<std::uint64_t, FormulaRecord>& FormulaArchive::records() const noexcept {
    return records_;
}

std::vector<std::uint64_t> FormulaArchive::elites() const {
    std::map<std::string, const FormulaRecord*> best;
    for (const auto& [hash, record] : records_) {
        if (record.niche.empty() || record.status == FormulaStatus::Rejected)
            continue;
        auto& slot = best[record.niche];
        if (slot == nullptr || record.fitness > slot->fitness)
            slot = &record;
    }
    std::vector<std::uint64_t> result;
    for (const auto& [niche, record] : best)
        result.push_back(record->hash);
    return result;
}

std::string FormulaArchive::serialize() const {
    std::string text = "kadoka.formula_archive\t1\t" + std::to_string(capacity_) + "\n";
    for (const auto& [hash, record] : records_) {
        std::string refs;
        for (const auto& ref : record.evaluations) {
            if (ref.find_first_of(",\t\n") != std::string::npos)
                throw std::invalid_argument("evaluation reference must not contain separators");
            refs += (refs.empty() ? "" : ",") + ref;
        }
        for (const auto* field : {&record.mutation, &record.feature_schema, &record.niche}) {
            if (field->find_first_of("\t\n") != std::string::npos)
                throw std::invalid_argument("record field must not contain tab or newline");
        }
        char fitness[64];
        const auto end = std::to_chars(fitness, fitness + sizeof(fitness), record.fitness).ptr;
        text += std::to_string(hash) + "\t" + record.text + "\t" + join_hashes(record.parents) + "\t" +
                record.mutation + "\t" + std::to_string(record.seed) + "\t" + std::to_string(record.generator_version) +
                "\t" + record.feature_schema + "\t" + refs + "\t" + std::to_string(static_cast<int>(record.status)) +
                "\t" + record.niche + "\t" + std::string(fitness, end) + "\n";
    }
    return text;
}

FormulaArchive FormulaArchive::deserialize(const std::string_view text) {
    const auto lines = split_fields(text, '\n');
    const auto header = split_fields(lines.front(), '\t');
    if (header.size() != 3 || header[0] != "kadoka.formula_archive" || header[1] != "1")
        throw std::invalid_argument("unsupported formula archive");
    FormulaArchive archive(parse_number<std::size_t>(header[2]));
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty())
            continue;
        const auto f = split_fields(lines[i], '\t');
        if (f.size() != 11)
            throw std::invalid_argument("invalid formula archive record");
        const FormulaSpec spec = parse_formula(f[1]);
        FormulaRecord record;
        record.hash = parse_number<std::uint64_t>(f[0]);
        if (record.hash != spec.canonical_hash() || archive.records_.size() >= archive.capacity_)
            throw std::invalid_argument("formula archive hash or capacity mismatch");
        record.text = f[1];
        if (!f[2].empty()) {
            for (const auto& parent : split_fields(f[2], ','))
                record.parents.push_back(parse_number<std::uint64_t>(parent));
        }
        record.mutation = f[3];
        record.seed = parse_number<std::uint64_t>(f[4]);
        record.generator_version = parse_number<std::uint32_t>(f[5]);
        record.feature_schema = f[6];
        if (!f[7].empty())
            record.evaluations = split_fields(f[7], ',');
        const int status = parse_number<int>(f[8]);
        if (status < 0 || status > static_cast<int>(FormulaStatus::ImportedUnverified))
            throw std::invalid_argument("unknown formula status");
        record.status = static_cast<FormulaStatus>(status);
        record.niche = f[9];
        record.fitness = parse_number<double>(f[10]);
        record.cost = spec.node_count();
        archive.records_.emplace(record.hash, std::move(record));
    }
    return archive;
}

std::string probe_signature(const FormulaSpec& spec) {
    static constexpr FeatureVector probes[] = {
        {0.0, 0.5, 1.0, 0.0},  {0.9, 0.01, 100.0, 80.0},    {-0.9, 0.9, 100.0, 1.0},  {0.1, 0.2, 10000.0, 5.0},
        {0.5, 0.1, 10.0, 2.0}, {-0.2, 0.05, 1000.0, 300.0}, {1.0, 0.0, 4.0e9, 4.0e9}, {0.0, 1.0, 2.0, 1.0}};
    std::vector<std::optional<double>> values;
    for (const auto& probe : probes)
        values.push_back(spec.evaluate(probe));
    std::string signature;
    for (const auto& value : values) {
        if (!value) {
            signature += "x,";
            continue;
        }
        const auto rank =
            std::count_if(values.begin(), values.end(), [&](const auto& other) { return other && *other < *value; });
        signature += std::to_string(rank) + ",";
    }
    return signature;
}

} // namespace kadoka::formula_search
