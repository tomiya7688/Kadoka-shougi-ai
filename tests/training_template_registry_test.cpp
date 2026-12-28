#include "kadoka/dataset/dataset_recipe_resolver.hpp"
#include "kadoka/training/training_template_registry.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace kadoka::shogi::training;

namespace {

// 実行したcheckの件数と失敗件数。最後に表示して終了コードへ反映する。
int g_checks = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "1件の条件を検証し、失敗時は項目名を標準エラーへ出す"
  },
  "処理": [
    "検証件数を増やす",
    "条件が偽なら失敗件数を増やして名前を出す"
  ],
  "引数": {
    "condition": "成功条件",
    "label": "検証の名前"
  },
  "戻り値": {
    "void": "なし"
  },
  "副作用": {
    "g_checks": "件数を増やす",
    "g_failures": "失敗時に増やす"
  }
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << label << "\n";
    }
}

/*
{
  "責務": {
    "error_code_of": "処理を実行し、送出されたTrainingTemplateRegistryErrorの種別を返す"
  },
  "処理": [
    "処理を実行する",
    "構造化例外なら種別を返す",
    "例外がなければ空を返す"
  ],
  "引数": {
    "function": "実行する処理"
  },
  "戻り値": {
    "optional<TemplateRegistryErrorCode>": "送出された種別。送出されなければstd::nullopt"
  }
}
*/
template <class Function> std::optional<TemplateRegistryErrorCode> error_code_of(Function&& function) {
    try {
        function();
    } catch (const TrainingTemplateRegistryError& error) {
        return error.code();
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "make_template": "検証を通るテンプレートを組み立てる"
  },
  "引数": {
    "id": "テンプレート識別子",
    "version": "版番号"
  },
  "戻り値": {
    "TrainingTemplate": "有効なテンプレート"
  }
}
*/
TrainingTemplate make_template(std::string id, std::uint32_t version) {
    TrainingTemplate tmpl;
    tmpl.template_id = std::move(id);
    tmpl.version = version;
    tmpl.display_name = "テスト表示名";
    tmpl.trainer_type = TrainerType::PolicyValue;
    tmpl.hyperparameters = {{"learning_rate", 1e-5, 1e-1, 0.001, false}, {"batch_size", 16, 4096, 256, true}};
    tmpl.required_dataset_roles = {"training", "validation"};
    tmpl.required_checkpoint_fields = {"weights", "generation"};
    tmpl.hardware = {false, true, 4096, "fp32"};
    tmpl.compatibility = {"policy_value_resnet", 1, 2, {"board_planes_v1"}};
    return tmpl;
}

/*
{
  "責務": {
    "replace_once": "テキスト中の最初の一致を置き換える（一致しない場合は検証失敗）"
  },
  "引数": {
    "text": "元の文字列",
    "from": "探す文字列",
    "to": "置き換える文字列"
  },
  "戻り値": {
    "string": "置き換え後の文字列"
  }
}
*/
std::string replace_once(std::string text, std::string_view from, std::string_view to) {
    const std::size_t pos = text.find(from);
    check(pos != std::string::npos, "置換対象が見つかること");
    if (pos != std::string::npos)
        text.replace(pos, from.size(), to);
    return text;
}

/*
{
  "責務": {
    "base_json": "有効な1件のregistryをシリアライズしたJSONを返す（異常系テストの元にする）"
  },
  "戻り値": {
    "string": "基準となるJSON文字列"
  }
}
*/
std::string base_json() {
    TrainingTemplateRegistry registry;
    registry.register_template(make_template("test_template", 1));
    return serialize_training_template_registry(registry);
}

/*
{
  "責務": {
    "parse_only": "JSONを復元して結果を捨てる（例外の発生だけを検証する用途）"
  },
  "引数": {
    "json": "読み込むJSON文字列"
  },
  "戻り値": {
    "void": "結果は保持しない"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "復元に失敗したとき（呼び出し元の検証対象）"
  }
}
*/
void parse_only(std::string_view json) {
    [[maybe_unused]] const TrainingTemplateRegistry registry = deserialize_training_template_registry(json);
}

