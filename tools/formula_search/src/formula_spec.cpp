#include "kadoka/formula_search/formula_spec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::formula_search {
namespace {

/* {
  "責務": {"arity": "演算子が取る子ノードの個数を返す"},
  "処理": ["葉は0、単項は1、三項は3、その他の二項は2を返す"],
  "引数": {"op": "演算子"},
  "戻り値": {"count": "子ノードの個数"},
  "副作用": {},
  "エラー": {}
} */
std::size_t arity(const Op op) {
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
  "責務": {"result_type": "演算子の結果の型を返す"},
  "処理": ["Lessだけ真偽を返し、他は実数を返す"],
  "引数": {"op": "演算子"},
  "戻り値": {"type": "結果の型"},
  "副作用": {},
  "エラー": {}
} */
ValueType result_type(const Op op) {
    return op == Op::Less ? ValueType::Bool : ValueType::Real;
}

/* {
  "責務": {"op_name": "正規形で使う演算子の名前を返す"},
  "処理": ["演算子ごとに固定の名前を返す"],
  "引数": {"op": "演算子"},
  "戻り値": {"name": "演算子の名前"},
  "副作用": {},
  "エラー": {}
} */
std::string op_name(const Op op) {
    switch (op) {
    case Op::Constant:
        return "const";
    case Op::Feature:
        return "feature";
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
    case Op::Abs:
        return "abs";
    case Op::Log1p:
        return "log1p";
    case Op::SafeSqrt:
        return "ssqrt";
    case Op::Clip:
        return "clip";
    case Op::Less:
        return "<";
    case Op::Conditional:
        return "if";
    }
    return "?";
}

/* {
  "責務": {"is_commutative": "子の順序を入れ替えても値が変わらない演算かを返す"},
  "処理": ["加算・乗算・最小・最大だけをtrueにする（IEEE上で厳密に交換可能）"],
  "引数": {"op": "演算子"},
  "戻り値": {"commutative": "交換可能ならtrue"},
  "副作用": {},
  "エラー": {}
} */
bool is_commutative(const Op op) {
    return op == Op::Add || op == Op::Mul || op == Op::Min || op == Op::Max;
}

/* {
  "責務": {"check_node": "ノードの型・個数・深さ・ノード数・定数の範囲を再帰的に検証する"},
  "処理": [
    "深さが上限を超えたら拒否する",
    "ノード数を数えて上限を超えたら拒否する",
    "定数が有限かつ範囲内か確かめる",
    "子の個数と型が演算子の要求に合うか確かめる"
  ],
  "引数": {"node": "検証するノード", "depth": "根からの深さ（根は1）", "count": "これまでのノード数（更新される）"},
  "戻り値": {"type": "ノードの結果の型"},
  "副作用": {"count": "検証したノード数を加算する"},
  "エラー": {"std::invalid_argument": "型・個数・深さ・ノード数・定数のいずれかが範囲外"},
  "補足": ["深さを先に検査するため、再帰の深さは kMaxDepth で有界になる"]
} */
ValueType check_node(const Node& node, const std::size_t depth, std::size_t& count) {
    if (depth > kMaxDepth)
        throw std::invalid_argument("formula depth exceeds kMaxDepth");
    count += 1;
    if (count > kMaxNodes)
        throw std::invalid_argument("formula node count exceeds kMaxNodes");
    if (node.op == Op::Constant) {
        if (!std::isfinite(node.constant) || std::abs(node.constant) > kMaxConstantAbs)
            throw std::invalid_argument("formula constant must be finite and within kMaxConstantAbs");
    }
    if (node.children.size() != arity(node.op))
        throw std::invalid_argument("formula node has wrong number of children");
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        const ValueType child_type = check_node(node.children[i], depth + 1, count);
        const bool want_bool = node.op == Op::Conditional && i == 0;
        const ValueType want = want_bool ? ValueType::Bool : ValueType::Real;
        if (child_type != want)
            throw std::invalid_argument("formula child type mismatch");
    }
    return result_type(node.op);
}

/* {
  "責務": {"feature_value": "特徴量の名前に対応する値を返す"},
  "処理": ["Feature列挙に応じてFeatureVectorの成分を返す"],
  "引数": {"feature": "特徴量", "features": "特徴量の組"},
  "戻り値": {"value": "特徴量の値"},
  "副作用": {},
  "エラー": {}
} */
double feature_value(const Feature feature, const FeatureVector& features) {
    switch (feature) {
    case Feature::Q:
        return features.q;
    case Feature::P:
        return features.p;
    case Feature::NParent:
        return features.n_parent;
    case Feature::NChild:
        return features.n_child;
    }
    return std::numeric_limits<double>::quiet_NaN();
}

