#include "kadoka/evaluation_program/dsl.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::evaluation_program {
namespace {

// 演算子の名前と演算子の対応。テキストの読み書きに使う。
struct OpName {
    Op op;
    std::string_view name;
};

constexpr OpName kOpNames[] = {
    {Op::Add, "add"},   {Op::Sub, "sub"},   {Op::Mul, "mul"},     {Op::Div, "div"},
    {Op::Min, "min"},   {Op::Max, "max"},   {Op::Abs, "abs"},     {Op::Clamp, "clamp"},
    {Op::Log2, "log2"}, {Op::Sqrt, "sqrt"}, {Op::Ratio, "ratio"}, {Op::SumRange, "sum_range"},
    {Op::Lt, "lt"},     {Op::Le, "le"},     {Op::Gt, "gt"},       {Op::Ge, "ge"},
    {Op::Eq, "eq"},     {Op::And, "and"},   {Op::Or, "or"},       {Op::Not, "not"},
    {Op::If, "if"},
};

// 可換な演算（子を正準形で並べ替える）。
bool is_commutative(const Op op) {
    return op == Op::Add || op == Op::Mul || op == Op::Min || op == Op::Max || op == Op::Eq || op == Op::And ||
           op == Op::Or;
}

/*
{
  "責務": {
    "op_name": "演算子の名前を返す"
  },
  "処理": [
    "1: 名前の表を探す"
  ],
  "引数": {
    "op": "演算子"
  },
  "戻り値": {
    "name": "演算子の名前（見つからなければ空）"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view op_name(const Op op) {
    for (const auto& entry : kOpNames) {
        if (entry.op == op)
            return entry.name;
    }
    return {};
}

/*
{
  "責務": {
    "saturate": "値を ±kValueLimit の範囲へ飽和させる"
  },
  "処理": [
    "1: 上限を超えたら上限へ、下限を下回ったら下限へ寄せる"
  ],
  "引数": {
    "value": "飽和前の値"
  },
  "戻り値": {
    "saturated": "飽和後の値"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t saturate(const __int128 value) {
    if (value > kValueLimit)
        return kValueLimit;
    if (value < -kValueLimit)
        return -kValueLimit;
    return static_cast<std::int64_t>(value);
}

/*
{
  "責務": {
    "floor_log2": "正の整数の床の2進対数を返す"
  },
  "処理": [
    "1: 2で割れる回数を数える"
  ],
  "引数": {
    "value": "正の整数"
  },
  "戻り値": {
    "log": "床の対数"
  },
  "副作用": {},
  "エラー": [
    "なし（0以下は呼ばれない前提で0を返す）"
  ]
}
*/
std::int64_t floor_log2(std::int64_t value) {
    std::int64_t log = 0;
    while (value > 1) {
        value >>= 1;
        ++log;
    }
    return log;
}

/*
{
  "責務": {
    "floor_sqrt": "0以上の整数の平方根の床を返す"
  },
  "処理": [
    "1: 浮動小数で概算する",
    "2: 前後へ1ずつ調整して正確な床にする"
  ],
  "引数": {
    "value": "0以上の整数"
  },
  "戻り値": {
    "root": "平方根の床"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t floor_sqrt(const std::int64_t value) {
    if (value <= 0)
        return 0;
    auto root = static_cast<std::int64_t>(std::sqrt(static_cast<double>(value)));
    while (root * root > value)
        --root;
    while ((root + 1) * (root + 1) <= value)
        ++root;
    return root;
}

/*
{
  "責務": {
    "infer_type": "節点の型を検査し、違反があれば説明を返す"
  },
  "処理": [
    "1: 特徴量と反復の範囲を確かめる",
    "2: 子の個数を確かめる",
    "3: 子の型を確かめて結果の型を返す"
  ],
  "引数": {
    "node": "検査する節点",
    "error": "違反の説明の出力先"
  },
  "戻り値": {
    "type": "節点の型（違反があれば空）"
  },
  "副作用": [
    "error に違反の説明を書く"
  ],
  "エラー": [
    "違反は戻り値の空とerrorで返す（例外は投げない）"
  ]
}
*/
std::optional<Type> infer_type(const Node& node, std::string& error) {
    const auto expect_arity = [&](const std::size_t arity) {
        if (node.children.size() != arity) {
            error = std::string("演算子 ") + std::string(op_name(node.op)) + " の引数の個数が違います";
            return false;
        }
        return true;
    };
    // 子の型が期待どおりかを確かめる。
    const auto expect_child = [&](const std::size_t index, const Type want) {
        const auto got = infer_type(node.children[index], error);
        if (!got)
            return false;
        if (*got != want) {
            error = std::string("演算子 ") + std::string(op_name(node.op)) + " の引数の型が違います";
            return false;
        }
        return true;
    };

    switch (node.op) {
    case Op::Const:
        if (node.value > kMaxConstant || node.value < -kMaxConstant) {
            error = "定数の絶対値が上限を超えています";
            return std::nullopt;
        }
        return expect_arity(0) ? std::optional<Type>(Type::Int) : std::nullopt;
    case Op::Feature:
        if (node.value < 0 || static_cast<std::size_t>(node.value) >= kFeatureCount) {
            error = "特徴量の添字が範囲外です";
            return std::nullopt;
        }
        return expect_arity(0) ? std::optional<Type>(Type::Int) : std::nullopt;
    case Op::SumRange:
        if (node.value < 0 || node.count < 1 || node.count > kMaxLoopCount ||
            static_cast<std::size_t>(node.value) + static_cast<std::size_t>(node.count) > kFeatureCount) {
            error = "有界ループの範囲が不正です";
            return std::nullopt;
        }
        return expect_arity(0) ? std::optional<Type>(Type::Int) : std::nullopt;
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::Div:
    case Op::Min:
    case Op::Max:
    case Op::Ratio:
        if (!expect_arity(2) || !expect_child(0, Type::Int) || !expect_child(1, Type::Int))
            return std::nullopt;
        return Type::Int;
    case Op::Abs:
    case Op::Log2:
    case Op::Sqrt:
        if (!expect_arity(1) || !expect_child(0, Type::Int))
            return std::nullopt;
        return Type::Int;
    case Op::Clamp:
        if (!expect_arity(3) || !expect_child(0, Type::Int) || !expect_child(1, Type::Int) ||
            !expect_child(2, Type::Int))
            return std::nullopt;
        return Type::Int;
    case Op::Lt:
    case Op::Le:
    case Op::Gt:
    case Op::Ge:
    case Op::Eq:
        if (!expect_arity(2) || !expect_child(0, Type::Int) || !expect_child(1, Type::Int))
            return std::nullopt;
        return Type::Bool;
    case Op::And:
    case Op::Or:
        if (!expect_arity(2) || !expect_child(0, Type::Bool) || !expect_child(1, Type::Bool))
            return std::nullopt;
        return Type::Bool;
    case Op::Not:
        if (!expect_arity(1) || !expect_child(0, Type::Bool))
            return std::nullopt;
        return Type::Bool;
    case Op::If: {
        if (!expect_arity(3) || !expect_child(0, Type::Bool))
            return std::nullopt;
        const auto then_type = infer_type(node.children[1], error);
        const auto else_type = infer_type(node.children[2], error);
        if (!then_type || !else_type)
            return std::nullopt;
        if (*then_type != *else_type) {
            error = "if の両枝の型が揃っていません";
            return std::nullopt;
        }
        return then_type;
    }
    }
    error = "未知の演算子です";
    return std::nullopt;
}

/*
{
  "責務": {
    "depth_of": "木の深さを返す（葉は1）"
  },
  "処理": [
    "1: 子の最大の深さに1を足す"
  ],
  "引数": {
    "node": "節点"
  },
  "戻り値": {
    "depth": "木の深さ"
  },
  "副作用": {},
  "エラー": {}
}
*/
int depth_of(const Node& node) {
    int deepest = 0;
    for (const auto& child : node.children)
        deepest = std::max(deepest, depth_of(child));
    return deepest + 1;
}

/*
{
  "責務": {
    "canonical_of": "節点の正準テキストを再帰的に作る"
  },
  "処理": [
    "1: 子の正準テキストを作る",
    "2: 可換な演算なら子を辞書順に並べる",
    "3: 括弧で連結する"
  ],
  "引数": {
    "node": "節点"
  },
  "戻り値": {
    "text": "正準テキスト"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string canonical_of(const Node& node) {
    if (node.op == Op::Const)
        return std::to_string(node.value);
    if (node.op == Op::Feature)
        return "$" + std::string(kFeatureNames[static_cast<std::size_t>(node.value)]);
    if (node.op == Op::SumRange) {
        return "(sum_range $" + std::string(kFeatureNames[static_cast<std::size_t>(node.value)]) + " " +
               std::to_string(node.count) + ")";
    }
    std::vector<std::string> parts;
    parts.reserve(node.children.size());
    for (const auto& child : node.children)
        parts.push_back(canonical_of(child));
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

// 字句の種類。
struct Token {
    enum class Kind : std::uint8_t { Open, Close, Atom } kind;
    std::string text;
};

/*
{
  "責務": {
    "tokenize": "式のテキストを括弧と原子の字句へ分ける"
  },
  "処理": [
    "1: 空白で区切る",
    "2: 括弧を単独の字句にする"
  ],
  "引数": {
    "text": "式のテキスト"
  },
  "戻り値": {
    "tokens": "字句の列"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<Token> tokenize(const std::string_view text) {
    std::vector<Token> tokens;
    std::string atom;
    const auto flush = [&]() {
        if (!atom.empty()) {
            tokens.push_back(Token{Token::Kind::Atom, atom});
            atom.clear();
        }
    };
    for (const char c : text) {
        if (c == '(' || c == ')') {
            flush();
            tokens.push_back(Token{c == '(' ? Token::Kind::Open : Token::Kind::Close, std::string(1, c)});
        } else if (std::isspace(static_cast<unsigned char>(c))) {
            flush();
        } else {
            atom += c;
        }
    }
    flush();
    return tokens;
}

/*
{
  "責務": {
    "ParseState": "字句列の読み取り位置を保持する"
  },
  "フィールド": {
    "tokens": "字句の列",
    "position": "次に読む字句の位置"
  }
}
*/
struct ParseState {
    std::vector<Token> tokens;
    std::size_t position = 0;
};

/*
{
  "責務": {
    "parse_node": "字句列から1つの式の節点を読む（再帰の深さは上限つき）"
  },
  "処理": [
    "1: 原子なら定数か特徴量にする",
    "2: 括弧なら演算子名と子を読む",
    "3: 対応する括弧を確かめる"
  ],
  "引数": {
    "state": "読み取り状態",
    "depth": "再帰の深さ"
  },
  "戻り値": {
    "node": "読んだ節点"
  },
  "副作用": [
    "state の読み取り位置を進める"
  ],
  "エラー": {
    "std::invalid_argument": "形式が不正なら"
  }
}
*/
Node parse_node(ParseState& state, const int depth) {
    if (depth > 64)
        throw std::invalid_argument("式の入れ子が深すぎます");
    if (state.position >= state.tokens.size())
        throw std::invalid_argument("式が途中で終わっています");
    const Token token = state.tokens[state.position++];
    if (token.kind == Token::Kind::Close)
        throw std::invalid_argument("閉じ括弧が余分です");
    if (token.kind == Token::Kind::Atom) {
        if (token.text.front() == '$') {
            const auto index = feature_index(std::string_view(token.text).substr(1));
            if (!index)
                throw std::invalid_argument("未知の特徴量です: " + token.text);
            return make_feature(*index);
        }
        std::size_t used = 0;
        std::int64_t number = 0;
        try {
            number = std::stoll(token.text, &used);
        } catch (const std::exception&) {
            throw std::invalid_argument("数ではない原子です: " + token.text);
        }
        if (used != token.text.size())
            throw std::invalid_argument("数ではない原子です: " + token.text);
        return make_const(number);
    }

    // 括弧の中は演算子名で始まる。
    if (state.position >= state.tokens.size() || state.tokens[state.position].kind != Token::Kind::Atom)
        throw std::invalid_argument("演算子名が必要です");
    const std::string name = state.tokens[state.position++].text;
    Op op{};
    bool found = false;
    for (const auto& entry : kOpNames) {
        if (entry.name == name) {
            op = entry.op;
            found = true;
            break;
        }
    }
    if (!found)
        throw std::invalid_argument("未知の演算子です: " + name);

    if (op == Op::SumRange) {
        // (sum_range $特徴量 N) の形だけを受け付ける。
        if (state.position + 3 > state.tokens.size())
            throw std::invalid_argument("sum_range の形が不正です");
        const Token feature = state.tokens[state.position++];
        const Token count = state.tokens[state.position++];
        if (state.tokens[state.position++].kind != Token::Kind::Close)
            throw std::invalid_argument("sum_range の閉じ括弧が不正です");
        if (feature.text.empty() || feature.text.front() != '$')
            throw std::invalid_argument("sum_range の特徴量が不正です");
        const auto index = feature_index(std::string_view(feature.text).substr(1));
        if (!index)
            throw std::invalid_argument("未知の特徴量です: " + feature.text);
        Node node;
        node.op = Op::SumRange;
        node.value = static_cast<std::int64_t>(*index);
        // 反復数は数字だけを受け付ける（範囲の検査は check_program で行う）。
        if (count.text.empty() || !std::all_of(count.text.begin(), count.text.end(), [](const char c) {
                return std::isdigit(static_cast<unsigned char>(c)) != 0;
            }))
            throw std::invalid_argument("sum_range の反復数が数ではありません");
        // 桁数が多すぎる反復数は、範囲外として check_program で拒否できる値に丸める。
        constexpr std::size_t kCountDigitsLimit = 9;
        node.count = count.text.size() > kCountDigitsLimit ? kMaxLoopCount + 1 : std::stoi(count.text);
        return node;
    }

    std::vector<Node> children;
    while (state.position < state.tokens.size() && state.tokens[state.position].kind != Token::Kind::Close)
        children.push_back(parse_node(state, depth + 1));
    if (state.position >= state.tokens.size())
        throw std::invalid_argument("閉じ括弧が足りません");
    ++state.position; // 閉じ括弧
    return make_op(op, std::move(children));
}

} // namespace

