#include "kadoka/dataset/dataset_recipe_resolver.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace kadoka::dataset {
namespace {

/* { "責務": { "is_positive_finite": "値が有限かつ0より大きいかを判定する" }, "戻り値": { "result": "有限かつ正ならtrue"
 } } */
bool is_positive_finite(double value) noexcept {
    // NaNは比較が常に偽になるため有限性の判定と併用する
    return std::isfinite(value) && value > 0.0;
}

/* { "責務": { "sum_weights": "エントリ列の重みを先頭から順に加算する" }, "処理":
 ["順序を固定し直列化と読み戻しの合計を一致させる"] } */
double sum_weights(const std::vector<ResolvedDatasetEntry>& entries) {
    double total = 0.0;
    for (const auto& entry : entries) {
        total += entry.weight;
    }
    return total;
}

/*
{
  "責務": {
    "validate_plan": "解決済み計画の版・値・並び順・合計を検証する"
  },
  "処理": [
    "版が1であることを確認する",
    "エントリが空でなく、識別子と重みと正規化重みが妥当か確認する",
    "dataset_idが昇順で重複しないことを確認する",
    "合計件数と合計重みをエントリから再計算した値と照合する",
    "正規化重みが weight / total_weight と誤差1e-9以内で一致し、合計が1になることを確認する"
  ],
  "引数": {
    "plan": "検証する計画"
  },
  "エラー": {
    "不整合": "std::invalid_argumentを送出する"
  }
}
*/
void validate_plan(const ResolvedDatasetPlan& plan) {
    if (plan.schema_version != kResolvedPlanSchemaVersion) {
        throw std::invalid_argument("未対応の計画versionです");
    }
    if (plan.entries.empty()) {
        throw std::invalid_argument("計画のentriesが空です");
    }
    std::uint64_t total_records = 0;
    for (std::size_t i = 0; i < plan.entries.size(); ++i) {
        const auto& entry = plan.entries[i];
        if (entry.dataset_id.empty() || entry.digest.empty()) {
            throw std::invalid_argument("dataset_idとdigestは空にできません");
        }
        if (!is_positive_finite(entry.weight)) {
            throw std::invalid_argument("重みは有限かつ正である必要があります");
        }
        if (!std::isfinite(entry.normalized_weight) || entry.normalized_weight < 0.0 || entry.normalized_weight > 1.0) {
            throw std::invalid_argument("正規化重みは0以上1以下である必要があります");
        }
        // 昇順かつ重複なしであることを確認する
        if (i > 0 && !(plan.entries[i - 1].dataset_id < entry.dataset_id)) {
            throw std::invalid_argument("entriesはdataset_idの昇順で重複があってはいけません");
        }
        if (entry.record_count > std::numeric_limits<std::uint64_t>::max() - total_records) {
            throw std::invalid_argument("合計件数がオーバーフローしています");
        }
        total_records += entry.record_count;
    }
    if (total_records != plan.total_record_count) {
        throw std::invalid_argument("total_record_countがentriesの合計と一致しません");
    }
    if (sum_weights(plan.entries) != plan.total_weight) {
        throw std::invalid_argument("total_weightがentriesの合計と一致しません");
    }

    // 正規化重みは weight / total_weight と一致し、全体の合計が1になる必要がある。
    // 改ざんされた重みを通さないため、各値を再計算して許容誤差1e-9で照合する
    constexpr double kNormalizedWeightTolerance = 1e-9;
    double normalized_sum = 0.0;
    for (const auto& entry : plan.entries) {
        const double expected = entry.weight / plan.total_weight;
        if (!(std::fabs(entry.normalized_weight - expected) <= kNormalizedWeightTolerance)) {
            throw std::invalid_argument("正規化重みがweight/total_weightと一致しません");
        }
        normalized_sum += entry.normalized_weight;
    }
    if (!(std::fabs(normalized_sum - 1.0) <= kNormalizedWeightTolerance)) {
        throw std::invalid_argument("正規化重みの合計が1になりません");
    }
}

/* { "責務": { "json_quote": "文字列をJSONの文字列リテラルに変換する" }, "処理":
 ["二重引用符と反斜線と制御文字を退避する"] } */
std::string json_quote(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (byte < 0x20) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned int>(byte));
            out += buf;
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

/*
{
  "責務": {
    "format_double": "実数を読み戻しで同じ値になる十進表記にする"
  },
  "処理": [
    "17桁の有効数字で書式化する"
  ]
}
*/
std::string format_double(double value) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.17g", value);
    return std::string(buf);
}

