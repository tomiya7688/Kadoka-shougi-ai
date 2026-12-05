#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::training {

// 永続化JSONの "schema" に入る固定のschema名。
inline constexpr std::string_view kTrainingTemplateRegistrySchemaName = "kadoka.training_template_registry";

// 受け付けるschema版。これ以外の版は UnsupportedSchemaVersion として拒否する。
inline constexpr std::uint32_t kTrainingTemplateRegistrySchemaVersion = 1;

/*
{
  "責務": {
    "TrainerType": "学習方式（教師あり・Policy-Value・TD）を区別する列挙型"
  },
  "処理": [],
  "副作用": {},
  "エラー": {},
  "補足": [
    "永続化時の文字列は supervised・policy_value・temporal_difference とする"
  ]
}
*/
enum class TrainerType { Supervised, PolicyValue, TemporalDifference };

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
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string_view trainer_type_name(TrainerType type);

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
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::optional<TrainerType> parse_trainer_type(std::string_view name);

/*
{
  "責務": {
    "HyperparameterRange": "テンプレートが許容するハイパーパラメータの範囲と既定値を表す"
  },
  "フィールド": {
    "name": "パラメータ名（識別子形式）",
    "minimum": "許容する最小値",
    "maximum": "許容する最大値",
    "default_value": "既定値。minimum以上maximum以下",
    "integer": "trueなら値は整数に限る"
  }
}
*/
struct HyperparameterRange {
    std::string name{};
    double minimum{0.0};
    double maximum{0.0};
    double default_value{0.0};
    bool integer{false};
};

/*
{
  "責務": {
    "HardwareHints": "テンプレートを動かす際のハードウェア上の推奨と要件を表す"
  },
  "フィールド": {
    "gpu_required": "trueならGPUが必須。trueのときgpu_preferredもtrueが必要",
    "gpu_preferred": "GPUを優先して使う推奨",
    "min_memory_mb": "必要な最小メモリ量（MB）。0は指定なし",
    "preferred_precision": "推奨演算精度（fp32・bf16・fp16のいずれか）"
  }
}
*/
struct HardwareHints {
    bool gpu_required{false};
    bool gpu_preferred{true};
    std::uint32_t min_memory_mb{0};
    std::string preferred_precision{"fp32"};
};

/*
{
  "責務": {
    "CompatibilityMetadata": "テンプレートが対象とするアーキテクチャと互換範囲を表す"
  },
  "フィールド": {
    "architecture_id": "対象アーキテクチャ識別子",
    "min_checkpoint_schema": "読める最小のcheckpoint schema版",
    "max_checkpoint_schema": "読める最大のcheckpoint schema版",
    "input_feature_sets": "対応する入力特徴セット識別子の一覧"
  }
}
*/
struct CompatibilityMetadata {
    std::string architecture_id{};
    std::uint32_t min_checkpoint_schema{1};
    std::uint32_t max_checkpoint_schema{1};
    std::vector<std::string> input_feature_sets{};
};

/*
{
  "責務": {
    "TrainingTemplate": "学習方式を宣言的に表す不変の学習テンプレート（実際の学習処理は含まない）"
  },
  "フィールド": {
    "template_id": "テンプレート識別子。registry内で version と組で一意",
    "version": "1以上の版番号。変更時は新しい版として登録する",
    "display_name": "表示名（UTF-8、空白のみ不可）",
    "trainer_type": "学習方式",
    "hyperparameters": "ハイパーパラメータの範囲と既定値（既定の設定に相当）",
    "required_dataset_roles": "学習時に必要なdatasetの用途。DatasetRoleの名前（training, validation, benchmark, league_eval）で宣言する",
    "required_checkpoint_fields": "checkpointに必須の項目名",
    "hardware": "ハードウェアの推奨と要件",
    "compatibility": "アーキテクチャと互換範囲"
  }
}
*/
struct TrainingTemplate {
    std::string template_id{};
    std::uint32_t version{1};
    std::string display_name{};
    TrainerType trainer_type{TrainerType::Supervised};
    std::vector<HyperparameterRange> hyperparameters{};
    std::vector<std::string> required_dataset_roles{};
    std::vector<std::string> required_checkpoint_fields{};
    HardwareHints hardware{};
    CompatibilityMetadata compatibility{};
};

