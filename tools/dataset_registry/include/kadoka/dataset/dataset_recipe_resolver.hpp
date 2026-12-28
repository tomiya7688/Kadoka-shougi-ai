#ifndef KADOKA_DATASET_DATASET_RECIPE_RESOLVER_HPP
#define KADOKA_DATASET_DATASET_RECIPE_RESOLVER_HPP

#include "kadoka/dataset/dataset_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dataset {

/*
{
  "責務": {
    "DatasetRecipeFilter": "Dataset候補を件数の範囲で採用するかを決める条件を表す"
  },
  "フィールド": {
    "min_record_count": "採用に必要な最小件数",
    "max_record_count": "採用を許す最大件数。0は上限なしを表す"
  }
}
*/
struct DatasetRecipeFilter {
    std::uint64_t min_record_count{0};
    std::uint64_t max_record_count{0};
};

/*
{
  "責務": {
    "DatasetRecipeSource": "recipeに含める1つのDataset参照と混合比を表す"
  },
  "フィールド": {
    "dataset_id": "参照するDatasetの安定ID",
    "expected_digest": "固定したい内容digest。空文字は固定しないことを表す",
    "role": "recipeがこのDatasetに期待する用途",
    "weight": "混合比。有限かつ正の値である必要がある",
    "filter": "件数範囲による採用条件",
    "max_share": "このsourceに許す正規化重みの上限。0より大きく1以下で、1は上限なしを表す"
  }
}
*/
struct DatasetRecipeSource {
    std::string dataset_id;
    std::string expected_digest;
    DatasetRole role{DatasetRole::training};
    double weight{1.0};
    DatasetRecipeFilter filter{};
    double max_share{1.0};
};

/*
{
  "責務": {
    "SplitPolicy": "recipeが対象とする分割の用途と固定方針を表す"
  },
  "フィールド": {
    "role": "対象分割の用途。全sourceの用途がこれと一致する必要がある",
    "require_pinned_digest": "trueなら全sourceにexpected_digestが必要"
  }
}
*/
struct SplitPolicy {
    DatasetRole role{DatasetRole::training};
    bool require_pinned_digest{false};
};

/*
{
  "責務": {
    "DatasetRecipe": "分割に使うDataset混合の宣言を保持する"
  },
  "フィールド": {
    "schema_version": "recipe構造の版。現在は1",
    "split_policy": "対象分割の用途と固定方針",
    "sources": "混合に使うDataset参照。並び順は解決結果に影響しない"
  }
}
*/
struct DatasetRecipe {
    std::uint32_t schema_version{1};
    SplitPolicy split_policy{};
    std::vector<DatasetRecipeSource> sources{};
};

/*
{
  "責務": {
    "DatasetCatalogEntry": "dataset pool上の1つのDataset実体の情報を表す"
  },
  "フィールド": {
    "dataset_id": "Datasetの安定ID",
    "digest": "内容の識別子。空文字は不可",
    "role": "poolに登録された用途",
    "record_count": "レコード数"
  }
}
*/
struct DatasetCatalogEntry {
    std::string dataset_id;
    std::string digest;
    DatasetRole role{DatasetRole::training};
    std::uint64_t record_count{0};
};

/*
{
  "責務": {
    "DatasetResolveErrorCode": "recipe解決で起きる構造化エラーの種類を表す"
  },
  "処理": [
    "empty_recipeはsourcesが空",
    "invalid_identifierは空のdataset_idまたはdigest",
    "missing_sourceはpoolに無いsource",
    "role_mismatchは用途が分割方針またはpoolと一致しない",
    "invalid_weightは重みが有限かつ正でない",
    "invalid_weight_sumは重み合計が有限かつ正でない",
    "duplicate_sourceは同じdataset_idの複数宣言",
    "digest_mismatchは固定digestとpoolのdigestが異なる",
    "digest_unpinnedは固定方針なのにdigestが無い",
    "filter_rejectedは件数範囲の条件違反",
    "duplicate_catalog_entryはpoolに同じdataset_idが複数ある",
    "record_count_overflowは合計件数が上限超え",
    "invalid_source_limitはmax_shareが0より大きく1以下でない",
    "source_limit_exceededは正規化重みがmax_shareを超える"
  ]
}
*/
enum class DatasetResolveErrorCode : std::uint8_t {
    empty_recipe,
    invalid_identifier,
    missing_source,
    role_mismatch,
    invalid_weight,
    invalid_weight_sum,
    duplicate_source,
    digest_mismatch,
    digest_unpinned,
    filter_rejected,
    duplicate_catalog_entry,
    record_count_overflow,
    invalid_source_limit,
    source_limit_exceeded,
};

/*
{
  "責務": {
    "DatasetResolveError": "解決失敗の1件を機械可読な形で表す"
  },
  "フィールド": {
    "code": "エラーの種類",
    "dataset_id": "対象のdataset_id。全体に関わるエラーでは空文字",
    "message": "人が読むための日本語の説明"
  }
}
*/
struct DatasetResolveError {
    DatasetResolveErrorCode code{DatasetResolveErrorCode::empty_recipe};
    std::string dataset_id;
    std::string message;
};

