#include "kadoka/best/champion_gate.hpp"

#include "kadoka/json/json_document.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <algorithm>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace kadoka::best {
namespace {

// JSON構築で使う「キーと描画済みの値」の組です。
using JsonFields = std::vector<std::pair<std::string, std::string>>;

// 入れ子の深さの上限です。過度な再帰によるスタック枯渇を防ぎます。

/*
{
  "責務": {
    "is_valid_utf8": "バイト列がUTF-8として妥当かを検査する"
  },
  "引数": {
    "text": "検査する文字列"
  },
  "戻り値": [
    "妥当ならtrue"
  ],
  "処理": [
    "1: 先頭バイトから継続バイト数と許容範囲を決める",
    "2: 継続バイトを検査し、サロゲートと過長を除外する"
  ]
}
*/
bool is_valid_utf8(std::string_view text) noexcept {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        // 先頭バイトごとに、後続1バイト目の許容範囲と継続バイト数を決める
        std::size_t extra = 0;
        unsigned char lo = 0x80;
        unsigned char hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) {
            extra = 1;
        } else if (c == 0xE0) {
            extra = 2;
            lo = 0xA0;
        } else if (c >= 0xE1 && c <= 0xEC) {
            extra = 2;
        } else if (c == 0xED) {
            // サロゲート領域（U+D800以降）を除外する
            extra = 2;
            hi = 0x9F;
        } else if (c >= 0xEE && c <= 0xEF) {
            extra = 2;
        } else if (c == 0xF0) {
            extra = 3;
            lo = 0x90;
        } else if (c >= 0xF1 && c <= 0xF3) {
            extra = 3;
        } else if (c == 0xF4) {
            extra = 3;
            hi = 0x8F;
        } else {
            return false;
        }
        if (i + extra >= text.size())
            return false;
        for (std::size_t k = 1; k <= extra; ++k) {
            const auto b = static_cast<unsigned char>(text[i + k]);
            const unsigned char low = (k == 1) ? lo : 0x80;
            const unsigned char high = (k == 1) ? hi : 0xBF;
            if (b < low || b > high)
                return false;
        }
        i += extra + 1;
    }
    return true;
}

/*
{
  "責務": {
    "check_identifier": "識別子が空でなく、制御文字を含まないUTF-8かを検査する"
  },
  "引数": {
    "issues": "問題の追加先",
    "field": "項目の経路",
    "value": "検査する文字列"
  },
  "処理": [
    "1: 空なら空識別子の問題を追加する",
    "2: 制御文字とUTF-8の不正を検査する"
  ]
}
*/
void check_identifier(std::vector<GateIssue>& issues, const std::string& field, std::string_view value) {
    if (value.empty()) {
        issues.push_back({GateIssueCode::empty_identifier, field, field + " が空です"});
        return;
    }
    bool has_control = false;
    for (char ch : value) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F)
            has_control = true;
    }
    if (has_control || !is_valid_utf8(value))
        issues.push_back({GateIssueCode::invalid_identifier, field, field + " に制御文字または不正なUTF-8があります"});
}

/*
{
  "責務": {
    "check_finite": "数値が有限値であることを検査する"
  },
  "引数": {
    "issues": "問題の追加先",
    "field": "項目の経路",
    "value": "検査する値"
  },
  "処理": [
    "1: NaNまたは無限大なら非有限値の問題を追加する"
  ]
}
*/
void check_finite(std::vector<GateIssue>& issues, const std::string& field, double value) {
    if (!std::isfinite(value))
        issues.push_back({GateIssueCode::non_finite_value, field, field + " が有限値ではありません"});
}

/*
{
  "責務": {
    "check_summary": "1モデルの評価結果の識別子・数値・対局数の整合を検査する"
  },
  "引数": {
    "issues": "問題の追加先",
    "prefix": "項目の接頭辞",
    "summary": "検査する評価結果"
  },
  "処理": [
    "1: モデルIDとversionを検査する",
    "2: ratingと安全指標の有限性を検査する",
    "3: 勝敗内訳が対局数と一致するか検査する"
  ]
}
*/
void check_summary(std::vector<GateIssue>& issues, const std::string& prefix, const EvaluationSummary& summary) {
    check_identifier(issues, prefix + ".model.id", summary.model.id);
    check_identifier(issues, prefix + ".model.version", summary.model.version);
    check_finite(issues, prefix + ".rating", summary.rating);
    // 比較の順序で引き算の桁落ちとオーバーフローを避ける
    const bool counts_ok = summary.wins <= summary.games && summary.losses <= summary.games - summary.wins &&
                           summary.draws == summary.games - summary.wins - summary.losses;
    if (!counts_ok)
        issues.push_back({GateIssueCode::inconsistent_counts, prefix + ".games",
                          prefix + " の勝敗・引き分けの内訳が対局数と一致しません"});
    for (const auto& [name, value] : summary.metrics) {
        check_identifier(issues, prefix + ".metrics." + name, name);
        check_finite(issues, prefix + ".metrics." + name, value);
    }
}

/*
{
  "責務": {
    "min_games_criterion": "対局数が下限以上かを判定項目にする"
  },
  "引数": {
    "name": "判定項目名",
    "kind": "項目の種類",
    "games": "実際の対局数",
    "minimum": "下限"
  },
  "戻り値": [
    "合否・実測値・閾値を入れた判定項目"
  ],
  "処理": [
    "1: 対局数と下限を比較する",
    "2: 理由文を合否に応じて選ぶ"
  ]
}
*/
CriterionResult min_games_criterion(std::string name, CriterionKind kind, std::uint64_t games, std::uint64_t minimum) {
    CriterionResult result;
    result.name = std::move(name);
    result.kind = kind;
    result.passed = games >= minimum;
    result.measured = static_cast<double>(games);
    result.threshold = static_cast<double>(minimum);
    result.comparison = ">=";
    result.reason = result.passed ? "対局数が下限以上" : "対局数が下限未満";
    return result;
}

