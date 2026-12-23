#include "kadoka/formula_search/formula_search.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::formula_search::evaluate;
using kadoka::formula_search::Expression;
using kadoka::formula_search::ExpressionBuilder;
using kadoka::formula_search::extract_features;
using kadoka::formula_search::FeatureIndex;
using kadoka::formula_search::FeatureVector;
using kadoka::formula_search::FormulaLimits;
using kadoka::formula_search::FormulaPolicy;
using kadoka::formula_search::FormulaSpec;
using kadoka::formula_search::kNoNode;
using kadoka::formula_search::make_puct_spec;
using kadoka::formula_search::Node;
using kadoka::formula_search::Op;
using kadoka::formula_search::validate_expression;
using kadoka::formula_search::ValidationError;
using kadoka::tree_strategy::ChildStats;
using kadoka::tree_strategy::PuctStrategy;

/* {
  "責務": "条件が偽なら失敗理由を付けて例外を送出する",
  "処理": ["1: 条件が偽なら runtime_error を送出する"],
  "引数": {"condition": "期待する条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "式が指定の検証結果になることを確かめる",
  "処理": ["1: validate_expression を呼ぶ", "2: 結果が期待と違えば失敗にする"],
  "引数": {"expression": "検査する式", "limits": "上限", "expected": "期待する結果", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "結果が違えば runtime_error"
} */
void expect_validation(const Expression& expression, const FormulaLimits& limits, const ValidationError expected,
                       const std::string& message) {
    require(validate_expression(expression, limits) == expected, message);
}

/* {
  "責務": "定数だけの1演算を組み、その結果を評価する補助",
  "処理": ["1: 演算ノードを作る", "2: FormulaSpec にして評価する"],
  "引数": {"op": "二項演算", "a": "第1引数", "b": "第2引数"},
  "戻り値": "評価値（失敗時は nullopt 相当として NaN）",
  "副作用": "なし",
  "エラー": "式が不正なら invalid_argument"
} */
double eval_binary_constants(const Op op, const double a, const double b) {
    ExpressionBuilder builder;
    const std::size_t x = builder.constant(a);
    const std::size_t y = builder.constant(b);
    const std::size_t root = builder.binary(op, x, y);
    const FormulaSpec spec = FormulaSpec::create(builder.build(root));
    const auto value = evaluate(spec, FeatureVector{});
    return value ? *value : std::numeric_limits<double>::quiet_NaN();
}

/* {
  "責務": "子ノードの統計を乱数で作る",
  "処理": ["1: 子の数を1〜8で選ぶ", "2: 訪問数・価値・事前確率を乱数で決める"],
  "引数": {"rng": "乱数生成器"},
  "戻り値": "子ノードの統計",
  "副作用": "乱数生成器の状態が進む",
  "エラー": "なし"
} */
std::vector<ChildStats> random_children(std::mt19937& rng) {
    std::uniform_int_distribution<std::size_t> count_dist(1, 8);
    std::uniform_int_distribution<std::uint32_t> visit_dist(0, 20);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<ChildStats> children(count_dist(rng));
    for (auto& child : children) {
        child.visits = visit_dist(rng);
        child.value_sum = (unit(rng) * 2.0 - 1.0) * static_cast<double>(child.visits);
        child.prior = unit(rng);
    }
    return children;
}