/*
{
  "責務": {
    "ResolvedDatasetEntry": "解決済み計画の1件、具体的なdigestと重みを表す"
  },
  "フィールド": {
    "dataset_id": "Datasetの安定ID",
    "digest": "poolで確認した具体的な内容digest",
    "role": "用途",
    "record_count": "レコード数",
    "weight": "recipeで宣言された重み",
    "normalized_weight": "全エントリの重みを合計1に正規化した値"
  }
}
*/
struct ResolvedDatasetEntry {
    std::string dataset_id;
    std::string digest;
    DatasetRole role{DatasetRole::training};
    std::uint64_t record_count{0};
    double weight{0.0};
    double normalized_weight{0.0};
};

/*
{
  "責務": {
    "ResolvedDatasetPlan": "解決済みの学習入力計画を保持する"
  },
  "処理": [
    "dataset_idの昇順に並んだentriesを持つ",
    "合計件数と合計重みを保持する"
  ],
  "フィールド": {
    "schema_version": "計画の版。現在は1",
    "entries": "dataset_idの昇順に並んだ解決済みエントリ",
    "total_record_count": "全エントリのレコード数の合計",
    "total_weight": "全エントリの重みの合計"
  }
}
*/
struct ResolvedDatasetPlan {
    std::uint32_t schema_version{1};
    std::vector<ResolvedDatasetEntry> entries{};
    std::uint64_t total_record_count{0};
    double total_weight{0.0};
};

/*
{
  "責務": {
    "DatasetResolveResult": "解決結果として計画またはエラー一覧を返す"
  },
  "フィールド": {
    "plan": "エラーが無い場合だけ存在する解決済み計画",
    "errors": "dataset_idと種別の昇順に並んだエラー一覧"
  }
}
*/
struct DatasetResolveResult {
    std::optional<ResolvedDatasetPlan> plan{};
    std::vector<DatasetResolveError> errors{};

    /*
    {
      "責務": {
        "ok": "エラーが無く計画が存在するかを返す"
      },
      "戻り値": {
        "ok": "エラーが無く計画があればtrue"
      }
    }
    */
    [[nodiscard]] bool ok() const noexcept {
        return errors.empty() && plan.has_value();
    }
};

/*
{
  "責務": {
    "dataset_role_name": "用途をシリアライズ用の安定した文字列に変換する"
  },
  "引数": {
    "role": "変換する用途"
  },
  "戻り値": {
    "name": "training、validation、benchmark、league_evalのいずれか"
  }
}
*/
[[nodiscard]] std::string_view dataset_role_name(DatasetRole role) noexcept;

/*
{
  "責務": {
    "parse_dataset_role": "安定した文字列から用途を復元する"
  },
  "引数": {
    "name": "用途の名前。完全一致のみ受け付ける"
  },
  "戻り値": {
    "role": "一致した用途。未知の名前ならnullopt"
  },
  "エラー": {
    "未知の名前": "nulloptを返し例外は送出しない"
  }
}
*/
[[nodiscard]] std::optional<DatasetRole> parse_dataset_role(std::string_view name) noexcept;

/*
{
  "責務": {
    "dataset_resolve_error_name": "エラー種別を安定したsnake_caseの文字列に変換する"
  },
  "引数": {
    "code": "変換するエラー種別"
  },
  "戻り値": {
    "name": "エラー種別の名前"
  }
}
*/
[[nodiscard]] std::string_view dataset_resolve_error_name(DatasetResolveErrorCode code) noexcept;

/*
{
  "責務": {
    "resolve_dataset_recipe": "recipeをdataset pool catalogと照合し決定的な解決済み計画を作る"
  },
  "処理": [
    "recipeとcatalogの空・重複・識別子の形式を検査する",
    "dataset_idで並べ替えて重複sourceを検出する",
    "重みの有限性・正値と合計の有限性を検査する",
    "用途、固定digest、件数範囲、poolの有無を順に照合する",
    "sourceごとの正規化重みの上限(max_share)を照合し、超過は重みを丸めず拒否する",
    "エラーが無い場合だけ正規化重みと合計を付けて計画を作る",
    "エラーをdataset_idと種別の昇順に並べる"
  ],
  "引数": {
    "recipe": "解決対象のrecipe。sourcesの並び順は結果に影響しない",
    "catalog": "dataset pool上のDataset一覧"
  },
  "戻り値": {
    "result": "計画またはエラー一覧を持つ結果"
  },
  "エラー": {
    "各種エラー": "errorsに構造化して格納し例外は送出しない",
    "件数の合計オーバーフロー": "record_count_overflowとして格納する"
  },
  "補足": [
    "同じ入力は必ず同じ結果を返す",
    "重み付き抽出そのものは範囲外で、正規化重みを後続の抽出器に渡す"
  ]
}
*/
[[nodiscard]] DatasetResolveResult resolve_dataset_recipe(const DatasetRecipe& recipe,
                                                          std::span<const DatasetCatalogEntry> catalog);