/*
{
  "責務": {
    "json_string": "文字列をJSON文字列リテラルへ変換する"
  },
  "引数": {
    "text": "変換する文字列"
  },
  "戻り値": [
    "ダブルクォートで囲みエスケープした文字列"
  ],
  "処理": [
    "1: 引用符とバックスラッシュをエスケープする",
    "2: 制御文字を\\u00XXで表す"
  ]
}
*/
std::string json_string(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out = "\"";
    for (char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (ch == '"') {
            out += "\\\"";
        } else if (ch == '\\') {
            out += "\\\\";
        } else if (c < 0x20) {
            out += "\\u00";
            out += kHex[c >> 4];
            out += kHex[c & 0xF];
        } else {
            out += ch;
        }
    }
    out += '"';
    return out;
}

/*
{
  "責務": {
    "json_double": "有限のdoubleを往復可能な最短表記のJSON数値へ変換する"
  },
  "引数": {
    "value": "変換する値"
  },
  "戻り値": [
    "JSON数値の文字列"
  ],
  "エラー": {
    "std": ":invalid_argument: NaNまたは無限大"
  },
  "処理": [
    "1: 非有限値を拒否する",
    "2: to_charsの最短表記で出力する"
  ]
}
*/
std::string json_double(double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("JSONに出力できない非有限値です");
    std::array<char, 64> buffer{};
    const auto [end, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (ec != std::errc{})
        throw std::invalid_argument("doubleの文字列化に失敗しました");
    return std::string(buffer.data(), end);
}

/*
{
  "責務": {
    "json_object": "描画済みの値を固定順のJSONオブジェクトへ組み立てる"
  },
  "引数": {
    "fields": "キーと描画済み値の一覧（並びが出力順）"
  },
  "戻り値": [
    "JSONオブジェクトの文字列"
  ],
  "処理": [
    "1: キーをエスケープして値と組み合わせる",
    "2: カンマ区切りで波括弧に包む"
  ]
}
*/
std::string json_object(const JsonFields& fields) {
    std::string out = "{";
    bool first = true;
    for (const auto& [key, value] : fields) {
        if (!first)
            out += ',';
        first = false;
        out += json_string(key);
        out += ':';
        out += value;
    }
    out += '}';
    return out;
}

/*
{
  "責務": {
    "json_array": "描画済みの要素を順序通りのJSON配列へ組み立てる"
  },
  "引数": {
    "items": "描画済みの要素一覧"
  },
  "戻り値": [
    "JSON配列の文字列"
  ],
  "処理": [
    "1: 要素をカンマ区切りで並べ角括弧に包む"
  ]
}
*/
std::string json_array(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0)
            out += ',';
        out += items[i];
    }
    out += ']';
    return out;
}

/*
{
  "責務": {
    "summary_to_json": "評価結果を固定順のJSONオブジェクトへ変換する"
  },
  "引数": {
    "summary": "変換する評価結果"
  },
  "戻り値": [
    "評価結果のJSON"
  ],
  "処理": [
    "1: モデル識別子と対局内訳を並べる",
    "2: 安全指標をキー順（map順）で並べる"
  ]
}
*/
std::string summary_to_json(const EvaluationSummary& summary) {
    JsonFields metrics;
    for (const auto& [name, value] : summary.metrics)
        metrics.emplace_back(name, json_double(value));
    return json_object({
        {"model_id", json_string(summary.model.id)},
        {"model_version", json_string(summary.model.version)},
        {"games", std::to_string(summary.games)},
        {"wins", std::to_string(summary.wins)},
        {"losses", std::to_string(summary.losses)},
        {"draws", std::to_string(summary.draws)},
        {"rating", json_double(summary.rating)},
        {"metrics", json_object(metrics)},
    });
}

/*
{
  "責務": {
    "thresholds_to_json": "閾値一覧を固定順のJSONオブジェクトへ変換する"
  },
  "引数": {
    "thresholds": "変換する閾値"
  },
  "戻り値": [
    "閾値のJSON"
  ],
  "処理": [
    "1: 数値条件を並べる",
    "2: 安全指標規則を配列にして並べる"
  ]
}
*/
std::string thresholds_to_json(const GateThresholds& thresholds) {
    std::vector<std::string> rules;
    for (const auto& rule : thresholds.safety_rules) {
        rules.push_back(json_object({
            {"metric", json_string(rule.metric)},
            {"direction", json_string(metric_direction_name(rule.direction))},
            {"max_regression", json_double(rule.max_regression)},
        }));
    }
    return json_object({
        {"min_games_champion", std::to_string(thresholds.min_games_champion)},
        {"min_games_candidate", std::to_string(thresholds.min_games_candidate)},
        {"min_score_rate", json_double(thresholds.min_score_rate)},
        {"min_rating_margin", json_double(thresholds.min_rating_margin)},
        {"safety_rules", json_array(rules)},
    });
}

/*
{
  "責務": {
    "criterion_to_json": "判定項目を固定順のJSONオブジェクトへ変換する"
  },
  "引数": {
    "criterion": "変換する判定項目"
  },
  "戻り値": [
    "判定項目のJSON。実測値が無い場合はnull"
  ],
  "処理": [
    "1: 実測値の有無で数値かnullを選ぶ",
    "2: 合否と理由を並べる"
  ]
}
*/
std::string criterion_to_json(const CriterionResult& criterion) {
    return json_object({
        {"name", json_string(criterion.name)},
        {"kind", json_string(criterion_kind_name(criterion.kind))},
        {"passed", criterion.passed ? "true" : "false"},
        {"measured", criterion.measured ? json_double(*criterion.measured) : std::string("null")},
        {"threshold", json_double(criterion.threshold)},
        {"comparison", json_string(criterion.comparison)},
        {"reason", json_string(criterion.reason)},
    });
}