/*
{
  "責務": {
    "JsonValue": "解析済みJSONの1値を保持する"
  },
  "フィールド": {
    "kind": "値の種類",
    "boolean": "真偽値",
    "text": "文字列値、または数値の元の表記",
    "items": "配列の要素",
    "keys": "オブジェクトのキー。valuesと同じ位置に対応する",
    "values": "オブジェクトの値"
  }
}
*/
struct JsonValue {
    enum class Kind : std::uint8_t { null_value, boolean, number, string, array, object };
    Kind kind{Kind::null_value};
    bool boolean{false};
    std::string text;
    std::vector<JsonValue> items;
    std::vector<std::string> keys;
    std::vector<JsonValue> values;
};

/*
{
  "責務": {
    "JsonParser": "読み込むJSON文字列を厳格に解析する"
  },
  "処理": [
    "オブジェクト・配列・文字列・数値・真偽値・nullを解析する",
    "重複キー、末尾の余分な文字、深すぎるネストを拒否する"
  ],
  "フィールド": {
    "text_": "解析対象の文字列",
    "pos_": "現在の読み取り位置"
  }
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": {
        "JsonParser": "解析対象を受け取る"
      },
      "引数": {
        "text": "解析するJSON文字列"
      }
    }
    */
    explicit JsonParser(std::string_view text) : text_(text) {}

    /*
    {
      "責務": {
        "parse_document": "文書全体を1つのJSON値として解析する"
      },
      "戻り値": {
        "value": "解析したJSON値"
      },
      "エラー": {
        "構文エラー": "std::invalid_argumentを送出する"
      }
    }
    */
    JsonValue parse_document() {
        skip_ws();
        JsonValue value = parse_value(0);
        skip_ws();
        if (pos_ != text_.size()) {
            fail("末尾に余分な文字があります");
        }
        return value;
    }

  private:
    static constexpr std::size_t kMaxDepth = 32;

    /* { "責務": { "parse_value": "次の位置のJSON値を先頭文字で振り分けて解析する" }, "引数": { "depth":
     "現在のネストの深さ" } } */
    JsonValue parse_value(std::size_t depth) {
        if (depth > kMaxDepth) {
            fail("ネストが深すぎます");
        }
        if (pos_ >= text_.size()) {
            fail("値が途中で終わっています");
        }
        const char c = text_[pos_];
        if (c == '{') {
            return parse_object(depth);
        }
        if (c == '[') {
            return parse_array(depth);
        }
        if (c == '"') {
            JsonValue value;
            value.kind = JsonValue::Kind::string;
            value.text = parse_string();
            return value;
        }
        if (c == 't') {
            return parse_literal("true", JsonValue::Kind::boolean, true);
        }
        if (c == 'f') {
            return parse_literal("false", JsonValue::Kind::boolean, false);
        }
        if (c == 'n') {
            return parse_literal("null", JsonValue::Kind::null_value, false);
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parse_number();
        }
        fail("値の先頭文字が不正です");
    }

    /* { "責務": { "parse_object": "オブジェクトを解析し重複キーを拒否する" }, "引数": { "depth": "現在のネストの深さ" }
     } */
    JsonValue parse_object(std::size_t depth) {
        JsonValue value;
        value.kind = JsonValue::Kind::object;
        ++pos_; // '{' を読み飛ばす
        skip_ws();
        if (peek() == '}') {
            ++pos_;
            return value;
        }
        while (true) {
            skip_ws();
            if (peek() != '"') {
                fail("オブジェクトのキーは文字列である必要があります");
            }
            std::string key = parse_string();
            if (std::find(value.keys.begin(), value.keys.end(), key) != value.keys.end()) {
                fail("重複したキーがあります");
            }
            skip_ws();
            if (peek() != ':') {
                fail("キーの後に:がありません");
            }
            ++pos_;
            skip_ws();
            value.values.push_back(parse_value(depth + 1));
            value.keys.push_back(std::move(key));
            skip_ws();
            if (peek() == ',') {
                ++pos_;
            } else if (peek() == '}') {
                ++pos_;
                return value;
            } else {
                fail("オブジェクトの区切りが不正です");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_array": "配列を解析する"
      },
      "引数": {
        "depth": "現在のネストの深さ"
      }
    }
    */
    JsonValue parse_array(std::size_t depth) {
        JsonValue value;
        value.kind = JsonValue::Kind::array;
        ++pos_; // '[' を読み飛ばす
        skip_ws();
        if (peek() == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            skip_ws();
            value.items.push_back(parse_value(depth + 1));
            skip_ws();
            if (peek() == ',') {
                ++pos_;
            } else if (peek() == ']') {
                ++pos_;
                return value;
            } else {
                fail("配列の区切りが不正です");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_string": "二重引用符で囲まれた文字列を解析しUTF-8で返す"
      },
      "処理": [
        "制御文字を拒否する",
        "エスケープを解釈する",
        "\\uはBMPのみ受け付けサロゲートは拒否する"
      ],
      "戻り値": {
        "text": "解析した文字列"
      },
      "エラー": {
        "不正な文字列": "std::invalid_argumentを送出する"
      }
    }
    */
    std::string parse_string() {
        ++pos_; // 開きの二重引用符を読み飛ばす
        std::string out;
        while (true) {
            if (pos_ >= text_.size()) {
                fail("文字列が閉じられていません");
            }
            const char c = text_[pos_++];
            if (c == '"') {
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                fail("文字列に制御文字があります");
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            const char esc = peek();
            if (esc == '\0') {
                fail("エスケープが途中で終わっています");
            }
            ++pos_;
            switch (esc) {
            case '"':
            case '\\':
            case '/':
                out.push_back(esc);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                const std::uint32_t code = parse_hex4();
                if (code >= 0x80) {
                    fail("\\u のエスケープは ASCII の範囲だけを受け付けます");
                }
                append_utf8(out, code);
                break;
            }
            default:
                fail("未知のエスケープです");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_hex4": "\\uに続く16進4桁を数値にする"
      },
      "戻り値": {
        "code": "コードポイント"
      }
    }
    */
    std::uint32_t parse_hex4() {
        if (pos_ + 4 > text_.size()) {
            fail("\\uの後の16進数が不足しています");
        }
        std::uint32_t code = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            std::uint32_t digit = 0;
            if (c >= '0' && c <= '9') {
                digit = static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<std::uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<std::uint32_t>(c - 'A' + 10);
            } else {
                fail("\\uの後に16進以外の文字があります");
            }
            code = code * 16 + digit;
        }
        return code;
    }

    /* { "責務": { "append_utf8": "BMPのコードポイントをUTF-8にして追加する" }, "副作用": { "out":
     "UTF-8のバイト列を追加する" } } */
    static void append_utf8(std::string& out, std::uint32_t code) {
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }

    /* { "責務": { "parse_number": "JSONの数値文法に従う文字列を切り出し元の表記を保持する" }, "エラー": { "文法違反":
     "std::invalid_argumentを送出する" } } */
    JsonValue parse_number() {
        const std::size_t start = pos_;
        if (peek() == '-') {
            ++pos_;
        }
        // RFC 8259 では先頭ゼロの後に数字が続く整数を受け付けない（例: 01、-01）
        if (peek() == '0' && pos_ + 1 < text_.size() && text_[pos_ + 1] >= '0' && text_[pos_ + 1] <= '9') {
            fail("先頭に0を付けた数値は不正です");
        }
        if (!consume_digits()) {
            fail("数値の桁がありません");
        }
        if (peek() == '.') {
            ++pos_;
            if (!consume_digits()) {
                fail("小数点の後に桁がありません");
            }
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-') {
                ++pos_;
            }
            if (!consume_digits()) {
                fail("指数部に桁がありません");
            }
        }
        JsonValue value;
        value.kind = JsonValue::Kind::number;
        value.text = std::string(text_.substr(start, pos_ - start));
        return value;
    }

    /*
    {
      "責務": {
        "consume_digits": "10進の桁を1つ以上読み進める"
      },
      "戻り値": {
        "found": "1桁以上読めたらtrue"
      }
    }
    */
    bool consume_digits() {
        const std::size_t start = pos_;
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
            ++pos_;
        }
        return pos_ > start;
    }

    /* { "責務": { "parse_literal": "true、false、nullのいずれかを読む" }, "引数": { "word": "期待する語", "kind":
     "値の種類", "boolean": "真偽値" } } */
    JsonValue parse_literal(std::string_view word, JsonValue::Kind kind, bool boolean) {
        if (text_.substr(pos_, word.size()) != word) {
            fail("未知のリテラルです");
        }
        pos_ += word.size();
        JsonValue value;
        value.kind = kind;
        value.boolean = boolean;
        return value;
    }

    /* { "責務": { "peek": "現在位置の文字を返す。末尾では終端記号を返す" }, "戻り値": { "c":
     "現在の文字、末尾なら'\\0'" } } */
    char peek() const noexcept {
        return pos_ < text_.size() ? text_[pos_] : '\0';
    }

    /*
    {
      "責務": {
        "skip_ws": "JSONの空白文字を読み飛ばす"
      },
      "副作用": {
        "pos_": "空白の分だけ進める"
      }
    }
    */
    void skip_ws() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\r' || text_[pos_] == '\n')) {
            ++pos_;
        }
    }

    /*
    {
      "責務": {
        "fail": "位置付きの構文エラーを送出する"
      },
      "エラー": {
        "常に": "std::invalid_argumentを送出する"
      }
    }
    */
    [[noreturn]] void fail(const char* message) const {
        throw std::invalid_argument(std::string("JSON解析エラー: ") + message + " 位置=" + std::to_string(pos_));
    }

    std::string_view text_;
    std::size_t pos_{0};
};

