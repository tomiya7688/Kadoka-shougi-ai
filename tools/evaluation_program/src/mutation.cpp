#include "kadoka/evaluation_program/mutation.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::evaluation_program {

namespace {

// 木の中の位置（根からの子の番号の列）
using Path = std::vector<std::size_t>;

// #319 仮の値: 生成する定数の絶対値の範囲と、係数変異の増減の範囲
constexpr std::int64_t kLeafConstantRange = 8;
constexpr std::int64_t kCoefficientStep = 4;

// #319 仮の値: 新しい式を作る時の部分木の深さの予算
constexpr std::size_t kGrowBudget = 2;

/*
{
  "責務": {"is_valid": "式が制約を満たすかを返す"},
  "引数": {"node": "確かめる式", "library": "特徴量の表", "limits": "上限"},
  "戻り値": {"valid": "制約を満たせばtrue"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（制約違反は false になる）"]
}
*/
bool is_valid(const Node& node, const FeatureLibrary& library, const ProgramLimits& limits) {
    try {
        (void)check_program(node, library, limits);
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

/*
{
  "責務": {"random_int_leaf": "整数の葉（定数または特徴量）を作る"},
  "引数": {"rng": "乱数の生成器", "library": "特徴量の表"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {},
  "補足": ["rng の内部状態を進める"]
}
*/
Node random_int_leaf(SplitMix64& rng, const FeatureLibrary& library) {
    if (rng.below(2) == 0) {
        const auto offset = static_cast<std::int64_t>(rng.below(2 * kLeafConstantRange + 1));
        return make_const(offset - kLeafConstantRange);
    }
    return make_feature(static_cast<std::size_t>(rng.below(library.size())));
}

/*
{
  "責務": {"random_tree": "指定の型の部分木を、深さの予算の範囲で乱数に作る"},
  "処理": ["予算が尽きたら葉にする（整数）または比較にする（真偽値）", "型に応じた演算を選び子を作る"],
  "引数": {"rng": "乱数の生成器", "library": "特徴量の表", "type": "作る式の型", "budget": "深さの予算（子へは1ずつ減らす）"},
  "戻り値": {"node": "作った部分木"},
  "副作用": {},
  "エラー": {},
  "補足": ["rng の内部状態を進める"]
}
*/
Node random_tree(SplitMix64& rng, const FeatureLibrary& library, ValueType type, std::size_t budget) {
    const std::size_t child_budget = budget == 0 ? 0 : budget - 1;
    if (type == ValueType::Int) {
        if (budget == 0 || rng.below(3) == 0)
            return random_int_leaf(rng, library);
        switch (rng.below(12)) {
        case 0:
            return make_op(OpKind::Add, {random_tree(rng, library, ValueType::Int, child_budget),
                                         random_tree(rng, library, ValueType::Int, child_budget)});
        case 1:
            return make_op(OpKind::Sub, {random_tree(rng, library, ValueType::Int, child_budget),
                                         random_tree(rng, library, ValueType::Int, child_budget)});
        case 2:
            return make_op(OpKind::Mul, {random_tree(rng, library, ValueType::Int, child_budget),
                                         random_tree(rng, library, ValueType::Int, child_budget)});
        case 3:
            return make_op(OpKind::Div, {random_tree(rng, library, ValueType::Int, child_budget),
                                         random_tree(rng, library, ValueType::Int, child_budget)});
        case 4:
            return make_op(rng.below(2) == 0 ? OpKind::Min : OpKind::Max,
                           {random_tree(rng, library, ValueType::Int, child_budget),
                            random_tree(rng, library, ValueType::Int, child_budget)});
        case 5:
            return make_op(OpKind::Abs, {random_tree(rng, library, ValueType::Int, child_budget)});
        case 6:
            return make_op(OpKind::Clamp, {random_tree(rng, library, ValueType::Int, child_budget),
                                           random_tree(rng, library, ValueType::Int, child_budget),
                                           random_tree(rng, library, ValueType::Int, child_budget)});
        case 7:
        case 8:
            return make_op(OpKind::If, {random_tree(rng, library, ValueType::Bool, child_budget),
                                        random_tree(rng, library, ValueType::Int, child_budget),
                                        random_tree(rng, library, ValueType::Int, child_budget)});
        case 9:
            return make_op(rng.below(2) == 0 ? OpKind::Log2 : OpKind::Sqrt,
                           {random_tree(rng, library, ValueType::Int, child_budget)});
        case 10:
            return make_op(OpKind::Ratio, {random_tree(rng, library, ValueType::Int, child_budget),
                                           random_tree(rng, library, ValueType::Int, child_budget)});
        default: {
            // 有界ループ: 特徴量の範囲を乱数で選ぶ（反復数は表の大きさと kMaxLoopCount で抑える）
            const auto count = static_cast<std::int64_t>(
                1 + rng.below(static_cast<std::uint64_t>(std::min<std::int64_t>(4, kMaxLoopCount))));
            const auto max_start = library.size() - static_cast<std::size_t>(count);
            return make_sum_range(static_cast<std::size_t>(rng.below(max_start + 1)), count);
        }
        }
    }

    if (budget == 0 || rng.below(4) != 0) {
        const OpKind compare[] = {OpKind::Lt, OpKind::Le, OpKind::Gt, OpKind::Ge, OpKind::Eq};
        return make_op(compare[rng.below(5)], {random_tree(rng, library, ValueType::Int, child_budget),
                                               random_tree(rng, library, ValueType::Int, child_budget)});
    }
    if (rng.below(3) == 0)
        return make_op(OpKind::Not, {random_tree(rng, library, ValueType::Bool, child_budget)});
    return make_op(rng.below(2) == 0 ? OpKind::And : OpKind::Or,
                   {random_tree(rng, library, ValueType::Bool, child_budget),
                    random_tree(rng, library, ValueType::Bool, child_budget)});
}

/*
{
  "責務": {"collect_paths": "木の全節点の位置を根から順に集める"},
  "処理": ["現在の位置を記録する", "子へ進みながら再帰する"],
  "引数": {"node": "走査する節点", "current": "現在の位置（参照で一時的に変える）", "out": "集める先"},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": ["out に位置を追加する"]
}
*/
void collect_paths(const Node& node, Path& current, std::vector<Path>& out) {
    out.push_back(current);
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        current.push_back(i);
        collect_paths(node.children[i], current, out);
        current.pop_back();
    }
}

/*
{
  "責務": {"node_at": "位置の節点を返す（変更可能）"},
  "引数": {"root": "根", "path": "位置"},
  "戻り値": {"node": "位置の節点への参照"},
  "副作用": {},
  "エラー": {},
  "補足": ["位置が木の外なら std::out_of_range"]
}
*/
Node& node_at(Node& root, const Path& path) {
    Node* current = &root;
    for (const std::size_t index : path) {
        if (index >= current->children.size())
            throw std::out_of_range("木の位置が範囲外です");
        current = &current->children[index];
    }
    return *current;
}

/*
{
  "責務": {"const_node_at": "位置の節点を読み取り専用で返す"},
  "引数": {"root": "根", "path": "位置"},
  "戻り値": {"node": "位置の節点への参照"},
  "副作用": {},
  "エラー": {},
  "補足": ["位置が木の外なら std::out_of_range"]
}
*/
const Node& const_node_at(const Node& root, const Path& path) {
    const Node* current = &root;
    for (const std::size_t index : path) {
        if (index >= current->children.size())
            throw std::out_of_range("木の位置が範囲外です");
        current = &current->children[index];
    }
    return *current;
}

/*
{
  "責務": {"pick": "候補の中から乱数で1つ選ぶ"},
  "引数": {"candidates": "候補（空なら呼ばない）", "rng": "乱数の生成器"},
  "戻り値": {"path": "選んだ位置"},
  "副作用": {},
  "エラー": {},
  "補足": ["rng の内部状態を進める"]
}
*/
Path pick(const std::vector<Path>& candidates, SplitMix64& rng) {
    return candidates[static_cast<std::size_t>(rng.below(candidates.size()))];
}

/*
{
  "責務": {"apply_coefficient": "定数の1つを乱数で変える（係数変異）"},
  "処理": ["定数の位置を集める", "1つ選ぶ", "増減するか値を振り直すかを選び、範囲内に収める"],
  "引数": {"root": "変更する式（参照で変わる）", "rng": "乱数の生成器", "op": "操作名の出力先"},
  "戻り値": {"applied": "変えられたらtrue"},
  "副作用": {},
  "エラー": {},
  "補足": ["root と rng を変える"]
}
*/
bool apply_coefficient(Node& root, SplitMix64& rng, std::string& op) {
    std::vector<Path> constants;
    Path current;
    std::vector<Path> all;
    collect_paths(root, current, all);
    for (const auto& path : all) {
        if (const_node_at(root, path).op == OpKind::Const)
            constants.push_back(path);
    }
    if (constants.empty())
        return false;

    Node& target = node_at(root, pick(constants, rng));
    if (rng.below(2) == 0) {
        auto step = static_cast<std::int64_t>(rng.below(2 * kCoefficientStep)) - kCoefficientStep;
        if (step == 0)
            step = 1;
        target.value += step;
        op = "const_shift";
    } else {
        target.value = static_cast<std::int64_t>(rng.below(2 * kLeafConstantRange + 1)) - kLeafConstantRange;
        op = "const_reset";
    }
    if (target.value > kMaxConstant)
        target.value = kMaxConstant;
    if (target.value < -kMaxConstant)
        target.value = -kMaxConstant;
    return true;
}

/*
{
  "責務": {"binary_group": "演算の入れ替えが許される同じ型・同じ個数の演算の集まりを返す"},
  "引数": {"op": "現在の演算"},
  "戻り値": {"group": "入れ替え候補の演算（空なら入れ替え不可）"},
  "副作用": {},
  "エラー": {}
}
*/
std::vector<OpKind> binary_group(OpKind op) {
    switch (op) {
    case OpKind::Add:
    case OpKind::Sub:
    case OpKind::Mul:
    case OpKind::Div:
    case OpKind::Min:
    case OpKind::Max:
        return {OpKind::Add, OpKind::Sub, OpKind::Mul, OpKind::Div, OpKind::Min, OpKind::Max};
    case OpKind::Lt:
    case OpKind::Le:
    case OpKind::Gt:
    case OpKind::Ge:
    case OpKind::Eq:
        return {OpKind::Lt, OpKind::Le, OpKind::Gt, OpKind::Ge, OpKind::Eq};
    case OpKind::And:
    case OpKind::Or:
        return {OpKind::And, OpKind::Or};
    default:
        return {};
    }
}

/*
{
  "責務": {"apply_structure": "木の形を乱数で変える（構造変異）"},
  "処理": ["操作を選ぶ（部分木の置換・演算の入れ替え・分岐の追加・部分式の再利用）", "対象の位置を選び変更する"],
  "引数": {"root": "変更する式（参照で変わる）", "rng": "乱数の生成器", "library": "特徴量の表", "op": "操作名の出力先"},
  "戻り値": {"applied": "変えられたらtrue"},
  "副作用": {},
  "エラー": {},
  "補足": ["root と rng を変える"]
}
*/
bool apply_structure(Node& root, SplitMix64& rng, const FeatureLibrary& library, std::string& op) {
    Path current;
    std::vector<Path> all;
    collect_paths(root, current, all);

    switch (rng.below(4)) {
    case 0: {
        const Path path = pick(all, rng);
        const ValueType type = type_of(const_node_at(root, path));
        node_at(root, path) = random_tree(rng, library, type, kGrowBudget);
        op = "subtree_replace";
        return true;
    }
    case 1: {
        std::vector<Path> swappable;
        for (const auto& path : all) {
            if (!binary_group(const_node_at(root, path).op).empty())
                swappable.push_back(path);
        }
        if (swappable.empty())
            return false;
        Node& target = node_at(root, pick(swappable, rng));
        const std::vector<OpKind> group = binary_group(target.op);
        OpKind next = group[static_cast<std::size_t>(rng.below(group.size()))];
        if (next == target.op)
            return false;
        target.op = next;
        op = "operator_change";
        return true;
    }
    case 2: {
        std::vector<Path> ints;
        for (const auto& path : all) {
            if (type_of(const_node_at(root, path)) == ValueType::Int)
                ints.push_back(path);
        }
        const Path path = pick(ints, rng);
        const OpKind compare[] = {OpKind::Lt, OpKind::Le, OpKind::Gt, OpKind::Ge, OpKind::Eq};
        Node condition = make_op(compare[rng.below(5)], {random_int_leaf(rng, library), random_int_leaf(rng, library)});
        Node original = node_at(root, path);
        node_at(root, path) = make_op(
            OpKind::If, {std::move(condition), std::move(original), random_tree(rng, library, ValueType::Int, 1)});
        op = "branch_insert";
        return true;
    }
    default: {
        const Path path = pick(all, rng);
        const ValueType type = type_of(const_node_at(root, path));
        std::vector<Path> same_type;
        for (const auto& candidate : all) {
            if (type_of(const_node_at(root, candidate)) == type && candidate != path)
                same_type.push_back(candidate);
        }
        if (same_type.empty())
            return false;
        Node copy = const_node_at(root, pick(same_type, rng));
        node_at(root, path) = std::move(copy);
        op = "subexpression_reuse";
        return true;
    }
    }
}

} // namespace

SplitMix64::SplitMix64(std::uint64_t seed) : state_(seed) {}

std::uint64_t SplitMix64::next() {
    // SplitMix64 の標準の更新式
    state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

std::uint64_t SplitMix64::below(std::uint64_t bound) {
    if (bound == 0)
        return 0;
    return next() % bound;
}

Node random_program(SplitMix64& rng, const FeatureLibrary& library, const ProgramLimits& limits) {
    // #319 仮の値: 制約を満たす式が作れるまでの試行の上限
    constexpr std::size_t kGrowAttempts = 64;
    for (std::size_t attempt = 0; attempt < kGrowAttempts; ++attempt) {
        Node root = random_tree(rng, library, ValueType::Int, kGrowBudget);
        if (is_valid(root, library, limits))
            return root;
    }
    throw std::runtime_error("制約を満たす式を生成できませんでした");
}

MutationOutcome mutate_program(const Node& parent, MutationKind kind, SplitMix64& rng, const FeatureLibrary& library,
                               const ProgramLimits& limits) {
    if (kind == MutationKind::Crossover)
        throw std::invalid_argument("交叉は crossover_programs を使ってください");

    MutationOutcome outcome;
    outcome.kind = kind;
    for (std::size_t attempt = 0; attempt < kMutationAttempts; ++attempt) {
        Node child = parent;
        std::string op;
        const bool changed = kind == MutationKind::Coefficient ? apply_coefficient(child, rng, op)
                                                               : apply_structure(child, rng, library, op);
        if (changed && is_valid(child, library, limits)) {
            outcome.applied = true;
            outcome.child = std::move(child);
            outcome.op = op;
            return outcome;
        }
    }
    outcome.child = parent;
    return outcome;
}

MutationOutcome crossover_programs(const Node& first, const Node& second, SplitMix64& rng,
                                   const FeatureLibrary& library, const ProgramLimits& limits) {
    MutationOutcome outcome;
    outcome.kind = MutationKind::Crossover;
    outcome.op = "subtree_crossover";

    // 両親の整数の部分木だけを交換する（根は必ず整数なので候補は空にならない）
    Path root_path;
    std::vector<Path> first_paths;
    std::vector<Path> second_paths;
    collect_paths(first, root_path, first_paths);
    collect_paths(second, root_path, second_paths);
    std::vector<Path> first_ints;
    std::vector<Path> second_ints;
    for (const auto& path : first_paths) {
        if (type_of(const_node_at(first, path)) == ValueType::Int)
            first_ints.push_back(path);
    }
    for (const auto& path : second_paths) {
        if (type_of(const_node_at(second, path)) == ValueType::Int)
            second_ints.push_back(path);
    }

    for (std::size_t attempt = 0; attempt < kMutationAttempts; ++attempt) {
        Node child = first;
        const Path target_path = pick(first_ints, rng);
        const Path donor_path = pick(second_ints, rng);
        node_at(child, target_path) = const_node_at(second, donor_path);
        if (is_valid(child, library, limits)) {
            outcome.applied = true;
            outcome.child = std::move(child);
            return outcome;
        }
    }
    outcome.child = first;
    return outcome;
}

} // namespace kadoka::evaluation_program
