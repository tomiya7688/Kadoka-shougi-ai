#include "kadoka/evaluation_program/dsl.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace kadoka::evaluation_program {

namespace {

// 演算の名前の表（正準テキストと読み込みで共通に使う）
const std::array<std::pair<OpKind, std::string_view>, 23> kOpNames = {{
    {OpKind::Add, "add"},
    {OpKind::Sub, "sub"},
    {OpKind::Mul, "mul"},
    {OpKind::Div, "div"},
    {OpKind::Min, "min"},
    {OpKind::Max, "max"},
    {OpKind::Abs, "abs"},
    {OpKind::Clamp, "clamp"},
    {OpKind::Lt, "lt"},
    {OpKind::Le, "le"},
    {OpKind::Gt, "gt"},
    {OpKind::Ge, "ge"},
    {OpKind::Eq, "eq"},
    {OpKind::And, "and"},
    {OpKind::Or, "or"},
    {OpKind::Not, "not"},
    {OpKind::If, "if"},
    {OpKind::Const, "const"},
    {OpKind::Feature, "feature"},
    {OpKind::Log2, "log2"},
    {OpKind::Sqrt, "sqrt"},
    {OpKind::Ratio, "ratio"},
    {OpKind::SumRange, "sum_range"},
}};

/*
{
  "責務": {"op_name": "演算の名前を返す"},
  "引数": {"op": "演算の種類"},
  "戻り値": {"name": "演算の名前"},
  "副作用": {},
  "エラー": {},
  "補足": ["表に無い演算は std::logic_error"]
}
*/
std::string_view op_name(OpKind op) {
    for (const auto& entry : kOpNames) {
        if (entry.first == op)
            return entry.second;
    }
    throw std::logic_error("演算の名前が表にありません");
}

/*
{
  "責務": {"arity_of": "演算の子の個数を返す"},
  "引数": {"op": "演算の種類"},
  "戻り値": {"arity": "子の個数"},
  "副作用": {},
  "エラー": {}
}
*/
std::size_t arity_of(OpKind op) {
    switch (op) {
    case OpKind::Const:
    case OpKind::Feature:
    case OpKind::SumRange:
        return 0;
    case OpKind::Abs:
    case OpKind::Not:
    case OpKind::Log2:
    case OpKind::Sqrt:
        return 1;
    case OpKind::Clamp:
    case OpKind::If:
        return 3;
    default:
        return 2;
    }
}

/*
{
  "責務": {"is_commutative": "子の順序を入れ替えても値が変わらない演算かを返す"},
  "引数": {"op": "演算の種類"},
  "戻り値": {"commutative": "可換ならtrue"},
  "副作用": {},
  "エラー": {}
}
*/
bool is_commutative(OpKind op) {
    return op == OpKind::Add || op == OpKind::Mul || op == OpKind::Min || op == OpKind::Max || op == OpKind::Eq ||
           op == OpKind::And || op == OpKind::Or;
}

/*
{
  "責務": {"check_node": "1つの節点の個数・型・範囲・大きさを再帰的に確かめ、型を返す"},
  "処理": ["深さと節点数の上限を確かめる", "葉の値と番号を確かめる", "子を再帰的に確かめる", "演算の型規則を確かめて結果の型を返す"],
  "引数": {"node": "確かめる節点", "library": "特徴量の表", "limits": "上限", "depth": "根からの深さ（根は1）", "nodes": "数えた節点数（参照で増やす）"},
  "戻り値": {"type": "この節点の型"},
  "副作用": {},
  "エラー": {},
  "補足": ["nodes を増やす", "制約違反は std::invalid_argument"]
}
*/
ValueType check_node(const Node& node, const FeatureLibrary& library, const ProgramLimits& limits, std::size_t depth,
                     std::size_t& nodes) {
    if (depth > limits.max_depth)
        throw std::invalid_argument("式の深さが上限を超えています");
    ++nodes;
    if (nodes > limits.max_nodes)
        throw std::invalid_argument("式の節点数が上限を超えています");
    if (node.children.size() != arity_of(node.op))
        throw std::invalid_argument("演算の子の個数が不正です");

    if (node.op == OpKind::Const) {
        if (node.value > kMaxConstant || node.value < -kMaxConstant)
            throw std::invalid_argument("定数が許容範囲の外です");
        return ValueType::Int;
    }
    if (node.op == OpKind::Feature) {
        if (node.feature >= library.size())
            throw std::invalid_argument("特徴量の番号が範囲外です");
        return ValueType::Int;
    }
    if (node.op == OpKind::SumRange) {
        if (node.value < 1 || node.value > kMaxLoopCount)
            throw std::invalid_argument("有界ループの反復数が範囲外です");
        if (node.feature + static_cast<std::size_t>(node.value) > library.size())
            throw std::invalid_argument("有界ループの範囲が特徴量の表を超えています");
        return ValueType::Int;
    }

    std::vector<ValueType> types;
    types.reserve(node.children.size());
    for (const auto& child : node.children)
        types.push_back(check_node(child, library, limits, depth + 1, nodes));

    const auto all_are = [&types](ValueType expected) {
        return std::all_of(types.begin(), types.end(), [expected](ValueType t) { return t == expected; });
    };

    switch (node.op) {
    case OpKind::Add:
    case OpKind::Sub:
    case OpKind::Mul:
    case OpKind::Div:
    case OpKind::Min:
    case OpKind::Max:
    case OpKind::Abs:
    case OpKind::Clamp:
    case OpKind::Log2:
    case OpKind::Sqrt:
    case OpKind::Ratio:
        if (!all_are(ValueType::Int))
            throw std::invalid_argument("整数の演算に真偽値が渡されています");
        return ValueType::Int;
    case OpKind::Lt:
    case OpKind::Le:
    case OpKind::Gt:
    case OpKind::Ge:
    case OpKind::Eq:
        if (!all_are(ValueType::Int))
            throw std::invalid_argument("比較の引数は整数である必要があります");
        return ValueType::Bool;
    case OpKind::And:
    case OpKind::Or:
    case OpKind::Not:
        if (!all_are(ValueType::Bool))
            throw std::invalid_argument("論理演算の引数は真偽値である必要があります");
        return ValueType::Bool;
    case OpKind::If:
        if (types[0] != ValueType::Bool)
            throw std::invalid_argument("if の条件は真偽値である必要があります");
        if (types[1] != types[2])
            throw std::invalid_argument("if の両枝の型が一致しません");
        return types[1];
    default:
        throw std::invalid_argument("未知の演算です");
    }
}

/*
{
  "責務": {"cost_of": "式の評価の費用（節点数と有界ループの反復数の和）を求める"},
  "引数": {"node": "求める節点"},
  "戻り値": {"cost": "費用"},
  "副作用": {},
  "エラー": {}
}
*/
std::size_t cost_of(const Node& node) {
    std::size_t cost = 1;
    if (node.op == OpKind::SumRange)
        cost += static_cast<std::size_t>(node.value);
    for (const auto& child : node.children)
        cost += cost_of(child);
    return cost;
}

/*
{
  "責務": {"saturate": "整数の値を飽和範囲に収める"},
  "引数": {"value": "収める値"},
  "戻り値": {"clamped": "kValueLimit の範囲内の値"},
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t saturate(std::int64_t value) {
    if (value > kValueLimit)
        return kValueLimit;
    if (value < -kValueLimit)
        return -kValueLimit;
    return value;
}

/*
{
  "責務": {"saturating_mul": "飽和つきの積を求める（オーバーフローを起こさない）"},
  "処理": ["どちらかが0なら0", "絶対値の積が上限を超えるかを割り算で確かめる", "超えたら符号つきの上限を返す"],
  "引数": {"a": "左の値", "b": "右の値"},
  "戻り値": {"product": "飽和した積"},
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t saturating_mul(std::int64_t a, std::int64_t b) {
    if (a == 0 || b == 0)
        return 0;
    const bool negative = (a < 0) != (b < 0);
    const auto ua = static_cast<std::uint64_t>(a < 0 ? -a : a);
    const auto ub = static_cast<std::uint64_t>(b < 0 ? -b : b);
    const auto limit = static_cast<std::uint64_t>(kValueLimit);
    if (ua > limit / ub)
        return negative ? -kValueLimit : kValueLimit;
    const auto magnitude = static_cast<std::int64_t>(std::min(ua * ub, limit));
    return negative ? -magnitude : magnitude;
}

/*
{
  "責務": {"log2_floor": "正の整数の底2の対数の切り捨てを返す（1未満は0）"},
  "引数": {"value": "対数を求める値"},
  "戻り値": {"log": "floor(log2(value))"},
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t log2_floor(std::int64_t value) {
    std::int64_t log = 0;
    while (value > 1) {
        value /= 2;
        ++log;
    }
    return log;
}

/*
{
  "責務": {"sqrt_floor": "整数の平方根の切り捨てを返す（負の値は0）"},
  "引数": {"value": "平方根を求める値"},
  "戻り値": {"root": "floor(sqrt(value))"},
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t sqrt_floor(std::int64_t value) {
    if (value <= 0)
        return 0;
    std::int64_t root = 0;
    while ((root + 1) * (root + 1) <= value)
        ++root;
    return root;
}

/*
{
  "責務": {"ratio_scaled": "a / (a + b) を kRatioScale 倍した整数を返す（分母が0なら0）"},
  "処理": ["分母 a+b が0なら0", "a * kRatioScale を分母で割る（0方向へ切り捨て）", "飽和範囲に収める"],
  "引数": {"a": "分子", "b": "分母を作る相手の値"},
  "戻り値": {"ratio": "千分率の比"},
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t ratio_scaled(std::int64_t a, std::int64_t b) {
    const std::int64_t sum = a + b;
    if (sum == 0)
        return 0;
    return saturate(a * kRatioScale / sum);
}

/*
{
  "責務": {"EvalState": "評価中の状態（特徴量・予算・費用・記録先）をまとめる"},
  "フィールド": {"features": "特徴量の値", "max_ops": "演算の上限", "ops": "数えた演算", "ok": "予算内か", "trace": "記録先（nullptr なら記録しない）"}
}
*/
struct EvalState {
    const std::vector<std::int64_t>& features;
    std::size_t max_ops;
    std::size_t ops = 0;
    bool ok = true;
    std::vector<TraceEntry>* trace;
};

/*
{
  "責務": {"eval_node": "1つの節点を評価する（子から順に）"},
  "処理": ["予算を数える", "葉なら値を返す", "子を評価し演算の規則で結合する", "trace が有効なら先に記録枠を作り後で値を入れる"],
  "引数": {"node": "評価する節点", "state": "評価の状態（参照で更新）", "path": "この節点の経路（trace 無効時は使わない）"},
  "戻り値": {"value": "節点の値（bool は 0/1）"},
  "副作用": {},
  "エラー": {},
  "補足": ["state.ops・state.ok・trace を更新する", "予算超過は state.ok を偽にして 0 を返す"]
}
*/
std::int64_t eval_node(const Node& node, EvalState& state, const std::string& path) {
    if (!state.ok)
        return 0;
    ++state.ops;
    if (state.ops > state.max_ops) {
        state.ok = false;
        return 0;
    }

    std::size_t trace_index = 0;
    if (state.trace != nullptr) {
        trace_index = state.trace->size();
        state.trace->push_back(TraceEntry{path, std::string(op_name(node.op)), 0});
    }
    const auto child_path = [&path, &state](std::size_t i) {
        return state.trace != nullptr ? path + "." + std::to_string(i) : std::string();
    };

    std::int64_t result = 0;
    if (node.op == OpKind::Const) {
        result = node.value;
    } else if (node.op == OpKind::Feature) {
        result = state.features[node.feature];
    } else if (node.op == OpKind::SumRange) {
        // 反復1回につき1演算として予算を数える（1回目は上で数えた）
        const auto count = static_cast<std::size_t>(node.value);
        state.ops += count - 1;
        if (state.ops > state.max_ops) {
            state.ok = false;
            return 0;
        }
        for (std::size_t i = 0; i < count; ++i)
            result += state.features[node.feature + i];
    } else if (node.op == OpKind::If) {
        const std::int64_t condition = eval_node(node.children[0], state, child_path(0));
        if (!state.ok)
            return 0;
        result = condition != 0 ? eval_node(node.children[1], state, child_path(1))
                                : eval_node(node.children[2], state, child_path(2));
    } else {
        std::array<std::int64_t, 3> values{0, 0, 0};
        for (std::size_t i = 0; i < node.children.size(); ++i) {
            values[i] = eval_node(node.children[i], state, child_path(i));
            if (!state.ok)
                return 0;
        }
        const std::int64_t a = values[0];
        const std::int64_t b = values[1];
        switch (node.op) {
        case OpKind::Add:
            result = saturate(a + b);
            break;
        case OpKind::Sub:
            result = saturate(a - b);
            break;
        case OpKind::Mul:
            result = saturating_mul(a, b);
            break;
        case OpKind::Div:
            // 0除算は0とする。整数の除算は0方向へ切り捨てる。
            result = b == 0 ? 0 : a / b;
            break;
        case OpKind::Min:
            result = std::min(a, b);
            break;
        case OpKind::Max:
            result = std::max(a, b);
            break;
        case OpKind::Abs:
            result = saturate(a < 0 ? -a : a);
            break;
        case OpKind::Clamp:
            // clamp(x, lo, hi) = min(max(x, lo), hi)
            result = std::min(std::max(a, b), values[2]);
            break;
        case OpKind::Lt:
            result = a < b ? 1 : 0;
            break;
        case OpKind::Le:
            result = a <= b ? 1 : 0;
            break;
        case OpKind::Gt:
            result = a > b ? 1 : 0;
            break;
        case OpKind::Ge:
            result = a >= b ? 1 : 0;
            break;
        case OpKind::Eq:
            result = a == b ? 1 : 0;
            break;
        case OpKind::And:
            result = (a != 0 && b != 0) ? 1 : 0;
            break;
        case OpKind::Or:
            result = (a != 0 || b != 0) ? 1 : 0;
            break;
        case OpKind::Not:
            result = a == 0 ? 1 : 0;
            break;
        case OpKind::Log2:
            result = log2_floor(a);
            break;
        case OpKind::Sqrt:
            result = sqrt_floor(a);
            break;
        case OpKind::Ratio:
            result = ratio_scaled(a, b);
            break;
        default:
            state.ok = false;
            return 0;
        }
    }

    if (state.trace != nullptr)
        (*state.trace)[trace_index].value = result;
    return result;
}

/*
{
  "責務": {"ProgramParser": "正準テキストを再帰下降で読む"},
  "フィールド": {"text_": "読む文字列", "library_": "特徴量の表", "limits_": "上限", "pos_": "読み位置"}
}
*/
class ProgramParser {
  public:
    /*
    {
      "責務": {"ProgramParser": "読む対象を受け取って読み位置を先頭にする"},
      "引数": {"text": "読む文字列", "library": "特徴量の表", "limits": "上限"},
      "戻り値": {"parser": "作った読み手"},
      "副作用": {},
      "エラー": {}
    }
    */
    ProgramParser(std::string_view text, const FeatureLibrary& library, const ProgramLimits& limits)
        : text_(text), library_(library), limits_(limits) {}