/*
{
  "責務": {
    "test_validation": "テンプレート検証の正常系と異常系を確認する"
  },
  "処理": [
    "有効なテンプレートが問題なしになることを確認する",
    "項目ごとの不正値が期待する種別で拒否されることを確認する"
  ]
}
*/
void test_validation() {
    check(validate_training_template(make_template("ok_template", 1)).empty(), "有効なテンプレートは問題なし");

    for (const TrainingTemplate& ref : reference_training_templates())
        check(validate_training_template(ref).empty(), "参照テンプレートはすべて有効");
    check(reference_training_templates().size() == 3, "参照テンプレートは3種類");

    // 参照テンプレートの必須役割は、すべてDatasetRoleの名前で宣言されている
    for (const TrainingTemplate& ref : reference_training_templates()) {
        for (const std::string& role : ref.required_dataset_roles)
            check(kadoka::dataset::parse_dataset_role(role).has_value() &&
                      kadoka::dataset::dataset_role_name(*kadoka::dataset::parse_dataset_role(role)) == role,
                  "参照テンプレートの役割はDatasetRoleの名前と一致する");
    }

    check(trainer_type_name(TrainerType::Supervised) == "supervised", "教師あり方策の文字列");
    check(parse_trainer_type("policy_value") == TrainerType::PolicyValue, "Policy-Valueの文字列を解析できる");
    check(parse_trainer_type("temporal_difference") == TrainerType::TemporalDifference, "TDの文字列を解析できる");
    check(!parse_trainer_type("reinforce").has_value(), "未知の学習方式は拒否される");

    check(error_code_of([] { require_valid_training_template(make_template("", 1)); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "空の識別子はInvalidField");
    check(error_code_of([] { require_valid_training_template(make_template("Bad", 1)); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "大文字の識別子はInvalidField");
    check(error_code_of([] { require_valid_training_template(make_template("ok", 0)); }) ==
              TemplateRegistryErrorCode::OutOfRange,
          "版番号0はOutOfRange");

    TrainingTemplate blank = make_template("blank_name", 1);
    blank.display_name = "   ";
    check(error_code_of([&] { require_valid_training_template(blank); }) == TemplateRegistryErrorCode::InvalidField,
          "空白のみの表示名はInvalidField");

    TrainingTemplate long_name = make_template("long_name", 1);
    long_name.display_name = std::string(129, 'a');
    check(error_code_of([&] { require_valid_training_template(long_name); }) == TemplateRegistryErrorCode::OutOfRange,
          "129バイトの表示名はOutOfRange");

    TrainingTemplate control_char = make_template("control_char", 1);
    control_char.display_name = "改行\n入り";
    check(error_code_of([&] { require_valid_training_template(control_char); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "制御文字を含む表示名はInvalidField");

    TrainingTemplate bad_utf8 = make_template("bad_utf8", 1);
    bad_utf8.display_name = "\xC3\x28";
    check(validate_training_template(bad_utf8).size() == 1, "不正なUTF-8は1件の問題");

    TrainingTemplate out_of_range = make_template("out_of_range", 1);
    out_of_range.hyperparameters[0].default_value = 5.0;
    check(error_code_of([&] { require_valid_training_template(out_of_range); }) ==
              TemplateRegistryErrorCode::OutOfRange,
          "既定値が範囲外ならOutOfRange");

    TrainingTemplate inverted = make_template("inverted", 1);
    inverted.hyperparameters[0].minimum = 2.0;
    check(error_code_of([&] { require_valid_training_template(inverted); }) == TemplateRegistryErrorCode::OutOfRange,
          "最小値が最大値より大きいとOutOfRange");

    TrainingTemplate nan_value = make_template("nan_value", 1);
    nan_value.hyperparameters[0].maximum = std::numeric_limits<double>::quiet_NaN();
    check(error_code_of([&] { require_valid_training_template(nan_value); }) == TemplateRegistryErrorCode::InvalidField,
          "NaNはInvalidField");

    TrainingTemplate fractional_integer = make_template("fractional", 1);
    // 16.5は範囲内なので、整数指定の検査だけがInvalidFieldとして失敗する。
    fractional_integer.hyperparameters[1].default_value = 16.5;
    check(error_code_of([&] { require_valid_training_template(fractional_integer); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "整数指定に小数を入れるとInvalidField");

    TrainingTemplate duplicate_param = make_template("dup_param", 1);
    duplicate_param.hyperparameters.push_back(duplicate_param.hyperparameters[0]);
    check(error_code_of([&] { require_valid_training_template(duplicate_param); }) ==
              TemplateRegistryErrorCode::DuplicateEntry,
          "重複したハイパーパラメータ名はDuplicateEntry");

    TrainingTemplate no_roles = make_template("no_roles", 1);
    no_roles.required_dataset_roles.clear();
    check(error_code_of([&] { require_valid_training_template(no_roles); }) == TemplateRegistryErrorCode::InvalidField,
          "役割が空ならInvalidField");

    TrainingTemplate upper_role = make_template("upper_role", 1);
    upper_role.required_dataset_roles = {"Train"};
    check(error_code_of([&] { require_valid_training_template(upper_role); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "大文字の役割はInvalidField");

    TrainingTemplate dup_role = make_template("dup_role", 1);
    dup_role.required_dataset_roles = {"training", "training"};
    check(error_code_of([&] { require_valid_training_template(dup_role); }) ==
              TemplateRegistryErrorCode::DuplicateEntry,
          "重複した役割はDuplicateEntry");

    // 必須の役割はDatasetRoleの名前だけを許す。旧名や生成元の種類は用途ではないため拒否する
    TrainingTemplate legacy_train = make_template("legacy_train", 1);
    legacy_train.required_dataset_roles = {"train", "validation"};
    check(error_code_of([&] { require_valid_training_template(legacy_train); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "DatasetRoleではない旧名trainはInvalidField");

    TrainingTemplate source_role = make_template("source_role", 1);
    source_role.required_dataset_roles = {"training", "self_play"};
    check(error_code_of([&] { require_valid_training_template(source_role); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "生成元の種類self_playを役割にするとInvalidField");

    TrainingTemplate all_roles = make_template("all_roles", 1);
    all_roles.required_dataset_roles = {"training", "validation", "benchmark", "league_eval"};
    check(validate_training_template(all_roles).empty(), "DatasetRoleの4種類はすべて役割として受理する");

    TrainingTemplate many_roles = make_template("many_roles", 1);
    many_roles.required_dataset_roles.clear();
    for (int i = 0; i < 17; ++i)
        many_roles.required_dataset_roles.push_back("role_" + std::to_string(i));
    check(error_code_of([&] { require_valid_training_template(many_roles); }) == TemplateRegistryErrorCode::OutOfRange,
          "役割17件はOutOfRange");

    TrainingTemplate bad_precision = make_template("bad_precision", 1);
    bad_precision.hardware.preferred_precision = "fp8";
    check(error_code_of([&] { require_valid_training_template(bad_precision); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "未知の精度はInvalidField");

    TrainingTemplate gpu_conflict = make_template("gpu_conflict", 1);
    gpu_conflict.hardware.gpu_required = true;
    gpu_conflict.hardware.gpu_preferred = false;
    check(error_code_of([&] { require_valid_training_template(gpu_conflict); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "GPU必須なのに優先しない矛盾はInvalidField");

    TrainingTemplate huge_memory = make_template("huge_memory", 1);
    huge_memory.hardware.min_memory_mb = (1U << 20) + 1;
    check(error_code_of([&] { require_valid_training_template(huge_memory); }) == TemplateRegistryErrorCode::OutOfRange,
          "メモリ要件の上限超過はOutOfRange");

    TrainingTemplate schema_order = make_template("schema_order", 1);
    schema_order.compatibility.min_checkpoint_schema = 3;
    schema_order.compatibility.max_checkpoint_schema = 2;
    check(error_code_of([&] { require_valid_training_template(schema_order); }) ==
              TemplateRegistryErrorCode::OutOfRange,
          "checkpoint版の最小が最大を超えるとOutOfRange");

    TrainingTemplate no_features = make_template("no_features", 1);
    no_features.compatibility.input_feature_sets.clear();
    check(error_code_of([&] { require_valid_training_template(no_features); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "入力特徴セットが空ならInvalidField");

    TrainingTemplate bad_arch = make_template("bad_arch", 1);
    bad_arch.compatibility.architecture_id = "Arch";
    check(error_code_of([&] { require_valid_training_template(bad_arch); }) == TemplateRegistryErrorCode::InvalidField,
          "不正なアーキテクチャ識別子はInvalidField");

    // 複数の問題がある場合、validateは全件を返し、requireは先頭の問題を送出する。
    TrainingTemplate two_problems = make_template("", 0);
    check(validate_training_template(two_problems).size() >= 2, "validateは問題を全件返す");
    check(error_code_of([&] { require_valid_training_template(two_problems); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "requireは先頭の問題の種別を送出する");
}

/*
{
  "責務": {
    "test_registry": "registryの登録・参照・列挙と不変性を確認する"
  },
  "処理": [
    "登録と参照の一致を確認する",
    "重複登録の拒否と既存の不変性を確認する",
    "版と一覧の順序を確認する"
  ]
}
*/
void test_registry() {
    TrainingTemplateRegistry registry;
    registry.register_template(make_template("alpha", 1));
    const auto found = registry.find("alpha", 1);
    check(found.has_value(), "登録したテンプレートを参照できる");
    check(found && found->display_name == "テスト表示名", "参照した表示名が一致する");
    check(found && found->hyperparameters.size() == 2 && found->hyperparameters[0].minimum == 1e-5,
          "参照したハイパーパラメータが一致する");
    check(!registry.find("alpha", 2).has_value(), "未登録の版はnullopt");
    check(!registry.find("beta", 1).has_value(), "未登録の識別子はnullopt");

    const std::size_t before = registry.size();
    TrainingTemplate invalid = make_template("gamma", 1);
    invalid.version = 0;
    check(error_code_of([&] { registry.register_template(invalid); }) == TemplateRegistryErrorCode::OutOfRange,
          "無効なテンプレートの登録はOutOfRange");
    check(registry.size() == before, "無効な登録ではサイズが変わらない");
    check(registry.list_versions("gamma").empty(), "無効な登録で識別子の枠が残らない");

    TrainingTemplate changed = make_template("alpha", 1);
    changed.display_name = "変更後";
    check(error_code_of([&] { registry.register_template(changed); }) ==
              TemplateRegistryErrorCode::DuplicateTemplateVersion,
          "同じ識別子と版の再登録はDuplicateTemplateVersion");
    check(registry.find("alpha", 1)->display_name == "テスト表示名", "拒否された変更で既存の内容は変わらない");

    registry.register_template(make_template("alpha", 2));
    check(registry.latest_version("alpha") == 2U, "新しい版が最新版になる");
    check(registry.list_versions("alpha") == std::vector<std::uint32_t>({1, 2}), "版の一覧は昇順");
    check(!registry.latest_version("missing").has_value(), "未登録の最新版はnullopt");

    registry.register_template(make_template("beta", 2));
    registry.register_template(make_template("beta", 1));
    const std::vector<TemplateSummary> summaries = registry.list_templates();
    check(summaries.size() == 4 && registry.size() == 4, "一覧とsizeは版ごとに数える");
    check(summaries.size() == 4 && summaries[0].template_id == "alpha" && summaries[0].version == 1 &&
              summaries[1].template_id == "alpha" && summaries[1].version == 2 && summaries[2].template_id == "beta" &&
              summaries[2].version == 1 && summaries[3].template_id == "beta" && summaries[3].version == 2,
          "一覧は識別子・版の順で決定的");
    check(summaries.size() == 4 && summaries[0].trainer_type == TrainerType::PolicyValue, "要約に学習方式が入る");

    TrainingTemplateRegistry reference;
    register_reference_training_templates(reference);
    check(reference.size() == 3, "参照テンプレートを一括登録できる");
    check(error_code_of([&] { register_reference_training_templates(reference); }) ==
              TemplateRegistryErrorCode::DuplicateTemplateVersion,
          "参照テンプレートの二重登録は拒否される");

    // 途中で衝突した場合、登録先には1件も追加されない（原子性）
    TrainingTemplateRegistry partial;
    partial.register_template(reference_training_templates().front());
    check(partial.size() == 1, "先に1件だけ登録する");
    check(error_code_of([&] { register_reference_training_templates(partial); }) ==
              TemplateRegistryErrorCode::DuplicateTemplateVersion,
          "衝突する参照テンプレートは拒否される");
    check(partial.size() == 1, "衝突で失敗した時、登録先は変更されない");
}

/*
{
  "責務": {
    "test_persistence": "JSONの往復と正常な復元を確認する"
  },
  "処理": [
    "同じ内容の再シリアライズが一致することを確認する",
    "値と特殊文字が往復で保たれることを確認する"
  ]
}
*/
void test_persistence() {
    const std::string json = base_json();
    check(json.rfind("{\"schema\":\"kadoka.training_template_registry\",\"schema_version\":1", 0) == 0,
          "schema名とschema版が先頭に出る");

    const TrainingTemplateRegistry restored = deserialize_training_template_registry(json);
    check(serialize_training_template_registry(restored) == json, "往復後の再シリアライズが一致する");
    check(restored.find("test_template", 1).has_value() &&
              restored.find("test_template", 1)->display_name == "テスト表示名",
          "復元したテンプレートの表示名が一致する");
    check(restored.find("test_template", 1)->hyperparameters[0].minimum == 1e-5, "小さい数値が完全に往復する");

    TrainingTemplateRegistry reference;
    register_reference_training_templates(reference);
    const std::string reference_json = serialize_training_template_registry(reference);
    check(serialize_training_template_registry(deserialize_training_template_registry(reference_json)) ==
              reference_json,
          "参照テンプレートのregistryも往復で一致する");

    TrainingTemplateRegistry special;
    TrainingTemplate escaped = make_template("escaped", 1);
    escaped.display_name = "引用\"符\"と\\記号/表示";
    special.register_template(escaped);
    const std::string special_json = serialize_training_template_registry(special);
    const TrainingTemplateRegistry special_restored = deserialize_training_template_registry(special_json);
    check(special_restored.find("escaped", 1)->display_name == escaped.display_name,
          "引用符・改行を含む表示名が往復する");

    const TrainingTemplateRegistry empty_restored =
        deserialize_training_template_registry(serialize_training_template_registry(TrainingTemplateRegistry{}));
    check(empty_restored.size() == 0, "空のregistryも往復できる");

    // \u escapeで書かれた日本語も正しくUTF-8に復元される。
    const std::string escaped_json = replace_once(json, "テスト表示名", "\\u30c6\\u30b9\\u30c8\\u8868\\u793a\\u540d");
    check(deserialize_training_template_registry(escaped_json).find("test_template", 1)->display_name == "テスト表示名",
          "\\uエスケープを正しくUTF-8へ復元する");
}

/*
{
  "責務": {
    "test_deserialize_errors": "不正なJSONとschema項目の拒否を確認する"
  },
  "処理": [
    "schema名・版・未知項目・構文・型・値域・重複の各異常を確認する"
  ]
}
*/
void test_deserialize_errors() {
    const std::string json = base_json();
    check(error_code_of([&] { parse_only(replace_once(json, "\"schema_version\":1", "\"schema_version\":2")); }) ==
              TemplateRegistryErrorCode::UnsupportedSchemaVersion,
          "未知のschema版はUnsupportedSchemaVersion");
    check(error_code_of([&] { parse_only(replace_once(json, "\"schema_version\":1", "\"schema_version\":0")); }) ==
              TemplateRegistryErrorCode::UnsupportedSchemaVersion,
          "schema版0もUnsupportedSchemaVersion");
    check(error_code_of([&] { parse_only(replace_once(json, "kadoka.training_template_registry", "kadoka.other")); }) ==
              TemplateRegistryErrorCode::UnsupportedSchemaName,
          "未知のschema名はUnsupportedSchemaName");
    check(error_code_of([&] { parse_only(replace_once(json, "\"kadoka.training_template_registry\"", "1")); }) ==
              TemplateRegistryErrorCode::TypeMismatch,
          "schema が文字列でない時はTypeMismatch");
    check(error_code_of([&] { parse_only(replace_once(json, "{\"schema\":", "{\"extra\":1,\"schema\":")); }) ==
              TemplateRegistryErrorCode::UnknownField,
          "最上位の未知項目はUnknownField");

    std::optional<std::string> unknown_field_path;
    try {
        parse_only(replace_once(json, "{\"template_id\":", "{\"extra\":1,\"template_id\":"));
    } catch (const TrainingTemplateRegistryError& error) {
        unknown_field_path = error.field();
    }
    check(unknown_field_path && *unknown_field_path == "templates[0].extra",
          "未知項目の項目パスは templates[0] から始まる");

    check(error_code_of([&] { parse_only(replace_once(json, "\"schema_version\":1,", "\"schema_version\":1,}")); }) ==
              TemplateRegistryErrorCode::MalformedJson,
          "末尾カンマは構文不正");
    check(error_code_of([&] { parse_only(json.substr(0, json.size() - 5)); }) ==
              TemplateRegistryErrorCode::MalformedJson,
          "途中で切れたJSONはMalformedJson");
    check(error_code_of([&] { parse_only(replace_once(json, "テスト表示名", "\\x")); }) ==
              TemplateRegistryErrorCode::MalformedJson,
          "不正なエスケープはMalformedJson");
    check(error_code_of([&] {
              parse_only(replace_once(json, "\"default_value\":0.001", "\"default_value\":1e999"));
          }) == TemplateRegistryErrorCode::MalformedJson,
          "無限大になる数値はMalformedJson");
    check(error_code_of([&] {
              parse_only(replace_once(json, "\"schema_version\":1", "\"schema\":\"x\",\"schema_version\":1"));
          }) == TemplateRegistryErrorCode::DuplicateEntry,
          "重複したキーはDuplicateEntry");
    check(error_code_of([&] { parse_only(replace_once(json, "\"version\":1,", "\"version\":\"1\",")); }) ==
              TemplateRegistryErrorCode::TypeMismatch,
          "版番号が文字列ならTypeMismatch");
    check(error_code_of([&] { parse_only(replace_once(json, "\"version\":1,", "\"version\":1.5,")); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "小数の版番号はInvalidField");
    check(error_code_of([&] {
              parse_only(replace_once(json, "\"trainer_type\":\"policy_value\"", "\"trainer_type\":\"reinforce\""));
          }) == TemplateRegistryErrorCode::InvalidField,
          "未知の学習方式はInvalidField");
    check(error_code_of([&] { parse_only(replace_once(json, "\"default_value\":0.001", "\"default_value\":5")); }) ==
              TemplateRegistryErrorCode::OutOfRange,
          "JSON内の既定値が範囲外ならOutOfRange");

    std::optional<std::string> range_path;
    try {
        parse_only(replace_once(json, "\"default_value\":0.001", "\"default_value\":5"));
    } catch (const TrainingTemplateRegistryError& error) {
        range_path = error.field();
    }
    check(range_path && *range_path == "templates[0].hyperparameters[0].default_value",
          "範囲外の項目パスは配列位置を含む完全なパス");

    // 同じテンプレートを2回並べたJSONは、2件目で重複として拒否される。
    const std::size_t body_begin = json.find("\"templates\":[") + std::string("\"templates\":[").size();
    const std::string body = json.substr(body_begin, json.size() - body_begin - 2);
    const std::string duplicated = json.substr(0, body_begin) + body + "," + body + "]}";
    std::optional<std::string> duplicate_path;
    std::optional<TemplateRegistryErrorCode> duplicate_code;
    try {
        parse_only(duplicated);
    } catch (const TrainingTemplateRegistryError& error) {
        duplicate_code = error.code();
        duplicate_path = error.field();
    }
    check(duplicate_code == TemplateRegistryErrorCode::DuplicateTemplateVersion,
          "JSON内の同一版はDuplicateTemplateVersion");
    check(duplicate_path && *duplicate_path == "templates[1].version", "重複の項目パスは2件目を指す");

    check(error_code_of([] { parse_only("[]"); }) == TemplateRegistryErrorCode::TypeMismatch,
          "ルートが配列ならTypeMismatch");
    check(error_code_of([] { parse_only(std::string(40, '[')); }) == TemplateRegistryErrorCode::MalformedJson,
          "入れ子が深すぎるJSONはMalformedJson");
    check(std::string(template_registry_error_name(TemplateRegistryErrorCode::UnsupportedSchemaVersion)) ==
              "UnsupportedSchemaVersion",
          "エラー種別の名前が安定している");
}

/*
{
  "責務": {
    "test_reference_templates_match_spec": "参照テンプレートの識別子・学習方式・役割・必須項目・GPU要件が設計書の表と一致することを確認する"
  },
  "処理": [
    "識別子で3件の参照テンプレートを引き、版と学習方式を照合する",
    "必須の役割・checkpoint項目・既定設定の件数と、GPU要件を照合する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす",
    "g_failures": "不一致の時に増やす"
  }
}
*/
void test_reference_templates_match_spec() {
    const std::vector<TrainingTemplate> refs = reference_training_templates();
    const auto find_ref = [&refs](const std::string& id) -> const TrainingTemplate* {
        for (const TrainingTemplate& ref : refs) {
            if (ref.template_id == id)
                return &ref;
        }
        return nullptr;
    };

    const TrainingTemplate* supervised = find_ref("supervised_policy");
    check(supervised != nullptr, "supervised_policyが参照テンプレートにある");
    if (supervised != nullptr) {
        check(supervised->version == 2U, "supervised_policyは版2");
        check(supervised->trainer_type == TrainerType::Supervised, "supervised_policyは教師あり");
        check(supervised->required_dataset_roles == std::vector<std::string>({"training", "validation"}),
              "supervised_policyの役割はtrainingとvalidation");
        check(supervised->hyperparameters.size() == 4U, "supervised_policyの既定設定は4件");
        check(!supervised->hardware.gpu_required && supervised->hardware.gpu_preferred,
              "supervised_policyはGPU優先で必須ではない");
    }

    const TrainingTemplate* policy_value = find_ref("policy_value_baseline");
    check(policy_value != nullptr, "policy_value_baselineが参照テンプレートにある");
    if (policy_value != nullptr) {
        check(policy_value->trainer_type == TrainerType::PolicyValue, "policy_value_baselineはPolicy-Value");
        const std::vector<std::string>& fields = policy_value->required_checkpoint_fields;
        check(std::find(fields.begin(), fields.end(), "replay_cursor") != fields.end(),
              "policy_value_baselineのcheckpointにreplay_cursorがある");
        check(policy_value->compatibility.max_checkpoint_schema == 2U,
              "policy_value_baselineのcheckpoint schemaの最大は2");
    }

    const TrainingTemplate* td = find_ref("td_value_baseline");
    check(td != nullptr, "td_value_baselineが参照テンプレートにある");
    if (td != nullptr) {
        check(td->trainer_type == TrainerType::TemporalDifference, "td_value_baselineはTD");
        check(td->required_dataset_roles == std::vector<std::string>({"training", "benchmark"}),
              "td_value_baselineの役割はtrainingとbenchmark");
        check(!td->hardware.gpu_required && !td->hardware.gpu_preferred, "td_value_baselineはGPU任意で優先もしない");
    }
}

/*
{
  "責務": {
    "test_gui_catalog_matches_registry": "画面が読むテンプレート一覧が、参照テンプレートの直列化と一致することを確認する"
  },
  "処理": [
    "参照テンプレートを登録して直列化する",
    "ui/training_template/templates.json を読み、末尾の改行を除いて比較する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす",
    "g_failures": "不一致の時に増やす"
  }
}
*/
void test_gui_catalog_matches_registry() {
    TrainingTemplateRegistry registry;
    register_reference_training_templates(registry);
    std::ifstream file(KADOKA_TRAINING_TEMPLATES_JSON, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    while (!content.empty() && (content.back() == '\n' || content.back() == '\r'))
        content.pop_back();
    check(content == serialize_training_template_registry(registry), "画面の一覧が参照テンプレートと一致する");
}

} // namespace

int main() {
    test_validation();
    test_registry();
    test_persistence();
    test_deserialize_errors();
    test_reference_templates_match_spec();
    test_gui_catalog_matches_registry();

    std::cout << "training_template_registry_test: " << (g_checks - g_failures) << "/" << g_checks
              << " checks passed\n";
    if (g_failures != 0) {
        std::cout << "FAILED\n";
        return 1;
    }
    std::cout << "PASS\n";
    return 0;
}