/*
{
  "責務": {
    "decision_to_json": "決定を固定順のkadoka.champion_gate_decision v1 JSONへ変換する"
  },
  "引数": {
    "decision": "変換する決定（形式と版は検証済みであること）"
  },
  "戻り値": [
    "決定のJSON文字列"
  ],
  "処理": [
    "1: 形式名・版・決定種別・判定フラグを並べる",
    "2: 公式・候補・閾値・方針・判定項目を並べる"
  ]
}
*/
std::string decision_to_json(const GateDecision& decision) {
    std::vector<std::string> criteria;
    for (const auto& criterion : decision.criteria)
        criteria.push_back(criterion_to_json(criterion));
    return json_object({
        {"format", json_string(kChampionGateDecisionFormat)},
        {"version", std::to_string(kChampionGateDecisionVersion)},
        {"decision", json_string(decision_kind_name(decision.decision))},
        {"primary_passed", decision.primary_passed ? "true" : "false"},
        {"safety_passed", decision.safety_passed ? "true" : "false"},
        {"games_sufficient", decision.games_sufficient ? "true" : "false"},
        {"champion", summary_to_json(decision.champion)},
        {"candidate", summary_to_json(decision.candidate)},
        {"thresholds", thresholds_to_json(decision.thresholds)},
        {"policy", json_object({
                       {"rule", json_string(promotion_rule_name(decision.policy.rule))},
                       {"require_safety_metrics", decision.policy.require_safety_metrics ? "true" : "false"},
                   })},
        {"criteria", json_array(criteria)},
    });
}

/*
{
  "責務": {
    "JsonValue": "読み込んだJSON値を型付きで保持する"
  },
  "フィールド": {
    "kind": "値の種類 / boolean: 真偽値 / text: 文字列値または数値の原文 / items: 配列要素 / keys・values: オブジェクトのキーと値（同じ添字で対応）"
  }
}
*/
struct JsonValue {
    enum class Kind { null_value, boolean, number, string, array, object };
    Kind kind = Kind::null_value;
    bool boolean = false;
    std::string text;
    std::vector<JsonValue> items;
    std::vector<std::string> keys;
    std::vector<JsonValue> values;
};

/*
{
  "責務": "共通JSONコアの解析結果を、このファイルの JsonValue へ変換する",
  "引数": {
    "node": "共通コアが返した解析結果"
  },
  "戻り値": {
    "value": "同じ内容の JsonValue"
  },
  "補足": "Object のキーは共通コアが重複を拒否済み。数値は原文を text に保持する"
}
*/
JsonValue to_json_value(const ::kadoka::shogi::json::Node& node) {
    JsonValue value;
    switch (node.kind) {
    case ::kadoka::shogi::json::Kind::Null:
        value.kind = JsonValue::Kind::null_value;
        break;
    case ::kadoka::shogi::json::Kind::Boolean:
        value.kind = JsonValue::Kind::boolean;
        value.boolean = node.boolean;
        break;
    case ::kadoka::shogi::json::Kind::Number:
        value.kind = JsonValue::Kind::number;
        value.text = node.text;
        break;
    case ::kadoka::shogi::json::Kind::String:
        value.kind = JsonValue::Kind::string;
        value.text = node.text;
        break;
    case ::kadoka::shogi::json::Kind::Array:
        value.kind = JsonValue::Kind::array;
        for (const auto& child : node.values) {
            value.items.push_back(to_json_value(child));
        }
        break;
    case ::kadoka::shogi::json::Kind::Object:
        value.kind = JsonValue::Kind::object;
        value.keys = node.keys;
        for (const auto& child : node.values) {
            value.values.push_back(to_json_value(child));
        }
        break;
    }
    return value;
}

/*
{
  "責務": "入力文字列を共通コアで厳格に解析し、JsonValue として返す",
  "引数": {
    "text": "解析するJSON文字列"
  },
  "戻り値": {
    "value": "解析したJSON値"
  },
  "エラー": {
    "構文エラー": "共通コアの ParseError を、このファイルの従来の例外形式に変換して送出する"
  },
  "補足": "入れ子の上限は 64 段。ASCII限定の\\u制限: なし"
}
*/
JsonValue parse_json_document(std::string_view text) {
    ::kadoka::shogi::json::ParseOptions options;
    options.max_depth = 64;
    options.ascii_unicode_escapes_only = false;
    try {
        return to_json_value(::kadoka::shogi::json::parse(text, options));
    } catch (const ::kadoka::shogi::json::ParseError& error) {
        throw std::runtime_error("JSON構文エラー: " + error.message() + "（位置 " + std::to_string(error.offset()) +
                                 "）");
    }
}

/*
{
  "責務": {
    "object_field": "オブジェクトから必須キーの値を取り出す"
  },
  "引数": {
    "object": "対象のJSONオブジェクト",
    "key": "キー名"
  },
  "戻り値": [
    "キーに対応する値"
  ],
  "エラー": {
    "std": ":runtime_error: キーが存在しない"
  }
}
*/
const JsonValue& object_field(const JsonValue& object, std::string_view key) {
    for (std::size_t i = 0; i < object.keys.size(); ++i) {
        if (object.keys[i] == key)
            return object.values[i];
    }
    throw std::runtime_error("欠落したキーです: " + std::string(key));
}

/*
{
  "責務": {
    "require_object": "値がJSONオブジェクトであり、キー集合が期待どおりかを検査する"
  },
  "引数": {
    "value": "検査する値",
    "where": "項目の経路",
    "allowed": "必須かつ許可するキー一覧"
  },
  "エラー": {
    "std": ":runtime_error: オブジェクトでない・未知または欠落したキーがある"
  },
  "処理": [
    "1: 型を確認する",
    "2: キー数と各キーの所属を確認する"
  ]
}
*/
void require_object(const JsonValue& value, std::string_view where, std::initializer_list<std::string_view> allowed) {
    if (value.kind != JsonValue::Kind::object)
        throw std::runtime_error(std::string(where) + " はオブジェクトではありません");
    bool exact = value.keys.size() == allowed.size();
    for (const auto& key : value.keys) {
        bool known = false;
        for (std::string_view name : allowed)
            known = known || (key == name);
        exact = exact && known;
    }
    if (!exact)
        throw std::runtime_error(std::string(where) + " に未知または欠落したキーがあります");
}