/* {
  "責務": {"apply_op": "演算子を子の値に適用する（版1の意味）"},
  "処理": [
    "保護除算は分母の絶対値がkDivisionEpsilon未満なら1.0を返す",
    "平方根と対数は負の入力を0に丸めてから計算する",
    "clipは min(max(x, lo), hi) で計算する",
    "Conditionalは第1子が0以外なら第2子を返す"
  ],
  "引数": {"node": "演算子を持つノード", "values": "子の評価値", "features": "特徴量の組"},
  "戻り値": {"value": "演算結果（非有限の場合は呼び出し側で無効にする）"},
  "副作用": {},
  "エラー": {}
} */
double apply_op(const Node& node, const std::vector<double>& values, const FeatureVector& features) {
    switch (node.op) {
    case Op::Constant:
        return node.constant;
    case Op::Feature:
        return feature_value(node.feature, features);
    case Op::Add:
        return values[0] + values[1];
    case Op::Sub:
        return values[0] - values[1];
    case Op::Mul:
        return values[0] * values[1];
    case Op::ProtectedDiv:
        return std::abs(values[1]) < kDivisionEpsilon ? 1.0 : values[0] / values[1];
    case Op::Min:
        return std::min(values[0], values[1]);
    case Op::Max:
        return std::max(values[0], values[1]);
    case Op::Abs:
        return std::abs(values[0]);
    case Op::Log1p:
        return std::log1p(std::max(values[0], 0.0));
    case Op::SafeSqrt:
        return std::sqrt(std::max(values[0], 0.0));
    case Op::Clip:
        return std::min(std::max(values[0], values[1]), values[2]);
    case Op::Less:
        return values[0] < values[1] ? 1.0 : 0.0;
    case Op::Conditional:
        return values[0] != 0.0 ? values[1] : values[2];
    }
    return std::numeric_limits<double>::quiet_NaN();
}

/* {
  "責務": {"eval_node": "ノードを再帰的に評価し、非有限になったら無効を返す"},
  "処理": [
    "全ての子を評価する（無効な子が1つでもあれば無効）",
    "演算子を子の値に適用する",
    "結果が非有限なら無効にする"
  ],
  "引数": {"node": "評価するノード", "features": "特徴量の組"},
  "戻り値": {"value": "有限な値。無効ならnullopt"},
  "副作用": {},
  "エラー": {},
  "補足": ["条件分岐も両方の枝を評価する。どちらかの枝が無効なら式全体を無効にして基準式へ戻す"]
} */
std::optional<double> eval_node(const Node& node, const FeatureVector& features) {
    std::vector<double> values;
    values.reserve(node.children.size());
    for (const auto& child : node.children) {
        const auto value = eval_node(child, features);
        if (!value)
            return std::nullopt;
        values.push_back(*value);
    }
    const double result = apply_op(node, values, features);
    if (!std::isfinite(result))
        return std::nullopt;
    return result;
}

/* {
  "責務": {"canonical_node": "ノードの正規形の文字列を前置記法で作る"},
  "処理": [
    "定数は17桁で書き、-0.0は0.0として扱う",
    "交換可能な演算は子の文字列を並べ替えてから結合する",
    "それ以外は子の順序のまま括弧で囲む"
  ],
  "引数": {"node": "正規形にするノード"},
  "戻り値": {"text": "正規形の文字列"},
  "副作用": {},
  "エラー": {}
} */
std::string canonical_node(const Node& node) {
    if (node.op == Op::Constant) {
        double value = node.constant;
        if (value == 0.0)
            value = 0.0;
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.17g", value);
        return std::string("c") + buffer;
    }
    if (node.op == Op::Feature) {
        switch (node.feature) {
        case Feature::Q:
            return "Q";
        case Feature::P:
            return "P";
        case Feature::NParent:
            return "N_parent";
        case Feature::NChild:
            return "N_child";
        }
    }
    std::vector<std::string> parts;
    parts.reserve(node.children.size());
    for (const auto& child : node.children)
        parts.push_back(canonical_node(child));
    if (is_commutative(node.op))
        std::sort(parts.begin(), parts.end());
    std::string text = "(" + op_name(node.op);
    for (const auto& part : parts)
        text += " " + part;
    text += ")";
    return text;
}

/* {
  "責務": {"fnv1a64": "文字列の64bit FNV-1aハッシュを返す"},
  "処理": ["オフセット基数から始め、1バイトずつXORと乗算で畳み込む"],
  "引数": {"text": "ハッシュする文字列"},
  "戻り値": {"hash": "64bitハッシュ"},
  "副作用": {},
  "エラー": {}
} */
std::uint64_t fnv1a64(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char byte : text) {
        hash ^= static_cast<std::uint64_t>(byte);
        hash *= 1099511628211ULL;
    }
    return hash;
}