/*
{
  "責務": {
    "make_const": "定数の節点を作る"
  },
  "処理": [
    "1: 値を入れた Const 節点を返す"
  ],
  "引数": {
    "value": "定数値"
  },
  "戻り値": {
    "node": "定数の節点"
  },
  "副作用": {},
  "エラー": {}
}
*/
Node make_const(const std::int64_t value) {
    Node node;
    node.op = Op::Const;
    node.value = value;
    return node;
}

/*
{
  "責務": {
    "make_feature": "特徴量の節点を作る"
  },
  "処理": [
    "1: 添字を入れた Feature 節点を返す"
  ],
  "引数": {
    "index": "特徴量の添字"
  },
  "戻り値": {
    "node": "特徴量の節点"
  },
  "副作用": {},
  "エラー": {}
}
*/
Node make_feature(const std::size_t index) {
    Node node;
    node.op = Op::Feature;
    node.value = static_cast<std::int64_t>(index);
    return node;
}

/*
{
  "責務": {
    "make_op": "演算子の節点を子つきで作る"
  },
  "処理": [
    "1: 演算子と子を入れた節点を返す"
  ],
  "引数": {
    "op": "演算子",
    "children": "子の節点"
  },
  "戻り値": {
    "node": "演算子の節点"
  },
  "副作用": {},
  "エラー": [
    "なし（引数の個数は check_program で検査する）"
  ]
}
*/
Node make_op(const Op op, std::vector<Node> children) {
    Node node;
    node.op = op;
    node.children = std::move(children);
    return node;
}