    /*
    {
      "責務": {"parse": "文字列全体を1つの式として読む"},
      "処理": ["根の節点を読む", "末尾に余分な文字が無いか確かめる"],
      "引数": {},
      "戻り値": {"root": "読んだ式（制約の検査は呼び出し側で行う）"},
      "副作用": {},
      "エラー": {},
      "補足": ["読み位置を進める", "形式の誤りは std::invalid_argument"]
    }
    */
    Node parse() {
        Node root = parse_node(1);
        skip_spaces();
        if (pos_ != text_.size())
            throw std::invalid_argument("式の後に余分な文字があります");
        return root;
    }

  private:
    /*
    {
      "責務": {"skip_spaces": "読み位置の空白を飛ばす"},
      "引数": {},
      "戻り値": {},
      "副作用": {},
      "エラー": {},
      "補足": ["pos_ を進める"]
    }
    */
    void skip_spaces() {
        while (pos_ < text_.size() && text_[pos_] == ' ')
            ++pos_;
    }

    /*
    {
      "責務": {"read_word": "空白と括弧の前までの語を読む"},
      "引数": {},
      "戻り値": {"word": "読んだ語（空も有り得る）"},
      "副作用": {},
      "エラー": {},
      "補足": ["pos_ を進める"]
    }
    */
    std::string_view read_word() {
        const std::size_t start = pos_;
        while (pos_ < text_.size() && text_[pos_] != ' ' && text_[pos_] != '(' && text_[pos_] != ')')
            ++pos_;
        return text_.substr(start, pos_ - start);
    }