/// 解決済み計画のJSONスキーマ名。
inline constexpr std::string_view kResolvedPlanSchemaName = "kadoka.dataset_resolved_plan";
/// 解決済み計画のJSON版。読み込みはこの版だけを受け付ける。
inline constexpr std::uint32_t kResolvedPlanSchemaVersion = 1;

/*
{
  "責務": {
    "serialize_dataset_resolved_plan": "解決済み計画を決定的なJSON文字列に変換する"
  },
  "処理": [
    "計画を検証する",
    "キー順を固定してJSONを組み立てる",
    "実数は17桁で書き、読み戻しで同じ値になるようにする"
  ],
  "引数": {
    "plan": "直列化する解決済み計画"
  },
  "戻り値": {
    "json": "schema、version、件数、重み、entriesを持つJSON文字列"
  },
  "エラー": {
    "未対応の版・不正な値・並び順の誤り": "std::invalid_argumentを送出する"
  }
}
*/
[[nodiscard]] std::string serialize_dataset_resolved_plan(const ResolvedDatasetPlan& plan);

/*
{
  "責務": {
    "deserialize_dataset_resolved_plan": "JSON文字列から解決済み計画を厳格に復元する"
  },
  "処理": [
    "JSON構文を解析し、重複キーと未知のキーを拒否する",
    "schemaが kadoka.dataset_resolved_plan であることを確認する",
    "versionが1以外なら拒否する",
    "entriesから合計件数と合計重みを再計算して照合する"
  ],
  "引数": {
    "json": "読み込むJSON文字列"
  },
  "戻り値": {
    "plan": "検証を通過した解決済み計画"
  },
  "エラー": {
    "構文エラー": "std::invalid_argumentを送出する",
    "未対応のschemaまたはversion": "std::invalid_argumentを送出する",
    "不整合な合計や並び順": "std::invalid_argumentを送出する"
  }
}
*/
[[nodiscard]] ResolvedDatasetPlan deserialize_dataset_resolved_plan(std::string_view json);

/*
{
  "責務": {
    "select_weighted_dataset_stream": "解決済み計画の正規化重みに従い、seedで決まる決定的なDataset選択列を作る"
  },
  "処理": [
    "計画をvalidate_planで検証し、entriesが空なら拒否する",
    "splitmix64の状態をseedで初期化する",
    "各回に[0,1)の一様乱数を作り、正規化重みの累積和と比べて先頭の該当エントリを選ぶ",
    "丸め誤差で累積和が1に届かない場合は末尾のエントリを選ぶ"
  ],
  "引数": {
    "plan": "解決済みの学習入力計画",
    "seed": "抽選の初期値。同じ値と同じ計画からは必ず同じ列を返す",
    "draw_count": "選ぶ回数。0なら空の列を返す"
  },
  "戻り値": {
    "indices": "選ばれたplan.entriesの添字の列（長さはdraw_count）"
  },
  "エラー": {
    "不正な計画または空のentries": "std::invalid_argumentを送出する"
  },
  "補足": [
    "標準ライブラリの乱数分布は実装依存のため使わず、乱数と抽選を自前で固定している",
    "recipe hashや複数seedの管理は範囲外で、呼び出し側が扱う"
  ]
}
*/
[[nodiscard]] std::vector<std::size_t> select_weighted_dataset_stream(const ResolvedDatasetPlan& plan,
                                                                      std::uint64_t seed, std::size_t draw_count);

/*
{
  "責務": {
    "canonical_dataset_recipe_json": "recipeを宣言順に依存しない固定形式のJSON文字列にする"
  },
  "処理": [
    "各sourceを固定キー順のJSON断片にし、断片の文字列順に並べる（同じ内容の重複宣言も順序が決まる）",
    "重みは17桁有効数字で書き、読み戻しで同じ値になる形にする",
    "schema名・schema_version・split_policy・並べたsourcesを固定順に連結する"
  ],
  "引数": {
    "recipe": "直列化するDataset混合の宣言"
  },
  "戻り値": {
    "json": "宣言順に依存しない正準形のJSON文字列"
  },
  "補足": [
    "recipeの妥当性は検査しない。不正なrecipeでも同じ入力からは同じ文字列を返す",
    "catalogには依存しない（catalogを変えても宣言の内容が同じなら同じ文字列になる）"
  ]
}
*/
[[nodiscard]] std::string canonical_dataset_recipe_json(const DatasetRecipe& recipe);

/*
{
  "責務": {
    "dataset_recipe_hash": "recipeの正準形JSONのSHA-256を小文字16進64桁で返す"
  },
  "処理": [
    "canonical_dataset_recipe_jsonで正準形を作る",
    "正準形のUTF-8バイト列をsha256_hexで要約する"
  ],
  "引数": {
    "recipe": "ハッシュを求めるDataset混合の宣言"
  },
  "戻り値": {
    "hash": "小文字16進64桁のSHA-256"
  },
  "補足": [
    "学習の再現性の記録に使い、宣言順を変えても同じ値になる",
    "recipeの内容が1つでも変われば値が変わる（重み・件数範囲・固定digest・max_shareを含む）"
  ]
}
*/
[[nodiscard]] std::string dataset_recipe_hash(const DatasetRecipe& recipe);

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_DATASET_RECIPE_RESOLVER_HPP