/*
{
  "責務": {
    "node_type": "検査済みの節点の型（Int か Bool）を返す"
  },
  "処理": [
    "1: 演算子ごとに結果の型を返す",
    "2: If は両枝の型を返す"
  ],
  "引数": {
    "node": "検査済みの節点"
  },
  "戻り値": {
    "type": "節点の型"
  },
  "副作用": {},
  "エラー": [
    "なし（未検査の木では結果が不定。呼び出し前に check_program を通す）"
  ]
}
*/
Type node_type(const Node& node) {
    switch (node.op) {
    case Op::Lt:
    case Op::Le:
    case Op::Gt:
    case Op::Ge:
    case Op::Eq:
    case Op::And:
    case Op::Or:
    case Op::Not:
        return Type::Bool;
    case Op::If:
        return node.children.size() == 3 ? node_type(node.children[1]) : Type::Int;
    default:
        return Type::Int;
    }
}

/*
{
  "責務": {
    "check_program": "式が型・arity・木の深さ・費用・値の範囲の規則を満たすかを検査する"
  },
  "処理": [
    "1: 特徴量の添字と有界ループの範囲を確かめる",
    "2: 子の個数と型を確かめる",
    "3: 木の深さと費用（節点数＋反復の和）を確かめる",
    "4: 根が Int であることを確かめる"
  ],
  "引数": {
    "root": "検査する式",
    "limits": "検査の上限"
  },
  "戻り値": {
    "error": "違反の説明。問題が無ければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<std::string> check_program(const Node& root, const DslLimits& limits) {
    std::string error;
    const auto type = infer_type(root, error);
    if (!type)
        return error;
    if (*type != Type::Int)
        return std::string("根の型は Int でなければなりません");
    if (depth_of(root) > limits.max_depth)
        return std::string("木の深さが上限を超えています");
    if (program_cost(root) > limits.max_ops)
        return std::string("費用が上限を超えています");
    return std::nullopt;
}

/*
{
  "責務": {
    "program_cost": "式の費用（節点数と有界ループの反復の和）を返す"
  },
  "処理": [
    "1: 節点を数える",
    "2: SumRange は反復数を足す"
  ],
  "引数": {
    "root": "式"
  },
  "戻り値": {
    "cost": "費用"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::int64_t program_cost(const Node& root) {
    // 節点ごとに1、有界ループは反復数だけ追加する。
    std::int64_t cost = 1;
    if (root.op == Op::SumRange)
        cost += root.count;
    for (const auto& child : root.children)
        cost += program_cost(child);
    return cost;
}

/*
{
  "責務": {
    "to_canonical_text": "式の正準テキストを返す（可換な演算の子は辞書順）"
  },
  "処理": [
    "1: 子を再帰的に正準化する",
    "2: 可換な演算の子を並べ替える",
    "3: S式の形で連結する"
  ],
  "引数": {
    "root": "式"
  },
  "戻り値": {
    "text": "正準テキスト（例: (add $own_pawn 3)）"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string to_canonical_text(const Node& root) {
    return canonical_of(root);
}

/*
{
  "責務": {
    "parse_program": "正準テキスト（S式）を式の木へ読み込む"
  },
  "処理": [
    "1: 字句へ分ける",
    "2: S式を木にする",
    "3: 余りの字句が無いことを確かめる"
  ],
  "引数": {
    "text": "式のテキスト"
  },
  "戻り値": {
    "root": "式の木"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "形式が不正、未知の演算・特徴量、余りの字句は"
  }
}
*/
Node parse_program(const std::string_view text) {
    ParseState state{tokenize(text), 0};
    Node root = parse_node(state, 0);
    if (state.position != state.tokens.size())
        throw std::invalid_argument("式の後に余りの字句があります");
    return root;
}