    /*
    {
      "責務": {"parse_node": "1つの節点（葉または括弧の演算）を読む"},
      "処理": ["深さの上限を先に確かめる", "括弧なら演算名と子を読む", "語なら特徴量・定数として読む"],
      "引数": {"depth": "根からの深さ（根は1）"},
      "戻り値": {"node": "読んだ節点"},
      "副作用": {},
      "エラー": {},
      "補足": ["pos_ を進める", "形式・未知の名前・深さ超過は std::invalid_argument"]
    }
    */
    Node parse_node(std::size_t depth) {
        if (depth > limits_.max_depth)
            throw std::invalid_argument("式の深さが上限を超えています");
        skip_spaces();
        if (pos_ >= text_.size())
            throw std::invalid_argument("式が途中で終わっています");

        if (text_[pos_] == '(') {
            ++pos_;
            skip_spaces();
            const std::string_view word = read_word();
            if (word == "sum_range")
                return parse_sum_range();
            OpKind op = OpKind::Const;
            bool found = false;
            for (const auto& entry : kOpNames) {
                if (entry.second == word && entry.first != OpKind::Const && entry.first != OpKind::Feature) {
                    op = entry.first;
                    found = true;
                }
            }
            if (!found)
                throw std::invalid_argument("未知の演算名です");
            std::vector<Node> children;
            while (true) {
                skip_spaces();
                if (pos_ >= text_.size())
                    throw std::invalid_argument("括弧が閉じられていません");
                if (text_[pos_] == ')') {
                    ++pos_;
                    break;
                }
                if (children.size() >= limits_.max_nodes)
                    throw std::invalid_argument("式の節点数が上限を超えています");
                children.push_back(parse_node(depth + 1));
            }
            return make_op(op, std::move(children));
        }

        if (text_[pos_] == ')')
            throw std::invalid_argument("予期しない ')' です");

        const std::string_view word = read_word();
        if (word.empty())
            throw std::invalid_argument("語が空です");
        if (word.front() == '$') {
            const auto index = library_.index_of(word.substr(1));
            if (!index.has_value())
                throw std::invalid_argument("未知の特徴量名です");
            return make_feature(*index);
        }
        std::int64_t value = 0;
        const char* first = word.data();
        const char* last = word.data() + word.size();
        const auto [ptr, ec] = std::from_chars(first, last, value);
        if (ec != std::errc() || ptr != last)
            throw std::invalid_argument("定数として読めません");
        return make_const(value);
    }

