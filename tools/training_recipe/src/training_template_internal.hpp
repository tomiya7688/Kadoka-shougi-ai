#pragma once

#include "kadoka/training/training_template_registry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::training {

// 内部用（公開しない）。翻訳単位の間で共有する上限・補助関数。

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
[[noreturn]] inline void throw_registry_error(TemplateRegistryErrorCode code, std::string field, std::string message) {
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
inline std::string child(const std::string& base, std::string_view name) {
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
inline std::string indexed(const std::string& base, std::size_t index) {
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
inline void add_issue(std::vector<TemplateValidationIssue>& issues, TemplateRegistryErrorCode code, std::string field,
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
inline bool is_whole(double value) {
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
inline bool is_identifier(std::string_view text) {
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
inline bool is_slug(std::string_view text) {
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
inline bool is_valid_utf8(std::string_view text) {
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

// JSON 値の種類。検証と直列化の翻訳単位で共有する。
enum class JsonKind { Null, Boolean, Number, String, Array, Object };

// 検証済みのテンプレートを検査する。不正なら TrainingTemplateRegistryError を投げる。
void require_valid_training_template(const TrainingTemplate& tmpl);

} // namespace kadoka::shogi::training
