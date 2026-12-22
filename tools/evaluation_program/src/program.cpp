#include "kadoka/evaluation_program/program.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

namespace kadoka::evaluation_program {

namespace {

// { 責務: [NameEntry: 節の種類と正準表記の名前の対応], フィールド: {"kind": "節の種類", "name": "正準表記の名前"} }
struct NameEntry {
    NodeKind kind;
    std::string_view name;
};

// 正準表記で使う名前の表。読込と書出しの両方で同じ表を使う。
constexpr std::array<NameEntry, 13> kNames{{
    {NodeKind::Constant, "const"},
    {NodeKind::Feature, "feature"},
    {NodeKind::Add, "add"},
    {NodeKind::Sub, "sub"},
    {NodeKind::Mul, "mul"},
    {NodeKind::Div, "div"},
    {NodeKind::Min, "min"},
    {NodeKind::Max, "max"},
    {NodeKind::Abs, "abs"},
    {NodeKind::Clamp, "clamp"},
    {NodeKind::Less, "lt"},
    {NodeKind::Greater, "gt"},
    {NodeKind::If, "if"},
}};

// { 責務: [name_of: 節の種類から正準表記の名前を得る], 処理: ["名前の表を引く"], 引数: {"kind": "節の種類"}, 戻り値: {"name": "正準表記の名前"} }
std::string_view name_of(NodeKind kind) {
    for (const NameEntry& entry : kNames) {
        if (entry.kind == kind) {
            return entry.name;
        }
    }
    return "";
}

// { 責務: [kind_from_name: 正準表記の名前から節の種類を得る], 処理: ["名前の表を引く"], 引数: {"name": "正準表記の名前"}, 戻り値: {"kind": "節の種類。未知の名前は空"} }
std::optional<NodeKind> kind_from_name(std::string_view name) {
    for (const NameEntry& entry : kNames) {
        if (entry.name == name) {
            return entry.kind;
        }
    }
    return std::nullopt;
}

// { 責務: [format_number: 数値を往復可能な文字列にする], 処理: ["-0 は 0 に直す", "%.17g で書く"], 引数: {"value": "書く数値"}, 戻り値: {"text": "数値の文字列"} }
std::string format_number(double value) {
    // -0 と 0 を同じ表記にして正準形を一意にする
    if (value == 0.0) {
        value = 0.0;
    }
    std::array<char, 64> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%.17g", value);
    return std::string(buffer.data());
}

// { 責務: [serialize_node: 1節を正準表記へ追記する], 処理: ["括弧で名前と子を並べる", "定数と観測は値だけを書く"], 引数: {"node": "書く節", "out": "追記先"}, 戻り値: {}, 副作用: {"out": "文字列を追記する"} }
void serialize_node(const Node& node, std::string& out) {
    if (node.kind == NodeKind::Constant) {
        out += "(const " + format_number(node.constant) + ")";
        return;
    }
    if (node.kind == NodeKind::Feature) {
        out += "(feature " + std::to_string(node.feature) + ")";
        return;
    }
    out += "(";
    out += name_of(node.kind);
    for (const Node& child : node.children) {
        out += " ";
        serialize_node(child, out);
    }
    out += ")";
}

// { 責務: [set_error: 失敗理由の出力先が指定されていれば書く], 処理: ["出力先が null なら何もしない"], 引数: {"error": "出力先", "message": "失敗理由"}, 戻り値: {} }
void set_error(std::string* error, const char* message) {
    if (error != nullptr) {
        *error = message;
    }
}

// { 責務: [check_node: 1節の文法と参照範囲を検査する], 処理: ["深さの上限を確認する", "子の個数が arity と一致するか確認する", "定数の有限性と観測の添字を確認する", "子を再帰的に検査する"], 引数: {"node": "検査する節", "depth": "根からの深さ（根は1）", "error": "失敗理由の出力先"}, 戻り値: {"valid": "満たすならtrue"} }
bool check_node(const Node& node, std::size_t depth, std::string* error) {
    if (depth > kMaxDepth) {
        set_error(error, "式木の深さが上限を超えています");
        return false;
    }
    if (node.children.size() != arity_of(node.kind)) {
        set_error(error, "子の個数が節の種類と一致しません");
        return false;
    }
    if (node.kind == NodeKind::Constant && !std::isfinite(node.constant)) {
        set_error(error, "定数が有限の値ではありません");
        return false;
    }
    if (node.kind == NodeKind::Feature && node.feature >= kFeatureCount) {
        set_error(error, "観測の添字が範囲外です");
        return false;
    }
    for (const Node& child : node.children) {
        if (!check_node(child, depth + 1, error)) {
            return false;
        }
    }
    return true;
}

// { 責務: [EvalState: 1回の評価の作業状態], フィールド: {"features": "観測値への参照", "budget": "評価回数の上限", "operations": "使った評価回数", "sanitized": "置換した回数", "status": "終了状態", "record_trace": "記録するか", "trace": "記録の出力先"}, 補足: ["評価ごとに作り直す"] }
struct EvalState {
    const FeatureVector* features{nullptr};
    std::uint32_t budget{0};
    std::uint32_t operations{0};
    std::uint32_t sanitized{0};
    EvalStatus status{EvalStatus::Ok};
    bool record_trace{false};
    std::vector<TraceEntry>* trace{nullptr};
};

// { 責務: [eval_node: 1節を再帰的に評価する], 処理: ["予算と深さを確認する", "定数と観測は直接値を取る", "If は条件に応じて片方の枝だけを評価する", "それ以外は子を先に評価して演算する", "NaN/Inf は 0 に置換する", "記録が有効なら節の値を残す"], 引数: {"node": "評価する節", "depth": "根からの深さ", "state": "作業状態"}, 戻り値: {"value": "節の値。失敗時は0"}, 副作用: {"state": "評価回数・置換回数・終了状態・記録を更新する"}, エラー: {"BudgetExceeded": "評価回数が上限を超えた", "DepthExceeded": "再帰が深さの上限を超えた"} }
double eval_node(const Node& node, std::size_t depth, EvalState& state) {
    if (state.status != EvalStatus::Ok) {
        return 0.0;
    }
    if (depth > kMaxDepth) {
        state.status = EvalStatus::DepthExceeded;
        return 0.0;
    }
    if (++state.operations > state.budget) {
        state.status = EvalStatus::BudgetExceeded;
        return 0.0;
    }

    double value = 0.0;
    if (node.kind == NodeKind::Constant) {
        value = node.constant;
    } else if (node.kind == NodeKind::Feature) {
        value = node.feature < kFeatureCount ? (*state.features)[node.feature] : 0.0;
    } else if (node.kind == NodeKind::If) {
        // 条件を先に評価し、選んだ枝だけを評価する
        const double condition = eval_node(node.children[0], depth + 1, state);
        if (state.status != EvalStatus::Ok) {
            return 0.0;
        }
        const bool take_then = condition != 0.0;
        value = eval_node(node.children[take_then ? 1 : 2], depth + 1, state);
        if (state.status != EvalStatus::Ok) {
            return 0.0;
        }
        if (state.record_trace) {
            state.trace->push_back({take_then ? "branch=then" : "branch=else", value});
        }
    } else {
        // 子を先に評価する（arity は validate_program で3以下に保たれる）
        std::array<double, 3> args{0.0, 0.0, 0.0};
        for (std::size_t i = 0; i < node.children.size(); ++i) {
            args[i] = eval_node(node.children[i], depth + 1, state);
            if (state.status != EvalStatus::Ok) {
                return 0.0;
            }
        }
        switch (node.kind) {
        case NodeKind::Add:
            value = args[0] + args[1];
            break;
        case NodeKind::Sub:
            value = args[0] - args[1];
            break;
        case NodeKind::Mul:
            value = args[0] * args[1];
            break;
        case NodeKind::Div:
            // 分母が0に近い時は 0 を返す（division-by-zero の保護）
            value = std::fabs(args[1]) < kDivisionEpsilon ? 0.0 : args[0] / args[1];
            break;
        case NodeKind::Min:
            value = std::min(args[0], args[1]);
            break;
        case NodeKind::Max:
            value = std::max(args[0], args[1]);
            break;
        case NodeKind::Abs:
            value = std::fabs(args[0]);
            break;
        case NodeKind::Clamp:
            // 下限が上限を超える時も安全なように min と max で挟む
            value = std::min(std::max(args[0], args[1]), args[2]);
            break;
        case NodeKind::Less:
            value = args[0] < args[1] ? 1.0 : 0.0;
            break;
        case NodeKind::Greater:
            value = args[0] > args[1] ? 1.0 : 0.0;
            break;
        default:
            value = 0.0;
            break;
        }
    }

    // NaN と Inf は 0 に置換し、置換回数を数える
    if (!std::isfinite(value)) {
        ++state.sanitized;
        value = 0.0;
    }
    if (state.record_trace && node.kind != NodeKind::If) {
        std::string expression;
        serialize_node(node, expression);
        state.trace->push_back({expression, value});
    }
    return value;
}

// { 責務: [Cursor: パース中の読み取り位置], フィールド: {"text": "読む文字列", "pos": "次に読む位置"} }
struct Cursor {
    std::string_view text;
    std::size_t pos{0};
};

// { 責務: [skip_spaces: 空白を読み飛ばす], 処理: ["空白の文字だけを進める"], 引数: {"cursor": "読み取り位置"}, 戻り値: {}, 副作用: {"cursor": "位置を進める"} }
void skip_spaces(Cursor& cursor) {
    while (cursor.pos < cursor.text.size() && cursor.text[cursor.pos] == ' ') {
        ++cursor.pos;
    }
}

// { 責務: [read_word: 空白と括弧で区切られた語を読む], 処理: ["空白を読み飛ばす", "括弧と空白以外の文字を読む"], 引数: {"cursor": "読み取り位置"}, 戻り値: {"word": "読んだ語。無ければ空"}, 副作用: {"cursor": "位置を進める"} }
std::string_view read_word(Cursor& cursor) {
    skip_spaces(cursor);
    const std::size_t start = cursor.pos;
    while (cursor.pos < cursor.text.size()) {
        const char c = cursor.text[cursor.pos];
        if (c == ' ' || c == '(' || c == ')') {
            break;
        }
        ++cursor.pos;
    }
    return cursor.text.substr(start, cursor.pos - start);
}

// { 責務: [parse_node: 正準表記の1節を再帰的に読む], 処理: ["開き括弧と名前を読む", "定数と観測は値を読む", "それ以外は arity 個の子を読む", "閉じ括弧を確認する", "ノード数と深さの上限を確認する"], 引数: {"cursor": "読み取り位置", "depth": "根からの深さ", "nodes": "読んだノード数の累計", "error": "失敗理由の出力先"}, 戻り値: {"node": "読めた節。失敗時は空"}, 副作用: {"cursor": "位置を進める", "nodes": "読んだ数を増やす"}, エラー: {"parse_error": "括弧・名前・数値・上限の違反"} }
std::optional<Node> parse_node(Cursor& cursor, std::size_t depth, std::size_t& nodes, std::string* error) {
    skip_spaces(cursor);
    if (cursor.pos >= cursor.text.size() || cursor.text[cursor.pos] != '(') {
        set_error(error, "開き括弧が必要です");
        return std::nullopt;
    }
    ++cursor.pos;
    const std::string_view head = read_word(cursor);
    const std::optional<NodeKind> kind = kind_from_name(head);
    if (!kind) {
        set_error(error, "未知の節の名前です");
        return std::nullopt;
    }
    ++nodes;
    if (nodes > kMaxNodes) {
        set_error(error, "ノード数が上限を超えています");
        return std::nullopt;
    }
    if (depth > kMaxDepth) {
        set_error(error, "式木の深さが上限を超えています");
        return std::nullopt;
    }

    Node node;
    node.kind = *kind;
    if (node.kind == NodeKind::Constant) {
        const std::string word(read_word(cursor));
        char* end = nullptr;
        const double value = std::strtod(word.c_str(), &end);
        if (word.empty() || end != word.c_str() + word.size() || !std::isfinite(value)) {
            set_error(error, "定数は有限の数値である必要があります");
            return std::nullopt;
        }
        node.constant = value;
    } else if (node.kind == NodeKind::Feature) {
        const std::string word(read_word(cursor));
        char* end = nullptr;
        const unsigned long long index = std::strtoull(word.c_str(), &end, 10);
        if (word.empty() || end != word.c_str() + word.size() || index >= kFeatureCount) {
            set_error(error, "観測の添字が範囲外です");
            return std::nullopt;
        }
        node.feature = static_cast<std::size_t>(index);
    } else {
        for (std::size_t i = 0; i < arity_of(node.kind); ++i) {
            std::optional<Node> child = parse_node(cursor, depth + 1, nodes, error);
            if (!child) {
                return std::nullopt;
            }
            node.children.push_back(std::move(*child));
        }
    }

    skip_spaces(cursor);
    if (cursor.pos >= cursor.text.size() || cursor.text[cursor.pos] != ')') {
        set_error(error, "閉じ括弧が必要です");
        return std::nullopt;
    }
    ++cursor.pos;
    return node;
}

} // namespace

// { 責務: [arity_of: 節の種類ごとの子の個数を返す], 処理: ["種類ごとに個数を返す"], 引数: {"kind": "節の種類"}, 戻り値: {"arity": "子の個数"} }
std::size_t arity_of(NodeKind kind) noexcept {
    switch (kind) {
    case NodeKind::Constant:
    case NodeKind::Feature:
        return 0;
    case NodeKind::Abs:
        return 1;
    case NodeKind::Clamp:
    case NodeKind::If:
        return 3;
    default:
        return 2;
    }
}

// { 責務: [count_nodes: 式木のノード数を数える], 処理: ["自分を1と数え、子の数を足す"], 引数: {"node": "数える節"}, 戻り値: {"count": "節の総数"} }
std::size_t count_nodes(const Node& node) noexcept {
    std::size_t count = 1;
    for (const Node& child : node.children) {
        count += count_nodes(child);
    }
    return count;
}

// { 責務: [validate_program: 式木が文法・複雑度・参照範囲を満たすか検査する], 処理: ["節を再帰的に検査する", "全体のノード数を上限と比べる"], 引数: {"program": "検査する式", "error": "拒否理由の出力先（省略可）"}, 戻り値: {"valid": "満たすならtrue"}, エラー: {"invalid": "文法・上限・範囲の違反"} }
bool validate_program(const EvaluationProgram& program, std::string* error) {
    if (!check_node(program.root, 1, error)) {
        return false;
    }
    if (count_nodes(program.root) > kMaxNodes) {
        set_error(error, "ノード数が上限を超えています");
        return false;
    }
    return true;
}

// { 責務: [evaluate: 式木を観測値で評価する], 処理: ["作業状態を作る", "根を評価する", "終了状態が Ok なら最終値を kScoreLimit で飽和させる", "Ok 以外は score を 0 にする"], 引数: {"program": "評価する式", "features": "観測値", "operation_budget": "評価回数の上限", "record_trace": "節ごとの記録を残すか"}, 戻り値: {"result": "評価結果"}, 副作用: {"なし": "入力を変更しない"}, 補足: ["同じ式と観測値には常に同じ結果を返す"] }
EvalResult evaluate(const EvaluationProgram& program, const FeatureVector& features, std::uint32_t operation_budget,
                    bool record_trace) {
    EvalResult result;
    EvalState state;
    state.features = &features;
    state.budget = operation_budget;
    state.record_trace = record_trace;
    state.trace = &result.trace;

    const double value = eval_node(program.root, 1, state);
    result.status = state.status;
    result.operations = state.operations;
    result.sanitized = state.sanitized;
    if (state.status != EvalStatus::Ok) {
        // 予算超過や深さ超過は評価を打ち切り、スコアを0にする
        result.score = 0.0;
        return result;
    }
    result.score = std::clamp(value, -kScoreLimit, kScoreLimit);
    return result;
}

// { 責務: [serialize_program: 式木を正準表記の文字列にする], 処理: ["版名を先頭に付ける", "根から順に節を書く"], 引数: {"program": "シリアル化する式"}, 戻り値: {"text": "正準表記"} }
std::string serialize_program(const EvaluationProgram& program) {
    std::string out(kDslVersion);
    out += " ";
    serialize_node(program.root, out);
    return out;
}

// { 責務: [parse_program: 正準表記から式木を読む], 処理: ["版名を照合する", "根から節を読む", "末尾に余分な文字が無いか確認する", "validate_program で検査する"], 引数: {"text": "正準表記", "error": "失敗理由の出力先（省略可）"}, 戻り値: {"program": "読めた式。失敗時は空"}, エラー: {"parse_error": "括弧・名前・数値・版の不一致"} }
std::optional<EvaluationProgram> parse_program(std::string_view text, std::string* error) {
    const std::string prefix = std::string(kDslVersion) + " ";
    if (text.substr(0, prefix.size()) != prefix) {
        set_error(error, "DSL の版が一致しません");
        return std::nullopt;
    }
    Cursor cursor{text, prefix.size()};
    std::size_t nodes = 0;
    std::optional<Node> root = parse_node(cursor, 1, nodes, error);
    if (!root) {
        return std::nullopt;
    }
    skip_spaces(cursor);
    if (cursor.pos != text.size()) {
        set_error(error, "末尾に余分な文字があります");
        return std::nullopt;
    }
    EvaluationProgram program{std::move(*root)};
    if (!validate_program(program, error)) {
        return std::nullopt;
    }
    return program;
}

// { 責務: [fnv1a64: 文字列の FNV-1a 64bit ハッシュを返す], 処理: ["1バイトずつ XOR と乗算で混ぜる"], 引数: {"text": "ハッシュする文字列"}, 戻り値: {"hash": "64bit の値"}, 補足: ["改ざん検出用であり暗号学的な保証ではない"] }
std::uint64_t fnv1a64(std::string_view text) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : text) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

// { 責務: [program_hash: 式の正準表記から16桁の16進ハッシュを作る], 処理: ["serialize_program の結果を fnv1a64 でハッシュする", "小文字16桁で返す"], 引数: {"program": "対象の式"}, 戻り値: {"hash": "16桁の16進文字列"} }
std::string program_hash(const EvaluationProgram& program) {
    std::array<char, 17> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%016llx",
                  static_cast<unsigned long long>(fnv1a64(serialize_program(program))));
    return std::string(buffer.data());
}

} // namespace kadoka::evaluation_program