    /*
    {
      "責務": {"parse_sum_range": "\"(sum_range $名前 反復数)\" の演算名の後を読む"},
      "処理": ["特徴量の名前を読む", "反復数を読む", "閉じ括弧を確かめる"],
      "引数": {},
      "戻り値": {"node": "有界ループの葉"},
      "副作用": {},
      "エラー": {},
      "補足": ["pos_ を進める", "形式・未知の名前は std::invalid_argument"]
    }
    */
    Node parse_sum_range() {
        skip_spaces();
        const std::string_view name = read_word();
        if (name.empty() || name.front() != '$')
            throw std::invalid_argument("sum_range の最初の引数は $名前 である必要があります");
        const auto index = library_.index_of(name.substr(1));
        if (!index.has_value())
            throw std::invalid_argument("未知の特徴量名です");
        skip_spaces();
        const std::string_view number = read_word();
        std::int64_t count = 0;
        const auto [ptr, ec] = std::from_chars(number.data(), number.data() + number.size(), count);
        if (number.empty() || ec != std::errc() || ptr != number.data() + number.size())
            throw std::invalid_argument("sum_range の反復数が整数ではありません");
        skip_spaces();
        if (pos_ >= text_.size() || text_[pos_] != ')')
            throw std::invalid_argument("sum_range は閉じ括弧で終わる必要があります");
        ++pos_;
        return make_sum_range(*index, count);
    }