/* { "責務": { "required_member": "オブジェクトから必須キーの値を取り出す" }, "エラー": { "キーが無い":
 "std::invalid_argumentを送出する" } } */
const JsonValue& required_member(const JsonValue& object, std::string_view key) {
    for (std::size_t i = 0; i < object.keys.size(); ++i) {
        if (object.keys[i] == key) {
            return object.values[i];
        }
    }
    throw std::invalid_argument("必須キーがありません: " + std::string(key));
}

/* { "責務": { "expect_object": "値がオブジェクトで、許可外のキーが無いことを確認する" }, "エラー": {
 "型違い・未知のキー": "std::invalid_argumentを送出する" } } */
void expect_object(const JsonValue& value, std::initializer_list<std::string_view> allowed) {
    if (value.kind != JsonValue::Kind::object) {
        throw std::invalid_argument("オブジェクトである必要があります");
    }
    for (const auto& key : value.keys) {
        if (std::find(allowed.begin(), allowed.end(), std::string_view(key)) == allowed.end()) {
            throw std::invalid_argument("未知のキーです: " + key);
        }
    }
}

/* { "責務": { "as_string": "JSON値が文字列であることを確認して取り出す" }, "エラー": { "型違い":
 "std::invalid_argumentを送出する" } } */
const std::string& as_string(const JsonValue& value, std::string_view name) {
    if (value.kind != JsonValue::Kind::string) {
        throw std::invalid_argument(std::string(name) + "は文字列である必要があります");
    }
    return value.text;
}

