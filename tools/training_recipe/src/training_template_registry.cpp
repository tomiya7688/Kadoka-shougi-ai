#include "kadoka/training/training_template_registry.hpp"

#include "kadoka/dataset/dataset_recipe_resolver.hpp"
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
    "reference_training_templates": "基準となる参照テンプレート（教師あり・Policy-Value・TD）を返す"
  },
  "処理": [
    "3種類の学習方式それぞれの宣言的テンプレートを組み立てて返す"
  ],
  "戻り値": {
    "vector<TrainingTemplate>": "すべて版2の有効なテンプレート"
  },
  "補足": [
    "学習処理そのものは含まない。値は宣言であり、学習結果の性能を保証しない",
    "既定値: 学習率・価値損失の重み・エポック・減衰係数は小さな合成データの測定で決めた（版2）。測定条件と退けた案は設計書の「既定値の測定」を参照する",
    "必要メモリは実機で測っていない仮の値（Issue #66）"
  ]
}
*/
std::vector<TrainingTemplate> reference_training_templates() {
    // 学習の既定値は合成データの測定値。必要メモリは GPU で未測定の仮の値（Issue #66）。
    std::vector<TrainingTemplate> templates;

    TrainingTemplate supervised;
    supervised.version = 2;
    supervised.template_id = "supervised_policy";
    supervised.display_name = "教師あり方策学習";
    supervised.trainer_type = TrainerType::Supervised;
    supervised.hyperparameters = {
        {"learning_rate", 1e-5, 1e-1, 1e-2, false},
        {"batch_size", 16, 4096, 256, true},
        {"epochs", 1, 100, 4, true},
        {"weight_decay", 0.0, 1e-2, 1e-4, false},
    };
    supervised.required_dataset_roles = {"training", "validation"};
    supervised.required_checkpoint_fields = {"weights", "optimizer_state", "generation", "config_hash"};
    supervised.hardware = {false, true, 4096, "fp32"};
    supervised.compatibility = {"policy_cnn_v1", 1, 1, {"board_planes_v1"}};
    templates.push_back(std::move(supervised));

    TrainingTemplate policy_value;
    policy_value.version = 2;
    policy_value.template_id = "policy_value_baseline";
    policy_value.display_name = "Policy-Value基準学習";
    policy_value.trainer_type = TrainerType::PolicyValue;
    policy_value.hyperparameters = {
        {"learning_rate", 1e-5, 1e-1, 1e-2, false},
        {"batch_size", 16, 4096, 256, true},
        {"value_loss_weight", 0.0, 10.0, 5.0, false},
    };
    policy_value.required_dataset_roles = {"training", "validation"};
    policy_value.required_checkpoint_fields = {"weights", "optimizer_state", "generation", "config_hash",
                                               "replay_cursor"};
    policy_value.hardware = {false, true, 6144, "bf16"};
    policy_value.compatibility = {"policy_value_resnet", 1, 2, {"board_planes_v1", "board_planes_v2"}};
    templates.push_back(std::move(policy_value));

    TrainingTemplate td;
    td.version = 2;
    td.template_id = "td_value_baseline";
    td.display_name = "TD価値学習";
    td.trainer_type = TrainerType::TemporalDifference;
    td.hyperparameters = {
        {"learning_rate", 1e-5, 1e-1, 3e-3, false},
        {"discount", 0.5, 1.0, 0.99, false},
        {"trace_decay", 0.0, 1.0, 0.9, false},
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
