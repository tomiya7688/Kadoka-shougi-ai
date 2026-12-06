#include "kadoka/training/training_template_registry.hpp"

#include "kadoka/dataset/dataset_recipe_resolver.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::training {
namespace {

// 識別子・表示名・件数・値域の上限。
constexpr std::size_t kMaxIdentifierLength = 64;
constexpr std::size_t kMaxDisplayNameBytes = 128;
constexpr std::size_t kMaxHyperparameters = 64;
constexpr std::size_t kMaxDatasetRoles = 16;
constexpr std::size_t kMaxCheckpointFields = 64;
constexpr std::size_t kMaxFeatureSets = 32;
constexpr std::uint32_t kMaxCheckpointSchema = 1000;
constexpr std::uint32_t kMaxMemoryMb = 1U << 20;
constexpr std::uint32_t kMaxTemplateVersion = 1000000;
// JSONの入れ子の上限。深すぎる入力で再帰が溢れないようにする。
constexpr std::size_t kMaxJsonDepth = 32;
constexpr char kHexDigits[] = "0123456789abcdef";

/*
{
  "責務": {
    "throw_registry_error": "構造化例外を種別・項目パス・説明つきで送出する"
  },
  "引数": {
    "code": "失敗種別",
    "field": "失敗した項目パス",
    "message": "日本語の説明"
  },
  "戻り値": {
    "void": "返らない"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "常に送出する"
  }
}
*/
[[noreturn]] void throw_registry_error(TemplateRegistryErrorCode code, std::string field, std::string message) {
    throw TrainingTemplateRegistryError(code, std::move(field), std::move(message));
}

/*
{
  "責務": {
    "child": "親の項目パスに子の項目名を連結する"
  },
  "処理": [
    "親が空なら子の名前だけを返す",
    "そうでなければ「親.子」を返す"
  ],
  "引数": {
    "base": "親の項目パス",
    "name": "子の項目名"
  },
  "戻り値": {
    "string": "連結した項目パス"
  }
}
*/
std::string child(const std::string& base, std::string_view name) {
    return base.empty() ? std::string(name) : base + "." + std::string(name);
}

/*
{
  "責務": {
    "indexed": "項目パスに添字を付ける"
  },
  "引数": {
    "base": "項目パス",
    "index": "添字"
  },
  "戻り値": {
    "string": "「項目[添字]」形式の項目パス"
  }
}
*/
std::string indexed(const std::string& base, std::size_t index) {
    return base + "[" + std::to_string(index) + "]";
}

/*
{
  "責務": {
    "add_issue": "検証で見つかった問題を一覧へ追加する"
  },
  "引数": {
    "issues": "追加先",
    "code": "問題種別",
    "field": "項目パス",
    "message": "説明"
  },
  "副作用": {
    "issues": "1件追加する"
  }
}
*/
void add_issue(std::vector<TemplateValidationIssue>& issues, TemplateRegistryErrorCode code, std::string field,
               std::string message) {
    issues.push_back(TemplateValidationIssue{code, std::move(field), std::move(message)});
}

/*
{
  "責務": {
    "is_whole": "数値が整数値かを判定する"
  },
  "引数": {
    "value": "判定する値（有限値を前提とする）"
  },
  "戻り値": {
    "bool": "整数値ならtrue"
  }
}
*/
bool is_whole(double value) {
    return std::trunc(value) == value;
}

/*
{
  "責務": {
    "is_identifier": "識別子（小文字英字で始まり、英小文字・数字・_のみ、64文字以内）か判定する"
  },
  "引数": {
    "text": "判定する文字列"
  },
  "戻り値": {
    "bool": "識別子形式ならtrue"
  }
}
*/
bool is_identifier(std::string_view text) {
    if (text.empty() || text.size() > kMaxIdentifierLength)
        return false;
    if (text.front() < 'a' || text.front() > 'z')
        return false;
    return std::all_of(text.begin() + 1, text.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

/*
{
  "責務": {
    "is_slug": "テンプレート識別子・アーキテクチャ識別子の形式（識別子に-を加えたもの）か判定する"
  },
  "引数": {
    "text": "判定する文字列"
  },
  "戻り値": {
    "bool": "形式に合えばtrue"
  }
}
*/
bool is_slug(std::string_view text) {
    if (text.empty() || text.size() > kMaxIdentifierLength)
        return false;
    if (text.front() < 'a' || text.front() > 'z')
        return false;
    return std::all_of(text.begin() + 1, text.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
}

/*
{
  "責務": {
    "is_valid_utf8": "バイト列が整形されたUTF-8かを判定する（サロゲートと過長形式は拒否）"
  },
  "処理": [
    "先頭バイトから系列長を決め、続くバイトの許容範囲を確認する"
  ],
  "引数": {
    "text": "判定するバイト列"
  },
  "戻り値": {
    "bool": "整形されたUTF-8ならtrue"
  }
}
*/
bool is_valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        if (lead < 0x80) {
            ++i;
            continue;
        }
        // 2バイト目の許容範囲。過長形式とサロゲートを除くため先頭バイトごとに絞る。
        std::size_t length = 0;
        unsigned char second_min = 0x80;
        unsigned char second_max = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            if (lead == 0xE0)
                second_min = 0xA0;
            if (lead == 0xED)
                second_max = 0x9F;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            if (lead == 0xF0)
                second_min = 0x90;
            if (lead == 0xF4)
                second_max = 0x8F;
        } else {
            return false;
        }
        if (i + length > text.size())
            return false;
        for (std::size_t k = 1; k < length; ++k) {
            const auto byte = static_cast<unsigned char>(text[i + k]);
            const unsigned char low = (k == 1) ? second_min : static_cast<unsigned char>(0x80);
            const unsigned char high = (k == 1) ? second_max : static_cast<unsigned char>(0xBF);
            if (byte < low || byte > high)
                return false;
        }
        i += length;
    }
    return true;
}

/*
{
  "責務": {
    "validate_name_list": "識別子の一覧を空・件数・形式・重複の観点で検証する"
  },
  "処理": [
    "空でないことと件数上限を確認する",
    "各要素の識別子形式を確認する",
    "重複を集合で検出する"
  ],
  "引数": {
    "names": "検証する一覧",
    "field": "項目パス",
    "max_count": "件数の上限",
    "issues": "問題の追加先"
  },
  "副作用": {
    "issues": "問題を追加する"
  }
}
*/
void validate_name_list(const std::vector<std::string>& names, const std::string& field, std::size_t max_count,
                        std::vector<TemplateValidationIssue>& issues) {
    if (names.empty())
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, field, "1件以上必要です");
    if (names.size() > max_count)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, field, "件数が上限を超えています");
    std::set<std::string> seen;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string path = indexed(field, i);
        if (!is_identifier(names[i]))
            add_issue(issues, TemplateRegistryErrorCode::InvalidField, path,
                      "識別子形式（小文字英字で始まる英小文字・数字・_）ではありません");
        // 同じ名前が2回現れたら重複として記録する。
        if (!seen.insert(names[i]).second)
            add_issue(issues, TemplateRegistryErrorCode::DuplicateEntry, path, "同じ名前が重複しています");
    }
}