/*
{
  "責務": {
    "TemplateRegistryErrorCode": "テンプレートregistryの失敗理由を機械判定できる種類で表す"
  },
  "処理": [],
  "副作用": {},
  "エラー": {},
  "補足": [
    "InvalidFieldは形式不正、OutOfRangeは範囲外、UnknownFieldは未知の項目を表す"
  ]
}
*/
enum class TemplateRegistryErrorCode {
    InvalidField,
    OutOfRange,
    UnknownField,
    DuplicateEntry,
    DuplicateTemplateVersion,
    NotFound,
    TypeMismatch,
    MalformedJson,
    UnsupportedSchemaName,
    UnsupportedSchemaVersion,
};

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
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string_view template_registry_error_name(TemplateRegistryErrorCode code);

/*
{
  "責務": {
    "TemplateValidationIssue": "検証で見つかった1件の問題を項目パスと理由つきで表す"
  },
  "フィールド": {
    "code": "問題の種別",
    "field": "問題のある項目パス（例: hyperparameters[0].default_value）",
    "message": "日本語の説明"
  }
}
*/
struct TemplateValidationIssue {
    TemplateRegistryErrorCode code{TemplateRegistryErrorCode::InvalidField};
    std::string field{};
    std::string message{};
};

/*
{
  "責務": {
    "TrainingTemplateRegistryError": "registryの操作失敗を種別と項目パスつきの構造化例外として送出する"
  },
  "フィールド": {
    "code": "失敗種別",
    "field": "失敗した項目パス。項目に紐づかない場合は空文字"
  },
  "補足": [
    "what()は日本語の説明を返す"
  ]
}
*/
class TrainingTemplateRegistryError : public std::runtime_error {
  public:
    /*
    {
      "責務": {
        "TrainingTemplateRegistryError": "構造化例外を生成する"
      },
      "処理": [
        "種別・項目パス・説明をメンバーへ保存し、説明をruntime_errorへ渡す"
      ],
      "引数": {
        "code": "失敗種別",
        "field": "失敗した項目パス",
        "message": "日本語の説明"
      },
      "戻り値": {},
      "副作用": {},
      "エラー": {}
    }
    */
    TrainingTemplateRegistryError(TemplateRegistryErrorCode code, std::string field, std::string message);

    /*
    {
      "責務": {
        "code": "失敗種別を返す"
      },
      "処理": [
        "保存済みの種別を返す"
      ],
      "引数": {},
      "戻り値": {
        "TemplateRegistryErrorCode": "失敗種別"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] TemplateRegistryErrorCode code() const noexcept;

    /*
    {
      "責務": {
        "field": "失敗した項目パスを返す"
      },
      "処理": [
        "保存済みの項目パスへの参照を返す"
      ],
      "引数": {},
      "戻り値": {
        "string": "項目パス。項目に紐づかない場合は空文字"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const std::string& field() const noexcept;

  private:
    // 失敗種別。code()で返す。
    TemplateRegistryErrorCode code_;
    // 失敗した項目パス。field()で返す。
    std::string field_;
};

/*
{
  "責務": {
    "validate_training_template": "テンプレートの全項目を検証し、見つかった問題をすべて返す"
  },
  "処理": [
    "識別子・版・表示名を確認する",
    "ハイパーパラメータの名前・有限性・範囲・整数指定・重複を確認する",
    "役割とcheckpoint項目の形式・件数・重複を確認する",
    "ハードウェア要件と互換情報の値域を確認する"
  ],
  "引数": {
    "tmpl": "検証対象のテンプレート"
  },
  "戻り値": {
    "vector<TemplateValidationIssue>": "問題の一覧。空なら有効"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::vector<TemplateValidationIssue> validate_training_template(const TrainingTemplate& tmpl);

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
  "副作用": {},
  "エラー": {
    "TrainingTemplateRegistryError": "1件でも問題があるとき。種別と項目パスは先頭の問題に一致する"
  }
}
*/
void require_valid_training_template(const TrainingTemplate& tmpl);

/*
{
  "責務": {
    "TemplateSummary": "一覧表示用にテンプレートの要点を表す"
  },
  "フィールド": {
    "template_id": "識別子",
    "version": "版番号",
    "trainer_type": "学習方式",
    "display_name": "表示名"
  }
}
*/
struct TemplateSummary {
    std::string template_id{};
    std::uint32_t version{1};
    TrainerType trainer_type{TrainerType::Supervised};
    std::string display_name{};
};

/*
{
  "責務": {
    "TrainingTemplateRegistry": "テンプレートを識別子と版で保持し、登録・参照・列挙を提供する（不変・メモリ内のみ）"
  },
  "フィールド": {
    "templates_": "識別子ごとに版番号順のテンプレートを保持する内部表"
  },
  "処理": [
    "登録時に検証し、同じ識別子と版の既存エントリは上書きせず拒否する",
    "参照はコピーを返し、登録済みのテンプレートを外部から変更させない"
  ],
  "補足": [
    "テンプレートの更新・削除の操作は提供しない。変更は新しい版の登録で行う",
    "ファイルシステムには触れない"
  ]
}
*/
class TrainingTemplateRegistry {
  public:
    /*
    {
      "責務": {
        "register_template": "検証済みのテンプレートを新しい識別子と版の組として登録する"
      },
      "処理": [
        "require_valid_training_templateで検証する",
        "同じ識別子と版が既にあれば拒否する",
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
        "TrainingTemplateRegistryError": "検証失敗、または同じ識別子と版が既に登録済みのとき（DuplicateTemplateVersion）"
      }
    }
    */
    void register_template(TrainingTemplate tmpl);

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
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::optional<TrainingTemplate> find(std::string_view template_id, std::uint32_t version) const;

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
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::optional<std::uint32_t> latest_version(std::string_view template_id) const;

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
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<std::uint32_t> list_versions(std::string_view template_id) const;