/*
{
  "責務": {
    "as_string": "値が文字列であることを確認して取り出す"
  },
  "引数": {
    "value": "対象の値",
    "where": "項目の経路"
  },
  "戻り値": [
    "文字列"
  ],
  "エラー": {
    "std": ":runtime_error: 文字列でない"
  }
}
*/
const std::string& as_string(const JsonValue& value, std::string_view where) {
    if (value.kind != JsonValue::Kind::string)
        throw std::runtime_error(std::string(where) + " は文字列ではありません");
    return value.text;
}

/*
{
  "責務": {
    "as_bool": "値が真偽値であることを確認して取り出す"
  },
  "引数": {
    "value": "対象の値",
    "where": "項目の経路"
  },
  "戻り値": [
    "真偽値"
  ],
  "エラー": {
    "std": ":runtime_error: 真偽値でない"
  }
}
*/
bool as_bool(const JsonValue& value, std::string_view where) {
    if (value.kind != JsonValue::Kind::boolean)
        throw std::runtime_error(std::string(where) + " は真偽値ではありません");
    return value.boolean;
}

/*
{
  "責務": {
    "as_uint": "符号も小数も指数もない整数の原文を64bit符号なし整数へ変換する"
  },
  "引数": {
    "value": "対象の値",
    "where": "項目の経路"
  },
  "戻り値": [
    "符号なし整数"
  ],
  "エラー": {
    "std": ":runtime_error: 整数の文法でない・範囲外"
  }
}
*/
std::uint64_t as_uint(const JsonValue& value, std::string_view where) {
    if (value.kind != JsonValue::Kind::number || value.text.empty())
        throw std::runtime_error(std::string(where) + " は数値ではありません");
    std::uint64_t out = 0;
    const char* first = value.text.data();
    const char* last = first + value.text.size();
    const auto [ptr, ec] = std::from_chars(first, last, out);
    if (ec != std::errc{} || ptr != last)
        throw std::runtime_error(std::string(where) + " は符号なし整数ではありません");
    return out;
}

/*
{
  "責務": {
    "as_double": "有限のdoubleとして数値を取り出す"
  },
  "引数": {
    "value": "対象の値",
    "where": "項目の経路"
  },
  "戻り値": [
    "有限の数値"
  ],
  "エラー": {
    "std": ":runtime_error: 数値でない・範囲外・非有限"
  }
}
*/
double as_double(const JsonValue& value, std::string_view where) {
    if (value.kind != JsonValue::Kind::number || value.text.empty())
        throw std::runtime_error(std::string(where) + " は数値ではありません");
    double out = 0.0;
    const char* first = value.text.data();
    const char* last = first + value.text.size();
    const auto [ptr, ec] = std::from_chars(first, last, out);
    if (ec != std::errc{} || ptr != last || !std::isfinite(out))
        throw std::runtime_error(std::string(where) + " は有限の数値ではありません");
    return out;
}

/*
{
  "責務": {
    "as_array": "値が配列であることを確認して取り出す"
  },
  "引数": {
    "value": "対象の値",
    "where": "項目の経路"
  },
  "戻り値": [
    "配列の要素一覧"
  ],
  "エラー": {
    "std": ":runtime_error: 配列でない"
  }
}
*/
const std::vector<JsonValue>& as_array(const JsonValue& value, std::string_view where) {
    if (value.kind != JsonValue::Kind::array)
        throw std::runtime_error(std::string(where) + " は配列ではありません");
    return value.items;
}

/*
{
  "責務": {
    "parse_enum": "文書上の名前を列挙型へ対応付ける"
  },
  "引数": {
    "text": "文書上の名前",
    "table": "名前と値の対応表",
    "where": "項目の経路"
  },
  "戻り値": [
    "対応する列挙値"
  ],
  "エラー": {
    "std": ":runtime_error: 対応表に無い名前"
  },
  "処理": [
    "1: 対応表を先頭から照合する",
    "2: 無ければ未知の値として拒否する"
  ]
}
*/
template <typename E>
E parse_enum(std::string_view text, std::initializer_list<std::pair<std::string_view, E>> table,
             std::string_view where) {
    for (const auto& [name, value] : table) {
        if (name == text)
            return value;
    }
    throw std::runtime_error("未知の値です: " + std::string(where) + " = " + std::string(text));
}

/*
{
  "責務": {
    "summary_from": "JSON値から評価結果を復元する"
  },
  "引数": {
    "value": "評価結果のJSON値",
    "where": "項目の経路"
  },
  "戻り値": [
    "復元した評価結果"
  ],
  "エラー": {
    "std": ":runtime_error: 形の不一致・型の不一致"
  }
}
*/
EvaluationSummary summary_from(const JsonValue& value, const std::string& where) {
    require_object(value, where,
                   {"model_id", "model_version", "games", "wins", "losses", "draws", "rating", "metrics"});
    EvaluationSummary summary;
    summary.model.id = as_string(object_field(value, "model_id"), where + ".model_id");
    summary.model.version = as_string(object_field(value, "model_version"), where + ".model_version");
    summary.games = as_uint(object_field(value, "games"), where + ".games");
    summary.wins = as_uint(object_field(value, "wins"), where + ".wins");
    summary.losses = as_uint(object_field(value, "losses"), where + ".losses");
    summary.draws = as_uint(object_field(value, "draws"), where + ".draws");
    summary.rating = as_double(object_field(value, "rating"), where + ".rating");
    // 安全指標は任意キーのオブジェクトなので、キーごとに数値を取り出す
    const JsonValue& metrics = object_field(value, "metrics");
    if (metrics.kind != JsonValue::Kind::object)
        throw std::runtime_error(where + ".metrics はオブジェクトではありません");
    for (std::size_t i = 0; i < metrics.keys.size(); ++i)
        summary.metrics.emplace(metrics.keys[i], as_double(metrics.values[i], where + ".metrics." + metrics.keys[i]));
    return summary;
}

