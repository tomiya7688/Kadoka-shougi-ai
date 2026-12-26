#include "kadoka/formula_search/formula_archive.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace kadoka::formula_search {
namespace {

/* {
  "責務": {"SplitMix64": "splitmix64の乱数列を作る。処理系が変わっても同じ種から同じ列を返す"},
  "処理": ["状態を黄金比の定数で進め、混合関数を通して64bitを返す"],
  "フィールド": {"state_": "乱数の内部状態"},
  "補足": ["std::uniform_int_distribution は処理系で結果が違うため使わない"]
} */
class SplitMix64 {
  public:
    /* {
      "責務": {"SplitMix64": "種から乱数列を始める"},
      "引数": {"seed": "乱数の種"},
      "戻り値": {},
      "副作用": {"state_": "種で初期化する"},
      "エラー": {}
    } */
    explicit SplitMix64(const std::uint64_t seed) : state_(seed) {}

    /* {
      "責務": {"next": "次の64bit乱数を返す"},
      "引数": {},
      "戻り値": {"value": "64bitの乱数"},
      "副作用": {"state_": "内部状態を1つ進める"},
      "エラー": {}
    } */
    std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    /* {
      "責務": {"below": "0以上n未満の一様に近い整数を返す"},
      "引数": {"n": "上限（1以上）"},
      "戻り値": {"value": "0以上n未満の整数"},
      "副作用": {"state_": "内部状態を1つ進める"},
      "エラー": {}
    } */
    std::size_t below(const std::size_t n) {
        return static_cast<std::size_t>(next() % n);
    }

  private:
    std::uint64_t state_;
};

/* {
  "責務": {"nodes_needed": "型の部分木が取る最小のノード数を返す"},
  "処理": ["実数の葉は1、真偽はLess（2つの葉を持つ）で3とする"],
  "引数": {"type": "型"},
  "戻り値": {"count": "最小ノード数"},
  "副作用": {},
  "エラー": {}
} */
std::size_t nodes_needed(const ValueType type) {
    return type == ValueType::Bool ? 3 : 1;
}

/* {
  "責務": {"height_needed": "型の部分木が取る最小の高さ（根を1とする）を返す"},
  "処理": ["実数の葉は1、真偽はLessの下の葉まで含めて2とする"],
  "引数": {"type": "型"},
  "戻り値": {"height": "最小の高さ"},
  "副作用": {},
  "エラー": {}
} */
std::size_t height_needed(const ValueType type) {
    return type == ValueType::Bool ? 2 : 1;
}

/* {
  "責務": {"child_types_of": "演算子の子の型の列を返す（版1の型規則）"},
  "処理": [
    "Conditionalは第1子が真偽、他の子は実数",
    "Lessは2つの実数を取り真偽を返す",
    "葉は子を持たない"
  ],
  "引数": {"op": "演算子"},
  "戻り値": {"types": "子の型の列"},
  "副作用": {},
  "エラー": {}
} */
std::vector<ValueType> child_types_of(const Op op) {
    switch (op) {
    case Op::Constant:
    case Op::Feature:
        return {};
    case Op::Abs:
    case Op::Log1p:
    case Op::SafeSqrt:
        return {ValueType::Real};
    case Op::Clip:
        return {ValueType::Real, ValueType::Real, ValueType::Real};
    case Op::Conditional:
        return {ValueType::Bool, ValueType::Real, ValueType::Real};
    default:
        return {ValueType::Real, ValueType::Real};
    }
}

/* {
  "責務": {"count_nodes": "部分木のノード数を数える"},
  "処理": ["子を再帰的に数えて1を加える"],
  "引数": {"node": "部分木の根"},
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
  "責務": {"feasible": "演算子を根にした部分木が、残りの大きさと深さの上限に収まるかを返す"},
  "処理": [
    "子のノード数の最小値の合計と自分の1を、大きさの上限と比べる",
    "各子の最小の高さが深さの上限を超えないか確かめる"
  ],
  "引数": {"op": "演算子", "depth": "この節の深さ（根は1）", "max_size": "部分木のノード数の上限", "max_depth": "深さの上限"},
  "戻り値": {"ok": "収まる時true"},
  "副作用": {},
  "エラー": {}
} */
bool feasible(const Op op, const std::size_t depth, const std::size_t max_size, const std::size_t max_depth) {
    std::size_t size_needed = 1;
    for (const auto type : child_types_of(op)) {
        size_needed += nodes_needed(type);
        if (depth + height_needed(type) > max_depth)
            return false;
    }
    return size_needed <= max_size;
}

/* {
  "責務": {"make_leaf": "実数の葉（定数または特徴量）を乱数で作る"},
  "処理": [
    "半分の確率で定数を選び、-2.0から2.0の0.25刻みの値を入れる（仮の値（#433））",
    "残りは4つの特徴量から1つを選ぶ"
  ],
  "引数": {"rng": "乱数列"},
  "戻り値": {"node": "作った葉"},
  "副作用": {"rng": "乱数を消費する"},
  "エラー": {}
} */
Node make_leaf(SplitMix64& rng) {
    Node node;
    if (rng.below(2) == 0) {
        node.op = Op::Constant;
        node.constant = static_cast<double>(static_cast<int>(rng.below(17)) - 8) / 4.0;
        return node;
    }
    node.op = Op::Feature;
    switch (rng.below(4)) {
    case 0:
        node.feature = Feature::Q;
        break;
    case 1:
        node.feature = Feature::P;
        break;
    case 2:
        node.feature = Feature::NParent;
        break;
    default:
        node.feature = Feature::NChild;
        break;
    }
    return node;
}

/* {
  "責務": {"generate_node": "型・深さ・大きさの上限を守る部分木を乱数で作る"},
  "処理": [
    "真偽の型はLessだけを作る",
    "実数の型は3回に1回葉にし、それ以外は演算子を1つ選ぶ",
    "選んだ演算子が収まらない時は葉にする"
  ],
  "引数": {"rng": "乱数列", "type": "作る部分木の型", "depth": "この節の深さ（根は1）", "max_size": "部分木のノード数の上限", "max_depth": "深さの上限"},
  "戻り値": {"node": "作った部分木（検証前）"},
  "副作用": {"rng": "乱数を消費する"},
  "エラー": {},
  "補足": ["呼び出し側は、型の最小ノード数と最小の高さが収まる範囲で呼ぶ"]
} */
Node generate_node(SplitMix64& rng, const ValueType type, const std::size_t depth, const std::size_t max_size,
                   const std::size_t max_depth);

/* {
  "責務": {"build_op": "演算子の子を順に作り、演算子ノードを組む"},
  "処理": [
    "残りの大きさから、後続の子が必要とする最小ノード数を予約する",
    "各子を予約の残りの範囲で作り、使ったノード数を差し引く"
  ],
  "引数": {"rng": "乱数列", "op": "演算子", "depth": "この節の深さ", "max_size": "部分木のノード数の上限", "max_depth": "深さの上限"},
  "戻り値": {"node": "作った演算ノード（検証前）"},
  "副作用": {"rng": "乱数を消費する"},
  "エラー": {}
} */
Node build_op(SplitMix64& rng, const Op op, const std::size_t depth, const std::size_t max_size,
              const std::size_t max_depth) {
    const auto types = child_types_of(op);
    Node node;
    node.op = op;
    std::size_t remaining = max_size - 1;
    std::size_t later_min = 0;
    for (const auto type : types)
        later_min += nodes_needed(type);
    for (const auto type : types) {
        later_min -= nodes_needed(type);
        const std::size_t child_limit = remaining - later_min;
        Node child = generate_node(rng, type, depth + 1, child_limit, max_depth);
        remaining -= count_nodes(child);
        node.children.push_back(std::move(child));
    }
    return node;
}

/* {
  "責務": {"real_ops": "実数を返す演算子の候補を返す"},
  "処理": ["葉を除く実数の演算子の一覧を返す"],
  "引数": {},
  "戻り値": {"ops": "演算子の一覧"},
  "副作用": {},
  "エラー": {}
} */
const std::array<Op, 11>& real_ops() {
    static const std::array<Op, 11> ops{Op::Add, Op::Sub,   Op::Mul,      Op::ProtectedDiv, Op::Min,        Op::Max,
                                        Op::Abs, Op::Log1p, Op::SafeSqrt, Op::Clip,         Op::Conditional};
    return ops;
}

Node generate_node(SplitMix64& rng, const ValueType type, const std::size_t depth, const std::size_t max_size,
                   const std::size_t max_depth) {
    if (type == ValueType::Bool)
        return build_op(rng, Op::Less, depth, max_size, max_depth);
    if (rng.below(3) == 0)
        return make_leaf(rng);
    const Op op = real_ops()[rng.below(real_ops().size())];
    if (!feasible(op, depth, max_size, max_depth))
        return make_leaf(rng);
    return build_op(rng, op, depth, max_size, max_depth);
}

} // namespace

