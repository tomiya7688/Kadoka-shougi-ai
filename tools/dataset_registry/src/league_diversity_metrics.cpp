#include "kadoka/dataset/league_diversity_metrics.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::dataset {
namespace {

// 小数の固定桁数。小数点以下6桁を単位にして丸める。
constexpr std::uint64_t kFixedScale = 1000000ULL;

// JSON解析の最大ネスト深さ。深すぎる入力で再帰が膨らむのを防ぐ。
constexpr int kMaxJsonDepth = 32;

/*
{
  "責務": {
    "add_checked": "2つのサンプル数を桁あふれなく加算する"
  },
  "処理": [
    "和が表現範囲を超えるか判定する",
    "超えなければ和を返す"
  ],
  "引数": {
    "lhs": "左辺",
    "rhs": "右辺"
  },
  "戻り値": {
    "sum": "加算結果"
  },
  "エラー": {
    "invalid_argument": "和がuint64の上限を超える"
  }
}
*/
std::uint64_t add_checked(std::uint64_t lhs, std::uint64_t rhs) {
    // 残り容量より大きい加算は桁あふれになるため拒否する
    if (rhs > std::numeric_limits<std::uint64_t>::max() - lhs)
        throw std::invalid_argument("sample count overflows uint64");
    return lhs + rhs;
}

/*
{
  "責務": {
    "validate_inputs": "寄与記録と計算条件が指標計算の前提を満たすか検証する"
  },
  "処理": [
    "記録が空でなく、件数がuint32に収まることを確認する",
    "閾値が0より大きく1以下であることを確認する",
    "参加者IDが空でなく重複しないことを確認する",
    "系統の指定が全記録で揃い、空文字でないことを確認する"
  ],
  "引数": {
    "records": "検証する寄与記録",
    "options": "検証する計算条件"
  },
  "戻り値": {},
  "エラー": {
    "invalid_argument": "上記のいずれかに違反する"
  }
}
*/
void validate_inputs(std::span<const LeagueContributionRecord> records, const LeagueDiversityOptions& options) {
    if (records.empty())
        throw std::invalid_argument("records must not be empty");
    if (records.size() > std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("too many participants");
    // NaNも拒否するため、否定形ではなく許容範囲の肯定形で判定する
    const double threshold = options.max_share_threshold;
    // 直列化は小数6桁のため、1e-6 未満の閾値は読み込みで 0 になり復元できない
    if (!(threshold >= 1e-6 && threshold <= 1.0))
        throw std::invalid_argument("max_share_threshold must be in [1e-6, 1]");

    // 先頭記録の系統指定の有無を、全記録が従うべき基準にする
    const bool with_family = records.front().family.has_value();
    std::set<std::string> seen_ids;
    for (const auto& record : records) {
        if (record.participant.value.empty())
            throw std::invalid_argument("participant id must not be empty");
        if (!seen_ids.insert(record.participant.value).second)
            throw std::invalid_argument("duplicate participant id");
        if (record.family.has_value() != with_family)
            throw std::invalid_argument("family must be given for all records or none");
        if (with_family && record.family->empty())
            throw std::invalid_argument("family must not be empty");
    }
}

/*
{
  "責務": {
    "checked_total": "全記録のサンプル数の合計を求め、0でないことを保証する"
  },
  "処理": [
    "各記録のサンプル数を桁あふれ検査付きで加算する",
    "合計が0なら拒否する"
  ],
  "引数": {
    "records": "寄与記録"
  },
  "戻り値": {
    "total": "全参加者のサンプル数の合計（1以上）"
  },
  "エラー": {
    "invalid_argument": "合計が0、または桁あふれする"
  }
}
*/
std::uint64_t checked_total(std::span<const LeagueContributionRecord> records) {
    std::uint64_t total = 0;
    for (const auto& record : records)
        total = add_checked(total, record.sample_count);
    if (total == 0)
        throw std::invalid_argument("total samples must be positive");
    return total;
}

/*
{
  "責務": {
    "shannon_entropy": "確率分布のShannonエントロピーを自然対数で求める"
  },
  "処理": [
    "確率が正の要素だけについて -p * ln(p) を加算する"
  ],
  "引数": {
    "probabilities": "合計1の確率分布（0を含んでよい）"
  },
  "戻り値": {
    "entropy": "エントロピー（nat単位、0以上）"
  },
  "補足": [
    "0の要素は寄与0とみなすため、対数を取らない"
  ]
}
*/
double shannon_entropy(std::span<const double> probabilities) {
    double entropy = 0.0;
    for (const double probability : probabilities) {
        if (probability > 0.0)
            entropy -= probability * std::log(probability);
    }
    return entropy;
}

/*
{
  "責務": {
    "inverse_simpson_index": "寄与率から逆Simpson指数（有効数）を求める"
  },
  "処理": [
    "寄与率の二乗和を求める",
    "その逆数を返す"
  ],
  "引数": {
    "shares": "合計1の寄与率"
  },
  "戻り値": {
    "effective": "1 / sum(share^2)。1以上、要素数以下"
  },
  "補足": [
    "寄与率の合計が正であることを呼び出し側が保証する"
  ]
}
*/
double inverse_simpson_index(std::span<const double> shares) {
    double square_sum = 0.0;
    for (const double share : shares)
        square_sum += share * share;
    return 1.0 / square_sum;
}

/*
{
  "責務": {
    "format_fixed6": "非負の有限な小数を小数点以下6桁の固定表記へ丸めて文字列にする"
  },
  "処理": [
    "値を10^6倍し、半数を0から遠い方へ丸める",
    "整数部と小数部を分けて6桁固定で出力する"
  ],
  "引数": {
    "value": "出力する非負の有限な小数"
  },
  "戻り値": {
    "text": "例: 0.333333 や 1.000000 の形式の文字列"
  },
  "エラー": {
    "invalid_argument": "値が有限でない、負、または出力範囲を超える"
  },
  "補足": [
    "ロケールに依存せず、同じ入力から常に同じ文字列を得る"
  ]
}
*/
std::string format_fixed6(double value) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument("serialized value must be finite and non-negative");
    const double scaled = std::round(value * static_cast<double>(kFixedScale));
    // uint64に確実に収まる上限。超える値は出力形式の想定外として拒否する
    if (scaled > 9.0e18)
        throw std::invalid_argument("serialized value is out of range");
    const auto units = static_cast<std::uint64_t>(scaled);
    std::string integer_part = std::to_string(units / kFixedScale);
    std::string fraction_part = std::to_string(units % kFixedScale);
    // 小数部は必ず6桁になるよう先頭を0で埋める
    fraction_part.insert(0, 6 - fraction_part.size(), '0');
    return integer_part + "." + fraction_part;
}

/*
{
  "責務": {
    "quoted": "文字列をJSONの文字列リテラルへエスケープして囲む"
  },
  "処理": [
    "二重引用符と反斜線を退避する",
    "制御文字を\\u00XXの形式へ変換する",
    "それ以外の文字はそのまま出力する"
  ],
  "引数": {
    "value": "エスケープする文字列"
  },
  "戻り値": {
    "literal": "両端に二重引用符を付けたJSON文字列"
  }
}
*/
std::string quoted(std::string_view value) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string literal = "\"";
    for (const char character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '"') {
            literal += "\\\"";
        } else if (character == '\\') {
            literal += "\\\\";
        } else if (byte < 0x20) {
            // 制御文字は仕様上の表記 \u00XX に変換する
            literal += "\\u00";
            literal += kHex[byte >> 4];
            literal += kHex[byte & 0x0F];
        } else {
            literal += character;
        }
    }
    literal += '"';
    return literal;
}