/*
{
  "責務": {
    "decision_from_value": "JSON値から決定を復元し、入力からの再計算と一致するか検査する"
  },
  "引数": {
    "root": "kadoka.champion_gate_decision のJSON値"
  },
  "戻り値": [
    "検証済みの決定"
  ],
  "エラー": {
    "std": ":runtime_error: 形式名・版・型・構造の不正、入力の不正、再計算結果との不一致"
  },
  "処理": [
    "1: 形式名と版を確認する",
    "2: 各項目を型付きで復元する",
    "3: 入力を再検証し、同じ入力から再計算した決定と比べる"
  ]
}
*/
GateDecision decision_from_value(const JsonValue& root) {
    require_object(root, "decision",
                   {"format", "version", "decision", "primary_passed", "safety_passed", "games_sufficient", "champion",
                    "candidate", "thresholds", "policy", "criteria"});
    if (as_string(object_field(root, "format"), "format") != kChampionGateDecisionFormat)
        throw std::runtime_error("形式名が kadoka.champion_gate_decision ではありません");
    const std::uint64_t version = as_uint(object_field(root, "version"), "version");
    if (version != static_cast<std::uint64_t>(kChampionGateDecisionVersion))
        throw std::runtime_error("未対応の決定version: " + std::to_string(version));

    GateDecision decision;
    decision.decision = parse_enum<GateDecisionKind>(as_string(object_field(root, "decision"), "decision"),
                                                     {{"promote", GateDecisionKind::promote},
                                                      {"keep_champion", GateDecisionKind::keep_champion},
                                                      {"needs_more_games", GateDecisionKind::needs_more_games}},
                                                     "decision");
    decision.primary_passed = as_bool(object_field(root, "primary_passed"), "primary_passed");
    decision.safety_passed = as_bool(object_field(root, "safety_passed"), "safety_passed");
    decision.games_sufficient = as_bool(object_field(root, "games_sufficient"), "games_sufficient");
    decision.champion = summary_from(object_field(root, "champion"), "champion");
    decision.candidate = summary_from(object_field(root, "candidate"), "candidate");

    // 閾値の復元
    const JsonValue& thresholds = object_field(root, "thresholds");
    require_object(
        thresholds, "thresholds",
        {"min_games_champion", "min_games_candidate", "min_score_rate", "min_rating_margin", "safety_rules"});
    decision.thresholds.min_games_champion =
        as_uint(object_field(thresholds, "min_games_champion"), "min_games_champion");
    decision.thresholds.min_games_candidate =
        as_uint(object_field(thresholds, "min_games_candidate"), "min_games_candidate");
    decision.thresholds.min_score_rate = as_double(object_field(thresholds, "min_score_rate"), "min_score_rate");
    decision.thresholds.min_rating_margin =
        as_double(object_field(thresholds, "min_rating_margin"), "min_rating_margin");
    for (const auto& rule : as_array(object_field(thresholds, "safety_rules"), "safety_rules")) {
        require_object(rule, "safety_rules[]", {"metric", "direction", "max_regression"});
        SafetyMetricRule parsed;
        parsed.metric = as_string(object_field(rule, "metric"), "safety_rules[].metric");
        parsed.direction =
            parse_enum<MetricDirection>(as_string(object_field(rule, "direction"), "safety_rules[].direction"),
                                        {{"higher_is_better", MetricDirection::higher_is_better},
                                         {"lower_is_better", MetricDirection::lower_is_better}},
                                        "safety_rules[].direction");
        parsed.max_regression = as_double(object_field(rule, "max_regression"), "safety_rules[].max_regression");
        decision.thresholds.safety_rules.push_back(std::move(parsed));
    }

    // 方針の復元
    const JsonValue& policy = object_field(root, "policy");
    require_object(policy, "policy", {"rule", "require_safety_metrics"});
    decision.policy.rule =
        parse_enum<PromotionRule>(as_string(object_field(policy, "rule"), "policy.rule"),
                                  {{"score_rate", PromotionRule::score_rate},
                                   {"rating_margin", PromotionRule::rating_margin},
                                   {"score_rate_and_rating_margin", PromotionRule::score_rate_and_rating_margin},
                                   {"score_rate_or_rating_margin", PromotionRule::score_rate_or_rating_margin}},
                                  "policy.rule");
    decision.policy.require_safety_metrics =
        as_bool(object_field(policy, "require_safety_metrics"), "policy.require_safety_metrics");

    // 判定項目の復元
    for (const auto& item : as_array(object_field(root, "criteria"), "criteria")) {
        require_object(item, "criteria[]", {"name", "kind", "passed", "measured", "threshold", "comparison", "reason"});
        CriterionResult criterion;
        criterion.name = as_string(object_field(item, "name"), "criteria[].name");
        criterion.kind = parse_enum<CriterionKind>(as_string(object_field(item, "kind"), "criteria[].kind"),
                                                   {{"champion_min_games", CriterionKind::champion_min_games},
                                                    {"candidate_min_games", CriterionKind::candidate_min_games},
                                                    {"score_rate", CriterionKind::score_rate},
                                                    {"rating_margin", CriterionKind::rating_margin},
                                                    {"safety_metric", CriterionKind::safety_metric}},
                                                   "criteria[].kind");
        criterion.passed = as_bool(object_field(item, "passed"), "criteria[].passed");
        const JsonValue& measured = object_field(item, "measured");
        if (measured.kind != JsonValue::Kind::null_value)
            criterion.measured = as_double(measured, "criteria[].measured");
        criterion.threshold = as_double(object_field(item, "threshold"), "criteria[].threshold");
        criterion.comparison = as_string(object_field(item, "comparison"), "criteria[].comparison");
        criterion.reason = as_string(object_field(item, "reason"), "criteria[].reason");
        decision.criteria.push_back(std::move(criterion));
    }

    // 入力を再検証し、同じ入力から再計算した決定と文書内容が一致するかを確かめる
    const GateInput input{decision.champion, decision.candidate, decision.thresholds, decision.policy};
    const auto issues = validate_gate_input(input);
    if (!issues.empty())
        throw std::runtime_error("決定の入力が不正です: " + issues.front().message);
    const GateEvaluation recomputed = evaluate_champion_gate(input);
    // 差分が有限値にならない入力は、再計算の段階で問題として拒否される
    if (!recomputed.decision && !recomputed.issues.empty())
        throw std::runtime_error("決定の再計算に失敗しました: " + recomputed.issues.front().message);
    if (!recomputed.decision ||
        serialize_champion_gate_decision(*recomputed.decision) != serialize_champion_gate_decision(decision))
        throw std::runtime_error("決定が入力から再計算した結果と一致しません");
    return decision;
}

} // namespace