/* { "責務": { "as_uint64": "JSON数値を非負の整数として完全に読む" }, "エラー": { "整数でない・範囲外":
 "std::invalid_argumentを送出する" } } */
std::uint64_t as_uint64(const JsonValue& value, std::string_view name) {
    std::uint64_t number = 0;
    const char* first = value.text.data();
    const char* last = first + value.text.size();
    if (value.kind != JsonValue::Kind::number) {
        throw std::invalid_argument(std::string(name) + "は数値である必要があります");
    }
    const auto result = std::from_chars(first, last, number);
    if (result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument(std::string(name) + "は非負の整数である必要があります");
    }
    return number;
}

/* { "責務": { "as_double": "JSON数値を有限の実数として完全に読む" }, "エラー": { "範囲外・型違い":
 "std::invalid_argumentを送出する" } } */
double as_double(const JsonValue& value, std::string_view name) {
    double number = 0.0;
    const char* first = value.text.data();
    const char* last = first + value.text.size();
    if (value.kind != JsonValue::Kind::number) {
        throw std::invalid_argument(std::string(name) + "は数値である必要があります");
    }
    const auto result = std::from_chars(first, last, number);
    if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(number)) {
        throw std::invalid_argument(std::string(name) + "は有限の実数である必要があります");
    }
    return number;
}

} // namespace