/*
{
  "責務": {
    "program_hash": "式の正準テキストと DSL の版から64bitのhash（16桁の16進）を作る"
  },
  "処理": [
    "1: 版と正準テキストを連結する",
    "2: FNV-1a 64bit で畳み込む",
    "3: 16桁の16進にする"
  ],
  "引数": {
    "root": "式"
  },
  "戻り値": {
    "hash": "16桁の16進文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string program_hash(const Node& root) {
    constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    const std::string material = std::string(kDslVersion) + "\n" + to_canonical_text(root);
    std::uint64_t hash = kOffsetBasis;
    for (const unsigned char c : material) {
        hash ^= c;
        hash *= kPrime;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int i = 15; i >= 0; --i) {
        text[static_cast<std::size_t>(i)] = kHex[hash & 0xFu];
        hash >>= 4;
    }
    return text;
}

/*
{
  "責務": {
    "evaluate_program": "検査済みの式を特徴量の値で評価する（真偽値は0か1）"
  },
  "処理": [
    "1: 節点を再帰的に評価する",
    "2: 演算結果を ±kValueLimit に飽和させる",
    "3: 0除算は0とする"
  ],
  "引数": {
    "root": "検査済みの式",
    "features": "特徴量ベクトル"
  },
  "戻り値": {
    "value": "式の値"
  },
  "副作用": {},
  "エラー": [
    "なし（未検査の式は不定。呼び出し前に check_program を通す）"
  ],
  "補足": [
    "if は両枝を必ず評価する。費用は両枝ぶんを数えるので、評価の費用は program_cost と一致する"
  ]
}
*/
std::int64_t evaluate_program(const Node& root, const FeatureVector& features) {
    const auto child = [&](const std::size_t i) { return evaluate_program(root.children[i], features); };
    switch (root.op) {
    case Op::Const:
        return root.value;
    case Op::Feature:
        return features[static_cast<std::size_t>(root.value)];
    case Op::SumRange: {
        __int128 sum = 0;
        for (int i = 0; i < root.count; ++i)
            sum += features[static_cast<std::size_t>(root.value) + static_cast<std::size_t>(i)];
        return saturate(sum);
    }
    case Op::Add:
        return saturate(static_cast<__int128>(child(0)) + child(1));
    case Op::Sub:
        return saturate(static_cast<__int128>(child(0)) - child(1));
    case Op::Mul:
        return saturate(static_cast<__int128>(child(0)) * child(1));
    case Op::Div: {
        const std::int64_t a = child(0);
        const std::int64_t b = child(1);
        return b == 0 ? 0 : saturate(static_cast<__int128>(a) / b);
    }
    case Op::Min:
        return std::min(child(0), child(1));
    case Op::Max:
        return std::max(child(0), child(1));
    case Op::Abs: {
        const std::int64_t a = child(0);
        return saturate(a < 0 ? -static_cast<__int128>(a) : static_cast<__int128>(a));
    }
    case Op::Clamp:
        return std::min(std::max(child(0), child(1)), child(2));
    case Op::Log2: {
        const std::int64_t a = child(0);
        return a <= 0 ? 0 : floor_log2(a);
    }
    case Op::Sqrt:
        return floor_sqrt(child(0));
    case Op::Ratio: {
        const std::int64_t a = child(0);
        const std::int64_t b = child(1);
        const std::int64_t denominator = a + b;
        if (denominator == 0)
            return 0;
        return saturate(static_cast<__int128>(a) * kRatioScale / denominator);
    }
    case Op::Lt:
        return child(0) < child(1) ? 1 : 0;
    case Op::Le:
        return child(0) <= child(1) ? 1 : 0;
    case Op::Gt:
        return child(0) > child(1) ? 1 : 0;
    case Op::Ge:
        return child(0) >= child(1) ? 1 : 0;
    case Op::Eq:
        return child(0) == child(1) ? 1 : 0;
    case Op::And:
        return (child(0) != 0 && child(1) != 0) ? 1 : 0;
    case Op::Or:
        return (child(0) != 0 || child(1) != 0) ? 1 : 0;
    case Op::Not:
        return child(0) != 0 ? 0 : 1;
    case Op::If: {
        // 両枝を必ず評価し、費用の上限と評価の費用を一致させる。
        const std::int64_t cond = child(0);
        const std::int64_t then_value = child(1);
        const std::int64_t else_value = child(2);
        return cond != 0 ? then_value : else_value;
    }
    }
    return 0;
}

} // namespace kadoka::evaluation_program