// 以下は公開APIの実装です。

std::uint64_t ChampionGateHistory::append(GateDecision decision) {
    // 読み込みと同じく、入力を再検証して同じ入力から再計算した決定と一致する時だけ追記する
    const GateInput input{decision.champion, decision.candidate, decision.thresholds, decision.policy};
    const auto issues = validate_gate_input(input);
    if (!issues.empty())
        throw std::invalid_argument("決定の入力が不正です: " + issues.front().message);
    const GateEvaluation recomputed = evaluate_champion_gate(input);
    // 差分が有限値にならない入力は、再計算の段階で問題として拒否される
    if (!recomputed.decision && !recomputed.issues.empty())
        throw std::invalid_argument("決定の再計算に失敗しました: " + recomputed.issues.front().message);
    if (!recomputed.decision ||
        serialize_champion_gate_decision(*recomputed.decision) != serialize_champion_gate_decision(decision))
        throw std::invalid_argument("決定が入力から再計算した結果と一致しません");

    // 追記専用のため、末尾へ積むだけにする
    entries_.push_back(std::move(decision));
    return static_cast<std::uint64_t>(entries_.size());
}

const std::vector<GateDecision>& ChampionGateHistory::entries() const noexcept {
    return entries_;
}

const GateDecision* ChampionGateHistory::latest() const noexcept {
    return entries_.empty() ? nullptr : &entries_.back();
}

std::string_view decision_kind_name(GateDecisionKind kind) noexcept {
    switch (kind) {
    case GateDecisionKind::promote:
        return "promote";
    case GateDecisionKind::keep_champion:
        return "keep_champion";
    case GateDecisionKind::needs_more_games:
        return "needs_more_games";
    }
    return "invalid";
}

std::string_view promotion_rule_name(PromotionRule rule) noexcept {
    switch (rule) {
    case PromotionRule::score_rate:
        return "score_rate";
    case PromotionRule::rating_margin:
        return "rating_margin";
    case PromotionRule::score_rate_and_rating_margin:
        return "score_rate_and_rating_margin";
    case PromotionRule::score_rate_or_rating_margin:
        return "score_rate_or_rating_margin";
    }
    return "invalid";
}

std::string_view metric_direction_name(MetricDirection direction) noexcept {
    switch (direction) {
    case MetricDirection::higher_is_better:
        return "higher_is_better";
    case MetricDirection::lower_is_better:
        return "lower_is_better";
    }
    return "invalid";
}

std::string_view criterion_kind_name(CriterionKind kind) noexcept {
    switch (kind) {
    case CriterionKind::champion_min_games:
        return "champion_min_games";
    case CriterionKind::candidate_min_games:
        return "candidate_min_games";
    case CriterionKind::score_rate:
        return "score_rate";
    case CriterionKind::rating_margin:
        return "rating_margin";
    case CriterionKind::safety_metric:
        return "safety_metric";
    }
    return "invalid";
}

double score_rate(const EvaluationSummary& summary) {
    // 対局数0は判定不能なので、得点率は0として扱う（対局数の下限で落ちる）
    if (summary.games == 0)
        return 0.0;
    const double points = static_cast<double>(summary.wins) + 0.5 * static_cast<double>(summary.draws);
    return points / static_cast<double>(summary.games);
}

EvaluationSummary tally_match_results(const ArtifactReference& model, const std::vector<MatchOutcome>& outcomes,
                                      double rating, const std::map<std::string, double>& metrics) {
    EvaluationSummary summary;
    summary.model = model;
    summary.rating = rating;
    summary.metrics = metrics;
    summary.games = static_cast<std::uint64_t>(outcomes.size());
    for (const auto& outcome : outcomes) {
        // 先手視点の結果を評価対象の視点へ直す
        if (outcome.result == league::GameResult::draw) {
            ++summary.draws;
            continue;
        }
        const bool black_won = outcome.result == league::GameResult::black_win;
        const bool model_won = outcome.model_played_black ? black_won : !black_won;
        if (model_won)
            ++summary.wins;
        else
            ++summary.losses;
    }
    return summary;
}