/*
{
  "責務": {
    "validate_dataset_role_names": "必須の役割がDatasetRoleの名前（training・validation・benchmark・league_eval）であることを検査する"
  },
  "引数": {
    "names": "検査する役割名の一覧",
    "field": "問題の経路の基になる項目名",
    "issues": "問題を追加する一覧"
  },
  "処理": [
    "1: 各名前をDatasetRoleの安定した名前として解析する",
    "2: 解析できない名前はInvalidFieldとして記録する"
  ],
  "副作用": [
    "issuesへ問題を追加する"
  ]
}
*/
void validate_dataset_role_names(const std::vector<std::string>& names, const std::string& field,
                                 std::vector<TemplateValidationIssue>& issues) {
    // 用途ではない名前（生成元の種類など）を役割として使うと、datasetと結び付かないため拒否する
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (!::kadoka::dataset::parse_dataset_role(names[i]))
            add_issue(issues, TemplateRegistryErrorCode::InvalidField, indexed(field, i),
                      "DatasetRoleの名前（training・validation・benchmark・league_eval）ではありません");
    }
}

/*
{
  "責務": {
    "validate_display_name": "表示名の空白のみ・長さ・UTF-8・制御文字を検証する"
  },
  "引数": {
    "name": "表示名",
    "issues": "問題の追加先"
  },
  "副作用": {
    "issues": "問題を追加する"
  }
}
*/
void validate_display_name(const std::string& name, std::vector<TemplateValidationIssue>& issues) {
    // 空文字もここで空白のみとして扱う。
    const bool blank =
        std::all_of(name.begin(), name.end(), [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; });
    if (blank)
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "display_name", "空白のみの表示名は使えません");
    if (name.size() > kMaxDisplayNameBytes)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, "display_name", "表示名は128バイト以内です");
    if (!is_valid_utf8(name))
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "display_name", "UTF-8として不正です");
    if (std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; }))
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "display_name", "制御文字は使えません");
}

/*
{
  "責務": {
    "validate_hyperparameters": "ハイパーパラメータの名前・有限性・範囲・整数指定・重複を検証する"
  },
  "処理": [
    "件数上限を確認する",
    "名前の形式と重複を確認する",
    "値が有限かを確認し、最小値・最大値・既定値の順序と範囲を確認する",
    "整数指定の項目は3つの値がすべて整数であることを確認する"
  ],
  "引数": {
    "ranges": "検証する範囲の一覧",
    "issues": "問題の追加先"
  },
  "副作用": {
    "issues": "問題を追加する"
  }
}
*/
void validate_hyperparameters(const std::vector<HyperparameterRange>& ranges,
                              std::vector<TemplateValidationIssue>& issues) {
    if (ranges.size() > kMaxHyperparameters)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, "hyperparameters", "件数が上限を超えています");
    std::set<std::string> seen;
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const HyperparameterRange& range = ranges[i];
        const std::string path = indexed("hyperparameters", i);
        if (!is_identifier(range.name))
            add_issue(issues, TemplateRegistryErrorCode::InvalidField, path + ".name", "識別子形式ではありません");
        else if (!seen.insert(range.name).second)
            add_issue(issues, TemplateRegistryErrorCode::DuplicateEntry, path + ".name", "同じ名前が重複しています");

        // NaNと無限大は範囲比較が成り立たないので、先に有限性を確認する。
        if (!std::isfinite(range.minimum) || !std::isfinite(range.maximum) || !std::isfinite(range.default_value)) {
            add_issue(issues, TemplateRegistryErrorCode::InvalidField, path + ".value", "有限の数値のみ使えます");
            continue;
        }
        if (range.minimum > range.maximum) {
            add_issue(issues, TemplateRegistryErrorCode::OutOfRange, path + ".maximum", "最大値は最小値以上が必要です");
            continue;
        }
        if (range.default_value < range.minimum || range.default_value > range.maximum)
            add_issue(issues, TemplateRegistryErrorCode::OutOfRange, path + ".default_value",
                      "既定値は最小値以上最大値以下が必要です");
        if (range.integer && !(is_whole(range.minimum) && is_whole(range.maximum) && is_whole(range.default_value)))
            add_issue(issues, TemplateRegistryErrorCode::InvalidField, path + ".integer",
                      "整数指定の項目は整数値のみ使えます");
    }
}

/*
{
  "責務": {
    "validate_hardware": "ハードウェア要件の値域と組み合わせを検証する"
  },
  "引数": {
    "hw": "検証するハードウェア要件",
    "issues": "問題の追加先"
  },
  "副作用": {
    "issues": "問題を追加する"
  }
}
*/
void validate_hardware(const HardwareHints& hw, std::vector<TemplateValidationIssue>& issues) {
    if (hw.min_memory_mb > kMaxMemoryMb)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, "hardware.min_memory_mb", "1048576MB以下です");
    const bool known_precision =
        hw.preferred_precision == "fp32" || hw.preferred_precision == "bf16" || hw.preferred_precision == "fp16";
    if (!known_precision)
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "hardware.preferred_precision",
                  "fp32・bf16・fp16のいずれかです");
    // GPU必須なのに優先しない、という矛盾を拒否する。
    if (hw.gpu_required && !hw.gpu_preferred)
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "hardware.gpu_preferred",
                  "gpu_requiredがtrueのときは必ずtrueが必要です");
}

/*
{
  "責務": {
    "validate_compatibility": "互換メタデータの識別子・checkpoint版の範囲・特徴セットを検証する"
  },
  "引数": {
    "compat": "検証する互換情報",
    "issues": "問題の追加先"
  },
  "副作用": {
    "issues": "問題を追加する"
  }
}
*/
void validate_compatibility(const CompatibilityMetadata& compat, std::vector<TemplateValidationIssue>& issues) {
    if (!is_slug(compat.architecture_id))
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "compatibility.architecture_id",
                  "小文字英字で始まり、英小文字・数字・_・-のみ、64文字以内です");
    const bool min_ok = compat.min_checkpoint_schema >= 1 && compat.min_checkpoint_schema <= kMaxCheckpointSchema;
    const bool max_ok = compat.max_checkpoint_schema >= 1 && compat.max_checkpoint_schema <= kMaxCheckpointSchema;
    if (!min_ok)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, "compatibility.min_checkpoint_schema",
                  "1以上1000以下です");
    if (!max_ok)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, "compatibility.max_checkpoint_schema",
                  "1以上1000以下です");
    // 両方が範囲内のときだけ大小関係を見る。
    if (min_ok && max_ok && compat.min_checkpoint_schema > compat.max_checkpoint_schema)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, "compatibility.max_checkpoint_schema",
                  "最大版は最小版以上が必要です");
    validate_name_list(compat.input_feature_sets, "compatibility.input_feature_sets", kMaxFeatureSets, issues);
}

/*
{
  "責務": {
    "JsonKind": "構文解析したJSON値の種類を表す"
  },
  "処理": [],
  "補足": [
    "数値は有限の倍精度として扱い、整数かどうかは利用側で判定する"
  ]
}
*/
enum class JsonKind { Null, Boolean, Number, String, Array, Object };

/*
{
  "責務": {
    "JsonValue": "構文解析済みのJSON値を木構造で保持する"
  },
  "フィールド": {
    "kind": "値の種類",
    "boolean": "真偽値",
    "number": "数値",
    "text": "文字列",
    "items": "配列の要素",
    "keys": "オブジェクトのキー",
    "values": "オブジェクトの値。keysと添字が対応する"
  },
  "補足": [
    "重複キーは解析時に拒否する"
  ]
}
*/
struct JsonValue {
    JsonKind kind{JsonKind::Null};
    bool boolean{false};
    double number{0.0};
    std::string text{};
    std::vector<JsonValue> items{};
    std::vector<std::string> keys{};
    std::vector<JsonValue> values{};
};

