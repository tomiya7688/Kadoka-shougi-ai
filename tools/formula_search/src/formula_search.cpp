#include "kadoka/formula_search/formula_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kadoka::formula_search {
namespace {

/* FNV-1a 64 ビットの初期値と素数 */
constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

/* {
  "責務": "演算種別の引数の個数を返す",
  "処理": ["1: 葉は0個、単項は1個、二項は2個、三項は3個を返す"],
  "引数": {"op": "演算種別"},
  "戻り値": "引数の個数",
  "副作用": "なし",
  "エラー": "なし"
} */
std::size_t arity_of(const Op op) {
    switch (op) {
    case Op::Constant:
    case Op::Feature:
        return 0;
    case Op::Neg:
    case Op::Abs:
    case Op::Log1p:
    case Op::SafeSqrt:
        return 1;
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::ProtectedDiv:
    case Op::Min:
    case Op::Max:
        return 2;
    case Op::Clip:
    case Op::Conditional:
        return 3;
    }
    return 0;
}

/* {
  "責務": "演算種別の正規形の記号を返す",
  "引数": {"op": "演算種別"},
  "戻り値": "記号（英数字と記号）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view op_symbol(const Op op) {
    switch (op) {
    case Op::Constant:
        return "const";
    case Op::Feature:
        return "feat";
    case Op::Neg:
        return "neg";
    case Op::Abs:
        return "abs";
    case Op::Log1p:
        return "log1p";
    case Op::SafeSqrt:
        return "ssqrt";
    case Op::Add:
        return "+";
    case Op::Sub:
        return "-";
    case Op::Mul:
        return "*";
    case Op::ProtectedDiv:
        return "pdiv";
    case Op::Min:
        return "min";
    case Op::Max:
        return "max";
    case Op::Clip:
        return "clip";
    case Op::Conditional:
        return "if";
    }
    return "?";
}

/* {
  "責務": "特徴量の正規形の名前を返す",
  "引数": {"index": "特徴量の添字（検証済み）"},
  "戻り値": "名前",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view feature_name(const std::size_t index) {
    switch (static_cast<FeatureIndex>(index)) {
    case FeatureIndex::Q:
        return "Q";
    case FeatureIndex::Prior:
        return "P";
    case FeatureIndex::ParentVisits:
        return "NP";
    case FeatureIndex::ChildVisits:
        return "NC";
    }
    return "?";
}

/* {
  "責務": "正規形の文字列を、指定ノードを根とする部分式について末尾へ追記する（前置記法）",
  "処理": ["1: 定数は -0 を +0 に統一して %.17g で書く", "2: 特徴量は名前で書く", "3: 演算は（記号 引数…）の形で子を再帰的に書く"],
  "引数": {"expression": "検証済みの式", "index": "ノードの添字", "out": "追記先"},
  "戻り値": "なし",
  "副作用": "out に文字列を追記する",
  "エラー": "なし（再帰の深さは検証で上限内に収まっている）"
} */
void append_canonical(const Expression& expression, const std::size_t index, std::string& out) {
    const Node& node = expression.nodes[index];
    if (node.op == Op::Constant) {
        /* -0.0 + 0.0 は +0.0 になるので、符号の違いを正規形から除く */
        const double normalized = node.constant + 0.0;
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.17g", normalized);
        out += buffer;
        return;
    }
    if (node.op == Op::Feature) {
        out += feature_name(node.feature);
        return;
    }
    out += '(';
    out += op_symbol(node.op);
    const std::size_t count = arity_of(node.op);
    for (std::size_t k = 0; k < count; ++k) {
        out += ' ';
        append_canonical(expression, node.args[k], out);
    }
    out += ')';
}

/* {
  "責務": "バイト列の FNV-1a 64 ビットハッシュを計算する",
  "引数": {"text": "入力の文字列"},
  "戻り値": "ハッシュ値",
  "副作用": "なし",
  "エラー": "なし"
} */
std::uint64_t fnv1a_64(const std::string& text) {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= kFnvPrime;
    }
    return hash;
}

