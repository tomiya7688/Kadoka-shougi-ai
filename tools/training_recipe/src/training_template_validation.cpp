#include "kadoka/dataset/dataset_recipe_resolver.hpp"
#include "kadoka/training/training_template_registry.hpp"
#include "training_template_internal.hpp"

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

} // namespace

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

} // namespace kadoka::shogi::training