/*
{
  "責務": {
    "JsonParser": "JSON文字列を再帰下降で解析し、JsonValueの木を作る"
  },
  "フィールド": {
    "text_": "入力全体",
    "pos_": "現在の読み取り位置"
  },
  "補足": [
    "入れ子はkMaxJsonDepthまで受け付ける",
    "ファイルやネットワークには触れない"
  ]
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": {
        "JsonParser": "入力文字列を保持して解析の準備をする"
      },
      "処理": [
        "入力を保存し、読み取り位置を先頭にする"
      ],
      "引数": {
        "text": "解析する文字列（呼び出し中は生存していること）"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    explicit JsonParser(std::string_view text) : text_(text) {}

    /*
    {
      "責務": {
        "parse_document": "入力全体を1つのJSON値として解析する"
      },
      "処理": [
        "空白を読み飛ばして値を解析する",
        "末尾に余分な文字がないことを確認する"
      ],
      "戻り値": {
        "JsonValue": "解析したルート値"
      },
      "副作用": {
        "pos_": "読み取り位置を進める"
      },
      "エラー": {
        "MalformedJson": "構文が不正なとき"
      }
    }
    */
    JsonValue parse_document() {
        skip_whitespace();
        JsonValue root = parse_value(0);
        skip_whitespace();
        if (pos_ != text_.size())
            fail("JSONの末尾に余分な文字があります");
        return root;
    }

  private:
    /*
    {
      "責務": {
        "fail": "構文不正を理由と位置つきでMalformedJsonとして送出する"
      },
      "引数": {
        "reason": "日本語の理由"
      },
      "戻り値": {
        "void": "返らない"
      },
      "エラー": {
        "MalformedJson": "常に送出する"
      }
    }
    */
    [[noreturn]] void fail(const std::string& reason) const {
        throw_registry_error(TemplateRegistryErrorCode::MalformedJson, "",
                             reason + "（位置 " + std::to_string(pos_) + "）");
    }

    /*
    {
      "責務": {
        "peek": "現在位置の文字を読むが進めない"
      },
      "戻り値": {
        "char": "現在の文字。末尾なら終端記号として'\\0'"
      }
    }
    */
    [[nodiscard]] char peek() const {
        return pos_ < text_.size() ? text_[pos_] : '\0';
    }

    /*
    {
      "責務": {
        "next_char": "現在位置の文字を読み、位置を1つ進める"
      },
      "戻り値": {
        "char": "読んだ文字"
      },
      "副作用": {
        "pos_": "1つ進める"
      },
      "エラー": {
        "MalformedJson": "末尾に達しているとき"
      }
    }
    */
    char next_char() {
        if (pos_ >= text_.size())
            fail("入力が途中で終わっています");
        return text_[pos_++];
    }

    /*
    {
      "責務": {
        "skip_whitespace": "JSONの空白文字（空白・タブ・改行・復帰）を読み飛ばす"
      },
      "副作用": {
        "pos_": "空白の分だけ進める"
      }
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
        "parse_value": "現在位置の値（オブジェクト・配列・文字列・真偽・null・数値）を解析する"
      },
      "処理": [
        "入れ子の深さを確認する",
        "先頭文字で値の種類を決める"
      ],
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "JsonValue": "解析した値"
      },
      "副作用": {
        "pos_": "値の末尾まで進める"
      },
      "エラー": {
        "MalformedJson": "想定しない文字や深すぎる入れ子のとき"
      }
    }
    */
    JsonValue parse_value(std::size_t depth) {
        if (depth > kMaxJsonDepth)
            fail("入れ子が深すぎます");
        skip_whitespace();
        if (pos_ >= text_.size())
            fail("値がありません");
        const char c = text_[pos_];
        if (c == '{')
            return parse_object(depth);
        if (c == '[')
            return parse_array(depth);
        if (c == '"') {
            JsonValue value;
            value.kind = JsonKind::String;
            value.text = parse_string();
            return value;
        }
        if (c == 't' || c == 'f' || c == 'n')
            return parse_keyword();
        if (c == '-' || (c >= '0' && c <= '9'))
            return parse_number();
        fail("想定しない文字です");
    }

    /*
    {
      "責務": {
        "match": "現在位置が指定の語と一致すれば読み進める"
      },
      "引数": {
        "word": "照合する語"
      },
      "戻り値": {
        "bool": "一致して読み進めたらtrue"
      },
      "副作用": {
        "pos_": "一致したとき語の長さだけ進める"
      }
    }
    */
    bool match(std::string_view word) {
        if (text_.substr(pos_, word.size()) != word)
            return false;
        pos_ += word.size();
        return true;
    }

    /*
    {
      "責務": {
        "parse_keyword": "true・false・nullのいずれかを解析する"
      },
      "処理": [
        "3語を順に照合する",
        "一致しなければ構文不正とする"
      ],
      "戻り値": {
        "JsonValue": "真偽値またはnullの値"
      },
      "副作用": {
        "pos_": "語の末尾まで進める"
      },
      "エラー": {
        "MalformedJson": "3語のどれにも一致しないとき"
      }
    }
    */
    JsonValue parse_keyword() {
        JsonValue value;
        if (match("true")) {
            value.kind = JsonKind::Boolean;
            value.boolean = true;
        } else if (match("false")) {
            value.kind = JsonKind::Boolean;
            value.boolean = false;
        } else if (match("null")) {
            value.kind = JsonKind::Null;
        } else {
            fail("不正なリテラルです");
        }
        return value;
    }

    /*
    {
      "責務": {
        "skip_digits": "10進数字が続く限り読み進める"
      },
      "副作用": {
        "pos_": "数字の分だけ進める"
      }
    }
    */
    void skip_digits() {
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
            ++pos_;
    }

    /*
    {
      "責務": {
        "parse_number": "JSONの数値文法に従って数値を解析する"
      },
      "処理": [
        "符号・整数部・小数部・指数部を文法どおりに読む",
        "読んだ範囲をfrom_charsで倍精度へ変換する",
        "有限値でなければ拒否する"
      ],
      "戻り値": {
        "JsonValue": "数値の値"
      },
      "副作用": {
        "pos_": "数値の末尾まで進める"
      },
      "エラー": {
        "MalformedJson": "文法不正・変換不能・無限大になるとき"
      }
    }
    */
    JsonValue parse_number() {
        const std::size_t start = pos_;
        if (peek() == '-')
            ++pos_;
        if (!(peek() >= '0' && peek() <= '9'))
            fail("数値の桁がありません");
        // 先頭の0の後に数字を続けることはJSONで許されない。
        if (peek() == '0')
            ++pos_;
        else
            skip_digits();
        if (peek() == '.') {
            ++pos_;
            if (!(peek() >= '0' && peek() <= '9'))
                fail("小数部の桁がありません");
            skip_digits();
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-')
                ++pos_;
            if (!(peek() >= '0' && peek() <= '9'))
                fail("指数部の桁がありません");
            skip_digits();
        }
        double number = 0.0;
        const char* first = text_.data() + start;
        const char* last = text_.data() + pos_;
        const auto [ptr, ec] = std::from_chars(first, last, number);
        if (ec != std::errc() || ptr != last || !std::isfinite(number))
            fail("数値を読み取れません");
        JsonValue value;
        value.kind = JsonKind::Number;
        value.number = number;
        return value;
    }

    /*
    {
      "責務": {
        "parse_hex4": "\\uに続く4桁の16進数を読む"
      },
      "処理": [
        "4文字を16進として読む",
        "サロゲート範囲は未対応として拒否する"
      ],
      "戻り値": {
        "uint32_t": "コードポイント"
      },
      "副作用": {
        "pos_": "4文字の分だけ進める"
      },
      "エラー": {
        "MalformedJson": "桁不足・16進でない文字・サロゲートのとき"
      }
    }
    */
    std::uint32_t parse_hex4() {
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
                fail("16進数ではありません");
            code = code * 16 + digit;
        }
        if (code >= 0xD800 && code <= 0xDFFF)
            fail("サロゲート文字は未対応です");
        return code;
    }

    /*
    {
      "責務": {
        "append_utf8": "コードポイントをUTF-8バイト列として追記する"
      },
      "引数": {
        "out": "追記先",
        "code": "サロゲートを除くコードポイント"
      },
      "副作用": {
        "out": "1〜3バイト追記する"
      }
    }
    */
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

    /*
    {
      "責務": {
        "parse_string": "開きの引用符から閉じまでのJSON文字列を解析する"
      },
      "処理": [
        "通常文字は追記する",
        "\\で始まる逸脱はエスケープとして変換する",
        "制御文字は拒否する"
      ],
      "戻り値": {
        "string": "解析した文字列"
      },
      "副作用": {
        "pos_": "閉じの引用符まで進める"
      },
      "エラー": {
        "MalformedJson": "閉じていない・不正なエスケープ・制御文字があるとき"
      }
    }
    */
    std::string parse_string() {
        ++pos_;
        std::string out;
        while (true) {
            const char c = next_char();
            if (c == '"')
                return out;
            if (static_cast<unsigned char>(c) < 0x20)
                fail("文字列内の制御文字は使えません");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            const char esc = next_char();
            switch (esc) {
            case '"':
                out.push_back('"');
                break;
            case '\\':
                out.push_back('\\');
                break;
            case '/':
                out.push_back('/');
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
            case 'u':
                append_utf8(out, parse_hex4());
                break;
            default:
                fail("不正なエスケープです");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_array": "角括弧で囲まれた配列を解析する"
      },
      "処理": [
        "要素を順に解析し、区切りのカンマか閉じの角括弧を確認する"
      ],
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "JsonValue": "配列の値"
      },
      "副作用": {
        "pos_": "閉じの角括弧まで進める"
      },
      "エラー": {
        "MalformedJson": "区切りが不正なとき"
      }
    }
    */
    JsonValue parse_array(std::size_t depth) {
        JsonValue value;
        value.kind = JsonKind::Array;
        ++pos_;
        skip_whitespace();
        if (peek() == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            value.items.push_back(parse_value(depth + 1));
            skip_whitespace();
            const char c = next_char();
            if (c == ']')
                return value;
            if (c != ',')
                fail("配列の区切りが不正です");
        }
    }

    /*
    {
      "責務": {
        "parse_object": "波括弧で囲まれたオブジェクトを解析し、重複キーを拒否する"
      },
      "処理": [
        "キーを文字列として読む",
        "既出のキーなら重複として拒否する",
        "コロンと値を読み、区切りを確認する"
      ],
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "JsonValue": "オブジェクトの値"
      },
      "副作用": {
        "pos_": "閉じの波括弧まで進める"
      },
      "エラー": {
        "MalformedJson": "構文が不正なとき",
        "DuplicateEntry": "同じキーが2回現れたとき"
      }
    }
    */
    JsonValue parse_object(std::size_t depth) {
        JsonValue value;
        value.kind = JsonKind::Object;
        ++pos_;
        skip_whitespace();
        if (peek() == '}') {
            ++pos_;
            return value;
        }
        // 重複検査は集合で行い、キー数に対して二乗の時間がかからないようにする
        std::set<std::string> seen_keys;
        while (true) {
            skip_whitespace();
            if (peek() != '"')
                fail("キーは文字列である必要があります");
            std::string key = parse_string();
            if (!seen_keys.insert(key).second)
                throw_registry_error(TemplateRegistryErrorCode::DuplicateEntry, key, "同じキーが重複しています");
            value.keys.push_back(key);
            skip_whitespace();
            if (next_char() != ':')
                fail(":がありません");
            value.values.push_back(parse_value(depth + 1));
            skip_whitespace();
            const char c = next_char();
            if (c == '}')
                return value;
            if (c != ',')
                fail("オブジェクトの区切りが不正です");
        }
    }

    // 解析対象の入力。呼び出し元が寿命を保証する。
    std::string_view text_{};
    // 現在の読み取り位置。
    std::size_t pos_{0};
};