/* {
  "責務": "有限の実数だけを返す演算結果を検査する",
  "引数": {"value": "演算結果"},
  "戻り値": "有限なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_finite_value(const double value) {
    return std::isfinite(value);
}

/* {
  "責務": "1つのノードの値を、子の値から計算する（保護演算の意味は版 protected-v1）",
  "処理": [
    "1: ProtectedDiv は分母が0なら0を返す",
    "2: SafeSqrt は0以下なら0を返す",
    "3: Log1p は -1 以下なら0を返す",
    "4: Clip は min(max(x, lo), hi) を返す",
    "5: Conditional は第1引数が0より大きければ第2、それ以外は第3を返す"
  ],
  "引数": {"node": "ノード", "values": "既に計算済みのノード値", "features": "特徴量"},
  "戻り値": "ノードの値（有限性はこの関数では検査しない）",
  "副作用": "なし",
  "エラー": "なし"
} */
double compute_node(const Node& node, const std::vector<double>& values, const FeatureVector& features) {
    const auto arg = [&](const std::size_t k) { return values[node.args[k]]; };
    switch (node.op) {
    case Op::Constant:
        return node.constant;
    case Op::Feature:
        return features[node.feature];
    case Op::Neg:
        return -arg(0);
    case Op::Abs:
        return std::fabs(arg(0));
    case Op::Log1p:
        return arg(0) > -1.0 ? std::log1p(arg(0)) : 0.0;
    case Op::SafeSqrt:
        return arg(0) > 0.0 ? std::sqrt(arg(0)) : 0.0;
    case Op::Add:
        return arg(0) + arg(1);
    case Op::Sub:
        return arg(0) - arg(1);
    case Op::Mul:
        return arg(0) * arg(1);
    case Op::ProtectedDiv:
        return arg(1) == 0.0 ? 0.0 : arg(0) / arg(1);
    case Op::Min:
        return std::min(arg(0), arg(1));
    case Op::Max:
        return std::max(arg(0), arg(1));
    case Op::Clip:
        return std::min(std::max(arg(0), arg(1)), arg(2));
    case Op::Conditional:
        return arg(0) > 0.0 ? arg(1) : arg(2);
    }
    return 0.0;
}

} /* namespace */

std::string_view to_string(const ValidationError error) noexcept {
    switch (error) {
    case ValidationError::None:
        return "None";
    case ValidationError::EmptyExpression:
        return "EmptyExpression";
    case ValidationError::TooManyNodes:
        return "TooManyNodes";
    case ValidationError::BadRoot:
        return "BadRoot";
    case ValidationError::BadArity:
        return "BadArity";
    case ValidationError::BadReference:
        return "BadReference";
    case ValidationError::BadFeature:
        return "BadFeature";
    case ValidationError::NonFiniteConstant:
        return "NonFiniteConstant";
    case ValidationError::ConstantTooLarge:
        return "ConstantTooLarge";
    case ValidationError::TooDeep:
        return "TooDeep";
    }
    return "Unknown";
}