    std::string_view text_;
    const FeatureLibrary& library_;
    ProgramLimits limits_;
    std::size_t pos_ = 0;
};

/*
{
  "責務": {"canonical_text_of": "節点の正準テキストを再帰的に作る"},
  "処理": ["葉を定数と特徴量の表記にする", "子の正準テキストを作る", "可換な演算の子を辞書順に並べる", "括弧で囲む"],
  "引数": {"node": "変換する節点", "library": "特徴量の名前の表"},
  "戻り値": {"text": "正準テキスト"},
  "副作用": {},
  "エラー": {}
}
*/
std::string canonical_text_of(const Node& node, const FeatureLibrary& library) {
    if (node.op == OpKind::Const)
        return std::to_string(node.value);
    if (node.op == OpKind::Feature)
        return "$" + std::string(library.name(node.feature));
    if (node.op == OpKind::SumRange)
        return "(sum_range $" + std::string(library.name(node.feature)) + " " + std::to_string(node.value) + ")";

    std::vector<std::string> parts;
    parts.reserve(node.children.size());
    for (const auto& child : node.children)
        parts.push_back(canonical_text_of(child, library));
    if (is_commutative(node.op))
        std::sort(parts.begin(), parts.end());

    std::string text = "(" + std::string(op_name(node.op));
    for (const auto& part : parts) {
        text += ' ';
        text += part;
    }
    text += ')';
    return text;
}

} // namespace