/*
{
  "責務": {
    "find_member": "オブジェクトから指定キーの値を探す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー"
  },
  "戻り値": {
    "JsonValue*": "見つかれば値への参照。なければnullptr"
  }
}
*/
const JsonValue* find_member(const JsonValue& object, std::string_view name) {
    for (std::size_t i = 0; i < object.keys.size(); ++i) {
        if (object.keys[i] == name)
            return &object.values[i];
    }
    return nullptr;
}

/*
{
  "責務": {
    "require_kind": "値の種類が期待どおりか確認する"
  },
  "引数": {
    "value": "確認する値",
    "kind": "期待する種類",
    "path": "項目パス",
    "expected": "日本語の種類名"
  },
  "エラー": {
    "TypeMismatch": "種類が一致しないとき"
  }
}
*/
void require_kind(const JsonValue& value, JsonKind kind, const std::string& path, const char* expected) {
    if (value.kind != kind)
        throw_registry_error(TemplateRegistryErrorCode::TypeMismatch, path, std::string(expected) + "が必要です");
}

/*
{
  "責務": {
    "reject_unknown_members": "許可されていないキーを拒否する"
  },
  "引数": {
    "object": "確認するオブジェクト",
    "allowed": "許可するキー",
    "path": "項目パス"
  },
  "エラー": {
    "UnknownField": "未知のキーがあるとき"
  }
}
*/
void reject_unknown_members(const JsonValue& object, std::initializer_list<std::string_view> allowed,
                            const std::string& path) {
    for (const std::string& key : object.keys) {
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw_registry_error(TemplateRegistryErrorCode::UnknownField, child(path, key), "未知の項目です");
    }
}

/*
{
  "責務": {
    "require_member": "必須のキーを取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "JsonValue": "キーに対応する値への参照"
  },
  "エラー": {
    "InvalidField": "キーがないとき"
  }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue* value = find_member(object, name);
    if (value == nullptr)
        throw_registry_error(TemplateRegistryErrorCode::InvalidField, child(path, name), "必須項目がありません");
    return *value;
}

/*
{
  "責務": {
    "as_uint32": "数値の値を0以上uint32以下の整数として取り出す"
  },
  "処理": [
    "数値であることを確認する",
    "整数であることを確認する",
    "範囲を確認して変換する"
  ],
  "引数": {
    "value": "変換する値",
    "path": "項目パス"
  },
  "戻り値": {
    "uint32_t": "変換した値"
  },
  "エラー": {
    "TypeMismatch": "数値でないとき",
    "InvalidField": "整数でないとき",
    "OutOfRange": "範囲外のとき"
  }
}
*/
std::uint32_t as_uint32(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Number, path, "数値");
    if (!is_whole(value.number))
        throw_registry_error(TemplateRegistryErrorCode::InvalidField, path, "整数が必要です");
    if (value.number < 0.0 || value.number > static_cast<double>(std::numeric_limits<std::uint32_t>::max()))
        throw_registry_error(TemplateRegistryErrorCode::OutOfRange, path, "32ビット符号なし整数の範囲外です");
    return static_cast<std::uint32_t>(value.number);
}

/*
{
  "責務": {
    "string_member": "必須の文字列項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "string": "文字列の値"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "文字列でない"
  }
}
*/
std::string string_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::String, child(path, name), "文字列");
    return value.text;
}

/*
{
  "責務": {
    "number_member": "必須の数値項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "double": "数値の値"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "数値でない"
  }
}
*/
double number_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::Number, child(path, name), "数値");
    return value.number;
}