ValidationError validate_expression(const Expression& expression, const FormulaLimits& limits) {
    const auto& nodes = expression.nodes;
    /* 空・ノード数・根の範囲を先に検査する */
    if (nodes.empty())
        return ValidationError::EmptyExpression;
    if (nodes.size() > limits.max_nodes)
        return ValidationError::TooManyNodes;
    if (expression.root >= nodes.size())
        return ValidationError::BadRoot;

    /* 各ノードの引数・特徴量・定数を検査し、深さを子より後で求める */
    std::vector<std::size_t> depth(nodes.size(), 0);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const Node& node = nodes[i];
        const std::size_t count = arity_of(node.op);
        for (std::size_t k = 0; k < node.args.size(); ++k) {
            if (k < count) {
                /* 子は自分より前にあることを要求する（循環と前方参照の禁止） */
                if (node.args[k] == kNoNode || node.args[k] >= i)
                    return ValidationError::BadReference;
            } else if (node.args[k] != kNoNode) {
                return ValidationError::BadArity;
            }
        }
        if (node.op == Op::Feature && node.feature >= kFeatureCount)
            return ValidationError::BadFeature;
        if (node.op == Op::Constant) {
            if (!std::isfinite(node.constant))
                return ValidationError::NonFiniteConstant;
            if (std::fabs(node.constant) > limits.max_abs_constant)
                return ValidationError::ConstantTooLarge;
        }
        /* 葉は深さ1、それ以外は子の最大深さに1を足す */
        std::size_t child_depth = 0;
        for (std::size_t k = 0; k < count; ++k)
            child_depth = std::max(child_depth, depth[node.args[k]]);
        depth[i] = child_depth + 1;
    }
    if (depth[expression.root] > limits.max_depth)
        return ValidationError::TooDeep;
    return ValidationError::None;
}

std::size_t ExpressionBuilder::constant(const double value) {
    Node node;
    node.op = Op::Constant;
    node.constant = value;
    nodes_.push_back(node);
    return nodes_.size() - 1;
}

std::size_t ExpressionBuilder::feature(const FeatureIndex index) {
    Node node;
    node.op = Op::Feature;
    node.feature = static_cast<std::size_t>(index);
    nodes_.push_back(node);
    return nodes_.size() - 1;
}

std::size_t ExpressionBuilder::unary(const Op op, const std::size_t a) {
    Node node;
    node.op = op;
    node.args = {a, kNoNode, kNoNode};
    nodes_.push_back(node);
    return nodes_.size() - 1;
}

std::size_t ExpressionBuilder::binary(const Op op, const std::size_t a, const std::size_t b) {
    Node node;
    node.op = op;
    node.args = {a, b, kNoNode};
    nodes_.push_back(node);
    return nodes_.size() - 1;
}

std::size_t ExpressionBuilder::ternary(const Op op, const std::size_t a, const std::size_t b, const std::size_t c) {
    Node node;
    node.op = op;
    node.args = {a, b, c};
    nodes_.push_back(node);
    return nodes_.size() - 1;
}

Expression ExpressionBuilder::build(const std::size_t root) const {
    Expression expression;
    expression.nodes = nodes_;
    expression.root = root;
    return expression;
}

FormulaSpec FormulaSpec::create(Expression expression, const FormulaLimits& limits) {
    const ValidationError error = validate_expression(expression, limits);
    if (error != ValidationError::None)
        throw std::invalid_argument(std::string("formula spec invalid: ") + std::string(to_string(error)));
    std::string canonical;
    append_canonical(expression, expression.root, canonical);
    const std::uint64_t hash = fnv1a_64(canonical);
    return FormulaSpec(std::move(expression), limits, std::move(canonical), hash);
}

FormulaSpec::FormulaSpec(Expression expression, FormulaLimits limits, std::string canonical, const std::uint64_t hash)
    : expression_(std::move(expression)), limits_(limits), canonical_(std::move(canonical)), hash_(hash) {}

const Expression& FormulaSpec::expression() const noexcept {
    return expression_;
}

const FormulaLimits& FormulaSpec::limits() const noexcept {
    return limits_;
}

const std::string& FormulaSpec::canonical() const noexcept {
    return canonical_;
}

std::uint64_t FormulaSpec::hash() const noexcept {
    return hash_;
}

std::string FormulaSpec::id() const {
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash_));
    return std::string(buffer);
}

