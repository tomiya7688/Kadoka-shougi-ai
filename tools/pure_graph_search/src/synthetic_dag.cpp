#include "kadoka/graph_search/synthetic_dag.hpp"

#include <cstdint>
#include <stdexcept>

namespace kadoka::graph_search {
namespace {

/* {
  "責務": "64ビット整数を混ぜて決定的な擬似乱数にする（splitmix64）",
  "引数": { "x": "混ぜる値" },
  "戻り値": "混ぜた値",
  "副作用": [],
  "エラー": []
} */
std::uint64_t mix(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

/* {
  "責務": "3つの値から決定的な擬似乱数を作る",
  "引数": { "a": "種", "b": "用途を表す値", "c": "局面の識別子" },
  "戻り値": "擬似乱数",
  "副作用": [],
  "エラー": []
} */
std::uint64_t hash3(std::uint64_t a, std::uint64_t b, std::uint64_t c) {
    return mix(mix(mix(a) ^ b) ^ c);
}

/* {
  "責務": "用途ごとの区別に使う定数（起始位置、終局の値、評価値）",
  "補足": "同じ局面でも用途が違えば別の乱数になるようにする"
} */
constexpr std::uint64_t kSaltStart = 0x1000000000000001ULL;
constexpr std::uint64_t kSaltTerminal = 0x2000000000000002ULL;
constexpr std::uint64_t kSaltEval = 0x3000000000000003ULL;

} // namespace

SyntheticLayeredDag::SyntheticLayeredDag(SyntheticDagOptions options) : options_(options) {
    if (options_.layers == 0 || options_.width == 0) {
        throw std::invalid_argument("layers と width は1以上が必要");
    }
    if (options_.branching == 0 || options_.branching > options_.width) {
        throw std::invalid_argument("branching は1以上で width 以下が必要");
    }
}

StateKey SyntheticLayeredDag::root() const {
    return 0;
}

void SyntheticLayeredDag::decode(StateKey state, std::uint32_t& depth, std::uint32_t& index) const {
    const std::uint64_t total = static_cast<std::uint64_t>(options_.layers) * options_.width;
    if (state > total) {
        throw std::invalid_argument("存在しない局面の識別子");
    }
    if (state == 0) {
        depth = 0;
        index = 0;
        return;
    }
    depth = static_cast<std::uint32_t>((state - 1) / options_.width) + 1;
    index = static_cast<std::uint32_t>((state - 1) % options_.width);
}

StateKey SyntheticLayeredDag::encode(std::uint32_t depth, std::uint32_t index) const {
    if (depth == 0) {
        return 0;
    }
    return static_cast<StateKey>(depth - 1) * options_.width + index + 1;
}

bool SyntheticLayeredDag::is_terminal(StateKey state) const {
    std::uint32_t depth = 0;
    std::uint32_t index = 0;
    decode(state, depth, index);
    return depth == options_.layers;
}

double SyntheticLayeredDag::terminal_value(StateKey state) const {
    std::uint32_t depth = 0;
    std::uint32_t index = 0;
    decode(state, depth, index);
    return static_cast<double>(hash3(options_.seed, kSaltTerminal, state) % 2001) / 1000.0 - 1.0;
}

std::vector<ChildEdge> SyntheticLayeredDag::children(StateKey state) const {
    std::uint32_t depth = 0;
    std::uint32_t index = 0;
    decode(state, depth, index);
    std::vector<ChildEdge> result;
    if (depth == options_.layers) {
        return result;
    }
    const std::uint64_t start = hash3(options_.seed, kSaltStart, state) % options_.width;
    result.reserve(options_.branching);
    for (std::uint32_t move = 0; move < options_.branching; ++move) {
        const std::uint32_t child_index = static_cast<std::uint32_t>((start + move) % options_.width);
        ChildEdge edge;
        edge.move = move;
        edge.child = encode(depth + 1, child_index);
        result.push_back(edge);
    }
    return result;
}

double SyntheticLayeredDag::evaluate(StateKey state) const {
    std::uint32_t depth = 0;
    std::uint32_t index = 0;
    decode(state, depth, index);
    return static_cast<double>(hash3(options_.seed, kSaltEval, state) % 2001) / 1000.0 - 1.0;
}

} // namespace kadoka::graph_search