/*
{
  "責務": {
    "bool_member": "必須の真偽値項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "bool": "真偽値"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "真偽値でない"
  }
}
*/
bool bool_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::Boolean, child(path, name), "真偽値");
    return value.boolean;
}

/*
{
  "責務": {
    "array_member": "必須の配列項目への参照を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "JsonValue": "配列の値への参照"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "配列でない"
  }
}
*/
const JsonValue& array_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& value = require_member(object, name, path);
    require_kind(value, JsonKind::Array, child(path, name), "配列");
    return value;
}

/*
{
  "責務": {
    "string_array_member": "必須の文字列配列項目を取り出す"
  },
  "引数": {
    "object": "オブジェクト",
    "name": "キー",
    "path": "オブジェクトの項目パス"
  },
  "戻り値": {
    "vector<string>": "文字列の一覧"
  },
  "エラー": {
    "InvalidField": "キーがない",
    "TypeMismatch": "配列でない、または要素が文字列でない"
  }
}
*/
std::vector<std::string> string_array_member(const JsonValue& object, std::string_view name, const std::string& path) {
    const JsonValue& array = array_member(object, name, path);
    std::vector<std::string> result;
    for (std::size_t i = 0; i < array.items.size(); ++i) {
        require_kind(array.items[i], JsonKind::String, indexed(child(path, name), i), "文字列");
        result.push_back(array.items[i].text);
    }
    return result;
}

/*
{
  "責務": {
    "parse_hyperparameter": "ハイパーパラメータ1件のJSONを復元する"
  },
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "HyperparameterRange": "復元した範囲"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし",
    "TypeMismatch": "型が違う"
  }
}
*/
HyperparameterRange parse_hyperparameter(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(value, {"name", "minimum", "maximum", "default_value", "integer"}, path);
    HyperparameterRange range;
    range.name = string_member(value, "name", path);
    range.minimum = number_member(value, "minimum", path);
    range.maximum = number_member(value, "maximum", path);
    range.default_value = number_member(value, "default_value", path);
    range.integer = bool_member(value, "integer", path);
    return range;
}

/*
{
  "責務": {
    "parse_hardware": "ハードウェア要件のJSONを復元する"
  },
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "HardwareHints": "復元したハードウェア要件"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし",
    "TypeMismatch": "型が違う"
  }
}
*/
HardwareHints parse_hardware(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(value, {"gpu_required", "gpu_preferred", "min_memory_mb", "preferred_precision"}, path);
    HardwareHints hw;
    hw.gpu_required = bool_member(value, "gpu_required", path);
    hw.gpu_preferred = bool_member(value, "gpu_preferred", path);
    hw.min_memory_mb = as_uint32(require_member(value, "min_memory_mb", path), child(path, "min_memory_mb"));
    hw.preferred_precision = string_member(value, "preferred_precision", path);
    return hw;
}

/*
{
  "責務": {
    "parse_compatibility": "互換メタデータのJSONを復元する"
  },
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "CompatibilityMetadata": "復元した互換情報"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし",
    "TypeMismatch": "型が違う"
  }
}
*/
CompatibilityMetadata parse_compatibility(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(
        value, {"architecture_id", "min_checkpoint_schema", "max_checkpoint_schema", "input_feature_sets"}, path);
    CompatibilityMetadata compat;
    compat.architecture_id = string_member(value, "architecture_id", path);
    compat.min_checkpoint_schema =
        as_uint32(require_member(value, "min_checkpoint_schema", path), child(path, "min_checkpoint_schema"));
    compat.max_checkpoint_schema =
        as_uint32(require_member(value, "max_checkpoint_schema", path), child(path, "max_checkpoint_schema"));
    compat.input_feature_sets = string_array_member(value, "input_feature_sets", path);
    return compat;
}

/*
{
  "責務": {
    "parse_template": "テンプレート1件のJSONを復元する（値の検証は登録時に行う）"
  },
  "処理": [
    "未知項目を拒否する",
    "各項目を型に従って取り出す",
    "学習方式名を列挙値へ変換する"
  ],
  "引数": {
    "value": "JSONオブジェクト",
    "path": "項目パス"
  },
  "戻り値": {
    "TrainingTemplate": "復元したテンプレート"
  },
  "エラー": {
    "UnknownField": "未知の項目",
    "InvalidField": "必須項目なし・未知の学習方式",
    "TypeMismatch": "型が違う"
  }
}
*/
TrainingTemplate parse_template(const JsonValue& value, const std::string& path) {
    require_kind(value, JsonKind::Object, path, "オブジェクト");
    reject_unknown_members(value,
                           {"template_id", "version", "display_name", "trainer_type", "hyperparameters",
                            "required_dataset_roles", "required_checkpoint_fields", "hardware", "compatibility"},
                           path);
    TrainingTemplate tmpl;
    tmpl.template_id = string_member(value, "template_id", path);
    tmpl.version = as_uint32(require_member(value, "version", path), child(path, "version"));
    tmpl.display_name = string_member(value, "display_name", path);
    const std::string type_name = string_member(value, "trainer_type", path);
    const std::optional<TrainerType> type = parse_trainer_type(type_name);
    if (!type)
        throw_registry_error(TemplateRegistryErrorCode::InvalidField, child(path, "trainer_type"),
                             "未知の学習方式です");
    tmpl.trainer_type = *type;

    const JsonValue& ranges = array_member(value, "hyperparameters", path);
    for (std::size_t i = 0; i < ranges.items.size(); ++i)
        tmpl.hyperparameters.push_back(
            parse_hyperparameter(ranges.items[i], indexed(child(path, "hyperparameters"), i)));
    tmpl.required_dataset_roles = string_array_member(value, "required_dataset_roles", path);
    tmpl.required_checkpoint_fields = string_array_member(value, "required_checkpoint_fields", path);
    tmpl.hardware = parse_hardware(require_member(value, "hardware", path), child(path, "hardware"));
    tmpl.compatibility =
        parse_compatibility(require_member(value, "compatibility", path), child(path, "compatibility"));
    return tmpl;
}

/*
{
  "責務": {
    "append_json_string": "文字列をJSONの文字列リテラルとして追記する"
  },
  "処理": [
    "引用符と逆スラッシュをエスケープする",
    "制御文字は\\u00XX形式にする",
    "それ以外のUTF-8はそのまま書く"
  ],
  "引数": {
    "out": "追記先",
    "value": "書く文字列"
  },
  "副作用": {
    "out": "文字列リテラルを追記する"
  }
}
*/
void append_json_string(std::string& out, std::string_view value) {
    out.push_back('"');
    for (const char raw : value) {
        const auto c = static_cast<unsigned char>(raw);
        if (raw == '"') {
            out += "\\\"";
        } else if (raw == '\\') {
            out += "\\\\";
        } else if (c < 0x20) {
            out += "\\u00";
            out.push_back(kHexDigits[c >> 4]);
            out.push_back(kHexDigits[c & 0x0F]);
        } else {
            out.push_back(raw);
        }
    }
    out.push_back('"');
}

/*
{
  "責務": {
    "append_unsigned": "符号なし整数を10進数で追記する"
  },
  "引数": {
    "out": "追記先",
    "value": "書く整数"
  },
  "副作用": {
    "out": "数字を追記する"
  }
}
*/
void append_unsigned(std::string& out, std::uint64_t value) {
    char buffer[24];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    (void)ec;
    out.append(buffer, ptr);
}