Node make_const(std::int64_t value) {
    Node node;
    node.op = OpKind::Const;
    node.value = value;
    return node;
}

Node make_feature(std::size_t feature) {
    Node node;
    node.op = OpKind::Feature;
    node.feature = feature;
    return node;
}

Node make_sum_range(std::size_t start, std::int64_t count) {
    Node node;
    node.op = OpKind::SumRange;
    node.feature = start;
    node.value = count;
    return node;
}

Node make_op(OpKind op, std::vector<Node> children) {
    Node node;
    node.op = op;
    node.children = std::move(children);
    return node;
}

ValueType check_program(const Node& root, const FeatureLibrary& library, const ProgramLimits& limits) {
    std::size_t nodes = 0;
    const ValueType type = check_node(root, library, limits, 1, nodes);
    if (type != ValueType::Int)
        throw std::invalid_argument("式の根は整数である必要があります");
    // 費用は節点数と有界ループの反復数の和。評価時の演算数はこれを超えない。
    if (cost_of(root) > limits.max_ops)
        throw std::invalid_argument("式の費用が予算の上限を超えています");
    return type;
}

ValueType type_of(const Node& node) {
    switch (node.op) {
    case OpKind::Lt:
    case OpKind::Le:
    case OpKind::Gt:
    case OpKind::Ge:
    case OpKind::Eq:
    case OpKind::And:
    case OpKind::Or:
    case OpKind::Not:
        return ValueType::Bool;
    case OpKind::If:
        return type_of(node.children[1]);
    default:
        return ValueType::Int;
    }
}

std::size_t node_count(const Node& root) {
    std::size_t count = 1;
    for (const auto& child : root.children)
        count += node_count(child);
    return count;
}

std::size_t tree_depth(const Node& root) {
    std::size_t deepest = 0;
    for (const auto& child : root.children)
        deepest = std::max(deepest, tree_depth(child));
    return deepest + 1;
}

std::string to_canonical_text(const Node& root, const FeatureLibrary& library) {
    return canonical_text_of(root, library);
}

Node parse_program(std::string_view text, const FeatureLibrary& library, const ProgramLimits& limits) {
    ProgramParser parser(text, library, limits);
    Node root = parser.parse();
    (void)check_program(root, library, limits);
    return root;
}

std::string program_hash(const Node& root, const FeatureLibrary& library) {
    // FNV-1a 64 bit。版の文字列を先頭に入れ、版が違えば別の identity になるようにする。
    const std::string material = std::string(kDslVersion) + "\n" + to_canonical_text(root, library);
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char byte : material) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    static const char kDigits[] = "0123456789abcdef";
    std::string hex(16, '0');
    for (std::size_t i = 0; i < 16; ++i)
        hex[15 - i] = kDigits[(hash >> (4 * i)) & 0xFU];
    return hex;
}

EvalOutcome evaluate_program(const Node& root, const std::vector<std::int64_t>& features, std::size_t max_ops,
                             std::vector<TraceEntry>* trace) {
    EvalState state{features, max_ops, 0, true, trace};
    const std::int64_t value = eval_node(root, state, "r");
    EvalOutcome outcome;
    outcome.ok = state.ok;
    outcome.value = state.ok ? value : 0;
    outcome.ops = state.ops;
    return outcome;
}

} // namespace kadoka::evaluation_program
