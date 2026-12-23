#include "kadoka/evaluation_program/mutation.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace kadoka::evaluation_program {
namespace {

// ランダム生成で試す回数の上限。
constexpr int kGenerationAttempts = 64;

/*
{
  "責務": {
    "pre_order": "式の節点を先行順（根から、子を左から）に並べる"
  },
  "処理": [
    "1: 節点を追加する",
    "2: 子を左から再帰的に並べる"
  ],
  "引数": {
    "node": "節点",
    "out": "追加先"
  },
  "戻り値": [],
  "副作用": [
    "out に節点の参照を追加する"
  ],
  "エラー": {}
}
*/
void pre_order(const Node& node, std::vector<const Node*>& out) {
    out.push_back(&node);
    for (const auto& child : node.children)
        pre_order(child, out);
}

/*
{
  "責務": {
    "node_at": "先行順の添字で節点を指す（可変）"
  },
  "処理": [
    "1: 添字が0なら根を返す",
    "2: 子へ残りの添字を渡して探す"
  ],
  "引数": {
    "root": "探す木",
    "index": "先行順の添字（残り）"
  },
  "戻り値": {
    "node": "見つけた節点。見つからなければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
Node* node_at(Node& root, std::size_t index) {
    if (index == 0)
        return &root;
    --index;
    for (auto& child : root.children) {
        const std::size_t size = [&] {
            std::vector<const Node*> nodes;
            pre_order(child, nodes);
            return nodes.size();
        }();
        if (index < size)
            return node_at(child, index);
        index -= size;
    }
    return nullptr;
}

/*
{
  "責務": {
    "gen_int": "型が整数のランダムな部分木を作る"
  },
  "処理": [
    "1: 深さが尽きたら葉（定数・特徴量・有界ループ）を作る",
    "2: それ以外は整数の演算を選んで子を作る"
  ],
  "引数": {
    "rng": "乱数器",
    "depth": "残りの深さ（1が葉）"
  },
  "戻り値": {
    "node": "整数の式"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
Node gen_int(SplitMix64& rng, int depth);

/*
{
  "責務": {
    "gen_bool": "型が真偽値のランダムな部分木を作る"
  },
  "処理": [
    "1: 比較で葉を作る",
    "2: 深さが残れば論理演算か比較を選ぶ"
  ],
  "引数": {
    "rng": "乱数器",
    "depth": "残りの深さ（1が葉）"
  },
  "戻り値": {
    "node": "真偽値の式"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
Node gen_bool(SplitMix64& rng, int depth);

/*
{
  "責務": {
    "gen_leaf_int": "整数の葉（定数・特徴量・有界ループ）をランダムに作る"
  },
  "処理": [
    "1: 定数か特徴量か有界ループを選ぶ",
    "2: 値の範囲に収めて作る"
  ],
  "引数": {
    "rng": "乱数器"
  },
  "戻り値": {
    "node": "葉の節点"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
Node gen_leaf_int(SplitMix64& rng) {
    const auto pick = rng.below(4);
    if (pick == 0) {
        const auto span = static_cast<std::uint64_t>(2 * kRandomConstantLimit + 1);
        return make_const(static_cast<std::int64_t>(rng.below(span)) - kRandomConstantLimit);
    }
    if (pick == 1) {
        // 有界ループ: 特徴量の添字から反復数の分だけ和を取る（範囲内に収める）。
        Node node;
        node.op = Op::SumRange;
        const auto count = static_cast<int>(rng.below(kMaxLoopCount)) + 1;
        const auto max_start = kFeatureCount - static_cast<std::size_t>(count);
        node.value = static_cast<std::int64_t>(rng.below(max_start + 1));
        node.count = count;
        return node;
    }
    return make_feature(static_cast<std::size_t>(rng.below(kFeatureCount)));
}

Node gen_int(SplitMix64& rng, const int depth) {
    if (depth <= 1 || rng.below(3) == 0)
        return gen_leaf_int(rng);
    switch (rng.below(12)) {
    case 0:
        return make_op(Op::Add, {gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    case 1:
        return make_op(Op::Sub, {gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    case 2:
        return make_op(Op::Mul, {gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    case 3:
        return make_op(Op::Div, {gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    case 4:
        return make_op(Op::Min, {gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    case 5:
        return make_op(Op::Max, {gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    case 6:
        return make_op(Op::Abs, {gen_int(rng, depth - 1)});
    case 7:
        return make_op(Op::Clamp, {gen_int(rng, depth - 1), gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    case 8:
        return make_op(Op::Log2, {gen_int(rng, depth - 1)});
    case 9:
        return make_op(Op::Sqrt, {gen_int(rng, depth - 1)});
    case 10:
        return make_op(Op::Ratio, {gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    default:
        return make_op(Op::If, {gen_bool(rng, depth - 1), gen_int(rng, depth - 1), gen_int(rng, depth - 1)});
    }
}

Node gen_bool(SplitMix64& rng, const int depth) {
    const auto comparison = [&](const Op op) {
        return make_op(op, {gen_int(rng, depth <= 1 ? 1 : depth - 1), gen_int(rng, depth <= 1 ? 1 : depth - 1)});
    };
    if (depth <= 1) {
        switch (rng.below(5)) {
        case 0:
            return comparison(Op::Lt);
        case 1:
            return comparison(Op::Le);
        case 2:
            return comparison(Op::Gt);
        case 3:
            return comparison(Op::Ge);
        default:
            return comparison(Op::Eq);
        }
    }
    switch (rng.below(8)) {
    case 0:
        return comparison(Op::Lt);
    case 1:
        return comparison(Op::Eq);
    case 2:
        return comparison(Op::Ge);
    case 3:
        return make_op(Op::And, {gen_bool(rng, depth - 1), gen_bool(rng, depth - 1)});
    case 4:
        return make_op(Op::Or, {gen_bool(rng, depth - 1), gen_bool(rng, depth - 1)});
    case 5:
        return make_op(Op::Not, {gen_bool(rng, depth - 1)});
    default:
        return comparison(Op::Le);
    }
}

/*
{
  "責務": {
    "gen_typed": "指定の型のランダムな部分木を作る"
  },
  "処理": [
    "1: Int なら gen_int、Bool なら gen_bool を呼ぶ"
  ],
  "引数": {
    "rng": "乱数器",
    "want": "作る型",
    "depth": "残りの深さ"
  },
  "戻り値": {
    "node": "指定の型の式"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
Node gen_typed(SplitMix64& rng, const Type want, const int depth) {
    return want == Type::Int ? gen_int(rng, depth) : gen_bool(rng, depth);
}

} // namespace

/*
{
  "責務": {
    "SplitMix64": "種を与えて乱数器を作る"
  },
  "引数": {
    "seed": "種"
  },
  "戻り値": {
    "rng": "作った乱数器"
  },
  "副作用": {},
  "エラー": {}
}
*/
SplitMix64::SplitMix64(const std::uint64_t seed) : state_(seed) {}

/*
{
  "責務": {
    "next": "次の64bit乱数を返す"
  },
  "処理": [
    "1: 内部状態を黄金比の定数で進める",
    "2: 固定の混ぜ方で混ぜて返す"
  ],
  "引数": {},
  "戻り値": {
    "value": "64bit乱数"
  },
  "副作用": [
    "内部状態を進める"
  ],
  "エラー": {}
}
*/
std::uint64_t SplitMix64::next() {
    state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": {
    "below": "0以上 n 未満の一様乱数を返す"
  },
  "処理": [
    "1: n が0なら0を返す",
    "2: next の値を n で割った余りを返す"
  ],
  "引数": {
    "n": "上限（含まない）"
  },
  "戻り値": {
    "value": "0以上 n 未満の値"
  },
  "副作用": [
    "内部状態を進める"
  ],
  "エラー": {}
}
*/
std::uint64_t SplitMix64::below(const std::uint64_t n) {
    if (n == 0)
        return 0;
    return next() % n;
}