/*
{
  "責務": {
    "append_double": "有限の倍精度数値を最短の往復可能な表記で追記する"
  },
  "処理": [
    "shortest形式で文字列化する",
    "値を復元すると元と同じになる表記を使う"
  ],
  "引数": {
    "out": "追記先",
    "value": "書く数値（有限値を前提とする）"
  },
  "副作用": {
    "out": "数値表記を追記する"
  }
}
*/
void append_double(std::string& out, double value) {
    char buffer[64];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    (void)ec;
    out.append(buffer, ptr);
}

/*
{
  "責務": {
    "append_string_array": "文字列の配列をJSON配列として追記する"
  },
  "引数": {
    "out": "追記先",
    "values": "書く文字列の一覧"
  },
  "副作用": {
    "out": "配列表記を追記する"
  }
}
*/
void append_string_array(std::string& out, const std::vector<std::string>& values) {
    out.push_back('[');
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0)
            out.push_back(',');
        append_json_string(out, values[i]);
    }
    out.push_back(']');
}

/*
{
  "責務": {
    "append_template": "テンプレート1件を固定の項目順でJSONオブジェクトとして追記する"
  },
  "引数": {
    "out": "追記先",
    "tmpl": "書くテンプレート"
  },
  "副作用": {
    "out": "オブジェクト表記を追記する"
  }
}
*/
void append_template(std::string& out, const TrainingTemplate& tmpl) {
    out += "{\"template_id\":";
    append_json_string(out, tmpl.template_id);
    out += ",\"version\":";
    append_unsigned(out, tmpl.version);
    out += ",\"display_name\":";
    append_json_string(out, tmpl.display_name);
    out += ",\"trainer_type\":";
    append_json_string(out, trainer_type_name(tmpl.trainer_type));
    out += ",\"hyperparameters\":[";
    for (std::size_t i = 0; i < tmpl.hyperparameters.size(); ++i) {
        const HyperparameterRange& range = tmpl.hyperparameters[i];
        if (i > 0)
            out.push_back(',');
        out += "{\"name\":";
        append_json_string(out, range.name);
        out += ",\"minimum\":";
        append_double(out, range.minimum);
        out += ",\"maximum\":";
        append_double(out, range.maximum);
        out += ",\"default_value\":";
        append_double(out, range.default_value);
        out += ",\"integer\":";
        out += range.integer ? "true" : "false";
        out.push_back('}');
    }
    out += "],\"required_dataset_roles\":";
    append_string_array(out, tmpl.required_dataset_roles);
    out += ",\"required_checkpoint_fields\":";
    append_string_array(out, tmpl.required_checkpoint_fields);
    out += ",\"hardware\":{\"gpu_required\":";
    out += tmpl.hardware.gpu_required ? "true" : "false";
    out += ",\"gpu_preferred\":";
    out += tmpl.hardware.gpu_preferred ? "true" : "false";
    out += ",\"min_memory_mb\":";
    append_unsigned(out, tmpl.hardware.min_memory_mb);
    out += ",\"preferred_precision\":";
    append_json_string(out, tmpl.hardware.preferred_precision);
    out += "},\"compatibility\":{\"architecture_id\":";
    append_json_string(out, tmpl.compatibility.architecture_id);
    out += ",\"min_checkpoint_schema\":";
    append_unsigned(out, tmpl.compatibility.min_checkpoint_schema);
    out += ",\"max_checkpoint_schema\":";
    append_unsigned(out, tmpl.compatibility.max_checkpoint_schema);
    out += ",\"input_feature_sets\":";
    append_string_array(out, tmpl.compatibility.input_feature_sets);
    out += "}}";
}

} // namespace

/*
{
  "責務": {
    "trainer_type_name": "TrainerTypeを永続化用の文字列へ変換する"
  },
  "処理": [
    "列挙値に対応する固定文字列を返す"
  ],
  "引数": {
    "type": "変換対象の学習方式"
  },
  "戻り値": {
    "string_view": "固定の文字列。寿命は静的記憶域と同じ"
  }
}
*/
std::string_view trainer_type_name(TrainerType type) {
    switch (type) {
    case TrainerType::Supervised:
        return "supervised";
    case TrainerType::PolicyValue:
        return "policy_value";
    case TrainerType::TemporalDifference:
        return "temporal_difference";
    }
    // 列挙範囲外の値は空文字にし、検証側で未知として扱わせる。
    return "";
}

/*
{
  "責務": {
    "parse_trainer_type": "永続化用の文字列をTrainerTypeへ変換する"
  },
  "処理": [
    "既知の3文字列と完全一致するかを調べる"
  ],
  "引数": {
    "name": "判定する文字列"
  },
  "戻り値": {
    "optional<TrainerType>": "既知の値ならその学習方式。未知ならstd::nullopt"
  }
}
*/
std::optional<TrainerType> parse_trainer_type(std::string_view name) {
    for (const TrainerType type :
         {TrainerType::Supervised, TrainerType::PolicyValue, TrainerType::TemporalDifference}) {
        if (trainer_type_name(type) == name)
            return type;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "template_registry_error_name": "エラー種別を安定した英字の名前へ変換する"
  },
  "処理": [
    "列挙値に対応する名前を返す"
  ],
  "引数": {
    "code": "変換対象のエラー種別"
  },
  "戻り値": {
    "string_view": "エラー種別の名前。寿命は静的記憶域と同じ"
  }
}
*/
std::string_view template_registry_error_name(TemplateRegistryErrorCode code) {
    switch (code) {
    case TemplateRegistryErrorCode::InvalidField:
        return "InvalidField";
    case TemplateRegistryErrorCode::OutOfRange:
        return "OutOfRange";
    case TemplateRegistryErrorCode::UnknownField:
        return "UnknownField";
    case TemplateRegistryErrorCode::DuplicateEntry:
        return "DuplicateEntry";
    case TemplateRegistryErrorCode::DuplicateTemplateVersion:
        return "DuplicateTemplateVersion";
    case TemplateRegistryErrorCode::NotFound:
        return "NotFound";
    case TemplateRegistryErrorCode::TypeMismatch:
        return "TypeMismatch";
    case TemplateRegistryErrorCode::MalformedJson:
        return "MalformedJson";
    case TemplateRegistryErrorCode::UnsupportedSchemaName:
        return "UnsupportedSchemaName";
    case TemplateRegistryErrorCode::UnsupportedSchemaVersion:
        return "UnsupportedSchemaVersion";
    }
    return "Unknown";
}

/*
{
  "責務": {
    "TrainingTemplateRegistryError": "構造化例外を生成する"
  },
  "処理": [
    "種別・項目パスを保存し、説明をruntime_errorへ渡す"
  ],
  "引数": {
    "code": "失敗種別",
    "field": "失敗した項目パス",
    "message": "日本語の説明"
  },
  "副作用": {},
  "エラー": {}
}
*/
TrainingTemplateRegistryError::TrainingTemplateRegistryError(TemplateRegistryErrorCode code, std::string field,
                                                             std::string message)
    : std::runtime_error(std::move(message)), code_(code), field_(std::move(field)) {}

/*
{
  "責務": {
    "code": "失敗種別を返す"
  },
  "戻り値": {
    "TemplateRegistryErrorCode": "失敗種別"
  }
}
*/
TemplateRegistryErrorCode TrainingTemplateRegistryError::code() const noexcept {
    return code_;
}

/*
{
  "責務": {
    "field": "失敗した項目パスを返す"
  },
  "戻り値": {
    "string": "項目パス。項目に紐づかない場合は空文字"
  }
}
*/
const std::string& TrainingTemplateRegistryError::field() const noexcept {
    return field_;
}