std::string_view dataset_role_name(DatasetRole role) noexcept {
    switch (role) {
    case DatasetRole::training:
        return "training";
    case DatasetRole::validation:
        return "validation";
    case DatasetRole::benchmark:
        return "benchmark";
    case DatasetRole::league_eval:
        return "league_eval";
    }
    return "unknown";
}

std::optional<DatasetRole> parse_dataset_role(std::string_view name) noexcept {
    // 大文字小文字や前後の空白は別名として扱わない
    if (name == "training") {
        return DatasetRole::training;
    }
    if (name == "validation") {
        return DatasetRole::validation;
    }
    if (name == "benchmark") {
        return DatasetRole::benchmark;
    }
    if (name == "league_eval") {
        return DatasetRole::league_eval;
    }
    return std::nullopt;
}

std::string_view dataset_resolve_error_name(DatasetResolveErrorCode code) noexcept {
    switch (code) {
    case DatasetResolveErrorCode::empty_recipe:
        return "empty_recipe";
    case DatasetResolveErrorCode::invalid_identifier:
        return "invalid_identifier";
    case DatasetResolveErrorCode::missing_source:
        return "missing_source";
    case DatasetResolveErrorCode::role_mismatch:
        return "role_mismatch";
    case DatasetResolveErrorCode::invalid_weight:
        return "invalid_weight";
    case DatasetResolveErrorCode::invalid_weight_sum:
        return "invalid_weight_sum";
    case DatasetResolveErrorCode::duplicate_source:
        return "duplicate_source";
    case DatasetResolveErrorCode::digest_mismatch:
        return "digest_mismatch";
    case DatasetResolveErrorCode::digest_unpinned:
        return "digest_unpinned";
    case DatasetResolveErrorCode::filter_rejected:
        return "filter_rejected";
    case DatasetResolveErrorCode::duplicate_catalog_entry:
        return "duplicate_catalog_entry";
    case DatasetResolveErrorCode::record_count_overflow:
        return "record_count_overflow";
    }
    return "unknown";
}

