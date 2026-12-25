#include "kadoka/formula_search/formula_generator.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::formula_search {
namespace {

/* {
  "責務": {"kConstantRange": "生成する定数の絶対値の上限"},
  "フィールド": {"kConstantRange": "4.0"},
  "補足": ["kMaxConstantAbs より小さく取り、変異で境界に張り付きにくくする"]
} */
constexpr double kConstantRange = 4.0;

/* {
  "責務": {"kConstantStep": "定数変異で一度にずらす値の絶対値の上限"},
  "フィールド": {"kConstantStep": "0.5"}
} */
constexpr double kConstantStep = 0.5;

/* {
  "責務": {"kLeafProbability": "生成時に内部ノードを作らず葉にする確率"},
  "フィールド": {"kLeafProbability": "0.35"}
} */
constexpr double kLeafProbability = 0.35;

/* {
  "責務": {"kFeatures": "生成と変異で参照する特徴量の一覧"},
  "フィールド": {"kFeatures": "Q・P・NParent・NChildの順"}
} */
constexpr std::array<Feature, 4> kFeatures{Feature::Q, Feature::P, Feature::NParent, Feature::NChild};

/* {
  "責務": {"kRealInterior": "実数を返す内部ノードの演算子の一覧（生成の候補）"},
  "フィールド": {"kRealInterior": "二項・単項・三項の実数演算子と条件分岐"}
} */
constexpr std::array<Op, 11> kRealInterior{Op::Add, Op::Sub,   Op::Mul,      Op::ProtectedDiv, Op::Min,        Op::Max,
                                           Op::Abs, Op::Log1p, Op::SafeSqrt, Op::Clip,         Op::Conditional};

/* {
  "責務": {"arity_of": "演算子の子の個数を返す"},
  "処理": ["葉は0、単項は1、Clipと条件分岐は3、その他の二項は2を返す"],
  "引数": {"op": "演算子"},
  "戻り値": {"count": "子ノードの個数"},
  "副作用": {},
  "エラー": {}
} */
std::size_t arity_of(const Op op) {
    switch (op) {
    case Op::Constant:
    case Op::Feature:
        return 0;
    case Op::Abs:
    case Op::Log1p:
    case Op::SafeSqrt:
        return 1;
    case Op::Clip:
    case Op::Conditional:
        return 3;
    default:
        return 2;
    }
}

/* {
  "責務": {"unit_interval": "乱数から [0, 1) の一様な実数を作る"},
  "処理": ["上位53ビットを2^53で割る（標準の分布を使わず、処理系によらず同じ値にする）"],
  "引数": {"rng": "乱数生成器（状態が進む）"},
  "戻り値": {"value": "[0, 1) の実数"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {}
} */
double unit_interval(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

/* {
  "責務": {"below": "乱数から 0 以上 count 未満の整数を作る"},
  "処理": ["乱数を count で割った余りを返す"],
  "引数": {"rng": "乱数生成器（状態が進む）", "count": "上限（1以上）"},
  "戻り値": {"index": "0 以上 count 未満の整数"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {}
} */
std::size_t below(std::mt19937_64& rng, const std::size_t count) {
    return static_cast<std::size_t>(rng() % count);
}

/* {
  "責務": {"leaf_feature": "特徴量の葉を作る"},
  "処理": ["Feature演算子の葉に特徴量を設定する"],
  "引数": {"feature": "参照する特徴量"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node leaf_feature(const Feature feature) {
    Node node;
    node.op = Op::Feature;
    node.feature = feature;
    return node;
}

/* {
  "責務": {"leaf_constant": "定数の葉を作る"},
  "処理": ["Constant演算子の葉に値を設定する"],
  "引数": {"value": "定数の値"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node leaf_constant(const double value) {
    Node node;
    node.op = Op::Constant;
    node.constant = value;
    return node;
}

/* {
  "責務": {"interior": "演算子と子から内部ノードを作る"},
  "処理": ["子の列を移動して内部ノードに設定する"],
  "引数": {"op": "演算子", "children": "子ノードの列"},
  "戻り値": {"node": "作ったノード"},
  "副作用": {},
  "エラー": {}
} */
Node interior(const Op op, std::vector<Node> children) {
    Node node;
    node.op = op;
    node.children = std::move(children);
    return node;
}

/* {
  "責務": {"random_real_leaf": "ランダムな特徴量または定数の葉を作る"},
  "処理": ["半々の確率で特徴量か定数を選ぶ", "定数は kConstantRange の範囲の一様な値にする"],
  "引数": {"rng": "乱数生成器（状態が進む）"},
  "戻り値": {"node": "作った葉"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {}
} */
Node random_real_leaf(std::mt19937_64& rng) {
    if (unit_interval(rng) < 0.5)
        return leaf_feature(kFeatures[below(rng, kFeatures.size())]);
    return leaf_constant((unit_interval(rng) * 2.0 - 1.0) * kConstantRange);
}

Node generate_real(std::mt19937_64& rng, std::size_t depth, std::size_t limit);

/* {
  "責務": {"generate_bool": "真偽を返す式（Less）をランダムに作る"},
  "処理": ["Lessの二つの子を実数式として深さdepth+1に生成する"],
  "引数": {"rng": "乱数生成器（状態が進む）", "depth": "このノードの深さ（根は1）", "limit": "深さの上限"},
  "戻り値": {"node": "作ったLessノード"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {},
  "補足": ["呼び出し側は depth + 1 <= limit を保証する"]
} */
Node generate_bool(std::mt19937_64& rng, const std::size_t depth, const std::size_t limit) {
    Node left = generate_real(rng, depth + 1, limit);
    Node right = generate_real(rng, depth + 1, limit);
    return interior(Op::Less, {std::move(left), std::move(right)});
}

/* {
  "責務": {"generate_real": "実数式をランダムに作る"},
  "処理": [
    "深さが上限に達したか確率に当たれば葉を作る",
    "そうでなければ実数の演算子を一つ選ぶ",
    "条件分岐は深さに余裕がある時だけ選ぶ",
    "子を深さdepth+1で再帰的に作る"
  ],
  "引数": {"rng": "乱数生成器（状態が進む）", "depth": "このノードの深さ（根は1）", "limit": "深さの上限"},
  "戻り値": {"node": "作った実数ノード"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {},
  "補足": ["呼び出し側は depth <= limit を保証する", "ノード数は呼び出し側が検証で確かめる"]
} */
Node generate_real(std::mt19937_64& rng, const std::size_t depth, const std::size_t limit) {
    if (depth >= limit || unit_interval(rng) < kLeafProbability)
        return random_real_leaf(rng);
    Op op = kRealInterior[below(rng, kRealInterior.size())];
    if (op == Op::Conditional && depth + 2 > limit)
        op = Op::Add;
    if (op == Op::Conditional) {
        Node condition = generate_bool(rng, depth + 1, limit);
        Node then_branch = generate_real(rng, depth + 1, limit);
        Node else_branch = generate_real(rng, depth + 1, limit);
        return interior(op, {std::move(condition), std::move(then_branch), std::move(else_branch)});
    }
    std::vector<Node> children;
    for (std::size_t i = 0; i < arity_of(op); ++i)
        children.push_back(generate_real(rng, depth + 1, limit));
    return interior(op, std::move(children));
}

/* {
  "責務": {"count_nodes": "木のノード数を数える"},
  "処理": ["根と全ての子を再帰的に数える"],
  "引数": {"node": "数える木の根"},
  "戻り値": {"count": "ノード数"},
  "副作用": {},
  "エラー": {}
} */
std::size_t count_nodes(const Node& node) {
    std::size_t count = 1;
    for (const auto& child : node.children)
        count += count_nodes(child);
    return count;
}

/* {
  "責務": {"find_preorder": "先行順で index 番目のノードを探す"},
  "処理": [
    "index が0なら現在のノードを返す",
    "そうでなければ index を1減らして子を順に探す"
  ],
  "引数": {"node": "探す木の根", "depth": "根の深さ", "index": "残りの先行順の位置（更新される）", "found_depth": "見つけたノードの深さ（見つけた時だけ書く）"},
  "戻り値": {"node": "見つけたノードへのポインタ。無ければnullptr"},
  "副作用": {"index": "探索で消費した分だけ減る", "found_depth": "見つけた時に設定する"},
  "エラー": {}
} */
Node* find_preorder(Node& node, const std::size_t depth, std::size_t& index, std::size_t& found_depth) {
    if (index == 0) {
        found_depth = depth;
        return &node;
    }
    --index;
    for (auto& child : node.children) {
        if (Node* hit = find_preorder(child, depth + 1, index, found_depth))
            return hit;
    }
    return nullptr;
}

/* {
  "責務": {"same_group": "同じ arity と型で入れ替えてよい演算子の一覧を返す"},
  "処理": ["二項の実数演算、単項の実数演算のそれぞれの一覧を返す", "それ以外は空の一覧を返す"],
  "引数": {"op": "演算子"},
  "戻り値": {"group": "入れ替え候補の演算子（元の演算子を含む）"},
  "副作用": {},
  "エラー": {}
} */
std::vector<Op> same_group(const Op op) {
    switch (op) {
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::ProtectedDiv:
    case Op::Min:
    case Op::Max:
        return {Op::Add, Op::Sub, Op::Mul, Op::ProtectedDiv, Op::Min, Op::Max};
    case Op::Abs:
    case Op::Log1p:
    case Op::SafeSqrt:
        return {Op::Abs, Op::Log1p, Op::SafeSqrt};
    default:
        return {};
    }
}

} // namespace

/* {
  "責務": {"random_formula": "指定の深さ上限の範囲で、検証を通るランダムな実数式を作る"},
  "処理": [
    "深さ上限の正当性を確かめる",
    "根を深さ1の実数ノードとして生成する",
    "FormulaSpec で検証し、通ったものを返す",
    "通らなければ kGenerationAttempts 回まで生成し直す"
  ],
  "引数": {"rng": "乱数生成器（状態が進む）", "max_depth": "深さの上限（1以上 kMaxDepth 以下）"},
  "戻り値": {"spec": "検証済みの式。上限回数内に得られなければnullopt"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {"std::invalid_argument": "max_depthが範囲外"}
} */
std::optional<FormulaSpec> random_formula(std::mt19937_64& rng, const std::size_t max_depth) {
    if (max_depth < 1 || max_depth > kMaxDepth)
        throw std::invalid_argument("max_depth must be within 1..kMaxDepth");
    for (std::size_t attempt = 0; attempt < kGenerationAttempts; ++attempt) {
        Node root = generate_real(rng, 1, max_depth);
        if (count_nodes(root) > kMaxNodes)
            continue;
        try {
            return FormulaSpec(std::move(root));
        } catch (const std::invalid_argument&) {
            // 検証に通らなければ次の試行へ進む
        }
    }
    return std::nullopt;
}

/* {
  "責務": {"make_seed_candidate": "既存の参照式（UCT・PUCTなど）を系譜の根をもつ候補にする"},
  "処理": ["系譜の変異記録に起源の名前を1つ入れる", "親は持たない"],
  "引数": {"spec": "種にする検証済みの式", "origin": "起源の名前（例: puct）", "seed": "種の乱数の種"},
  "戻り値": {"candidate": "作った候補"},
  "副作用": {},
  "エラー": {}
} */
Candidate make_seed_candidate(FormulaSpec spec, const std::string& origin, const std::uint64_t seed) {
    Lineage lineage;
    lineage.seed = seed;
    lineage.mutation_log.push_back("seed:" + origin);
    return Candidate{std::move(spec), std::move(lineage)};
}

/* {
  "責務": {"mutate_candidate": "親の式に1つの変異を加えた子候補を作る"},
  "処理": [
    "親の木のノードを先行順で数え、乱数で1つ選ぶ",
    "定数は値を小さくずらし、特徴量は別の特徴量に変える",
    "同じ arity と型の演算子の組に限って演算子を入れ替える",
    "それ以外は同じ型の部分木を生成し直して置き換える",
    "結果を FormulaSpec で検証し、通らなければ nullopt を返す"
  ],
  "引数": {"parent": "親の候補", "rng": "乱数生成器（状態が進む）", "seed": "子の系譜に記録する種"},
  "戻り値": {"candidate": "子候補。検証に通らなければnullopt"},
  "副作用": {"rng": "乱数の状態を進める"},
  "エラー": {},
  "補足": ["変異の結果が無効になる場合があるため、呼び出し側は別の乱数で再試行する"]
} */
std::optional<Candidate> mutate_candidate(const Candidate& parent, std::mt19937_64& rng, const std::uint64_t seed) {
    Node root = parent.spec.root();
    const std::size_t chosen = below(rng, count_nodes(root));
    std::size_t index = chosen;
    std::size_t depth = 0;
    Node* target = find_preorder(root, 1, index, depth);
    if (target == nullptr)
        return std::nullopt;

    const std::string position = std::to_string(chosen);
    std::string log;
    if (target->op == Op::Constant) {
        const double step = (unit_interval(rng) * 2.0 - 1.0) * kConstantStep;
        target->constant = std::clamp(target->constant + step, -kMaxConstantAbs, kMaxConstantAbs);
        log = "constant_change:" + position;
    } else if (target->op == Op::Feature) {
        const std::size_t current = static_cast<std::size_t>(target->feature);
        const std::size_t shift = 1 + below(rng, kFeatures.size() - 1);
        target->feature = kFeatures[(current + shift) % kFeatures.size()];
        log = "feature_change:" + position;
    } else {
        std::vector<Op> group = same_group(target->op);
        group.erase(std::remove(group.begin(), group.end(), target->op), group.end());
        if (!group.empty() && unit_interval(rng) < 0.5) {
            target->op = group[below(rng, group.size())];
            log = "operator_change:" + position;
        } else if (target->op == Op::Less) {
            *target = generate_bool(rng, depth, kMaxDepth);
            log = "subtree_replace:" + position;
        } else {
            *target = generate_real(rng, depth, kMaxDepth);
            log = "subtree_replace:" + position;
        }
    }

    try {
        Candidate child{FormulaSpec(std::move(root)), Lineage{}};
        child.lineage.seed = seed;
        child.lineage.parent_hashes.push_back(parent.spec.canonical_hash());
        child.lineage.mutation_log.push_back(std::move(log));
        return child;
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
}

/* {
  "責務": {"insert": "正規形が未保存の候補だけを保存する"},
  "処理": ["正規形の文字列が既にあれば保存せずfalseを返す", "無ければ保存してtrueを返す"],
  "引数": {"candidate": "保存する候補"},
  "戻り値": {"inserted": "保存したならtrue、重複ならfalse"},
  "副作用": {"entries_": "未保存なら追加する", "texts_": "未保存なら追加する"},
  "エラー": {}
} */
bool LineageArchive::insert(Candidate candidate) {
    if (!texts_.insert(candidate.spec.canonical_text()).second)
        return false;
    entries_.push_back(std::move(candidate));
    return true;
}

/* {
  "責務": {"contains": "同じ正規形の候補が保存済みかを返す"},
  "引数": {"spec": "調べる式"},
  "戻り値": {"found": "保存済みならtrue"},
  "副作用": {},
  "エラー": {}
} */
bool LineageArchive::contains(const FormulaSpec& spec) const {
    return texts_.count(spec.canonical_text()) > 0;
}

/* {
  "責務": {"size": "保存済みの候補数を返す"},
  "引数": {},
  "戻り値": {"count": "候補数"},
  "副作用": {},
  "エラー": {}
} */
std::size_t LineageArchive::size() const noexcept {
    return entries_.size();
}

/* {
  "責務": {"entries": "保存済みの候補の列を挿入順に返す"},
  "引数": {},
  "戻り値": {"entries": "候補の列への参照"},
  "副作用": {},
  "エラー": {}
} */
const std::vector<Candidate>& LineageArchive::entries() const noexcept {
    return entries_;
}

/* {
  "責務": {"build_initial_population": "UCT・PUCTのほか、PUCTの係数を半分・2倍にした定数変異と、乱数で作る小さな式からなる初期集団を、同じ正規形を除いて決定的に作る"},
  "処理": [
    "引数を検証する（係数は有限かつ0以上kMaxConstantAbs以下、乱数式の数はkMaxInitialRandom以下）",
    "UCT・PUCT(c)・PUCT(c/2)・PUCT(2c)の順に種の候補を作る（2cがkMaxConstantAbsを超えるものは作らない）",
    "乱数の種から std::mt19937_64 を作り、random_formula で random_count 個の式を作る（生成できなかったものは飛ばす）",
    "全候補を LineageArchive に入れ、正規形が重複するものを除く"
  ],
  "引数": {"exploration": "基準の探索係数c", "random_count": "乱数で作る式の数", "max_depth": "乱数式の深さの上限", "seed": "初期集団の乱数の種"},
  "戻り値": {"population": "重複のない候補の列。種の候補が先、乱数式が後"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "引数が範囲外のとき（max_depthはrandom_formulaの検証に従う）"},
  "補足": ["係数の半分と2倍は定数変異の固定規則であり、調整済みの値ではない"]
} */
std::vector<Candidate> build_initial_population(const double exploration, const std::size_t random_count,
                                                const std::size_t max_depth, const std::uint64_t seed) {
    if (!(exploration >= 0.0 && exploration <= kMaxConstantAbs))
        throw std::invalid_argument("exploration must be finite and within 0..kMaxConstantAbs");
    if (random_count > kMaxInitialRandom)
        throw std::invalid_argument("random_count must not exceed kMaxInitialRandom");

    LineageArchive archive;
    // 重複は LineageArchive が除くため、挿入の成否は使わない
    const auto add = [&archive](Candidate candidate) { static_cast<void>(archive.insert(std::move(candidate))); };
    add(make_seed_candidate(make_uct_formula(exploration), "uct", seed));
    add(make_seed_candidate(make_puct_formula(exploration), "puct", seed));
    add(make_seed_candidate(make_puct_formula(exploration * 0.5), "puct_half", seed));
    if (exploration * 2.0 <= kMaxConstantAbs)
        add(make_seed_candidate(make_puct_formula(exploration * 2.0), "puct_double", seed));

    std::mt19937_64 rng(seed);
    for (std::size_t index = 0; index < random_count; ++index) {
        std::optional<FormulaSpec> spec = random_formula(rng, max_depth);
        if (!spec)
            continue;
        Candidate candidate{std::move(*spec), Lineage{}};
        candidate.lineage.seed = seed;
        candidate.lineage.mutation_log.push_back("random:" + std::to_string(index));
        add(std::move(candidate));
    }
    return archive.entries();
}

} // namespace kadoka::formula_search