    /*
    {
      "責務": {
        "list_templates": "登録済みの全テンプレートの要点を識別子・版の順で返す"
      },
      "処理": [
        "識別子の辞書順に、版番号の昇順で要約を集める"
      ],
      "引数": {},
      "戻り値": {
        "vector<TemplateSummary>": "要約の一覧。並び順は決定的"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<TemplateSummary> list_templates() const;

    /*
    {
      "責務": {
        "size": "登録されているテンプレートの総数（版を区別して数える）を返す"
      },
      "処理": [
        "版番号表ごとの件数を合計する"
      ],
      "引数": {},
      "戻り値": {
        "size_t": "総数"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t size() const;

  private:
    // 識別子から「版番号 -> テンプレート」の表への対応。透過比較で文字列参照を許す。
    std::map<std::string, std::map<std::uint32_t, TrainingTemplate>, std::less<>> templates_{};
};

/*
{
  "責務": {
    "serialize_training_template_registry": "registry全体を決定的なJSON文字列へ変換する"
  },
  "処理": [
    "schema名・schema版・テンプレート配列を固定の順序で書き出す",
    "テンプレートは識別子と版の順に並べる"
  ],
  "引数": {
    "registry": "変換対象のregistry"
  },
  "戻り値": {
    "string": "1行のJSON文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string serialize_training_template_registry(const TrainingTemplateRegistry& registry);

/*
{
  "責務": {
    "deserialize_training_template_registry": "JSON文字列からregistryを復元し、すべての項目を検証する"
  },
  "処理": [
    "JSONを構文解析し、ルートがオブジェクトであることを確認する",
    "未知の最上位項目を拒否し、schema名とschema版を確認する",
    "テンプレートを1件ずつ復元し、未知項目・型違い・重複を拒否しながら登録する"
  ],
  "引数": {
    "json": "読み込むJSON文字列"
  },
  "戻り値": {
    "TrainingTemplateRegistry": "復元したregistry"
  },
  "副作用": {},
  "エラー": {
    "TrainingTemplateRegistryError": "構文不正（MalformedJson）、未知のschema名（UnsupportedSchemaName）、未知のschema版（UnsupportedSchemaVersion）、未知項目、型違い、値域外、重複などの各種別。項目パスは templates[i] から始まる"
  }
}
*/
[[nodiscard]] TrainingTemplateRegistry deserialize_training_template_registry(std::string_view json);

/*
{
  "責務": {
    "reference_training_templates": "基準となる参照テンプレート（教師あり・Policy-Value・TD）を返す"
  },
  "処理": [
    "3種類の学習方式それぞれの宣言的テンプレートを組み立てて返す"
  ],
  "引数": {},
  "戻り値": {
    "vector<TrainingTemplate>": "すべて版1の有効なテンプレート"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "学習処理そのものは含まない。値は宣言であり、学習結果の性能を保証しない"
  ]
}
*/
[[nodiscard]] std::vector<TrainingTemplate> reference_training_templates();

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
    "registry": "参照テンプレートを追加する"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "既に同じ識別子と版が登録されているとき（途中までの登録は残る）"
  }
}
*/
void register_reference_training_templates(TrainingTemplateRegistry& registry);

} // namespace kadoka::shogi::training
