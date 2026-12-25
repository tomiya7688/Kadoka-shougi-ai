#include "kadoka/formula_search/formula_spec.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::formula_search::Feature;
using kadoka::formula_search::FeatureVector;
using kadoka::formula_search::FormulaSpec;
using kadoka::formula_search::FormulaStrategy;
using kadoka::formula_search::make_puct_formula;
using kadoka::formula_search::make_uct_formula;
using kadoka::formula_search::Node;
using kadoka::formula_search::Op;
using kadoka::tree_strategy::ChildStats;
using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_strategy::UctStrategy;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"constant": "定数の葉を作る"},
  "処理": ["Constant演算子の葉に値を設定する"],
  "引数": {"value": "定数の値"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node constant(const double value) {
    Node node;
    node.op = Op::Constant;
    node.constant = value;
    return node;
}

/* {
  "責務": {"feature": "特徴量の葉を作る"},
  "処理": ["Feature演算子の葉を、指定の特徴量で作る"],
  "引数": {"which": "参照する特徴量"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node feature(const Feature which) {
    Node node;
    node.op = Op::Feature;
    node.feature = which;
    return node;
}

/* {
  "責務": {"op": "演算子の節を作る"},
  "処理": ["演算子と子の列を設定する"],
  "引数": {"op": "演算子", "children": "子ノードの列"},
  "戻り値": {"node": "作った節"},
  "副作用": {},
  "エラー": {}
} */
Node op(const Op kind, std::vector<Node> children) {
    Node node;
    node.op = kind;
    node.children = std::move(children);
    return node;
}

/* {
  "責務": {"balanced_sum": "葉の個数を指定して平衡な加算木を作る（ノード数と深さの検査用）"},
  "処理": ["葉が1つならQの葉を返す", "葉を半分に分けて左右の部分木を作り、Addで結ぶ"],
  "引数": {"leaves": "葉の個数（1以上）"},
  "戻り値": {"node": "作った加算木"},
  "副作用": {},
  "エラー": {}
} */
Node balanced_sum(const std::size_t leaves) {
    if (leaves <= 1)
        return feature(Feature::Q);
    const std::size_t left = leaves / 2;
    return op(Op::Add, {balanced_sum(left), balanced_sum(leaves - left)});
}

/* {
  "責務": {"expect_invalid": "探索式の構築が拒否されることを確かめる"},
  "処理": ["根ノードから探索式を作り、invalid_argumentが出るか確かめる"],
  "引数": {"root": "拒否されるべき根ノード", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "拒否されなかったとき"}
} */
void expect_invalid(Node root, const std::string& message) {
    bool thrown = false;
    try {
        FormulaSpec spec(std::move(root));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

/* {
  "責務": {"test_protected_operations": "保護演算と定義域の扱いが版1の規則どおりか確かめる"},
  "処理": [
    "分母が0に近いときの除算が1.0になるか確かめる",
    "負の入力の平方根と対数が0に丸められるか確かめる",
    "clipが min(max(x, lo), hi) になるか確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待と一致しないとき"}
} */
void test_protected_operations() {
    FeatureVector f;
    f.q = 3.0;
    f.p = 0.0;
    f.n_parent = 4.0;
    f.n_child = 0.0;
    Node div = op(Op::ProtectedDiv, {feature(Feature::Q), feature(Feature::NChild)});
    require(FormulaSpec(div).evaluate(f) == 1.0, "protected division by zero must return 1.0");
    Node root_neg = op(Op::SafeSqrt, {op(Op::Sub, {feature(Feature::P), constant(5.0)})});
    require(FormulaSpec(root_neg).evaluate(f) == 0.0, "safe_sqrt must clamp negative input to 0");
    Node log_neg = op(Op::Log1p, {op(Op::Sub, {feature(Feature::P), constant(5.0)})});
    require(FormulaSpec(log_neg).evaluate(f) == 0.0, "log1p must clamp negative input to 0");
    Node clip = op(Op::Clip, {constant(7.0), constant(0.0), constant(2.0)});
    require(FormulaSpec(clip).evaluate(f) == 2.0, "clip must return min(max(x, lo), hi)");
}

/* {
  "責務": {"test_validation_rejects_bad_trees": "型・個数・深さ・ノード数・定数の範囲外を拒否することを確かめる"},
  "処理": [
    "真偽を根にする式を拒否する",
    "子の個数が合わない式を拒否する",
    "条件分岐の第1子が実数の式を拒否する",
    "深さの上限を超える式を拒否する",
    "ノード数の上限を超える式を拒否する",
    "非有限または範囲外の定数を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "拒否されるべき式が受理されたとき"}
} */
void test_validation_rejects_bad_trees() {
    expect_invalid(op(Op::Less, {feature(Feature::Q), feature(Feature::P)}), "bool root must be rejected");
    expect_invalid(op(Op::Add, {feature(Feature::Q)}), "wrong arity must be rejected");
    expect_invalid(op(Op::Conditional, {feature(Feature::Q), feature(Feature::P), feature(Feature::NChild)}),
                   "conditional with real condition must be rejected");
    Node deep = feature(Feature::Q);
    for (std::size_t i = 0; i < kadoka::formula_search::kMaxDepth; ++i)
        deep = op(Op::Abs, {deep});
    expect_invalid(deep, "depth beyond kMaxDepth must be rejected");
    expect_invalid(balanced_sum(17), "node count beyond kMaxNodes must be rejected");
    const FormulaSpec accepted_spec(balanced_sum(16));
    require(accepted_spec.node_count() == 31, "16 leaves (31 nodes) must be accepted");
    expect_invalid(constant(std::numeric_limits<double>::quiet_NaN()), "NaN constant must be rejected");
    expect_invalid(constant(kadoka::formula_search::kMaxConstantAbs * 2.0), "constant beyond range must be rejected");
}

/* {
  "責務": {"test_canonical_form": "交換可能な子の順序を無視し、意味の違う式を区別することを確かめる"},
  "処理": ["Add(Q,P)とAdd(P,Q)の正規形ハッシュが同じか確かめる", "Sub(Q,P)とSub(P,Q)が違うか確かめる", "-0.0と0.0が同じ正規形になるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待と一致しないとき"}
} */
void test_canonical_form() {
    FormulaSpec qp(op(Op::Add, {feature(Feature::Q), feature(Feature::P)}));
    FormulaSpec pq(op(Op::Add, {feature(Feature::P), feature(Feature::Q)}));
    require(qp.canonical_hash() == pq.canonical_hash(), "commutative operands must give the same hash");
    require(qp.canonical_text() == pq.canonical_text(), "commutative operands must give the same text");
    FormulaSpec sub_qp(op(Op::Sub, {feature(Feature::Q), feature(Feature::P)}));
    FormulaSpec sub_pq(op(Op::Sub, {feature(Feature::P), feature(Feature::Q)}));
    require(sub_qp.canonical_hash() != sub_pq.canonical_hash(), "non-commutative operands must differ");
    FormulaSpec zero(constant(0.0));
    FormulaSpec negative_zero(constant(-0.0));
    require(zero.canonical_hash() == negative_zero.canonical_hash(), "-0.0 must equal 0.0 in canonical form");
}

/* {
  "責務": {"random_children": "決定的な乱数で子ノードの統計を作る"},
  "処理": ["訪問数・価値・事前確率を範囲内で作る", "一部の子は未訪問にする"],
  "引数": {"generator": "乱数生成器", "count": "子の個数"},
  "戻り値": {"children": "子ノードの統計"},
  "副作用": {"generator": "乱数列を進める"},
  "エラー": {}
} */
std::vector<ChildStats> random_children(std::mt19937_64& generator, const std::size_t count) {
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::uniform_int_distribution<std::uint32_t> visits(0, 500);
    std::vector<ChildStats> children(count);
    for (auto& child : children) {
        child.visits = unit(generator) < 0.2 ? 0 : visits(generator);
        child.value_sum = (unit(generator) * 2.0 - 1.0) * static_cast<double>(child.visits);
        child.prior = unit(generator);
    }
    return children;
}

/* {
  "責務": {"test_puct_equivalence": "PUCT参照式による選択がPuctStrategyと一致することを確かめる"},
  "処理": ["決定的な乱数で多数の子の並びを作る", "PuctStrategyと探索式の選んだ子を比べる", "基準式への戻りが起きないことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "選択が一致しないとき"}
} */
void test_puct_equivalence() {
    const double exploration = 1.5;
    const PuctStrategy reference(exploration);
    const FormulaStrategy formula(make_puct_formula(exploration), exploration, false);
    std::mt19937_64 generator(20261224U);
    for (int trial = 0; trial < 500; ++trial) {
        const auto children = random_children(generator, 1 + static_cast<std::size_t>(trial % 12));
        const auto expected = reference.select_child(children);
        const auto trace = formula.select_traced(children);
        require(!trace.fallback_used, "PUCT reference formula must never fall back");
        require(trace.index == expected, "PUCT formula must select the same child as PuctStrategy");
    }
}

/* {
  "責務": {"test_uct_equivalence": "UCT参照式と未訪問優先の設定がUctStrategyと一致することを確かめる"},
  "処理": ["決定的な乱数で子の並びを作る", "未訪問が無い並びでUctStrategyと比べる", "未訪問がある並びでも未訪問を先に選ぶことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "選択が一致しないとき"}
} */
void test_uct_equivalence() {
    const double exploration = 0.8;
    const UctStrategy reference(exploration);
    const FormulaStrategy formula(make_uct_formula(exploration), 0.0, true);
    std::mt19937_64 generator(7U);
    for (int trial = 0; trial < 500; ++trial) {
        auto children = random_children(generator, 1 + static_cast<std::size_t>(trial % 10));
        const auto expected = reference.select_child(children);
        require(formula.select_child(children) == expected, "UCT formula must match UctStrategy");
    }
    std::vector<ChildStats> with_unvisited(3);
    with_unvisited[0].visits = 5;
    with_unvisited[0].value_sum = 4.0;
    with_unvisited[0].prior = 0.5;
    with_unvisited[2].prior = 0.5;
    require(formula.select_child(with_unvisited) == std::optional<std::size_t>(1),
            "unvisited child must be chosen first when unvisited_first is set");
}

/* {
  "責務": {"test_non_finite_falls_back": "無効な値が出た時に基準式へ戻し、失敗を記録することを確かめる"},
  "処理": [
    "Qが有限最大値に近い子を作り、式の掛け算で無限大になる式を作る",
    "選択がPUCTと一致し、fallback_usedがtrueになることを確かめる",
    "通常の子では戻りが起きないことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "戻りの記録や選択が期待と違うとき"}
} */
void test_non_finite_falls_back() {
    const double exploration = 1.0;
    FormulaStrategy overflowing(
        FormulaSpec(op(Op::Add, {op(Op::Mul, {feature(Feature::Q), constant(1.0e6)}), feature(Feature::P)})),
        exploration, false);
    std::vector<ChildStats> children(2);
    children[0].visits = 1;
    children[0].value_sum = std::numeric_limits<double>::max();
    children[0].prior = 0.1;
    children[1].visits = 1;
    children[1].value_sum = 0.5;
    children[1].prior = 0.2;
    const auto trace = overflowing.select_traced(children);
    require(trace.fallback_used, "overflowing formula must record a fallback");
    require(trace.index == PuctStrategy(exploration).select_child(children),
            "fallback must choose the same child as PUCT");

    FormulaStrategy safe(FormulaSpec(op(Op::Add, {feature(Feature::Q), feature(Feature::P)})), exploration, false);
    require(!safe.select_traced(children).fallback_used, "finite formula must not fall back");
}

/* {
  "責務": {"test_extreme_inputs": "極端な訪問数・未訪問・低い事前確率で例外や非有限値が出ないことを確かめる"},
  "処理": [
    "訪問数が上限に近い子と未訪問の子を並べる",
    "事前確率が0の子を並べる",
    "空の子の並びでnulloptが返ることを確かめる",
    "負の事前確率が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待と一致しないとき"}
} */
void test_extreme_inputs() {
    const double exploration = 2.0;
    const FormulaStrategy formula(make_puct_formula(exploration), exploration, false);
    const PuctStrategy reference(exploration);
    std::vector<ChildStats> children(3);
    children[0].visits = std::numeric_limits<std::uint32_t>::max();
    children[0].value_sum = 1.0;
    children[0].prior = 0.0;
    children[1].visits = 0;
    children[1].prior = 0.9;
    children[2].visits = 3;
    children[2].value_sum = -3.0;
    children[2].prior = 1.0e-300;
    const auto trace = formula.select_traced(children);
    require(!trace.fallback_used, "extreme but finite inputs must not fall back");
    require(trace.index == reference.select_child(children), "extreme inputs must match PUCT");
    require(!formula.select_child(std::span<const ChildStats>{}).has_value(), "empty children must give nullopt");

    std::vector<ChildStats> negative(1);
    negative[0].prior = -0.1;
    bool thrown = false;
    try {
        static_cast<void>(formula.select_child(negative));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative prior must be rejected");
}

/* {
  "責務": {"test_determinism": "同じ入力に同じ結果を返し、評価が状態を持たないことを確かめる"},
  "処理": ["同じ式と同じ特徴量を2回評価して一致するか確かめる", "同じ子の並びを2回選んで一致するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "結果が一致しないとき"}
} */
void test_determinism() {
    const FormulaSpec spec = make_uct_formula(0.3);
    FeatureVector f;
    f.q = 0.25;
    f.p = 0.5;
    f.n_parent = 100.0;
    f.n_child = 7.0;
    require(spec.evaluate(f) == spec.evaluate(f), "same input must give the same value");
    const FormulaStrategy strategy(make_puct_formula(0.9), 0.9, false);
    std::mt19937_64 generator(99U);
    const auto children = random_children(generator, 8);
    require(strategy.select_child(children) == strategy.select_child(children),
            "same children must give the same choice");
}

} // namespace

int main() {
    try {
        test_protected_operations();
        test_validation_rejects_bad_trees();
        test_canonical_form();
        test_puct_equivalence();
        test_uct_equivalence();
        test_non_finite_falls_back();
        test_extreme_inputs();
        test_determinism();
    } catch (const std::exception& error) {
        std::cerr << "formula_spec_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "formula_spec_test passed\n";
    return 0;
}