/*
{
  "責務": {
    "validate_training_template": "テンプレートの全項目を検証し、見つかった問題をすべて返す"
  },
  "処理": [
    "識別子・版・表示名・学習方式を確認する",
    "ハイパーパラメータ・役割・checkpoint項目を確認する",
    "ハードウェア要件と互換情報を確認する"
  ],
  "引数": {
    "tmpl": "検証対象のテンプレート"
  },
  "戻り値": {
    "vector<TemplateValidationIssue>": "問題の一覧。空なら有効"
  }
}
*/
std::vector<TemplateValidationIssue> validate_training_template(const TrainingTemplate& tmpl) {
    std::vector<TemplateValidationIssue> issues;
    if (!is_slug(tmpl.template_id))
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "template_id",
                  "小文字英字で始まり、英小文字・数字・_・-のみ、64文字以内です");
    if (tmpl.version == 0 || tmpl.version > kMaxTemplateVersion)
        add_issue(issues, TemplateRegistryErrorCode::OutOfRange, "version", "版番号は1以上1000000以下です");
    validate_display_name(tmpl.display_name, issues);
    // 列挙範囲外の学習方式は文字列へ変換できないため未知として拒否する。
    if (!parse_trainer_type(trainer_type_name(tmpl.trainer_type)))
        add_issue(issues, TemplateRegistryErrorCode::InvalidField, "trainer_type", "未知の学習方式です");
    validate_hyperparameters(tmpl.hyperparameters, issues);
    validate_name_list(tmpl.required_dataset_roles, "required_dataset_roles", kMaxDatasetRoles, issues);
    validate_dataset_role_names(tmpl.required_dataset_roles, "required_dataset_roles", issues);
    validate_name_list(tmpl.required_checkpoint_fields, "required_checkpoint_fields", kMaxCheckpointFields, issues);
    validate_hardware(tmpl.hardware, issues);
    validate_compatibility(tmpl.compatibility, issues);
    return issues;
}

/*
{
  "責務": {
    "require_valid_training_template": "テンプレートが有効であることを保証し、無効なら最初の問題を例外で送出する"
  },
  "処理": [
    "validate_training_templateを実行する",
    "問題があれば先頭の問題を種別つきで送出する"
  ],
  "引数": {
    "tmpl": "検証対象のテンプレート"
  },
  "戻り値": {
    "void": "有効なら何も返さない"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "1件でも問題があるとき。種別と項目パスは先頭の問題に一致する"
  }
}
*/
void require_valid_training_template(const TrainingTemplate& tmpl) {
    const std::vector<TemplateValidationIssue> issues = validate_training_template(tmpl);
    if (issues.empty())
        return;
    const TemplateValidationIssue& first = issues.front();
    throw TrainingTemplateRegistryError(first.code, first.field, first.message);
}

/*
{
  "責務": {
    "register_template": "検証済みのテンプレートを識別子と版の組として登録する"
  },
  "処理": [
    "require_valid_training_templateで検証する",
    "同じ識別子と版が既にあれば拒否する（既存は変更しない）",
    "識別子ごとの版番号表へ格納する"
  ],
  "引数": {
    "tmpl": "登録するテンプレート（値渡し）"
  },
  "戻り値": {
    "void": "登録が完了したら何も返さない"
  },
  "副作用": {
    "templates_": "新しい版を1件追加する。失敗時は変更しない"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "検証失敗、または同じ識別子と版が登録済みのとき（DuplicateTemplateVersion）"
  }
}
*/
void TrainingTemplateRegistry::register_template(TrainingTemplate tmpl) {
    require_valid_training_template(tmpl);
    // 検証後に識別子の表を作るため、失敗しても空の識別子が残らない。
    auto& versions = templates_[tmpl.template_id];
    if (versions.contains(tmpl.version))
        throw_registry_error(TemplateRegistryErrorCode::DuplicateTemplateVersion, "version",
                             "同じ識別子と版が登録済みです。変更には新しい版を登録してください");
    const std::uint32_t version = tmpl.version;
    versions.emplace(version, std::move(tmpl));
}

/*
{
  "責務": {
    "find": "識別子と版を指定して登録済みテンプレートのコピーを返す"
  },
  "処理": [
    "識別子で表を引き、版番号で検索する",
    "見つかったものをコピーして返す"
  ],
  "引数": {
    "template_id": "テンプレート識別子",
    "version": "版番号"
  },
  "戻り値": {
    "optional<TrainingTemplate>": "見つかればコピー。なければstd::nullopt"
  }
}
*/
std::optional<TrainingTemplate> TrainingTemplateRegistry::find(std::string_view template_id,
                                                               std::uint32_t version) const {
    const auto id_it = templates_.find(template_id);
    if (id_it == templates_.end())
        return std::nullopt;
    const auto version_it = id_it->second.find(version);
    if (version_it == id_it->second.end())
        return std::nullopt;
    return version_it->second;
}

/*
{
  "責務": {
    "latest_version": "識別子の最新版番号を返す"
  },
  "処理": [
    "版番号表の最大キーを返す"
  ],
  "引数": {
    "template_id": "テンプレート識別子"
  },
  "戻り値": {
    "optional<uint32_t>": "登録があれば最大の版番号。なければstd::nullopt"
  }
}
*/
std::optional<std::uint32_t> TrainingTemplateRegistry::latest_version(std::string_view template_id) const {
    const auto id_it = templates_.find(template_id);
    if (id_it == templates_.end() || id_it->second.empty())
        return std::nullopt;
    return id_it->second.rbegin()->first;
}

/*
{
  "責務": {
    "list_versions": "識別子に登録されている版番号を昇順で返す"
  },
  "処理": [
    "版番号表のキーを昇順に集める"
  ],
  "引数": {
    "template_id": "テンプレート識別子"
  },
  "戻り値": {
    "vector<uint32_t>": "版番号の昇順一覧。未登録なら空"
  }
}
*/
std::vector<std::uint32_t> TrainingTemplateRegistry::list_versions(std::string_view template_id) const {
    std::vector<std::uint32_t> versions;
    const auto id_it = templates_.find(template_id);
    if (id_it == templates_.end())
        return versions;
    for (const auto& entry : id_it->second)
        versions.push_back(entry.first);
    return versions;
}

/*
{
  "責務": {
    "list_templates": "登録済みの全テンプレートの要点を識別子・版の順で返す"
  },
  "処理": [
    "識別子の辞書順に、版番号の昇順で要約を集める"
  ],
  "戻り値": {
    "vector<TemplateSummary>": "要約の一覧。並び順は決定的"
  }
}
*/
std::vector<TemplateSummary> TrainingTemplateRegistry::list_templates() const {
    std::vector<TemplateSummary> summaries;
    for (const auto& id_entry : templates_) {
        for (const auto& version_entry : id_entry.second) {
            const TrainingTemplate& tmpl = version_entry.second;
            summaries.push_back(TemplateSummary{tmpl.template_id, tmpl.version, tmpl.trainer_type, tmpl.display_name});
        }
    }
    return summaries;
}

/*
{
  "責務": {
    "size": "登録されているテンプレートの総数（版を区別して数える）を返す"
  },
  "処理": [
    "版番号表ごとの件数を合計する"
  ],
  "戻り値": {
    "size_t": "総数"
  }
}
*/
std::size_t TrainingTemplateRegistry::size() const {
    std::size_t total = 0;
    for (const auto& id_entry : templates_)
        total += id_entry.second.size();
    return total;
}

