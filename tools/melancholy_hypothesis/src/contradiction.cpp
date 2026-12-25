#include "kadoka/melancholy/contradiction.hpp"

#include <array>
#include <stdexcept>

namespace kadoka::melancholy {

namespace {

/*
{
  "責務": { "is_open_unit": "値が (0,1) の開区間にあるかを返す" },
  "引数": { "value": "検査する値" },
  "戻り値": { "ok": "0 より大きく 1 より小さい時に true。NaN は false" }
}
*/
bool is_open_unit(double value) {
    return value > 0.0 && value < 1.0;
}

/*
{
  "責務": { "is_half_open_unit": "値が (0,1] にあるかを返す" },
  "引数": { "value": "検査する値" },
  "戻り値": { "ok": "0 より大きく 1 以下の時に true。NaN は false" }
}
*/
bool is_half_open_unit(double value) {
    return value > 0.0 && value <= 1.0;
}

} /* namespace */

/*
{
  "責務": { "ContradictionMap::add": "仮説（#418）の組に矛盾辺を登録する" },
  "処理": [
    "両端が同じ、端点が集合に無い、強さが (0,1] に無い、同じ組が既にあるものは拒否する",
    "通ったら辺を末尾に追加する"
  ],
  "引数": {
    "set": "端点を確かめる仮説（#418）集合",
    "a": "一端の識別子",
    "b": "他端の識別子",
    "strength": "矛盾の強さ"
  },
  "戻り値": { "ok": "登録できた時に true" },
  "副作用": ["辺を1つ追加する"]
}
*/
bool ContradictionMap::add(const HypothesisSet& set, std::uint32_t a, std::uint32_t b, double strength) {
    if (a == b || set.find(a) == nullptr || set.find(b) == nullptr) {
        return false;
    }
    if (!is_half_open_unit(strength)) {
        return false;
    }
    for (const ContradictionEdge& edge : edges_) {
        if ((edge.a == a && edge.b == b) || (edge.a == b && edge.b == a)) {
            return false;
        }
    }
    edges_.push_back(ContradictionEdge{a, b, strength});
    return true;
}

/*
{
  "責務": { "ContradictionMap::edges": "登録された全ての矛盾辺を読み取り専用で返す" },
  "戻り値": { "edges": "登録順の矛盾辺の列への参照" }
}
*/
const std::vector<ContradictionEdge>& ContradictionMap::edges() const {
    return edges_;
}

/*
{
  "責務": { "find_high_tension": "両方が生存し、両方の信念が閾値以上の矛盾辺を調査候補として列挙する（#418 の矛盾仮説の検出）" },
  "処理": [
    "閾値が (0,1) の開区間に無ければ例外にする",
    "各辺について両端を集合から探し、両方が生存し、両方の信念が閾値以上なら報告に加える",
    "信念の小さい方を joint_confidence とする"
  ],
  "引数": {
    "set": "仮説（#418）集合",
    "map": "矛盾地図",
    "confidence_threshold": "両端がこの値以上の時に高い緊張とみなす閾値"
  },
  "戻り値": { "reports": "調査候補の列。該当が無ければ空" },
  "エラー": { "std::invalid_argument": "confidence_threshold が (0,1) の開区間に無い" },
  "副作用": ["なし"]
}
*/
std::vector<TensionReport> find_high_tension(const HypothesisSet& set, const ContradictionMap& map,
                                             double confidence_threshold) {
    if (!is_open_unit(confidence_threshold)) {
        throw std::invalid_argument("confidence_threshold は (0,1) の開区間である必要があります（#418）");
    }
    std::vector<TensionReport> reports;
    for (const ContradictionEdge& edge : map.edges()) {
        const Hypothesis* first = set.find(edge.a);
        const Hypothesis* second = set.find(edge.b);
        if (first == nullptr || second == nullptr) {
            continue;
        }
        if (!is_live(first->status) || !is_live(second->status)) {
            continue;
        }
        if (first->confidence < confidence_threshold || second->confidence < confidence_threshold) {
            continue;
        }
        const double joint = first->confidence < second->confidence ? first->confidence : second->confidence;
        reports.push_back(TensionReport{edge, joint});
    }
    return reports;
}

/*
{
  "責務": { "needs_alternatives": "生存仮説（#418）の種類が偏りすぎ、代替案の生成が必要かを判定する" },
  "処理": [
    "下限が 1 以上 5 以下でなければ例外にする",
    "生存仮説（#418）の種類を集め、相異なる種類の数を数える",
    "その数が下限未満なら代替案が必要とする。生存仮説（#418）が無い時も必要とする"
  ],
  "引数": {
    "set": "仮説（#418）集合",
    "config": "多様性の下限"
  },
  "戻り値": { "needed": "代替案の生成が必要なら true" },
  "エラー": { "std::invalid_argument": "min_distinct_types が 1 未満または 5 を超える" },
  "副作用": ["なし"]
}
*/
bool needs_alternatives(const HypothesisSet& set, const DiversityConfig& config) {
    constexpr std::size_t kTypeCount = 5;
    if (config.min_distinct_types < 1 || config.min_distinct_types > kTypeCount) {
        throw std::invalid_argument("min_distinct_types は 1 以上 5 以下である必要があります（#418）");
    }
    std::array<bool, kTypeCount> seen{};
    std::size_t distinct = 0;
    for (const Hypothesis& h : set.entries()) {
        if (!is_live(h.status)) {
            continue;
        }
        const auto index = static_cast<std::size_t>(h.type);
        if (!seen[index]) {
            seen[index] = true;
            ++distinct;
        }
    }
    return distinct < config.min_distinct_types;
}

} /* namespace kadoka::melancholy */