/*
{
  "責務": {
    "kind_name": "変異の種類の名前を返す"
  },
  "処理": [
    "1: 種類ごとの名前を返す"
  ],
  "引数": {
    "kind": "変異の種類"
  },
  "戻り値": {
    "name": "記録に使う名前"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view kind_name(const MutationKind kind) {
    switch (kind) {
    case MutationKind::Generation:
        return "generation";
    case MutationKind::Coefficient:
        return "coefficient";
    case MutationKind::Structure:
        return "structure";
    case MutationKind::Crossover:
        return "crossover";
    }
    return "generation";
}

/*
{
  "責務": {
    "random_program": "型の正しいランダムな式を作る（費用と深さの上限を満たすまで試す）"
  },
  "処理": [
    "1: 根を Int として生成する",
    "2: 上限を満たすか検査する",
    "3: 満たすまで数回再生成し、だめなら定数0を返す"
  ],
  "引数": {
    "rng": "乱数器",
    "limits": "検査の上限"
  },
  "戻り値": {
    "root": "検査を通る式"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": [
    "なし（最後の手段は定数0で、これは常に検査を通る）"
  ]
}
*/
Node random_program(SplitMix64& rng, const DslLimits& limits) {
    // 生成の深さは検査の深さの上限を超えないように抑える。
    const int depth = std::clamp(limits.max_depth, 1, 5);
    for (int attempt = 0; attempt < kGenerationAttempts; ++attempt) {
        Node root = gen_int(rng, depth);
        if (!check_program(root, limits))
            return root;
    }
    return make_const(0);
}

