#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "kPresetManifestSchema": "Preset manifestのschema名を保持する"
  },
  "補足": [
    "schema名は固定で、schema_version 1 のみを受け付ける"
  ]
}
*/
inline constexpr std::string_view kPresetManifestSchema = "kadoka.preset_manifest";

/*
{
  "責務": {
    "kPresetManifestSchemaVersion": "このschemaが対応する版番号を保持する"
  },
  "補足": [
    "未対応の版は deserialize 時に unsupported_version として拒否する",
    "JSONのキーは schema_version。Presetの版を表す version（文字列）とは別の項目である"
  ]
}
*/
inline constexpr int kPresetManifestSchemaVersion = 1;

/*
{
  "責務": {
    "PresetKind": "Presetの種類を表す"
  },
  "処理": [
    "technique（一般的な手法）と official_reference（公式AIの設定から書き出した参考Preset）を区別する"
  ]
}
*/
enum class PresetKind {
    technique,
    official_reference,
};

/*
{
  "責務": {
    "LearningMode": "Presetの学習の扱いを表す"
  },
  "処理": [
    "none（学習なし）、trainable（未学習から学習できる）、fixed（学習済みのみ）を区別する"
  ]
}
*/
enum class LearningMode {
    none,
    trainable,
    fixed,
};

/*
{
  "責務": {
    "PresetManifestIssueCode": "Preset manifestの検査で見つかった問題の種類を表す"
  },
  "処理": [
    "JSON構文、schema・版、未知の項目、必須項目の欠落、型の不一致、値の不備を区別する"
  ]
}
*/
enum class PresetManifestIssueCode {
    invalid_json,
    unsupported_schema,
    unsupported_version,
    unknown_field,
    missing_field,
    invalid_type,
    invalid_value,
};

/*
{
  "責務": {
    "PresetManifestIssue": "検査で見つかった1件の問題を、場所と理由つきで保持する"
  },
  "フィールド": {
    "code": "問題の種類",
    "path": "問題が起きたJSONの場所（例: $.compatible_games[0]）",
    "message": "人が読むための日本語の説明"
  }
}
*/
struct PresetManifestIssue {
    PresetManifestIssueCode code{PresetManifestIssueCode::invalid_json};
    std::string path{};
    std::string message{};
};

/*
{
  "責務": {
    "PresetManifest": "Preset manifestの内容を保持する"
  },
  "フィールド": {
    "id": "Technique ID（英小文字・数字・ハイフン・アンダースコアのみ、空は不可）",
    "version": "Presetの版（空は不可）",
    "kind": "Presetの種類",
    "compatible_games": "対応するゲームの一覧（1件以上必須）",
    "required_capabilities": "アダプタに必要な機能の一覧（空でもよい）",
    "learning": "学習の扱い",
    "config": "軽量の既定値のJSONオブジェクトの文字列（解析せず、元の文字列のまま保持する）"
  }
}
*/
struct PresetManifest {
    std::string id{};
    std::string version{};
    PresetKind kind{PresetKind::technique};
    std::vector<std::string> compatible_games{};
    std::vector<std::string> required_capabilities{};
    LearningMode learning{LearningMode::none};
    std::string config{};

    friend bool operator==(const PresetManifest&, const PresetManifest&) = default;
};

/*
{
  "責務": {
    "PresetManifestError": "Preset manifestの構文・schema・値の不備を、構造化された問題一覧つきで通知する"
  },
  "フィールド": {
    "issues": "見つかった問題の一覧（場所・種類・説明）"
  }
}
*/
class PresetManifestError : public std::runtime_error {
  public:
    /*
    {
      "責務": {
        "PresetManifestError": "メッセージと問題一覧から例外を作る"
      },
      "引数": {
        "message": "例外の要約メッセージ",
        "issues": "見つかった問題の一覧"
      },
      "副作用": {
        "内部状態": "問題一覧を例外オブジェクトへ移動する"
      }
    }
    */
    PresetManifestError(std::string message, std::vector<PresetManifestIssue> issues)
        : std::runtime_error(std::move(message)), issues_(std::move(issues)) {}

    /*
    {
      "責務": {
        "issues": "見つかった問題の一覧を返す"
      },
      "戻り値": {
        "issues": "問題一覧への参照"
      }
    }
    */
    [[nodiscard]] const std::vector<PresetManifestIssue>& issues() const noexcept {
        return issues_;
    }

  private:
    std::vector<PresetManifestIssue> issues_;
};

/*
{
  "責務": {
    "validate_preset_manifest": "構造体のPreset manifestを検証規則に照らし、見つかった問題を全て返す"
  },
  "引数": {
    "manifest": "検証するPreset manifest"
  },
  "戻り値": {
    "issues": "問題一覧。問題がなければ空"
  },
  "処理": [
    "id が空でなく、英小文字・数字・ハイフン・アンダースコアのみかを検査する",
    "version が空でないかを検査する",
    "kind と learning が許可された値かを検査する",
    "compatible_games が1件以上あり、各要素が空でなく制御文字を含まないかを検査する",
    "required_capabilities の各要素が空でなく制御文字を含まないかを検査する"
  ]
}
*/
[[nodiscard]] std::vector<PresetManifestIssue> validate_preset_manifest(const PresetManifest& manifest);

/*
{
  "責務": {
    "deserialize_preset_manifest": "JSONからPreset manifestを復元し、構造と値を検査する"
  },
  "引数": {
    "json": "読み込むPreset manifest JSON"
  },
  "戻り値": {
    "manifest": "復元して検査済みのPreset manifest"
  },
  "処理": [
    "JSON構文を解析し、ルートがobjectであることを確認する",
    "schema名と schema_version を確認し、未対応ならすぐに拒否する",
    "未知の項目、必須項目、型、kind と learning の値を検査しながら復元する",
    "config はJSONオブジェクトであることを確認し、元の文字列のまま保持する",
    "復元した内容を validate_preset_manifest で検査する"
  ],
  "エラー": {
    "PresetManifestError": "構文、schema、版、型、値などの問題が1件でもある場合（issuesに全件を入れる）"
  }
}
*/
[[nodiscard]] PresetManifest deserialize_preset_manifest(std::string_view json);

} // namespace kadoka::shogi::ai_package