DatasetResolveResult resolve_dataset_recipe(const DatasetRecipe& recipe, std::span<const DatasetCatalogEntry> catalog) {
    std::vector<DatasetResolveError> errors;
    const auto add_error = [&errors](DatasetResolveErrorCode code, const std::string& id, const char* message) {
        errors.push_back(DatasetResolveError{code, id, message});
    };

    if (recipe.sources.empty()) {
        add_error(DatasetResolveErrorCode::empty_recipe, "", "sourcesが空です");
    }

    // poolを識別子で索引化する。空の識別子と重複は解決対象から外す
    std::map<std::string, const DatasetCatalogEntry*> index;
    std::set<std::string> ambiguous;
    for (const auto& entry : catalog) {
        if (entry.dataset_id.empty() || entry.digest.empty()) {
            add_error(DatasetResolveErrorCode::invalid_identifier, entry.dataset_id,
                      "poolのdataset_idとdigestは空にできません");
            continue;
        }
        if (index.contains(entry.dataset_id)) {
            // 同じIDの実体がどれか決められないため、一度だけ報告する
            if (ambiguous.insert(entry.dataset_id).second) {
                add_error(DatasetResolveErrorCode::duplicate_catalog_entry, entry.dataset_id,
                          "poolに同じdataset_idが複数あります");
            }
            continue;
        }
        index.emplace(entry.dataset_id, &entry);
    }
    for (const auto& id : ambiguous) {
        index.erase(id);
    }

    // dataset_idで並べ、同じIDの塊を見つける。入力順に依存しないための処理
    std::vector<const DatasetRecipeSource*> sorted;
    sorted.reserve(recipe.sources.size());
    for (const auto& source : recipe.sources) {
        sorted.push_back(&source);
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const DatasetRecipeSource* lhs, const DatasetRecipeSource* rhs) {
        return lhs->dataset_id < rhs->dataset_id;
    });

    // 重複していない宣言だけを代表として残す
    std::vector<const DatasetRecipeSource*> representatives;
    for (std::size_t begin = 0; begin < sorted.size();) {
        std::size_t end = begin + 1;
        while (end < sorted.size() && sorted[end]->dataset_id == sorted[begin]->dataset_id) {
            ++end;
        }
        const DatasetRecipeSource* first = sorted[begin];
        if (first->dataset_id.empty()) {
            add_error(DatasetResolveErrorCode::invalid_identifier, "", "recipeのdataset_idは空にできません");
        } else if (end - begin > 1) {
            add_error(DatasetResolveErrorCode::duplicate_source, first->dataset_id,
                      "同じdataset_idが複数回宣言されています");
        } else {
            representatives.push_back(first);
        }
        begin = end;
    }

    // 重みを検査する。1件でも不正なら合計の検査は行わない
    bool weights_valid = true;
    for (const auto* source : representatives) {
        if (!is_positive_finite(source->weight)) {
            add_error(DatasetResolveErrorCode::invalid_weight, source->dataset_id,
                      "重みは有限かつ正である必要があります");
            weights_valid = false;
        }
    }
    if (weights_valid && !representatives.empty()) {
        double sum = 0.0;
        for (const auto* source : representatives) {
            sum += source->weight;
        }
        if (!std::isfinite(sum) || !(sum > 0.0)) {
            add_error(DatasetResolveErrorCode::invalid_weight_sum, "", "重み合計は有限かつ正である必要があります");
        }
    }

    // 用途・固定digest・件数範囲・poolの有無を順に照合する
    std::vector<ResolvedDatasetEntry> entries;
    entries.reserve(representatives.size());
    for (const auto* source : representatives) {
        const std::string& id = source->dataset_id;
        if (!is_positive_finite(source->weight)) {
            continue; // 重みの誤りは上で報告済み
        }
        if (source->role != recipe.split_policy.role) {
            add_error(DatasetResolveErrorCode::role_mismatch, id, "recipeの用途が分割方針と一致しません");
        }
        if (recipe.split_policy.require_pinned_digest && source->expected_digest.empty()) {
            add_error(DatasetResolveErrorCode::digest_unpinned, id, "分割方針によりdigestの固定が必要です");
        }
        if (ambiguous.contains(id)) {
            continue; // poolの重複は上で報告済み
        }
        const auto found = index.find(id);
        if (found == index.end()) {
            add_error(DatasetResolveErrorCode::missing_source, id, "poolに存在しません");
            continue;
        }
        const DatasetCatalogEntry& entry = *found->second;
        const std::size_t before = errors.size();
        if (entry.role != source->role) {
            add_error(DatasetResolveErrorCode::role_mismatch, id, "poolの用途がrecipeの用途と一致しません");
        }
        if (!source->expected_digest.empty() && entry.digest != source->expected_digest) {
            add_error(DatasetResolveErrorCode::digest_mismatch, id, "固定digestとpoolのdigestが一致しません");
        }
        const auto& filter = source->filter;
        const bool bad_range = filter.max_record_count != 0 && filter.min_record_count > filter.max_record_count;
        const bool out_of_range = entry.record_count < filter.min_record_count ||
                                  (filter.max_record_count != 0 && entry.record_count > filter.max_record_count);
        if (bad_range) {
            add_error(DatasetResolveErrorCode::filter_rejected, id, "件数範囲の最小値が最大値を超えています");
        } else if (out_of_range) {
            add_error(DatasetResolveErrorCode::filter_rejected, id, "件数が採用範囲の外にあります");
        }
        // この宣言に新しいエラーが無ければ採用する
        if (errors.size() == before) {
            entries.push_back(
                ResolvedDatasetEntry{id, entry.digest, entry.role, entry.record_count, source->weight, 0.0});
        }
    }

    // 合計件数をオーバーフロー検査付きで求める
    std::uint64_t total_records = 0;
    for (const auto& entry : entries) {
        if (entry.record_count > std::numeric_limits<std::uint64_t>::max() - total_records) {
            add_error(DatasetResolveErrorCode::record_count_overflow, "", "合計件数がオーバーフローしています");
            break;
        }
        total_records += entry.record_count;
    }

    // エラーを dataset_id と種別の順に並べ、結果を決定的にする
    std::stable_sort(errors.begin(), errors.end(), [](const DatasetResolveError& lhs, const DatasetResolveError& rhs) {
        if (lhs.dataset_id != rhs.dataset_id) {
            return lhs.dataset_id < rhs.dataset_id;
        }
        return lhs.code < rhs.code;
    });

    DatasetResolveResult result;
    if (errors.empty()) {
        ResolvedDatasetPlan plan;
        plan.schema_version = kResolvedPlanSchemaVersion;
        plan.entries = std::move(entries);
        plan.total_record_count = total_records;
        plan.total_weight = sum_weights(plan.entries);
        // 合計は検査済みで有限かつ正なので、そのまま割って正規化する
        for (auto& entry : plan.entries) {
            entry.normalized_weight = entry.weight / plan.total_weight;
        }
        result.plan = std::move(plan);
    }
    result.errors = std::move(errors);
    return result;
}