std::vector<GateIssue> validate_gate_input(const GateInput& input) {
    std::vector<GateIssue> issues;
    check_summary(issues, "champion", input.champion);
    check_summary(issues, "candidate", input.candidate);
    if (input.champion.model.id == input.candidate.model.id)
        issues.push_back({GateIssueCode::same_model, "candidate.model.id", "候補と公式が同じモデルIDです"});

    const GateThresholds& thresholds = input.thresholds;
    // 対局数の下限が0だと、対局0の候補が得点率0のまま規則次第で昇格しうるため、1以上に限る
    if (thresholds.min_games_champion == 0)
        issues.push_back(
            {GateIssueCode::out_of_range, "thresholds.min_games_champion", "公式の対局数の下限は1以上です"});
    if (thresholds.min_games_candidate == 0)
        issues.push_back(
            {GateIssueCode::out_of_range, "thresholds.min_games_candidate", "候補の対局数の下限は1以上です"});
    check_finite(issues, "thresholds.min_score_rate", thresholds.min_score_rate);
    if (std::isfinite(thresholds.min_score_rate) &&
        (thresholds.min_score_rate < 0.0 || thresholds.min_score_rate > 1.0))
        issues.push_back({GateIssueCode::out_of_range, "thresholds.min_score_rate", "得点率の下限は0以上1以下です"});
    check_finite(issues, "thresholds.min_rating_margin", thresholds.min_rating_margin);

    // 同じ指標名の規則が重なると判定が曖昧になるため拒否する
    std::set<std::string> seen;
    for (std::size_t i = 0; i < thresholds.safety_rules.size(); ++i) {
        const SafetyMetricRule& rule = thresholds.safety_rules[i];
        const std::string field = "thresholds.safety_rules[" + std::to_string(i) + "]";
        check_identifier(issues, field + ".metric", rule.metric);
        check_finite(issues, field + ".max_regression", rule.max_regression);
        if (std::isfinite(rule.max_regression) && rule.max_regression < 0.0)
            issues.push_back({GateIssueCode::out_of_range, field + ".max_regression", "許容する悪化幅は0以上です"});
        if (!seen.insert(rule.metric).second)
            issues.push_back(
                {GateIssueCode::duplicate_metric, field + ".metric", "同じ安全指標の規則が重複しています"});
    }
    return issues;
}

GateEvaluation evaluate_champion_gate(const GateInput& input) {
    GateEvaluation evaluation;
    evaluation.issues = validate_gate_input(input);
    if (!evaluation.issues.empty())
        return evaluation;

    const EvaluationSummary& champion = input.champion;
    const EvaluationSummary& candidate = input.candidate;
    const GateThresholds& thresholds = input.thresholds;
    const GatePolicy& policy = input.policy;

    GateDecision decision;
    decision.champion = champion;
    decision.candidate = candidate;
    decision.thresholds = thresholds;
    decision.policy = policy;

    // 対局数の判定
    const CriterionResult champion_games = min_games_criterion("champion_min_games", CriterionKind::champion_min_games,
                                                               champion.games, thresholds.min_games_champion);
    const CriterionResult candidate_games = min_games_criterion(
        "candidate_min_games", CriterionKind::candidate_min_games, candidate.games, thresholds.min_games_candidate);
    decision.criteria.push_back(champion_games);
    decision.criteria.push_back(candidate_games);
    decision.games_sufficient = champion_games.passed && candidate_games.passed;

    // 得点率の判定（引き分けは半分の勝ち）
    const double candidate_score = score_rate(candidate);
    CriterionResult score;
    score.name = "score_rate";
    score.kind = CriterionKind::score_rate;
    score.passed = candidate_score >= thresholds.min_score_rate;
    score.measured = candidate_score;
    score.threshold = thresholds.min_score_rate;
    score.comparison = ">=";
    score.reason = score.passed ? "得点率が下限以上" : "得点率が下限未満";
    decision.criteria.push_back(score);

    // rating差の判定（候補から公式を引いた差）
    const double margin = candidate.rating - champion.rating;
    if (!std::isfinite(margin)) {
        evaluation.issues.push_back(
            {GateIssueCode::non_finite_value, "candidate.rating", "rating差が有限値になりません"});
        return evaluation;
    }
    CriterionResult rating;
    rating.name = "rating_margin";
    rating.kind = CriterionKind::rating_margin;
    rating.passed = margin >= thresholds.min_rating_margin;
    rating.measured = margin;
    rating.threshold = thresholds.min_rating_margin;
    rating.comparison = ">=";
    rating.reason = rating.passed ? "rating差が下限以上" : "rating差が下限未満";
    decision.criteria.push_back(rating);

    // 安全指標の判定。悪化幅は良い方向に応じて符号を決め、正なら悪化を表す
    bool safety_passed = true;
    for (const SafetyMetricRule& rule : thresholds.safety_rules) {
        CriterionResult item;
        item.name = "safety:" + rule.metric;
        item.kind = CriterionKind::safety_metric;
        item.threshold = rule.max_regression;
        item.comparison = "<=";
        const auto champion_it = champion.metrics.find(rule.metric);
        const auto candidate_it = candidate.metrics.find(rule.metric);
        if (champion_it == champion.metrics.end() || candidate_it == candidate.metrics.end()) {
            // 欠落時の扱いは方針に従う
            item.passed = !policy.require_safety_metrics;
            item.reason = item.passed ? "指標の欠落を許容" : "指標が欠落";
        } else {
            const double regression = rule.direction == MetricDirection::higher_is_better
                                          ? champion_it->second - candidate_it->second
                                          : candidate_it->second - champion_it->second;
            if (!std::isfinite(regression)) {
                evaluation.issues.push_back({GateIssueCode::non_finite_value, "metrics." + rule.metric,
                                             "安全指標の悪化幅が有限値になりません"});
                return evaluation;
            }
            item.measured = regression;
            item.passed = regression <= rule.max_regression;
            item.reason = item.passed ? "悪化幅が許容内" : "悪化幅が許容を超過";
        }
        safety_passed = safety_passed && item.passed;
        decision.criteria.push_back(item);
    }
    decision.safety_passed = safety_passed;

    // 昇格条件は方針の組み合わせで決める
    const bool score_ok = score.passed;
    const bool rating_ok = rating.passed;
    bool primary = false;
    switch (policy.rule) {
    case PromotionRule::score_rate:
        primary = score_ok;
        break;
    case PromotionRule::rating_margin:
        primary = rating_ok;
        break;
    case PromotionRule::score_rate_and_rating_margin:
        primary = score_ok && rating_ok;
        break;
    case PromotionRule::score_rate_or_rating_margin:
        primary = score_ok || rating_ok;
        break;
    }
    decision.primary_passed = primary;

    // 対局数不足は最優先で「追加対局」にする。そうでなければ昇格条件と安全指標で決める
    if (!decision.games_sufficient)
        decision.decision = GateDecisionKind::needs_more_games;
    else if (primary && safety_passed)
        decision.decision = GateDecisionKind::promote;
    else
        decision.decision = GateDecisionKind::keep_champion;

    evaluation.decision = std::move(decision);
    return evaluation;
}

