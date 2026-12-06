#include "kadoka/best/champion_gate.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::best {
namespace {

// JSON構築で使う「キーと描画済みの値」の組です。
using JsonFields = std::vector<std::pair<std::string, std::string>>;

// 入れ子の深さの上限です。過度な再帰によるスタック枯渇を防ぎます。
constexpr std::size_t kMaxJsonDepth = 64;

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
  "責務": {
    "JsonParser": "厳格なJSON構文を再帰下降で読み取り、JsonValueを作る"
  },
  "フィールド": {
    "text_": "入力全体 / pos_: 現在の読み取り位置"
  }
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": {
        "JsonParser": "読み取る文字列を受け取る"
      },
      "引数": {
        "text": "読み取るJSON文字列（呼び出し中は生存していること）"
      }
    }
    */
    explicit JsonParser(std::string_view text) : text_(text) {}

    /*
    {
      "責務": {
        "parse_document": "文書全体を1つのJSON値として読み取り、末尾の余分な文字を拒否する"
      },
      "戻り値": [
        "読み取ったJSON値"
      ],
      "エラー": {
        "std": ":runtime_error: JSON構文の不正"
      },
      "処理": [
        "1: 空白を読み飛ばして値を読む",
        "2: 末尾に文字が残っていれば拒否する"
      ]
    }
    */
    JsonValue parse_document() {
        skip_whitespace();
        JsonValue value = parse_value(0);
        skip_whitespace();
        if (pos_ != text_.size())
            fail("末尾に余分な文字があります");
        return value;
    }

  private:
    /*
    {
      "責務": {
        "fail": "位置付きのJSON構文エラーを送出する"
      },
      "引数": {
        "message": "失敗理由"
      },
      "エラー": {
        "std": ":runtime_error: 常に送出する"
      }
    }
    */
    [[noreturn]] void fail(const std::string& message) const {
        throw std::runtime_error("JSON構文エラー: " + message + "（位置 " + std::to_string(pos_) + "）");
    }

    /*
    {
      "責務": {
        "skip_whitespace": "JSONの空白文字（空白・タブ・改行・復帰）を読み飛ばす"
      },
      "副作用": [
        "pos_を進める"
      ]
    }
    */
    void skip_whitespace() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r'))
            ++pos_;
    }

    /*
    {
      "責務": {
        "parse_value": "先頭文字から値の種類を判定して読み取る"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": [
        "読み取ったJSON値"
      ],
      "エラー": {
        "std": ":runtime_error: 深すぎる入れ子・想定外の文字"
      },
      "処理": [
        "1: 深さの上限を確認する",
        "2: 先頭文字で値の種類を選ぶ"
      ]
    }
    */
    JsonValue parse_value(std::size_t depth) {
        if (depth > kMaxJsonDepth)
            fail("入れ子が深すぎます");
        if (pos_ >= text_.size())
            fail("値がありません");
        const char c = text_[pos_];
        if (c == '{')
            return parse_object(depth);
        if (c == '[')
            return parse_array(depth);
        if (c == '"') {
            JsonValue value;
            value.kind = JsonValue::Kind::string;
            value.text = parse_string();
            return value;
        }
        if (c == 't')
            return parse_literal("true", JsonValue::Kind::boolean, true);
        if (c == 'f')
            return parse_literal("false", JsonValue::Kind::boolean, false);
        if (c == 'n')
            return parse_literal("null", JsonValue::Kind::null_value, false);
        if (c == '-' || (c >= '0' && c <= '9'))
            return parse_number();
        fail("予期しない文字です");
    }

    /*
    {
      "責務": {
        "parse_literal": "true・false・nullの固定語を読み取る"
      },
      "引数": {
        "word": "期待する語",
        "kind": "値の種類",
        "boolean": "真偽値"
      },
      "戻り値": [
        "読み取った値"
      ],
      "エラー": {
        "std": ":runtime_error: 語が一致しない"
      }
    }
    */
    JsonValue parse_literal(std::string_view word, JsonValue::Kind kind, bool boolean) {
        if (text_.substr(pos_, word.size()) != word)
            fail("不正な語です");
        pos_ += word.size();
        JsonValue value;
        value.kind = kind;
        value.boolean = boolean;
        return value;
    }

    /*
    {
      "責務": {
        "parse_number": "JSON数値の文法に従って数値の原文を読み取る"
      },
      "戻り値": [
        "数値のJsonValue（textに原文を保持）"
      ],
      "エラー": {
        "std": ":runtime_error: 数値の文法に合わない"
      },
      "処理": [
        "1: 符号と整数部を読む",
        "2: 小数部と指数部を任意に読む",
        "3: 原文を保持する"
      ]
    }
    */
    JsonValue parse_number() {
        const std::size_t start = pos_;
        if (text_[pos_] == '-')
            ++pos_;
        if (!digit_at(pos_))
            fail("数値の桁がありません");
        // RFC 8259 では整数部の先頭ゼロの後に数字を続けられない（例: 01 は不正）
        if (text_[pos_] == '0' && digit_at(pos_ + 1))
            fail("先頭に0を付けた数値は不正です");
        while (digit_at(pos_))
            ++pos_;
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (!digit_at(pos_))
                fail("小数部の桁がありません");
            while (digit_at(pos_))
                ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-'))
                ++pos_;
            if (!digit_at(pos_))
                fail("指数部の桁がありません");
            while (digit_at(pos_))
                ++pos_;
        }
        JsonValue value;
        value.kind = JsonValue::Kind::number;
        value.text = std::string(text_.substr(start, pos_ - start));
        return value;
    }

    /*
    {
      "責務": {
        "digit_at": "指定位置が10進数字かを判定する"
      },
      "引数": {
        "position": "判定する位置"
      },
      "戻り値": [
        "数字ならtrue、範囲外ならfalse"
      ]
    }
    */
    [[nodiscard]] bool digit_at(std::size_t position) const noexcept {
        return position < text_.size() && text_[position] >= '0' && text_[position] <= '9';
    }

    /*
    {
      "責務": {
        "parse_string": "JSON文字列を読み取り、エスケープを解決してUTF-8で返す"
      },
      "戻り値": [
        "解決後の文字列"
      ],
      "エラー": {
        "std": ":runtime_error: 閉じ引用符の欠落・制御文字・不正なエスケープ・不正なUTF-8"
      },
      "処理": [
        "1: 通常文字と制御文字を判定する",
        "2: エスケープを1文字ずつ解決する",
        "3: 結果のUTF-8を検査する"
      ]
    }
    */
    std::string parse_string() {
        ++pos_; // 開きの引用符を読み飛ばす
        std::string out;
        while (true) {
            if (pos_ >= text_.size())
                fail("文字列が閉じられていません");
            const char c = text_[pos_];
            if (c == '"') {
                ++pos_;
                break;
            }
            if (static_cast<unsigned char>(c) < 0x20)
                fail("文字列内の制御文字です");
            if (c != '\\') {
                out += c;
                ++pos_;
                continue;
            }
            ++pos_;
            if (pos_ >= text_.size())
                fail("エスケープが途中で終わっています");
            const char esc = text_[pos_++];
            switch (esc) {
            case '"':
                out += '"';
                break;
            case '\\':
                out += '\\';
                break;
            case '/':
                out += '/';
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u':
                append_unicode_escape(out);
                break;
            default:
                fail("不正なエスケープです");
            }
        }
        if (!is_valid_utf8(out))
            fail("文字列が不正なUTF-8です");
        return out;
    }

    /*
    {
      "責務": {
        "append_unicode_escape": "\\uXXXX の4桁を読み、UTF-8として out へ追加する"
      },
      "引数": {
        "out": "追加先の文字列"
      },
      "エラー": {
        "std": ":runtime_error: 16進4桁でない・サロゲート"
      },
      "処理": [
        "1: 16進4桁を読む",
        "2: サロゲートを拒否する",
        "3: 範囲に応じて1〜3バイトで符号化する"
      ]
    }
    */
    void append_unicode_escape(std::string& out) {
        if (pos_ + 4 > text_.size())
            fail("\\uの桁が不足しています");
        std::uint32_t code = 0;
        for (int i = 0; i < 4; ++i) {
            const char h = text_[pos_++];
            std::uint32_t digit = 0;
            if (h >= '0' && h <= '9')
                digit = static_cast<std::uint32_t>(h - '0');
            else if (h >= 'a' && h <= 'f')
                digit = static_cast<std::uint32_t>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F')
                digit = static_cast<std::uint32_t>(h - 'A' + 10);
            else
                fail("\\uの16進数字が不正です");
            code = code * 16 + digit;
        }
        if (code >= 0xD800 && code <= 0xDFFF)
            fail("サロゲートは未対応です");
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    /*
    {
      "責務": {
        "parse_array": "配列を読み取る"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": [
        "配列のJsonValue"
      ],
      "エラー": {
        "std": ":runtime_error: 区切り・閉じ括弧の欠落"
      }
    }
    */
    JsonValue parse_array(std::size_t depth) {
        ++pos_; // 開きの角括弧
        JsonValue value;
        value.kind = JsonValue::Kind::array;
        skip_whitespace();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            skip_whitespace();
            value.items.push_back(parse_value(depth + 1));
            skip_whitespace();
            if (pos_ >= text_.size())
                fail("配列が閉じられていません");
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                return value;
            }
            fail("配列の区切りが不正です");
        }
    }

    /*
    {
      "責務": {
        "parse_object": "オブジェクトを読み取り、重複キーを拒否する"
      },
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": [
        "オブジェクトのJsonValue"
      ],
      "エラー": {
        "std": ":runtime_error: キー・コロン・区切りの不正、重複キー"
      }
    }
    */
    JsonValue parse_object(std::size_t depth) {
        ++pos_; // 開きの波括弧
        JsonValue value;
        value.kind = JsonValue::Kind::object;
        skip_whitespace();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            return value;
        }
        while (true) {
            skip_whitespace();
            if (pos_ >= text_.size() || text_[pos_] != '"')
                fail("オブジェクトのキーが文字列ではありません");
            std::string key = parse_string();
            for (const auto& existing : value.keys) {
                if (existing == key)
                    fail("重複したキーです: " + key);
            }
            skip_whitespace();
            if (pos_ >= text_.size() || text_[pos_] != ':')
                fail("コロンがありません");
            ++pos_;
            skip_whitespace();
            value.keys.push_back(std::move(key));
            value.values.push_back(parse_value(depth + 1));
            skip_whitespace();
            if (pos_ >= text_.size())
                fail("オブジェクトが閉じられていません");
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                return value;
            }
            fail("オブジェクトの区切りが不正です");
        }
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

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
    GateDecision decision = decision_from_value(JsonParser(json).parse_document());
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
    const JsonValue root = JsonParser(json).parse_document();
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

} // namespace kadoka::best