std::string serialize_dataset_resolved_plan(const ResolvedDatasetPlan& plan) {
    validate_plan(plan);

    // キー順を固定して組み立てる。読み戻し側の検証と対になる形
    std::string out = "{\"schema\":" + json_quote(kResolvedPlanSchemaName);
    out += ",\"version\":" + std::to_string(kResolvedPlanSchemaVersion);
    out += ",\"total_record_count\":" + std::to_string(plan.total_record_count);
    out += ",\"total_weight\":" + format_double(plan.total_weight);
    out += ",\"entries\":[";
    for (std::size_t i = 0; i < plan.entries.size(); ++i) {
        const auto& entry = plan.entries[i];
        if (i > 0) {
            out += ',';
        }
        out += "{\"dataset_id\":" + json_quote(entry.dataset_id);
        out += ",\"digest\":" + json_quote(entry.digest);
        out += ",\"role\":" + json_quote(dataset_role_name(entry.role));
        out += ",\"record_count\":" + std::to_string(entry.record_count);
        out += ",\"weight\":" + format_double(entry.weight);
        out += ",\"normalized_weight\":" + format_double(entry.normalized_weight);
        out += '}';
    }
    out += "]}";
    return out;
}

ResolvedDatasetPlan deserialize_dataset_resolved_plan(std::string_view json) {
    JsonParser parser(json);
    const JsonValue root = parser.parse_document();
    expect_object(root, {"schema", "version", "total_record_count", "total_weight", "entries"});

    // schemaとversionを先に確認し、未対応の形式を早く拒否する
    if (as_string(required_member(root, "schema"), "schema") != kResolvedPlanSchemaName) {
        throw std::invalid_argument("未対応のschemaです");
    }
    const JsonValue& version = required_member(root, "version");
    if (version.kind != JsonValue::Kind::number || version.text != "1") {
        throw std::invalid_argument("未対応のversionです");
    }

    ResolvedDatasetPlan plan;
    plan.schema_version = kResolvedPlanSchemaVersion;
    plan.total_record_count = as_uint64(required_member(root, "total_record_count"), "total_record_count");
    plan.total_weight = as_double(required_member(root, "total_weight"), "total_weight");

    const JsonValue& entries = required_member(root, "entries");
    if (entries.kind != JsonValue::Kind::array) {
        throw std::invalid_argument("entriesは配列である必要があります");
    }
    for (const auto& item : entries.items) {
        expect_object(item, {"dataset_id", "digest", "role", "record_count", "weight", "normalized_weight"});
        ResolvedDatasetEntry entry;
        entry.dataset_id = as_string(required_member(item, "dataset_id"), "dataset_id");
        entry.digest = as_string(required_member(item, "digest"), "digest");
        const auto role = parse_dataset_role(as_string(required_member(item, "role"), "role"));
        if (!role) {
            throw std::invalid_argument("未知の用途です");
        }
        entry.role = *role;
        entry.record_count = as_uint64(required_member(item, "record_count"), "record_count");
        entry.weight = as_double(required_member(item, "weight"), "weight");
        entry.normalized_weight = as_double(required_member(item, "normalized_weight"), "normalized_weight");
        plan.entries.push_back(std::move(entry));
    }

    // 並び順・合計・値の範囲を確認して返す
    validate_plan(plan);
    return plan;
}

} // namespace kadoka::dataset