/* {
  "責務": {"make_leaf": "葉ノードを作る"},
  "処理": ["演算子と値を設定した葉を返す"],
  "引数": {"op": "演算子", "constant": "定数の値", "feature": "特徴量"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node make_leaf(const Op op, const double constant, const Feature feature) {
    Node node;
    node.op = op;
    node.constant = constant;
    node.feature = feature;
    return node;
}

/* {
  "責務": {"make_feature": "特徴量の葉を作る"},
  "処理": ["Feature演算子の葉を返す"],
  "引数": {"feature": "特徴量"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node make_feature(const Feature feature) {
    return make_leaf(Op::Feature, 0.0, feature);
}

/* {
  "責務": {"make_constant": "定数の葉を作る"},
  "処理": ["Constant演算子の葉を返す"],
  "引数": {"value": "定数の値"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node make_constant(const double value) {
    return make_leaf(Op::Constant, value, Feature::Q);
}

/* {
  "責務": {"make_node": "子を1つ以上持つ演算ノードを作る"},
  "処理": ["演算子と子の列を設定したノードを返す"],
  "引数": {"op": "演算子", "children": "子ノードの列（値渡し）"},
  "戻り値": {"node": "作ったノード"},
  "副作用": {},
  "エラー": {}
} */
Node make_node(const Op op, std::vector<Node> children) {
    Node node;
    node.op = op;
    node.children = std::move(children);
    return node;
}

/* {
  "責務": {"validate_prior": "事前確率が有限かつ非負であることを確かめる"},
  "処理": ["各子の事前確率を検査する"],
  "引数": {"children": "子ノードの統計"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "事前確率が負または非有限"}
} */
void validate_prior(const std::span<const tree_strategy::ChildStats> children) {
    for (const auto& child : children) {
        if (!std::isfinite(child.prior) || child.prior < 0.0)
            throw std::invalid_argument("prior must be finite and non-negative");
    }
}

} // namespace

FormulaSpec::FormulaSpec(Node root) : root_(std::move(root)) {
    std::size_t count = 0;
    if (check_node(root_, 1, count) != ValueType::Real)
        throw std::invalid_argument("formula root must be real");
}

const Node& FormulaSpec::root() const noexcept {
    return root_;
}

std::size_t FormulaSpec::node_count() const noexcept {
    std::size_t count = 0;
    std::vector<const Node*> stack{&root_};
    while (!stack.empty()) {
        const Node* current = stack.back();
        stack.pop_back();
        count += 1;
        for (const auto& child : current->children)
            stack.push_back(&child);
    }
    return count;
}

std::optional<double> FormulaSpec::evaluate(const FeatureVector& features) const {
    return eval_node(root_, features);
}

std::string FormulaSpec::canonical_text() const {
    return canonical_node(root_);
}

std::uint64_t FormulaSpec::canonical_hash() const {
    return fnv1a64("v" + std::to_string(kSemanticsVersion) + "|" + canonical_text());
}

FormulaSpec make_puct_formula(const double exploration) {
    Node cp = make_node(Op::Mul, {make_constant(exploration), make_feature(Feature::P)});
    Node numerator = make_node(Op::Mul, {cp, make_node(Op::SafeSqrt, {make_feature(Feature::NParent)})});
    Node denominator = make_node(Op::Add, {make_constant(1.0), make_feature(Feature::NChild)});
    Node bonus = make_node(Op::ProtectedDiv, {numerator, denominator});
    return FormulaSpec(make_node(Op::Add, {make_feature(Feature::Q), bonus}));
}

FormulaSpec make_uct_formula(const double exploration) {
    Node log_parent = make_node(Op::Log1p, {make_node(Op::Sub, {make_feature(Feature::NParent), make_constant(1.0)})});
    Node ratio = make_node(Op::ProtectedDiv, {log_parent, make_feature(Feature::NChild)});
    Node bonus = make_node(Op::Mul, {make_constant(exploration), make_node(Op::SafeSqrt, {ratio})});
    return FormulaSpec(make_node(Op::Add, {make_feature(Feature::Q), bonus}));
}

FormulaStrategy::FormulaStrategy(FormulaSpec spec, const double fallback_exploration, const bool unvisited_first)
    : spec_(std::move(spec)), fallback_(fallback_exploration), unvisited_first_(unvisited_first) {}

std::string FormulaStrategy::name() const {
    return "formula";
}

std::optional<std::size_t> FormulaStrategy::select_child(std::span<const tree_strategy::ChildStats> children) const {
    return select_traced(children).index;
}

SelectTrace FormulaStrategy::select_traced(std::span<const tree_strategy::ChildStats> children) const {
    validate_prior(children);
    if (children.empty())
        return SelectTrace{std::nullopt, false};
    if (unvisited_first_) {
        for (std::size_t i = 0; i < children.size(); ++i) {
            if (children[i].visits == 0)
                return SelectTrace{i, false};
        }
    }
    double total_visits = 0.0;
    for (const auto& child : children)
        total_visits += static_cast<double>(child.visits);
    const double n_parent = std::max(total_visits, 1.0);

    std::optional<std::size_t> best;
    double best_score = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < children.size(); ++i) {
        const auto& child = children[i];
        FeatureVector features;
        features.q = child.mean_value();
        features.p = child.prior;
        features.n_parent = n_parent;
        features.n_child = static_cast<double>(child.visits);
        const auto score = spec_.evaluate(features);
        if (!score) {
            return SelectTrace{fallback_.select_child(children), true};
        }
        if (!best || *score > best_score) {
            best = i;
            best_score = *score;
        }
    }
    return SelectTrace{best, false};
}

} // namespace kadoka::formula_search