/*
{
  "責務": {
    "mutate_coefficient": "式の定数の1つを変える（係数変異）"
  },
  "処理": [
    "1: 定数の節点を数える",
    "2: 一様に1つ選ぶ",
    "3: ±kCoefficientStep の範囲で値を変え、±kMaxConstant に収める"
  ],
  "引数": {
    "root": "元の式",
    "rng": "乱数器"
  },
  "戻り値": {
    "child": "変えた式。定数が無ければ元の式と同じ"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
Node mutate_coefficient(const Node& root, SplitMix64& rng) {
    std::vector<const Node*> nodes;
    pre_order(root, nodes);
    std::vector<std::size_t> constants;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i]->op == Op::Const)
            constants.push_back(i);
    }
    if (constants.empty())
        return root;

    Node child = root;
    Node* target = node_at(child, constants[static_cast<std::size_t>(rng.below(constants.size()))]);
    const auto span = static_cast<std::uint64_t>(2 * kCoefficientStep + 1);
    std::int64_t delta = static_cast<std::int64_t>(rng.below(span)) - kCoefficientStep;
    if (delta == 0)
        delta = 1; // 変わらない変異を避ける
    target->value = std::clamp(target->value + delta, -kMaxConstant, kMaxConstant);
    return child;
}

/*
{
  "責務": {
    "mutate_constant_random": "式の定数の1つを、±kRandomConstantLimit の一様乱数で置き換える（定数のランダム探索の候補）"
  },
  "処理": [
    "1: 定数の節点を数える",
    "2: 一様に1つ選ぶ",
    "3: -kRandomConstantLimit から kRandomConstantLimit の一様乱数に置き換える"
  ],
  "引数": {
    "root": "元の式",
    "rng": "乱数器"
  },
  "戻り値": {
    "child": "変えた式。定数が無ければ元の式と同じ"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
Node mutate_constant_random(const Node& root, SplitMix64& rng) {
    std::vector<const Node*> nodes;
    pre_order(root, nodes);
    std::vector<std::size_t> constants;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i]->op == Op::Const)
            constants.push_back(i);
    }
    if (constants.empty())
        return root;

    Node child = root;
    Node* target = node_at(child, constants[static_cast<std::size_t>(rng.below(constants.size()))]);
    const auto span = static_cast<std::uint64_t>(2 * kRandomConstantLimit + 1);
    target->value = static_cast<std::int64_t>(rng.below(span)) - kRandomConstantLimit;
    return child;
}

/*
{
  "責務": {
    "mutate_structure": "式の1つの部分木を、同じ型のランダムな部分木に差し替える（構造変異）"
  },
  "処理": [
    "1: 節点を一様に1つ選ぶ",
    "2: その型の部分木を生成する",
    "3: 差し替えて返す"
  ],
  "引数": {
    "root": "元の式",
    "rng": "乱数器",
    "limits": "生成の上限"
  },
  "戻り値": {
    "child": "差し替えた式（上限の検査は呼び出し側）"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
Node mutate_structure(const Node& root, SplitMix64& rng, const DslLimits& limits) {
    std::vector<const Node*> nodes;
    pre_order(root, nodes);
    Node child = root;
    const std::size_t index = static_cast<std::size_t>(rng.below(nodes.size()));
    Node* target = node_at(child, index);
    const Type type = node_type(*target);
    // 差し替えの深さは1から3の範囲で選ぶ。検査の深さの上限は呼び出し側が確かめる。
    const int depth = 1 + static_cast<int>(rng.below(3));
    *target = gen_typed(rng, type, std::min(depth, limits.max_depth));
    return child;
}

/*
{
  "責務": {
    "crossover": "2つの式の同じ型の部分木を交換する（部分木交叉）"
  },
  "処理": [
    "1: 片方の節点を一様に選ぶ",
    "2: 同じ型の節点をもう一方から一様に選ぶ",
    "3: 部分木を交換して子を返す"
  ],
  "引数": {
    "a": "1つ目の式",
    "b": "2つ目の式",
    "rng": "乱数器"
  },
  "戻り値": {
    "child": "交叉の子。同じ型の節点が無ければ空"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
std::optional<Node> crossover(const Node& a, const Node& b, SplitMix64& rng) {
    std::vector<const Node*> nodes_a;
    std::vector<const Node*> nodes_b;
    pre_order(a, nodes_a);
    pre_order(b, nodes_b);

    const std::size_t index_a = static_cast<std::size_t>(rng.below(nodes_a.size()));
    const Type type = node_type(*nodes_a[index_a]);

    // もう一方の木で同じ型の節点を集める。
    std::vector<std::size_t> candidates;
    for (std::size_t i = 0; i < nodes_b.size(); ++i) {
        if (node_type(*nodes_b[i]) == type)
            candidates.push_back(i);
    }
    if (candidates.empty())
        return std::nullopt;
    const std::size_t index_b = candidates[static_cast<std::size_t>(rng.below(candidates.size()))];

    Node child = a;
    *node_at(child, index_a) = *nodes_b[index_b];
    return child;
}

} // namespace kadoka::evaluation_program