/*
{
  "責務": {
    "put_raw": "JSONオブジェクトへ 'key':value の項目を末尾に追加する"
  },
  "処理": [
    "直前が開き括弧でなければカンマを付ける",
    "キーと値を追加する"
  ],
  "引数": {
    "out": "追記先のオブジェクト文字列",
    "key": "キー名",
    "raw": "整形済みのJSON値"
  },
  "戻り値": {},
  "副作用": {
    "out": "項目を末尾に追記する"
  },
  "補足": [
    "キーは固定の英字名だけを渡す前提で、エスケープしない"
  ]
}
*/
void put_raw(std::string& out, std::string_view key, std::string_view raw) {
    if (out.back() != '{')
        out += ',';
    out += '"';
    out += key;
    out += "\":";
    out += raw;
}

/*
{
  "責務": {
    "append_item": "JSON配列へ要素を末尾に追加する"
  },
  "処理": [
    "直前が開き括弧でなければカンマを付ける",
    "要素を追加する"
  ],
  "引数": {
    "array": "追記先の配列文字列",
    "item": "整形済みのJSON要素"
  },
  "戻り値": {},
  "副作用": {
    "array": "要素を末尾に追記する"
  }
}
*/
void append_item(std::string& array, std::string_view item) {
    if (array.back() != '[')
        array += ',';
    array += item;
}

/*
{
  "責務": {
    "bool_text": "真偽値をJSONのtrue/falseへ変換する"
  },
  "処理": [
    "真ならtrue、偽ならfalseを返す"
  ],
  "引数": {
    "value": "変換する真偽値"
  },
  "戻り値": {
    "text": "true または false"
  }
}
*/
std::string_view bool_text(bool value) {
    return value ? "true" : "false";
}

/*
{
  "責務": {
    "participant_json": "参加者の寄与をJSONオブジェクトへ変換する"
  },
  "処理": [
    "参加者ID、系統（無ければnull）、サンプル数、寄与率を固定順で出力する"
  ],
  "引数": {
    "entry": "変換する参加者の寄与"
  },
  "戻り値": {
    "json": "参加者寄与のJSONオブジェクト"
  }
}
*/
std::string participant_json(const ParticipantContribution& entry) {
    std::string out = "{";
    put_raw(out, "participant_id", quoted(entry.participant_id));
    put_raw(out, "family", entry.family ? quoted(*entry.family) : std::string("null"));
    put_raw(out, "sample_count", std::to_string(entry.sample_count));
    put_raw(out, "share", format_fixed6(entry.share));
    out += '}';
    return out;
}

/*
{
  "責務": {
    "family_json": "系統別内訳をJSONオブジェクトへ変換する"
  },
  "処理": [
    "系統名、参加者数、サンプル数、寄与率を固定順で出力する"
  ],
  "引数": {
    "entry": "変換する系統別内訳"
  },
  "戻り値": {
    "json": "系統別内訳のJSONオブジェクト"
  }
}
*/
std::string family_json(const FamilyContribution& entry) {
    std::string out = "{";
    put_raw(out, "family", quoted(entry.family));
    put_raw(out, "participant_count", std::to_string(entry.participant_count));
    put_raw(out, "sample_count", std::to_string(entry.sample_count));
    put_raw(out, "share", format_fixed6(entry.share));
    out += '}';
    return out;
}

/*
{
  "責務": {
    "outcome_json": "対局結果の集計をJSONオブジェクトへ変換する"
  },
  "処理": [
    "勝ち・引き分け・負け・報告参加者数・エントロピーを固定順で出力する"
  ],
  "引数": {
    "summary": "変換する対局結果集計"
  },
  "戻り値": {
    "json": "対局結果集計のJSONオブジェクト"
  }
}
*/
std::string outcome_json(const LeagueOutcomeSummary& summary) {
    std::string out = "{";
    put_raw(out, "wins", std::to_string(summary.wins));
    put_raw(out, "draws", std::to_string(summary.draws));
    put_raw(out, "losses", std::to_string(summary.losses));
    put_raw(out, "reported_participants", std::to_string(summary.reported_participants));
    put_raw(out, "entropy_nats", format_fixed6(summary.entropy_nats));
    out += '}';
    return out;
}

// JSON値の種類。解析結果の型判定に使う。
enum class JsonKind : std::uint8_t { null_value, boolean, number, string, array, object };