/*
{
  "責務": {
    "serialize_training_template_registry": "registry全体を決定的なJSON文字列へ変換する"
  },
  "処理": [
    "schema名・schema版・テンプレート配列を固定の順序で書き出す",
    "テンプレートは識別子と版の順に並べる（list_templatesの順序）"
  ],
  "引数": {
    "registry": "変換対象のregistry"
  },
  "戻り値": {
    "string": "1行のJSON文字列"
  }
}
*/
std::string serialize_training_template_registry(const TrainingTemplateRegistry& registry) {
    std::string out = "{\"schema\":";
    append_json_string(out, kTrainingTemplateRegistrySchemaName);
    out += ",\"schema_version\":";
    append_unsigned(out, kTrainingTemplateRegistrySchemaVersion);
    out += ",\"templates\":[";
    bool first = true;
    for (const TemplateSummary& summary : registry.list_templates()) {
        const auto tmpl = registry.find(summary.template_id, summary.version);
        // 一覧から取った識別子と版は必ず存在するが、念のため欠落は飛ばさず例外にする。
        if (!tmpl)
            throw_registry_error(TemplateRegistryErrorCode::NotFound, summary.template_id,
                                 "一覧にある版が見つかりません");
        if (!first)
            out.push_back(',');
        first = false;
        append_template(out, *tmpl);
    }
    out += "]}";
    return out;
}

/*
{
  "責務": {
    "deserialize_training_template_registry": "JSON文字列からregistryを復元し、すべての項目を検証する"
  },
  "処理": [
    "JSONを構文解析し、ルートがオブジェクトであることを確認する",
    "未知の最上位項目を拒否し、schema名とschema版を確認する",
    "テンプレートを1件ずつ復元し、登録時の検証と重複拒否を通す"
  ],
  "引数": {
    "json": "読み込むJSON文字列"
  },
  "戻り値": {
    "TrainingTemplateRegistry": "復元したregistry"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "構文不正（MalformedJson）、未知のschema名（UnsupportedSchemaName）、未知のschema版（UnsupportedSchemaVersion）、未知項目、型違い、値域外、重複など。項目パスはtemplates[i]から始まる"
  }
}
*/
TrainingTemplateRegistry deserialize_training_template_registry(std::string_view json) {
    JsonParser parser(json);
    const JsonValue root = parser.parse_document();
    require_kind(root, JsonKind::Object, "", "オブジェクト");
    reject_unknown_members(root, {"schema", "schema_version", "templates"}, "");

    // ルートの項目パスは空文字。参照を返す関数に一時オブジェクトを渡さないよう名前付きで保持する。
    const std::string root_path{};
    const JsonValue& schema = require_member(root, "schema", root_path);
    if (schema.kind != JsonKind::String)
        throw_registry_error(TemplateRegistryErrorCode::TypeMismatch, "schema", "文字列が必要です");
    if (schema.text != kTrainingTemplateRegistrySchemaName)
        throw_registry_error(TemplateRegistryErrorCode::UnsupportedSchemaName, "schema", "未対応のschema名です");

    const std::uint32_t version = as_uint32(require_member(root, "schema_version", root_path), "schema_version");
    if (version != kTrainingTemplateRegistrySchemaVersion)
        throw_registry_error(TemplateRegistryErrorCode::UnsupportedSchemaVersion, "schema_version",
                             "未対応のschema版です: " + std::to_string(version));

    const JsonValue& templates = array_member(root, "templates", root_path);
    TrainingTemplateRegistry registry;
    for (std::size_t i = 0; i < templates.items.size(); ++i) {
        const std::string path = indexed("templates", i);
        TrainingTemplate tmpl = parse_template(templates.items[i], path);
        try {
            registry.register_template(std::move(tmpl));
        } catch (const TrainingTemplateRegistryError& error) {
            // 登録時の項目パスに配列の位置を付けて、どのテンプレートの問題かを分かるようにする。
            throw_registry_error(error.code(), error.field().empty() ? path : path + "." + error.field(), error.what());
        }
    }
    return registry;
}

/*
{
  "責務": {
    "reference_training_templates": "基準となる参照テンプレート（教師あり・Policy-Value・TD）を返す"
  },
  "処理": [
    "3種類の学習方式それぞれの宣言的テンプレートを組み立てて返す"
  ],
  "戻り値": {
    "vector<TrainingTemplate>": "すべて版1の有効なテンプレート"
  },
  "補足": [
    "学習処理そのものは含まない。値は宣言であり、学習結果の性能を保証しない"
  ]
}
*/
std::vector<TrainingTemplate> reference_training_templates() {
    std::vector<TrainingTemplate> templates;

    TrainingTemplate supervised;
    supervised.template_id = "supervised_policy";
    supervised.display_name = "教師あり方策学習";
    supervised.trainer_type = TrainerType::Supervised;
    supervised.hyperparameters = {
        {"learning_rate", 1e-5, 1e-1, 1e-3, false},
        {"batch_size", 16, 4096, 512, true},
        {"epochs", 1, 100, 10, true},
        {"weight_decay", 0.0, 1e-2, 1e-4, false},
    };
    supervised.required_dataset_roles = {"training", "validation"};
    supervised.required_checkpoint_fields = {"weights", "optimizer_state", "generation", "config_hash"};
    supervised.hardware = {false, true, 4096, "fp32"};
    supervised.compatibility = {"policy_cnn_v1", 1, 1, {"board_planes_v1"}};
    templates.push_back(std::move(supervised));

    TrainingTemplate policy_value;
    policy_value.template_id = "policy_value_baseline";
    policy_value.display_name = "Policy-Value基準学習";
    policy_value.trainer_type = TrainerType::PolicyValue;
    policy_value.hyperparameters = {
        {"learning_rate", 1e-5, 1e-1, 1e-3, false},
        {"batch_size", 16, 4096, 256, true},
        {"value_loss_weight", 0.0, 10.0, 1.0, false},
    };
    policy_value.required_dataset_roles = {"training", "validation"};
    policy_value.required_checkpoint_fields = {"weights", "optimizer_state", "generation", "config_hash",
                                               "replay_cursor"};
    policy_value.hardware = {false, true, 8192, "bf16"};
    policy_value.compatibility = {"policy_value_resnet", 1, 2, {"board_planes_v1", "board_planes_v2"}};
    templates.push_back(std::move(policy_value));

    TrainingTemplate td;
    td.template_id = "td_value_baseline";
    td.display_name = "TD価値学習";
    td.trainer_type = TrainerType::TemporalDifference;
    td.hyperparameters = {
        {"learning_rate", 1e-5, 1e-1, 1e-3, false},
        {"discount", 0.5, 1.0, 0.99, false},
        {"trace_decay", 0.0, 1.0, 0.8, false},
    };
    td.required_dataset_roles = {"training", "benchmark"};
    td.required_checkpoint_fields = {"weights", "generation", "config_hash"};
    td.hardware = {false, false, 2048, "fp32"};
    td.compatibility = {"value_mlp_v1", 1, 1, {"board_planes_v1"}};
    templates.push_back(std::move(td));

    return templates;
}

/*
{
  "責務": {
    "register_reference_training_templates": "参照テンプレートをregistryへ一括登録する"
  },
  "処理": [
    "reference_training_templatesの各要素をregisterする"
  ],
  "引数": {
    "registry": "登録先のregistry"
  },
  "戻り値": {
    "void": "すべて登録できたら何も返さない"
  },
  "副作用": {
    "registry": "参照テンプレートを追加する（すべて成功した時だけ）"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "既に同じ識別子と版が登録されているとき（登録先は変更されない）"
  }
}
*/
void register_reference_training_templates(TrainingTemplateRegistry& registry) {
    // 途中の失敗で登録先を中途半端にしないため、コピーへ全件を登録し、すべて成功した時だけ差し替える
    TrainingTemplateRegistry staged = registry;
    for (TrainingTemplate& tmpl : reference_training_templates())
        staged.register_template(std::move(tmpl));
    registry = std::move(staged);
}

} // namespace kadoka::shogi::training