FormulaSpec generate_random_formula(const std::uint64_t seed, const std::size_t max_depth) {
    if (max_depth == 0)
        throw std::invalid_argument("max_depth must be at least 1");
    const std::size_t depth_limit = std::min(max_depth, kMaxDepth);
    SplitMix64 rng(seed);
    return FormulaSpec(generate_node(rng, ValueType::Real, 1, kMaxNodes, depth_limit));
}

InsertResult FormulaArchive::insert(FormulaSpec spec, std::vector<std::size_t> parent_indices) {
    std::size_t generation = 0;
    for (const auto parent : parent_indices) {
        if (parent >= entries_.size())
            throw std::out_of_range("parent index is out of range");
        generation = std::max(generation, entries_[parent].generation + 1);
    }
    std::string text = spec.canonical_text();
    const auto found = index_by_text_.find(text);
    if (found != index_by_text_.end())
        return InsertResult{found->second, false};
    const std::uint64_t hash = spec.canonical_hash();
    const std::size_t index = entries_.size();
    entries_.push_back(ArchiveEntry{std::move(spec), text, hash, std::move(parent_indices), generation});
    index_by_text_.emplace(std::move(text), index);
    return InsertResult{index, true};
}

std::size_t FormulaArchive::size() const noexcept {
    return entries_.size();
}

const ArchiveEntry& FormulaArchive::at(const std::size_t index) const {
    if (index >= entries_.size())
        throw std::out_of_range("archive index is out of range");
    return entries_[index];
}

std::optional<std::size_t> FormulaArchive::find(const std::string& canonical_text) const {
    const auto found = index_by_text_.find(canonical_text);
    if (found == index_by_text_.end())
        return std::nullopt;
    return found->second;
}

} // namespace kadoka::formula_search