/*
{
  "責務": {
    "JsonValue": "解析したJSON値を種類ごとに保持する"
  },
  "フィールド": {
    "kind": "値の種類",
    "boolean": "真偽値（kindがboolean のとき有効）",
    "text": "文字列値、または数値の字句（kindがstring/numberのとき有効）",
    "items": "配列の要素（kindがarrayのとき有効）",
    "keys/values": "オブジェクトのキーと値。同じ添字が対応する"
  }
}
*/
struct JsonValue {
    JsonKind kind = JsonKind::null_value;
    bool boolean = false;
    std::string text;
    std::vector<JsonValue> items;
    std::vector<std::string> keys;
    std::vector<JsonValue> values;
};

/*
{
  "責務": {
    "JsonParser": "UTF-8のJSON文書を厳密に構文解析する"
  },
  "フィールド": {
    "text_": "解析対象の文書",
    "pos_": "現在の読み取り位置"
  },
  "処理": [
    "空白を読み飛ばしながら値を再帰的に解析する",
    "文書末尾に余分な文字が残ればエラーにする",
    "同じキーが重複するオブジェクトは拒否する"
  ],
  "補足": [
    "数値の妥当性は値を取り出す時点で検査する",
    "\\uは ASCII 範囲のみ受け付ける"
  ]
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": {
        "JsonParser": "解析対象の文書を受け取り読み取り位置を先頭にする"
      },
      "引数": {
        "text": "解析するJSON文書"
      }
    }
    */
    explicit JsonParser(std::string_view text) : text_(text) {}

    /*
    {
      "責務": {
        "parse_document": "文書全体を1つのJSON値として解析する"
      },
      "処理": [
        "最上位の値を解析する",
        "末尾に余分な文字が無いことを確認する"
      ],
      "戻り値": {
        "root": "解析した最上位の値"
      },
      "エラー": {
        "invalid_argument": "構文エラー、または末尾に余分な文字がある"
      }
    }
    */
    [[nodiscard]] JsonValue parse_document() {
        JsonValue root = parse_value(0);
        skip_whitespace();
        if (pos_ != text_.size())
            fail("trailing characters after the document");
        return root;
    }

  private:
    /*
    {
      "責務": {
        "fail": "JSON構文エラーを統一した例外として投げる"
      },
      "引数": {
        "message": "エラーの理由"
      },
      "エラー": {
        "invalid_argument": "常に投げる"
      }
    }
    */
    [[noreturn]] void fail(const char* message) const {
        throw std::invalid_argument(std::string("invalid JSON: ") + message);
    }

    /*
    {
      "責務": {
        "skip_whitespace": "JSONの空白文字（空白・タブ・改行・復帰）を読み飛ばす"
      },
      "処理": [
        "空白以外の文字に達するまで位置を進める"
      ],
      "副作用": {
        "pos_": "空白の末尾へ進む"
      }
    }
    */
    void skip_whitespace() {
        while (pos_ < text_.size()) {
            const char character = text_[pos_];
            if (character != ' ' && character != '\t' && character != '\n' && character != '\r')
                break;
            ++pos_;
        }
    }

    /*
    {
      "責務": {
        "peek": "次の文字を読み進めずに返す"
      },
      "戻り値": {
        "character": "現在位置の文字"
      },
      "エラー": {
        "invalid_argument": "文書の末尾に達している"
      }
    }
    */
    [[nodiscard]] char peek() const {
        if (pos_ >= text_.size())
            fail("unexpected end of document");
        return text_[pos_];
    }

    /*
    {
      "責務": {
        "parse_value": "現在位置の値を種類に応じて解析する"
      },
      "処理": [
        "ネスト深さの上限を確認する",
        "先頭文字で種類を判定して対応する解析関数へ渡す"
      ],
      "引数": {
        "depth": "現在のネスト深さ"
      },
      "戻り値": {
        "value": "解析したJSON値"
      },
      "エラー": {
        "invalid_argument": "深さ超過、または認識できない文字"
      }
    }
    */
    [[nodiscard]] JsonValue parse_value(int depth) {
        if (depth > kMaxJsonDepth)
            fail("nesting is too deep");
        skip_whitespace();
        const char character = peek();
        if (character == '{')
            return parse_object(depth);
        if (character == '[')
            return parse_array(depth);
        if (character == '"') {
            JsonValue value;
            value.kind = JsonKind::string;
            value.text = parse_string();
            return value;
        }
        if (character == '-' || (character >= '0' && character <= '9'))
            return parse_number();
        if (character == 't' || character == 'f' || character == 'n')
            return parse_keyword();
        fail("unexpected character");
    }

    /*
    {
      "責務": {
        "parse_keyword": "true・false・nullのいずれかを読み取る"
      },
      "処理": [
        "3つの語を順に照合する",
        "一致した語の値を返し、読み位置を語の末尾へ進める"
      ],
      "戻り値": {
        "value": "真偽値またはnullのJSON値"
      },
      "エラー": {
        "invalid_argument": "いずれの語にも一致しない"
      }
    }
    */
    [[nodiscard]] JsonValue parse_keyword() {
        JsonValue value;
        if (text_.substr(pos_, 4) == "true") {
            value.kind = JsonKind::boolean;
            value.boolean = true;
            pos_ += 4;
        } else if (text_.substr(pos_, 5) == "false") {
            value.kind = JsonKind::boolean;
            pos_ += 5;
        } else if (text_.substr(pos_, 4) == "null") {
            pos_ += 4;
        } else {
            fail("invalid literal");
        }
        return value;
    }

    /*
    {
      "責務": {
        "parse_number": "数値の字句を切り出す（値の妥当性は取り出し時に検査する）"
      },
      "処理": [
        "数字・符号・小数点・指数記号が続く範囲を字句として切り出す"
      ],
      "戻り値": {
        "value": "字句を保持した数値のJSON値"
      },
      "エラー": {
        "invalid_argument": "数値として読める字句が無い"
      }
    }
    */
    [[nodiscard]] JsonValue parse_number() {
        const std::size_t start = pos_;
        while (pos_ < text_.size()) {
            const char character = text_[pos_];
            const bool numeric = (character >= '0' && character <= '9') || character == '-' || character == '+' ||
                                 character == '.' || character == 'e' || character == 'E';
            if (!numeric)
                break;
            ++pos_;
        }
        if (pos_ == start)
            fail("expected a number");
        // RFC 8259 では先頭ゼロの後に数字が続く整数を受け付けない（例: 01、-01）
        const std::size_t digits_start = text_[start] == '-' ? start + 1 : start;
        if (digits_start + 1 < pos_ && text_[digits_start] == '0' && text_[digits_start + 1] >= '0' &&
            text_[digits_start + 1] <= '9')
            fail("先頭に0を付けた数値は不正です");
        JsonValue value;
        value.kind = JsonKind::number;
        value.text = std::string(text_.substr(start, pos_ - start));
        return value;
    }

    /*
    {
      "責務": {
        "parse_string": "二重引用符で囲まれた文字列を読み取りエスケープを戻す"
      },
      "処理": [
        "開き引用符を確認する",
        "エスケープ列を対応する文字へ変換する",
        "閉じ引用符まで読み、生の制御文字は拒否する"
      ],
      "戻り値": {
        "text": "エスケープを戻した文字列"
      },
      "エラー": {
        "invalid_argument": "閉じ引用符が無い、不正なエスケープ、または生の制御文字"
      }
    }
    */
    [[nodiscard]] std::string parse_string() {
        if (peek() != '"')
            fail("expected a string");
        ++pos_;
        std::string result;
        while (true) {
            if (pos_ >= text_.size())
                fail("unterminated string");
            const char character = text_[pos_++];
            if (character == '"')
                return result;
            if (static_cast<unsigned char>(character) < 0x20)
                fail("raw control character in string");
            if (character != '\\') {
                result += character;
                continue;
            }
            if (pos_ >= text_.size())
                fail("unterminated escape");
            const char escape = text_[pos_++];
            switch (escape) {
            case '"':
                result += '"';
                break;
            case '\\':
                result += '\\';
                break;
            case '/':
                result += '/';
                break;
            case 'b':
                result += '\b';
                break;
            case 'f':
                result += '\f';
                break;
            case 'n':
                result += '\n';
                break;
            case 'r':
                result += '\r';
                break;
            case 't':
                result += '\t';
                break;
            case 'u': {
                // 4桁の16進数を読み、ASCII範囲だけを受け付ける
                if (pos_ + 4 > text_.size())
                    fail("short unicode escape");
                unsigned int code = 0;
                const auto parsed = std::from_chars(text_.data() + pos_, text_.data() + pos_ + 4, code, 16);
                if (parsed.ec != std::errc{} || parsed.ptr != text_.data() + pos_ + 4)
                    fail("invalid unicode escape");
                if (code >= 0x80)
                    fail("non-ASCII unicode escape is not supported");
                result += static_cast<char>(code);
                pos_ += 4;
                break;
            }
            default:
                fail("invalid escape");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_array": "角括弧で囲まれた配列を読み取る"
      },
      "処理": [
        "要素を読み、カンマ区切りで続く限り繰り返す",
        "閉じ括弧で終える"
      ],
      "引数": {
        "depth": "配列自身のネスト深さ"
      },
      "戻り値": {
        "value": "配列のJSON値"
      },
      "エラー": {
        "invalid_argument": "区切り・括弧の不整合"
      }
    }
    */
    [[nodiscard]] JsonValue parse_array(int depth) {
        JsonValue value;
        value.kind = JsonKind::array;
        ++pos_;
        skip_whitespace();
        if (peek() == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            value.items.push_back(parse_value(depth + 1));
            skip_whitespace();
            const char separator = peek();
            ++pos_;
            if (separator == ']')
                return value;
            if (separator != ',')
                fail("expected ',' or ']' in array");
        }
    }

    /*
    {
      "責務": {
        "parse_object": "波括弧で囲まれたオブジェクトを読み取る"
      },
      "処理": [
        "キーと値の組を読み、カンマ区切りで続く限り繰り返す",
        "重複キーを拒否する",
        "閉じ括弧で終える"
      ],
      "引数": {
        "depth": "オブジェクト自身のネスト深さ"
      },
      "戻り値": {
        "value": "オブジェクトのJSON値"
      },
      "エラー": {
        "invalid_argument": "キーの形式違い、重複キー、区切りの不整合"
      }
    }
    */
    [[nodiscard]] JsonValue parse_object(int depth) {
        JsonValue value;
        value.kind = JsonKind::object;
        ++pos_;
        skip_whitespace();
        if (peek() == '}') {
            ++pos_;
            return value;
        }
        while (true) {
            skip_whitespace();
            std::string key = parse_string();
            // 同じキーの2回目は曖昧なので拒否する
            if (std::find(value.keys.begin(), value.keys.end(), key) != value.keys.end())
                fail("duplicate key in object");
            skip_whitespace();
            if (peek() != ':')
                fail("expected ':' after key");
            ++pos_;
            value.keys.push_back(std::move(key));
            value.values.push_back(parse_value(depth + 1));
            skip_whitespace();
            const char separator = peek();
            ++pos_;
            if (separator == '}')
                return value;
            if (separator != ',')
                fail("expected ',' or '}' in object");
        }
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

/*
{
  "責務": {
    "require_member": "オブジェクトから必須キーの値を取り出す"
  },
  "処理": [
    "値がオブジェクトであることを確認する",
    "キーを順に照合して値を返す"
  ],
  "引数": {
    "object": "検索対象のJSON値",
    "key": "取り出すキー"
  },
  "戻り値": {
    "value": "キーに対応するJSON値"
  },
  "エラー": {
    "invalid_argument": "オブジェクトでない、またはキーが無い"
  }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonKind::object)
        throw std::invalid_argument("expected a JSON object");
    for (std::size_t index = 0; index < object.keys.size(); ++index) {
        if (object.keys[index] == key)
            return object.values[index];
    }
    throw std::invalid_argument("missing required field: " + std::string(key));
}

/*
{
  "責務": {
    "as_string": "JSON値を文字列として取り出す"
  },
  "処理": [
    "文字列であることを確認して本文を返す"
  ],
  "引数": {
    "value": "取り出すJSON値"
  },
  "戻り値": {
    "text": "文字列の本文"
  },
  "エラー": {
    "invalid_argument": "文字列ではない"
  }
}
*/
const std::string& as_string(const JsonValue& value) {
    if (value.kind != JsonKind::string)
        throw std::invalid_argument("expected a JSON string");
    return value.text;
}

/*
{
  "責務": {
    "as_bool": "JSON値を真偽値として取り出す"
  },
  "処理": [
    "真偽値であることを確認して返す"
  ],
  "引数": {
    "value": "取り出すJSON値"
  },
  "戻り値": {
    "flag": "真偽値"
  },
  "エラー": {
    "invalid_argument": "真偽値ではない"
  }
}
*/
bool as_bool(const JsonValue& value) {
    if (value.kind != JsonKind::boolean)
        throw std::invalid_argument("expected a JSON boolean");
    return value.boolean;
}

/*
{
  "責務": {
    "as_uint64": "JSON数値を十進の非負整数として取り出す"
  },
  "処理": [
    "数値であることを確認する",
    "字句全体が非負整数として読めることを確認する"
  ],
  "引数": {
    "value": "取り出すJSON値"
  },
  "戻り値": {
    "number": "非負整数の値"
  },
  "エラー": {
    "invalid_argument": "数値ではない、整数でない、負、または範囲外"
  }
}
*/
std::uint64_t as_uint64(const JsonValue& value) {
    if (value.kind != JsonKind::number)
        throw std::invalid_argument("expected a JSON number");
    std::uint64_t number = 0;
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto parsed = std::from_chars(begin, end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::invalid_argument("expected a non-negative integer");
    return number;
}

/*
{
  "責務": {
    "as_uint32": "JSON数値を32bit範囲の非負整数として取り出す"
  },
  "処理": [
    "uint64として取り出す",
    "uint32の範囲内であることを確認する"
  ],
  "引数": {
    "value": "取り出すJSON値"
  },
  "戻り値": {
    "number": "32bit非負整数の値"
  },
  "エラー": {
    "invalid_argument": "整数として不正、またはuint32の範囲外"
  }
}
*/
std::uint32_t as_uint32(const JsonValue& value) {
    const std::uint64_t number = as_uint64(value);
    if (number > std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("integer exceeds uint32 range");
    return static_cast<std::uint32_t>(number);
}

/*
{
  "責務": {
    "as_double": "JSON数値を倍精度小数として取り出す"
  },
  "処理": [
    "数値であることを確認する",
    "字句全体が有限な倍精度として読めることを確認する"
  ],
  "引数": {
    "value": "取り出すJSON値"
  },
  "戻り値": {
    "number": "倍精度小数の値"
  },
  "エラー": {
    "invalid_argument": "数値ではない、読めない字句、または範囲外"
  }
}
*/
double as_double(const JsonValue& value) {
    if (value.kind != JsonKind::number)
        throw std::invalid_argument("expected a JSON number");
    double number = 0.0;
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto parsed = std::from_chars(begin, end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(number))
        throw std::invalid_argument("expected a finite decimal number");
    return number;
}

/*
{
  "責務": {
    "as_array": "JSON値を配列として参照する"
  },
  "処理": [
    "配列であることを確認して要素一覧を返す"
  ],
  "引数": {
    "value": "参照するJSON値"
  },
  "戻り値": {
    "items": "配列の要素一覧"
  },
  "エラー": {
    "invalid_argument": "配列ではない"
  }
}
*/
const std::vector<JsonValue>& as_array(const JsonValue& value) {
    if (value.kind != JsonKind::array)
        throw std::invalid_argument("expected a JSON array");
    return value.items;
}

/*
{
  "責務": {
    "optional_string": "nullなら省略、文字列なら値を持つ任意文字列として取り出す"
  },
  "処理": [
    "nullならstd::nulloptを返す",
    "文字列なら本文を格納して返す"
  ],
  "引数": {
    "value": "取り出すJSON値（nullまたは文字列）"
  },
  "戻り値": {
    "text": "任意の文字列"
  },
  "エラー": {
    "invalid_argument": "nullでも文字列でもない"
  }
}
*/
std::optional<std::string> optional_string(const JsonValue& value) {
    if (value.kind == JsonKind::null_value)
        return std::nullopt;
    return as_string(value);
}

} // namespace

/*
{
  "責務": {
    "compute_league_diversity_metrics": "参加者の寄与記録からデータセットプールの多様性指標を純粋関数として計算する"
  },
  "処理": [
    "入力と条件を検証する",
    "参加者IDの昇順に寄与率を計算する",
    "有効参加者数、エントロピー、正規化エントロピーを計算する",
    "最大寄与率と警告判定を行う",
    "系統が指定されていれば系統別内訳を作る",
    "結果件数が1つでもあれば対局結果の集計を作る"
  ],
  "引数": {
    "records": "参加者ごとの寄与記録。空であってはならない",
    "options": "計算条件"
  },
  "戻り値": {
    "metrics": "計算済みの多様性指標"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "記録が空、参加者IDが空または重複、系統の指定が混在・空、総サンプル数が0、オーバーフロー、閾値が範囲外"
  }
}
*/
LeagueDiversityMetrics compute_league_diversity_metrics(std::span<const LeagueContributionRecord> records,
                                                        const LeagueDiversityOptions& options) {
    validate_inputs(records, options);
    const std::uint64_t total = checked_total(records);

    // 参加者IDの昇順に並べ、同率の判定と出力順を入力順に依存しないようにする
    std::map<std::string, const LeagueContributionRecord*> sorted;
    for (const auto& record : records)
        sorted.emplace(record.participant.value, &record);

    LeagueDiversityMetrics metrics;
    metrics.total_samples = total;
    metrics.participant_count = static_cast<std::uint32_t>(records.size());
    metrics.max_share_threshold = options.max_share_threshold;

    std::vector<double> shares;
    shares.reserve(sorted.size());
    for (const auto& [id, record] : sorted) {
        // 寄与率は全体に対する比。倍精度のまま保持し、丸めは出力時だけ行う
        const double share = static_cast<double>(record->sample_count) / static_cast<double>(total);
        shares.push_back(share);

        ParticipantContribution entry;
        entry.participant_id = id;
        entry.family = record->family;
        entry.sample_count = record->sample_count;
        entry.share = share;
        metrics.participants.push_back(std::move(entry));

        // 同率なら先に現れた（ID順で小さい）参加者を残すため、厳密な大小比較だけで更新する
        if (share > metrics.max_share) {
            metrics.max_share = share;
            metrics.max_share_participant_id = id;
        }
    }

    metrics.effective_participants = inverse_simpson_index(shares);
    metrics.entropy_nats = shannon_entropy(shares);
    // 参加者が1名のときは分散の比較対象が無いため正規化エントロピーを0とする
    if (metrics.participant_count <= 1) {
        metrics.normalized_entropy = 0.0;
    } else {
        const double maximum = std::log(static_cast<double>(metrics.participant_count));
        metrics.normalized_entropy = std::min(1.0, metrics.entropy_nats / maximum);
    }
    metrics.max_share_warning = metrics.max_share > options.max_share_threshold;

    // 系統が全記録で指定されている場合だけ系統別内訳を作る
    if (records.front().family.has_value()) {
        std::map<std::string, FamilyContribution> by_family;
        for (const auto& item : sorted) {
            const LeagueContributionRecord* record = item.second;
            auto& entry = by_family[*record->family];
            entry.family = *record->family;
            entry.participant_count += 1;
            entry.sample_count = add_checked(entry.sample_count, record->sample_count);
        }
        std::vector<double> family_shares;
        for (auto& item : by_family) {
            item.second.share = static_cast<double>(item.second.sample_count) / static_cast<double>(total);
            family_shares.push_back(item.second.share);
            metrics.families.push_back(item.second);
        }
        metrics.effective_families = inverse_simpson_index(family_shares);
    }

    // 結果件数が1件でも報告された場合だけ対局結果の集計を作る
    LeagueOutcomeSummary totals;
    bool any_outcome = false;
    for (const auto& record : records) {
        if (!record.outcomes.has_value())
            continue;
        any_outcome = true;
        totals.wins = add_checked(totals.wins, record.outcomes->wins);
        totals.draws = add_checked(totals.draws, record.outcomes->draws);
        totals.losses = add_checked(totals.losses, record.outcomes->losses);
        totals.reported_participants += 1;
    }
    if (any_outcome) {
        const std::uint64_t games = add_checked(add_checked(totals.wins, totals.draws), totals.losses);
        // 件数が0の分布は定義できないため、エントロピーは0とする
        if (games > 0) {
            const auto denominator = static_cast<double>(games);
            const std::array<double, 3> distribution{
                static_cast<double>(totals.wins) / denominator,
                static_cast<double>(totals.draws) / denominator,
                static_cast<double>(totals.losses) / denominator,
            };
            totals.entropy_nats = shannon_entropy(distribution);
        }
        metrics.outcomes = totals;
    }
    return metrics;
}

/*
{
  "責務": {
    "serialize_league_diversity_metrics": "多様性指標を決定的なJSON文書へ変換する"
  },
  "処理": [
    "キー順を固定して出力する",
    "小数は小数点以下6桁へ四捨五入する（半数は0から遠い方へ丸める）",
    "文字列はJSONの規則に従ってエスケープする"
  ],
  "引数": {
    "metrics": "出力する指標"
  },
  "戻り値": {
    "json": "schemaとversionを含むUTF-8のJSON文字列"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "小数値が有限でない、または出力範囲を超える"
  }
}
*/
std::string serialize_league_diversity_metrics(const LeagueDiversityMetrics& metrics) {
    std::string out = "{";
    put_raw(out, "schema", quoted(kLeagueDiversitySchemaName));
    put_raw(out, "version", std::to_string(kLeagueDiversitySchemaVersion));
    put_raw(out, "total_samples", std::to_string(metrics.total_samples));
    put_raw(out, "participant_count", std::to_string(metrics.participant_count));
    put_raw(out, "effective_participants", format_fixed6(metrics.effective_participants));
    put_raw(out, "entropy_nats", format_fixed6(metrics.entropy_nats));
    put_raw(out, "normalized_entropy", format_fixed6(metrics.normalized_entropy));
    put_raw(out, "max_share", format_fixed6(metrics.max_share));
    put_raw(out, "max_share_participant_id", quoted(metrics.max_share_participant_id));
    put_raw(out, "max_share_threshold", format_fixed6(metrics.max_share_threshold));
    put_raw(out, "max_share_warning", bool_text(metrics.max_share_warning));

    std::string participants = "[";
    for (const auto& entry : metrics.participants)
        append_item(participants, participant_json(entry));
    participants += ']';
    put_raw(out, "participants", participants);

    put_raw(out, "effective_families",
            metrics.effective_families.has_value() ? format_fixed6(*metrics.effective_families) : std::string("null"));

    std::string families = "[";
    for (const auto& entry : metrics.families)
        append_item(families, family_json(entry));
    families += ']';
    put_raw(out, "families", families);

    put_raw(out, "outcomes", metrics.outcomes.has_value() ? outcome_json(*metrics.outcomes) : std::string("null"));
    out += '}';
    return out;
}

namespace {

// 小数6桁で丸めた文書の値を比べるときの許容誤差です（丸めの半単位より大きく取る）
constexpr double kRoundedDocumentTolerance = 1e-6;

/*
{
  "責務": {
    "validate_document_contents": "復元した指標を寄与記録から再計算し、文書の値と照合して整合しない文書を拒否する"
  },
  "引数": {
    "metrics": "内容を検証する復元済みの指標"
  },
  "処理": [
    "1: 小数値が有限で、閾値と最大寄与率が仕様の範囲内かを確認する",
    "2: 参加者の空・重複・系統の混在、参加者数との一致、total_samplesとの合計の一致を確認する",
    "3: 寄与率を sample_count / total_samples から再計算して照合し、有効参加者数・エントロピー・正規化エントロピーを再計算して照合する",
    "4: 最大寄与率と、その参加者IDが同率の先頭の参加者であることを照合する",
    "5: 系統別内訳を参加者から再集計して照合し、有効系統数を再計算して照合する",
    "6: 勝敗の内訳の報告人数とエントロピーを照合し、最後に警告フラグを閾値と照合する"
  ],
  "エラー": {
    "invalid_argument": "上記のいずれかの規則に違反する文書"
  },
  "補足": [
    "文書は小数点以下6桁に丸められているため、再計算値との照合は許容誤差 1e-6 で行う",
    "警告フラグは閾値との差が許容誤差より大きい時だけ厳密に照合する"
  ]
}
*/
void validate_document_contents(const LeagueDiversityMetrics& metrics) {
    // NaNと無限大は再直列化で拒否されるため、読み込み時点で弾く
    const bool finite = std::isfinite(metrics.effective_participants) && std::isfinite(metrics.entropy_nats) &&
                        std::isfinite(metrics.normalized_entropy) && std::isfinite(metrics.max_share) &&
                        std::isfinite(metrics.max_share_threshold);
    if (!finite)
        throw std::invalid_argument("metric values must be finite");
    // NaNも拒否するため、否定形ではなく許容範囲の肯定形で判定する
    const auto in_unit_range = [](double value) { return value >= 0.0 && value <= 1.0; };
    // 丸めた文書の値と再計算値の照合。許容誤差内なら一致とみなす
    const auto close = [](double actual, double expected) {
        return std::fabs(actual - expected) <= kRoundedDocumentTolerance;
    };
    if (!(metrics.max_share_threshold > 0.0 && metrics.max_share_threshold <= 1.0))
        throw std::invalid_argument("max_share_threshold must be in (0, 1]");
    if (!in_unit_range(metrics.max_share))
        throw std::invalid_argument("max_share must be in [0, 1]");

    if (metrics.total_samples == 0)
        throw std::invalid_argument("total_samples must be positive");
    if (metrics.participants.empty())
        throw std::invalid_argument("participants must not be empty");
    if (metrics.participant_count != metrics.participants.size())
        throw std::invalid_argument("participant_count must match participants size");

    std::set<std::string> ids;
    std::uint64_t sample_sum = 0;
    std::size_t with_family = 0;
    for (const ParticipantContribution& entry : metrics.participants) {
        if (entry.participant_id.empty())
            throw std::invalid_argument("participant id must not be empty");
        if (!ids.insert(entry.participant_id).second)
            throw std::invalid_argument("duplicate participant id");
        if (entry.family.has_value()) {
            if (entry.family->empty())
                throw std::invalid_argument("family name must not be empty");
            ++with_family;
        }
        sample_sum = add_checked(sample_sum, entry.sample_count);
    }
    if (with_family != 0 && with_family != metrics.participants.size())
        throw std::invalid_argument("family must be specified for all participants or for none");
    if (sample_sum != metrics.total_samples)
        throw std::invalid_argument("total_samples must equal the sum of participant sample_count");

    // 寄与率は sample_count / total_samples から再計算し、参加者の並びで最大の参加者を求める
    const auto total = static_cast<double>(metrics.total_samples);
    std::vector<double> shares;
    shares.reserve(metrics.participants.size());
    const ParticipantContribution* largest = nullptr;
    for (const ParticipantContribution& entry : metrics.participants) {
        const double exact = static_cast<double>(entry.sample_count) / total;
        if (!close(entry.share, exact))
            throw std::invalid_argument("participant share must match sample_count / total_samples");
        shares.push_back(exact);
        // 同率なら先に現れた（ID順で小さい）参加者を残す。作成時と同じ規則
        if (largest == nullptr || entry.sample_count > largest->sample_count)
            largest = &entry;
    }

    // 最大寄与率は参加者の中の最大値であり、その参加者IDも同率の先頭の参加者である必要がある
    if (metrics.max_share_participant_id != largest->participant_id)
        throw std::invalid_argument("max_share_participant_id must be the first participant with the largest share");
    if (!close(metrics.max_share, static_cast<double>(largest->sample_count) / total))
        throw std::invalid_argument("max_share must match the largest participant share");

    // 有効参加者数・エントロピー・正規化エントロピーを寄与率から再計算して照合する
    if (!close(metrics.effective_participants, inverse_simpson_index(shares)))
        throw std::invalid_argument("effective_participants must match the recomputed value");
    const double entropy = shannon_entropy(shares);
    if (!close(metrics.entropy_nats, entropy))
        throw std::invalid_argument("entropy_nats must match the recomputed value");
    // 参加者が1名のときは正規化エントロピーを0とする（作成時と同じ規則）
    const double normalized = metrics.participant_count <= 1
                                  ? 0.0
                                  : std::min(1.0, entropy / std::log(static_cast<double>(metrics.participant_count)));
    if (!close(metrics.normalized_entropy, normalized))
        throw std::invalid_argument("normalized_entropy must match the recomputed value");

    // 系統別内訳は参加者の系統から再集計する。系統の指定が無い文書では内訳と有効系統数が無いこと
    std::map<std::string, FamilyContribution> expected_families;
    for (const ParticipantContribution& entry : metrics.participants) {
        if (!entry.family.has_value())
            continue;
        FamilyContribution& family = expected_families[*entry.family];
        family.family = *entry.family;
        family.participant_count += 1;
        family.sample_count = add_checked(family.sample_count, entry.sample_count);
    }
    if (metrics.families.size() != expected_families.size())
        throw std::invalid_argument("families must list each participant family exactly once");
    std::set<std::string> seen_families;
    std::vector<double> family_shares;
    family_shares.reserve(metrics.families.size());
    for (const FamilyContribution& entry : metrics.families) {
        if (!seen_families.insert(entry.family).second)
            throw std::invalid_argument("duplicate family in families");
        const auto found = expected_families.find(entry.family);
        if (found == expected_families.end())
            throw std::invalid_argument("families must match the participant families");
        if (entry.participant_count != found->second.participant_count ||
            entry.sample_count != found->second.sample_count)
            throw std::invalid_argument("families must match the participant counts and sample counts");
        const double exact = static_cast<double>(entry.sample_count) / total;
        if (!close(entry.share, exact))
            throw std::invalid_argument("family share must match sample_count / total_samples");
        family_shares.push_back(exact);
    }
    if (expected_families.empty()) {
        if (metrics.effective_families.has_value())
            throw std::invalid_argument("effective_families must be null when no family is specified");
    } else {
        if (!metrics.effective_families.has_value())
            throw std::invalid_argument("effective_families must be present when families are specified");
        if (!close(*metrics.effective_families, inverse_simpson_index(family_shares)))
            throw std::invalid_argument("effective_families must match the recomputed value");
    }

    // 勝敗の内訳がある場合は、報告人数が参加者数以下で、エントロピーが件数から再計算した値と一致する必要がある
    if (metrics.outcomes.has_value()) {
        const auto& outcomes = *metrics.outcomes;
        if (outcomes.reported_participants > metrics.participant_count)
            throw std::invalid_argument("outcomes reported_participants must not exceed participant_count");
        const std::uint64_t games = add_checked(add_checked(outcomes.wins, outcomes.draws), outcomes.losses);
        double expected_entropy = 0.0;
        // 件数が0の分布は定義できないため、再計算の値は0とする（集計と同じ規則）
        if (games > 0) {
            const auto denominator = static_cast<double>(games);
            const std::array<double, 3> distribution{
                static_cast<double>(outcomes.wins) / denominator,
                static_cast<double>(outcomes.draws) / denominator,
                static_cast<double>(outcomes.losses) / denominator,
            };
            expected_entropy = shannon_entropy(distribution);
        }
        if (!close(outcomes.entropy_nats, expected_entropy))
            throw std::invalid_argument("outcomes entropy_nats must match the recorded wins, draws and losses");
    }

    // 警告は max_share が閾値を超えた時だけ真になる。丸めの誤差内にある時は判定を文書から決められないため許容する
    const double gap = metrics.max_share - metrics.max_share_threshold;
    if (gap > kRoundedDocumentTolerance && !metrics.max_share_warning)
        throw std::invalid_argument("max_share_warning must be true when max_share exceeds the threshold");
    if (gap < -kRoundedDocumentTolerance && metrics.max_share_warning)
        throw std::invalid_argument("max_share_warning must be false when max_share is within the threshold");
}
} // namespace

/*
{
  "責務": {
    "deserialize_league_diversity_metrics": "schemaとversionを検証してJSON文書から多様性指標を復元し、内容の整合も確かめる"
  },
  "処理": [
    "JSONを厳密に構文解析する",
    "schemaがkadoka.league_diversity_metricsであることを確認する",
    "versionが対応版（1）であることを確認する",
    "各フィールドの型と存在を確認して値を復元する",
    "復元した内容が計算規則と整合するかを検証する"
  ],
  "引数": {
    "json": "読み込む文書"
  },
  "戻り値": {
    "metrics": "復元した多様性指標"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "JSON構文エラー、schemaの不一致、未知のversion、必須フィールドの欠落や型違い、寄与率・件数・合計・警告の不整合"
  }
}
*/
LeagueDiversityMetrics deserialize_league_diversity_metrics(std::string_view json) {
    const JsonValue root = JsonParser(json).parse_document();
    if (root.kind != JsonKind::object)
        throw std::invalid_argument("document must be a JSON object");

    // 他形式の文書や未知の版は、内容を解釈する前に拒否する
    if (as_string(require_member(root, "schema")) != kLeagueDiversitySchemaName)
        throw std::invalid_argument("schema name mismatch");
    if (as_uint64(require_member(root, "version")) != kLeagueDiversitySchemaVersion)
        throw std::invalid_argument("unsupported league diversity metrics version");

    LeagueDiversityMetrics metrics;
    metrics.total_samples = as_uint64(require_member(root, "total_samples"));
    metrics.participant_count = as_uint32(require_member(root, "participant_count"));
    metrics.effective_participants = as_double(require_member(root, "effective_participants"));
    metrics.entropy_nats = as_double(require_member(root, "entropy_nats"));
    metrics.normalized_entropy = as_double(require_member(root, "normalized_entropy"));
    metrics.max_share = as_double(require_member(root, "max_share"));
    metrics.max_share_participant_id = as_string(require_member(root, "max_share_participant_id"));
    metrics.max_share_threshold = as_double(require_member(root, "max_share_threshold"));
    metrics.max_share_warning = as_bool(require_member(root, "max_share_warning"));

    for (const JsonValue& item : as_array(require_member(root, "participants"))) {
        ParticipantContribution entry;
        entry.participant_id = as_string(require_member(item, "participant_id"));
        entry.family = optional_string(require_member(item, "family"));
        entry.sample_count = as_uint64(require_member(item, "sample_count"));
        entry.share = as_double(require_member(item, "share"));
        metrics.participants.push_back(std::move(entry));
    }

    const JsonValue& effective_families = require_member(root, "effective_families");
    if (effective_families.kind != JsonKind::null_value)
        metrics.effective_families = as_double(effective_families);

    for (const JsonValue& item : as_array(require_member(root, "families"))) {
        FamilyContribution entry;
        entry.family = as_string(require_member(item, "family"));
        entry.participant_count = as_uint32(require_member(item, "participant_count"));
        entry.sample_count = as_uint64(require_member(item, "sample_count"));
        entry.share = as_double(require_member(item, "share"));
        metrics.families.push_back(std::move(entry));
    }

    const JsonValue& outcomes = require_member(root, "outcomes");
    if (outcomes.kind != JsonKind::null_value) {
        LeagueOutcomeSummary summary;
        summary.wins = as_uint64(require_member(outcomes, "wins"));
        summary.draws = as_uint64(require_member(outcomes, "draws"));
        summary.losses = as_uint64(require_member(outcomes, "losses"));
        summary.reported_participants = as_uint32(require_member(outcomes, "reported_participants"));
        summary.entropy_nats = as_double(require_member(outcomes, "entropy_nats"));
        metrics.outcomes = summary;
    }

    // 型が合っていても内容が計算規則と矛盾する文書は、再直列化の前に拒否する
    validate_document_contents(metrics);
    return metrics;
}

} // namespace kadoka::dataset