/* {
  "責務": "PUCT の FormulaSpec が既存 PuctStrategy と同じ子を選ぶことを、乱数の局面で確かめる",
  "処理": ["1: 係数ごとに乱数の子統計を作る", "2: 既存 PuctStrategy と FormulaPolicy の選択を比べる", "3: fallback が起きていないことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_puct_spec_matches_puct_strategy() {
    std::mt19937 rng(433);
    for (const double c : {0.0, 0.5, 1.0, 2.5}) {
        const PuctStrategy reference(c);
        const FormulaPolicy policy(make_puct_spec(c), c);
        for (int trial = 0; trial < 300; ++trial) {
            const auto children = random_children(rng);
            const auto expected = reference.select_child(children);
            const auto actual = policy.select_child(children);
            require(!actual.used_fallback, "PUCT formula must not fall back");
            require(actual.index == expected, "PUCT formula must choose the same child as PuctStrategy");
        }
    }
}

/* {
  "責務": "親の訪問数の丸めと子の特徴量の取り出しを確かめる",
  "処理": ["1: 全部未訪問なら親の訪問数は1になる", "2: 訪問がある時は子の合計になる", "3: 範囲外の添字は例外になる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_extract_features() {
    const std::vector<ChildStats> unvisited(2);
    const FeatureVector zero = extract_features(unvisited, 0);
    require(zero[static_cast<std::size_t>(FeatureIndex::ParentVisits)] == 1.0, "parent visits must round up to 1");
    require(zero[static_cast<std::size_t>(FeatureIndex::Q)] == 0.0, "unvisited Q must be 0");

    std::vector<ChildStats> children(2);
    children[0].visits = 3;
    children[0].value_sum = 1.5;
    children[0].prior = 0.25;
    children[1].visits = 5;
    const FeatureVector first = extract_features(children, 0);
    require(first[static_cast<std::size_t>(FeatureIndex::ParentVisits)] == 8.0, "parent visits must be the sum");
    require(first[static_cast<std::size_t>(FeatureIndex::ChildVisits)] == 3.0, "child visits must be copied");
    require(first[static_cast<std::size_t>(FeatureIndex::Q)] == 0.5, "Q must be the mean value");
    require(first[static_cast<std::size_t>(FeatureIndex::Prior)] == 0.25, "prior must be copied");

    bool thrown = false;
    try {
        (void)extract_features(children, 2);
    } catch (const std::out_of_range&) {
        thrown = true;
    }
    require(thrown, "out-of-range index must throw out_of_range");
}

/* {
  "責務": "検証が不正な構造を拒否し、上限ちょうどは受け入れることを確かめる",
  "処理": [
    "1: 空・ノード数超過・根の範囲外を拒否する",
    "2: 引数の個数違い・前方参照・特徴量の範囲外を拒否する",
    "3: 非有限の定数と上限超えの定数を拒否する",
    "4: 深さ上限を超えると拒否し、ちょうどは受け入れる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_validation_rejects_bad_structures() {
    const FormulaLimits limits;
    expect_validation(Expression{}, limits, ValidationError::EmptyExpression, "empty must be rejected");

    ExpressionBuilder small;
    std::size_t node = small.constant(1.0);
    for (int i = 0; i < 3; ++i)
        node = small.unary(Op::Neg, node);
    expect_validation(small.build(node), FormulaLimits{8, 3, 1e6}, ValidationError::TooManyNodes,
                      "too many nodes must be rejected");

    Expression bad_root = small.build(node);
    bad_root.root = 99;
    expect_validation(bad_root, limits, ValidationError::BadRoot, "out-of-range root must be rejected");

    Expression bad_arity;
    bad_arity.nodes = {Node{Op::Constant, 1.0, 0, {kNoNode, kNoNode, kNoNode}}, Node{Op::Neg, 0.0, 0, {0, 0, kNoNode}}};
    bad_arity.root = 1;
    expect_validation(bad_arity, limits, ValidationError::BadArity, "wrong arity must be rejected");

    Expression forward;
    forward.nodes = {Node{Op::Neg, 0.0, 0, {1, kNoNode, kNoNode}},
                     Node{Op::Constant, 1.0, 0, {kNoNode, kNoNode, kNoNode}}};
    forward.root = 0;
    expect_validation(forward, limits, ValidationError::BadReference, "forward reference must be rejected");

    Expression bad_feature;
    bad_feature.nodes = {Node{Op::Feature, 0.0, 4, {kNoNode, kNoNode, kNoNode}}};
    bad_feature.root = 0;
    expect_validation(bad_feature, limits, ValidationError::BadFeature, "feature out of range must be rejected");

    ExpressionBuilder nan_builder;
    expect_validation(nan_builder.build(nan_builder.constant(std::numeric_limits<double>::quiet_NaN())), limits,
                      ValidationError::NonFiniteConstant, "NaN constant must be rejected");

    ExpressionBuilder big_builder;
    expect_validation(big_builder.build(big_builder.constant(2e6)), limits, ValidationError::ConstantTooLarge,
                      "constant above the limit must be rejected");

    ExpressionBuilder deep;
    std::size_t chain = deep.constant(1.0);
    for (int i = 0; i < 8; ++i)
        chain = deep.unary(Op::Neg, chain);
    expect_validation(deep.build(chain), limits, ValidationError::TooDeep, "depth 9 must be rejected");

    ExpressionBuilder edge;
    std::size_t edge_chain = edge.constant(1.0);
    for (int i = 0; i < 7; ++i)
        edge_chain = edge.unary(Op::Neg, edge_chain);
    expect_validation(edge.build(edge_chain), limits, ValidationError::None, "depth 8 must be accepted");
}

/* {
  "責務": "保護演算の意味（版 protected-v1）を具体値で確かめる",
  "処理": ["1: 0除算は0になる", "2: 負の平方根と -1 以下の log1p は0になる", "3: Clip と Conditional の値を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_protected_operations() {
    require(eval_binary_constants(Op::ProtectedDiv, 3.0, 0.0) == 0.0, "division by zero must give 0");
    require(eval_binary_constants(Op::ProtectedDiv, 6.0, 3.0) == 2.0, "division must be exact");

    ExpressionBuilder sqrt_neg;
    const FormulaSpec negative =
        FormulaSpec::create(sqrt_neg.build(sqrt_neg.unary(Op::SafeSqrt, sqrt_neg.constant(-4.0))));
    require(evaluate(negative, FeatureVector{}) == 0.0, "sqrt of a negative must give 0");

    ExpressionBuilder sqrt_pos;
    const FormulaSpec positive =
        FormulaSpec::create(sqrt_pos.build(sqrt_pos.unary(Op::SafeSqrt, sqrt_pos.constant(9.0))));
    require(evaluate(positive, FeatureVector{}) == 3.0, "sqrt of 9 must be 3");

    ExpressionBuilder log_edge;
    const FormulaSpec log_spec =
        FormulaSpec::create(log_edge.build(log_edge.unary(Op::Log1p, log_edge.constant(-1.0))));
    require(evaluate(log_spec, FeatureVector{}) == 0.0, "log1p at -1 must give 0");

    ExpressionBuilder clip;
    const std::size_t x = clip.constant(5.0);
    const std::size_t lo = clip.constant(0.0);
    const std::size_t hi = clip.constant(2.0);
    const FormulaSpec clip_spec = FormulaSpec::create(clip.build(clip.ternary(Op::Clip, x, lo, hi)));
    require(evaluate(clip_spec, FeatureVector{}) == 2.0, "clip must cap at the upper bound");

    ExpressionBuilder cond;
    const std::size_t flag = cond.constant(-1.0);
    const std::size_t yes = cond.constant(10.0);
    const std::size_t no = cond.constant(20.0);
    const FormulaSpec cond_spec = FormulaSpec::create(cond.build(cond.ternary(Op::Conditional, flag, yes, no)));
    require(evaluate(cond_spec, FeatureVector{}) == 20.0, "conditional must pick the else branch for flag <= 0");
}

/* {
  "責務": "オーバーフローと非有限の入力では評価が nullopt を返すことを確かめる",
  "処理": ["1: 中間値が無限大になる式は失敗する", "2: NaN の特徴量は評価しない"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_non_finite_values_return_nullopt() {
    ExpressionBuilder overflow;
    const std::size_t big = overflow.constant(1e200);
    const std::size_t product = overflow.binary(Op::Mul, big, big);
    /* 1e200 は既定の定数上限を超えるので、この試験だけ上限を広げる */
    const FormulaLimits wide{8, 64, 1e300};
    const FormulaSpec spec = FormulaSpec::create(overflow.build(product), wide);
    require(!evaluate(spec, FeatureVector{}).has_value(), "overflow must give nullopt");

    ExpressionBuilder feature;
    const FormulaSpec q_spec = FormulaSpec::create(feature.build(feature.feature(FeatureIndex::Q)));
    FeatureVector nan_features{};
    nan_features[0] = std::numeric_limits<double>::quiet_NaN();
    require(!evaluate(q_spec, nan_features).has_value(), "NaN feature must give nullopt");
}