std::optional<double> evaluate(const FormulaSpec& spec, const FeatureVector& features) {
    /* 入力の特徴量が有限でなければ評価しない */
    for (const double value : features) {
        if (!is_finite_value(value))
            return std::nullopt;
    }
    /* 子は親より前にあるので、添字の順に評価すれば子の値が揃っている。実行命令数はノード数と一致する */
    const auto& nodes = spec.expression().nodes;
    std::vector<double> values(nodes.size(), 0.0);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        values[i] = compute_node(nodes[i], values, features);
        if (!is_finite_value(values[i]))
            return std::nullopt;
    }
    return values[spec.expression().root];
}

FormulaSpec make_puct_spec(const double exploration) {
    if (!std::isfinite(exploration) || exploration < 0.0)
        throw std::invalid_argument("PUCT exploration must be finite and non-negative");
    /* 既存 PuctStrategy と同じ演算順序で組む: ((c·P)·√N_parent)/(1+N_child)、その後 Q を足す */
    ExpressionBuilder builder;
    const std::size_t q = builder.feature(FeatureIndex::Q);
    const std::size_t prior = builder.feature(FeatureIndex::Prior);
    const std::size_t parent = builder.feature(FeatureIndex::ParentVisits);
    const std::size_t child = builder.feature(FeatureIndex::ChildVisits);
    const std::size_t c = builder.constant(exploration);
    const std::size_t c_prior = builder.binary(Op::Mul, c, prior);
    const std::size_t root_visits = builder.unary(Op::SafeSqrt, parent);
    const std::size_t numerator = builder.binary(Op::Mul, c_prior, root_visits);
    const std::size_t one = builder.constant(1.0);
    const std::size_t denominator = builder.binary(Op::Add, one, child);
    const std::size_t bonus = builder.binary(Op::ProtectedDiv, numerator, denominator);
    const std::size_t score = builder.binary(Op::Add, q, bonus);
    return FormulaSpec::create(builder.build(score));
}

FeatureVector extract_features(std::span<const tree_strategy::ChildStats> children, const std::size_t index) {
    if (index >= children.size())
        throw std::out_of_range("child index out of range");
    /* 親の訪問数は子の合計を求め、1以上に丸める（PuctStrategy と同じ） */
    double total = 0.0;
    for (const auto& child : children)
        total += static_cast<double>(child.visits);
    const auto& child = children[index];
    FeatureVector features{};
    features[static_cast<std::size_t>(FeatureIndex::Q)] = child.mean_value();
    features[static_cast<std::size_t>(FeatureIndex::Prior)] = child.prior;
    features[static_cast<std::size_t>(FeatureIndex::ParentVisits)] = std::max(total, 1.0);
    features[static_cast<std::size_t>(FeatureIndex::ChildVisits)] = static_cast<double>(child.visits);
    return features;
}

FormulaPolicy::FormulaPolicy(FormulaSpec spec, const double fallback_exploration)
    : spec_(std::move(spec)), fallback_(fallback_exploration) {}

std::string FormulaPolicy::name() const {
    return "formula-" + spec_.id();
}

SelectionResult FormulaPolicy::select_child(std::span<const tree_strategy::ChildStats> children) const {
    /* 事前確率は式と基準の両方で使うので、先に有限で非負か検査する */
    for (const auto& child : children) {
        if (!std::isfinite(child.prior) || child.prior < 0.0)
            throw std::invalid_argument("prior must be finite and non-negative");
    }
    if (children.empty())
        return SelectionResult{std::nullopt, false};

    /* 子ごとに式を評価し、strict な比較で同点は先の添字を残す */
    std::optional<std::size_t> best;
    double best_score = 0.0;
    for (std::size_t i = 0; i < children.size(); ++i) {
        const std::optional<double> score = evaluate(spec_, extract_features(children, i));
        if (!score) {
            /* 1つでも失敗したら同じノードの比較を全部基準式に揃える */
            return SelectionResult{fallback_.select_child(children), true};
        }
        if (!best || *score > best_score) {
            best = i;
            best_score = *score;
        }
    }
    return SelectionResult{best, false};
}

} /* namespace kadoka::formula_search */