std::string serialize_champion_gate_decision(const GateDecision& decision) {
    if (decision.format != kChampionGateDecisionFormat || decision.version != kChampionGateDecisionVersion)
        throw std::invalid_argument("決定の形式名または版が対応外です");
    const GateInput input{decision.champion, decision.candidate, decision.thresholds, decision.policy};
    const auto issues = validate_gate_input(input);
    if (!issues.empty())
        throw std::invalid_argument("決定の入力が不正です: " + issues.front().message);
    return decision_to_json(decision);
}

GateDecision deserialize_champion_gate_decision(std::string_view json) {
    GateDecision decision = decision_from_value(parse_json_document(json));
    // 外部入力の不正（対局数0など）も読み込みで拒否し、失敗の型は runtime_error に統一する
    const auto issues =
        validate_gate_input(GateInput{decision.champion, decision.candidate, decision.thresholds, decision.policy});
    if (!issues.empty())
        throw std::runtime_error("決定の入力が不正です: " + issues.front().message);
    return decision;
}

std::string serialize_champion_gate_history(const ChampionGateHistory& history) {
    std::vector<std::string> entries;
    for (const auto& entry : history.entries())
        entries.push_back(serialize_champion_gate_decision(entry));
    return json_object({
        {"format", json_string(kChampionGateHistoryFormat)},
        {"version", std::to_string(kChampionGateHistoryVersion)},
        {"entries", json_array(entries)},
    });
}

ChampionGateHistory deserialize_champion_gate_history(std::string_view json) {
    const JsonValue root = parse_json_document(json);
    require_object(root, "history", {"format", "version", "entries"});
    if (as_string(object_field(root, "format"), "format") != kChampionGateHistoryFormat)
        throw std::runtime_error("形式名が kadoka.champion_gate_history ではありません");
    const std::uint64_t version = as_uint(object_field(root, "version"), "version");
    if (version != static_cast<std::uint64_t>(kChampionGateHistoryVersion))
        throw std::runtime_error("未対応の履歴version: " + std::to_string(version));
    ChampionGateHistory history;
    for (const auto& entry : as_array(object_field(root, "entries"), "entries")) {
        // 追記の再検証で出る invalid_argument も、外部入力の失敗として runtime_error に変換する
        try {
            history.append(decision_from_value(entry));
        } catch (const std::invalid_argument& failure) {
            throw std::runtime_error(failure.what());
        }
    }
    return history;
}

void save_champion_gate_history(const ChampionGateHistory& history, const std::filesystem::path& path) {
    // 文書の生成が失敗した時は、ファイルに触れずに例外を伝える
    const std::string json = serialize_champion_gate_history(history);
    detail::replace_file_durably(path, json);
}

ChampionGateHistory load_champion_gate_history(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("履歴ファイルを開けません: " + path.string());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad())
        throw std::runtime_error("履歴ファイルの読み込みに失敗しました: " + path.string());
    return deserialize_champion_gate_history(text);
}

namespace detail {
namespace {

// {"責務": {"write_and_sync": "一時ファイルへ全バイトを書き込み、記憶装置へ確定してから閉じる"},
// "引数": {"path": "一時ファイル", "content": "内容"}, "戻り値": ["全て成功すれば true"]}
bool write_and_sync(const std::filesystem::path& path, std::string_view content) {
#ifdef _WIN32
    const int file = ::_wopen(path.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
    const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
#endif
    if (file < 0)
        return false;
    bool ok = true;
    while (ok && !content.empty()) {
#ifdef _WIN32
        const auto chunk = static_cast<unsigned int>(std::min<std::size_t>(content.size(), 1U << 30));
        const int written = ::_write(file, content.data(), chunk);
#else
        const ssize_t written = ::write(file, content.data(), content.size());
        if (written < 0 && errno == EINTR)
            continue;
#endif
        ok = written > 0;
        if (ok)
            content.remove_prefix(static_cast<std::size_t>(written));
    }
#ifdef _WIN32
    ok = ok && ::_commit(file) == 0;
    return ::_close(file) == 0 && ok;
#else
    ok = ok && ::fsync(file) == 0;
    return ::close(file) == 0 && ok;
#endif
}

} // namespace

void replace_file_durably(const std::filesystem::path& path, std::string_view content) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    std::error_code remove_error;
    if (!write_and_sync(temporary, content)) {
        std::filesystem::remove(temporary, remove_error);
        throw std::runtime_error("一時ファイルを保存できません: " + temporary.string());
    }
    // 同じフォルダ内の rename で置き換え、途中で壊れた文書を残さない
    std::error_code rename_error;
    std::filesystem::rename(temporary, path, rename_error);
    if (rename_error) {
        std::filesystem::remove(temporary, remove_error);
        throw std::runtime_error("ファイルを置き換えできません: " + path.string());
    }
#ifndef _WIN32
    // rename の記録を確定する。置き換えは完了しているため、失敗は呼び出し元へ伝えない
    const std::filesystem::path parent = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
    const int directory = ::open(parent.c_str(), O_RDONLY | O_CLOEXEC);
    if (directory >= 0) {
        (void)::fsync(directory);
        (void)::close(directory);
    }
#endif
}

} // namespace detail

} // namespace kadoka::best