/* {
  "責務": "式が失敗したノードは基準 PUCT に fallback し、その旨を記録することを確かめる",
  "処理": ["1: 必ず無限大になる式で方策を作る", "2: 結果が PuctStrategy と同じで used_fallback が真になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_policy_falls_back_on_failure() {
    ExpressionBuilder builder;
    const std::size_t big = builder.constant(1e200);
    const std::size_t product = builder.binary(Op::Mul, big, big);
    const std::size_t root = builder.binary(Op::Add, product, builder.feature(FeatureIndex::Q));
    /* 1e200 は既定の定数上限を超えるので、上限を広げて式を作る */
    const FormulaLimits wide{8, 64, 1e300};
    const FormulaPolicy policy(FormulaSpec::create(builder.build(root), wide), 1.0);

    std::vector<ChildStats> children(3);
    children[0].visits = 4;
    children[0].value_sum = 1.0;
    children[0].prior = 0.2;
    children[1].visits = 1;
    children[1].value_sum = -0.5;
    children[1].prior = 0.7;
    children[2].prior = 0.1;
    const auto result = policy.select_child(children);
    require(result.used_fallback, "a failing formula must record fallback");
    require(result.index == PuctStrategy(1.0).select_child(children), "fallback must use PUCT's choice");
}

/* {
  "責務": "全候補が同点なら先の添字を選ぶことを確かめる。空と不正な事前確率も確かめる",
  "処理": ["1: 定数式で全候補を同点にして先頭を選ぶ", "2: 空は nullopt を返す", "3: 負の事前確率は拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_ties_and_bad_inputs() {
    ExpressionBuilder builder;
    const FormulaPolicy constant_policy(FormulaSpec::create(builder.build(builder.constant(1.0))), 1.0);
    const std::vector<ChildStats> same(4);
    const auto tie = constant_policy.select_child(same);
    require(tie.index == std::optional<std::size_t>(0), "ties must keep the first child");
    require(!tie.used_fallback, "a constant formula must not fall back");

    require(!constant_policy.select_child(std::vector<ChildStats>{}).index.has_value(), "empty must give nullopt");

    std::vector<ChildStats> negative(1);
    negative[0].prior = -1.0;
    bool thrown = false;
    try {
        (void)constant_policy.select_child(negative);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative prior must throw invalid_argument");
}

/* {
  "責務": "正規形と式IDが同じ式で同じになり、違う式で変わることを確かめる",
  "処理": ["1: 同じ式を2回作ると ID が同じ", "2: 定数が違うと ID が違う", "3: -0 と +0 は同じ正規形になる", "4: ID は16桁"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_canonical_identity() {
    const FormulaSpec a = make_puct_spec(1.5);
    const FormulaSpec b = make_puct_spec(1.5);
    require(a.id() == b.id(), "same formula must have the same id");
    require(a.canonical() == b.canonical(), "same formula must have the same canonical text");
    require(a.id().size() == 16, "id must be 16 hex digits");
    require(a.id() != make_puct_spec(1.25).id(), "different constants must change the id");

    ExpressionBuilder plus;
    const FormulaSpec pos = FormulaSpec::create(plus.build(plus.constant(0.0)));
    ExpressionBuilder minus;
    const FormulaSpec neg = FormulaSpec::create(minus.build(minus.constant(-0.0)));
    require(pos.canonical() == neg.canonical(), "-0 and +0 must have the same canonical text");
}

/* {
  "責務": "PUCT の係数が不正なら拒否され、方策の係数も検査されることを確かめる",
  "処理": ["1: 負・NaN・上限超えの係数を make_puct_spec で拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_bad_exploration_is_rejected() {
    const double bad[] = {-1.0, std::numeric_limits<double>::quiet_NaN(), 2e6};
    for (const double value : bad) {
        bool thrown = false;
        try {
            (void)make_puct_spec(value);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "invalid PUCT exploration must throw invalid_argument");
    }
}

} /* namespace */

int main() {
    try {
        test_puct_spec_matches_puct_strategy();
        test_extract_features();
        test_validation_rejects_bad_structures();
        test_protected_operations();
        test_non_finite_values_return_nullopt();
        test_policy_falls_back_on_failure();
        test_ties_and_bad_inputs();
        test_canonical_identity();
        test_bad_exploration_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << "formula_search_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
