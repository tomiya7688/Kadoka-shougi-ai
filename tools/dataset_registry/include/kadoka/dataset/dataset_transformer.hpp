#ifndef KADOKA_DATASET_DATASET_TRANSFORMER_HPP
#define KADOKA_DATASET_DATASET_TRANSFORMER_HPP

#include "kadoka/dataset/dataset_recipe_resolver.hpp"
#include "kadoka/dataset/dataset_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::dataset {

// プロヴェナンスJSONのスキーマ名。読み込み時にこの名前と一致しない文書を拒否する。
inline constexpr std::string_view kProvenanceSchemaName = "kadoka.dataset_provenance";

// プロヴェナンスJSONの版。対応していない版は読み込みを拒否する（前方互換を仮定しない）。
inline constexpr std::int64_t kProvenanceSchemaVersion = 1;

/* {"責務": {"ParameterKind": "変換パラメータ値の種類を表す"}, "値": {"text": "任意の文字列", "integer":
 "符号付き10進整数", "boolean": "true または false"}} */
enum class ParameterKind : std::uint8_t { text, integer, boolean };

/* {"責務": {"ParameterSpec": "変換パラメータ1件の宣言（名前・種類・必須性・許容値）を表す"}, "フィールド": {"name":
 "パラメータ名。空にできず、同一契約内で一意である必要がある", "kind": "値の種類", "required": "省略不可ならtrue",
 "allowed_values": "空なら任意の値を許す。空でなければ値はこの中のいずれかに一致する必要がある"}} */
struct ParameterSpec {
    std::string name;
    ParameterKind kind = ParameterKind::text;
    bool required = false;
    std::vector<std::string> allowed_values;
};

// 変換パラメータの実値。名前から文字列値への整列済み写像であり、同じ内容は常に同じ順序で処理される。
using TransformerParameters = std::map<std::string, std::string>;

/* {"責務": {"DatasetRecord": "raw Datasetの1レコード（一意キーと文字列フィールド）を表す"}, "フィールド": {"key":
 "レコードの一意キー。空にできない", "fields":
 "フィールド名から値への写像。整列済みのため正規化エンコードが一意に定まる"}} */
struct DatasetRecord {
    std::string key;
    std::map<std::string, std::string> fields;
};

/* {"責務": {"DatasetSnapshot": "変換の入力または出力となるDataset1つ分の内容を表す"}, "フィールド": {"dataset_id":
 "Datasetの安定ID。DatasetRegistryのIDと同じ形式", "role": "学習・検証・評価の用途", "records":
 "レコード列。並び順もダイジェストに含まれる"}} */
struct DatasetSnapshot {
    std::string dataset_id;
    DatasetRole role = DatasetRole::training;
    std::vector<DatasetRecord> records;
};

/* {"責務": {"TransformerContract": "変換器が宣言する入出力と決定性とパラメータ仕様を表す"}, "フィールド":
 {"input_roles": "受け付ける入力用途の集合。空不可", "output_roles": "出力として返してよい用途の集合。空不可",
 "deterministic": "同じ入力とパラメータに対して常に同じ出力を返すならtrue", "parameter_schema":
 "受け付けるパラメータの宣言。名前は一意"}} */
struct TransformerContract {
    std::vector<DatasetRole> input_roles;
    std::vector<DatasetRole> output_roles;
    bool deterministic = true;
    std::vector<ParameterSpec> parameter_schema;
};

/* {"責務": {"TransformOutput": "変換器が返す出力の用途とレコード列を表す"}, "フィールド": {"role":
 "出力の用途。契約のoutput_rolesに含まれる必要がある", "records": "派生Datasetのレコード列"}} */
struct TransformOutput {
    DatasetRole role = DatasetRole::training;
    std::vector<DatasetRecord> records;
};

/*
{
  "責務": {
    "sha256_hex": "バイト列のSHA-256を小文字16進64桁で返す（プロヴェナンスと内容ダイジェストの共通基盤）"
  },
  "処理": [
    "標準のSHA-256アルゴリズムで計算する"
  ],
  "引数": {
    "data": "ハッシュ対象のバイト列"
  },
  "戻り値": {
    "digest": "小文字16進64桁"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::string sha256_hex(std::string_view data);

/*
{
  "責務": {
    "snapshot_digest": "Datasetの用途とレコード列から正規化エンコードのSHA-256を計算する"
  },
  "処理": [
    "用途とレコード数をバイト列に直列化する",
    "各レコードのキーとフィールドを長さ接頭辞付きで直列化する",
    "直列化結果のSHA-256を小文字16進64桁で返す"
  ],
  "引数": {
    "snapshot": "ダイジェストを計算するDataset。dataset_idは含めない（内容だけで同一性を定める）"
  },
  "戻り値": {
    "digest": "小文字16進64桁のSHA-256"
  },
  "副作用": {
    "なし": "純粋関数であり、入力を変更せず、I/Oも行わない"
  },
  "エラー": {
    "std::invalid_argument": "用途が既知でない場合。レコード内容の不正は検証しない（validate_recordsが担当する）"
  }
}
*/
[[nodiscard]] std::string snapshot_digest(const DatasetSnapshot& snapshot);

/*
{
  "責務": {
    "is_valid_transformer_id": "変換器IDが小文字英字始まりの識別子形式かを判定する"
  },
  "処理": [
    "長さ1から64であることを確認する",
    "先頭が小文字英字であることを確認する",
    "残りが小文字英数字とアンダースコアだけかを確認する"
  ],
  "引数": {
    "value": "判定する変換器ID"
  },
  "戻り値": {
    "valid": "形式に従う場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "不正な値はfalseを返す"
  }
}
*/
[[nodiscard]] bool is_valid_transformer_id(std::string_view value);

/*
{
  "責務": {
    "is_valid_transformer_version": "変換器版の文字列が許容文字だけで構成されるかを判定する"
  },
  "処理": [
    "長さ1から32であることを確認する",
    "英数字と . _ - だけで構成されることを確認する"
  ],
  "引数": {
    "value": "判定する版文字列"
  },
  "戻り値": {
    "valid": "形式に従う場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "不正な値はfalseを返す"
  }
}
*/
[[nodiscard]] bool is_valid_transformer_version(std::string_view value);

/*
{
  "責務": {
    "is_valid_dataset_id": "Dataset IDが英数字・アンダースコア・ハイフン・ドットだけで構成されるかを判定する"
  },
  "処理": [
    "長さ1から128であることを確認する",
    "許容文字だけで構成されることを確認する"
  ],
  "引数": {
    "value": "判定するDataset ID"
  },
  "戻り値": {
    "valid": "形式に従う場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "不正な値はfalseを返す"
  }
}
*/
[[nodiscard]] bool is_valid_dataset_id(std::string_view value);

/*
{
  "責務": {
    "validate_records": "レコード列のキーとフィールド名が空でなく、制御文字を含まないことを検証する"
  },
  "処理": [
    "各レコードのキーが空でなく256バイト以下であることを確認する",
    "キーと各フィールド名・値に制御文字（0x00から0x1F、0x7F）が含まれないことを確認する",
    "フィールド名が空でないことを確認する"
  ],
  "引数": {
    "records": "検証するレコード列"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "違反したレコードがある場合"
  }
}
*/
void validate_records(const std::vector<DatasetRecord>& records);

/*
{
  "責務": {
    "validate_contract": "変換器契約の入出力集合・パラメータ宣言が整合しているかを検証する"
  },
  "処理": [
    "input_roles と output_roles が空でなく、既知の用途だけで重複がないことを確認する",
    "パラメータ名が空でなく一意であることを確認する",
    "許容値のあるパラメータで許容値が重複していないことを確認する"
  ],
  "引数": {
    "contract": "検証する契約"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "契約が整合しない場合"
  }
}
*/
void validate_contract(const TransformerContract& contract);

/*
{
  "責務": {
    "validate_parameters": "実パラメータが宣言されたスキーマに従うかを検証する"
  },
  "処理": [
    "必須パラメータが全て存在することを確認する",
    "integer種別の値が符号付き10進整数として解釈できることを確認する",
    "boolean種別の値がtrueまたはfalseであることを確認する",
    "許容値が宣言されている場合、値がその中に含まれることを確認する",
    "最後に、宣言されていない名前がないことを確認する"
  ],
  "引数": {
    "schema": "パラメータ宣言",
    "parameters": "検証する実パラメータ"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "スキーマに従わないパラメータがある場合"
  }
}
*/
void validate_parameters(const std::vector<ParameterSpec>& schema, const TransformerParameters& parameters);

/*
    {
      "責務": {
        "DatasetTransformer": "raw Datasetレコード集合から派生Datasetを生成する変換器の抽象インターフェース"
      },
      "フィールド": {},
      "処理": [
        "id と version で変換器を一意に識別する",
        "contract で入出力用途・決定性・パラメータ仕様を宣言する",
        "transform で入力Datasetから出力用途とレコード列を生成する"
      ],
      "補足": [
        "実装は純粋・決定的であることが望ましい。I/Oや時刻・乱数への依存を持たせない",
        "決定的と宣言した変換器はパイプラインが同一入力で2回実行して結果を比較する"
      ]
    }
*/
class DatasetTransformer {
  public:
    /*
    {
      "責務": {
        "~DatasetTransformer": "派生クラスを基底ポインタから安全に破棄する"
      },
      "処理": [
        "既定の破棄処理を行う"
      ],
      "引数": {},
      "戻り値": {},
      "副作用": {
        "なし": "状態を持たない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    virtual ~DatasetTransformer() = default;

    /*
    {
      "責務": {
        "id": "変換器の安定ID（小文字英字始まりの識別子）を返す"
      },
      "処理": [
        "派生クラスが定めたIDを返す"
      ],
      "引数": {},
      "戻り値": {
        "id": "変換器ID"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] virtual std::string id() const = 0;

    /*
    {
      "責務": {
        "version": "変換器の版文字列を返す。変換規則を変えたら必ず変える"
      },
      "処理": [
        "派生クラスが定めた版を返す"
      ],
      "引数": {},
      "戻り値": {
        "version": "版文字列"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] virtual std::string version() const = 0;

    /*
    {
      "責務": {
        "contract": "入出力用途・決定性・パラメータ仕様の契約を返す"
      },
      "処理": [
        "派生クラスが宣言した契約を返す"
      ],
      "引数": {},
      "戻り値": {
        "contract": "変換器の契約"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] virtual TransformerContract contract() const = 0;

    /*
    {
      "責務": {
        "transform": "入力Datasetと検証済みパラメータから出力用途とレコード列を生成する"
      },
      "処理": [
        "入力レコードを順に評価し、派生レコード列を組み立てる",
        "出力用途を決める"
      ],
      "引数": {
        "input": "入力Dataset。パイプラインが契約の入力用途を確認済みで渡す",
        "parameters": "パラメータ宣言に対して検証済みの実値"
      },
      "戻り値": {
        "output": "出力用途とレコード列"
      },
      "副作用": {
        "なし": "実装は入力を変更せず、I/Oを行わないこと"
      },
      "エラー": {
        "std::invalid_argument": "パラメータの意味として不正な値がある場合"
      }
    }
    */
    [[nodiscard]] virtual TransformOutput transform(const DatasetSnapshot& input,
                                                    const TransformerParameters& parameters) const = 0;
};

/* {"責務": {"DatasetProvenance": "派生Datasetがどの入力から・どの変換器と版・どのパラメータで作られたかを記録する"},
 "フィールド": {"derived_dataset_id": "派生Datasetの安定ID", "derived_digest":
 "派生Datasetの内容ダイジェスト（小文字16進64桁）", "input_dataset_ids":
 "親Datasetの安定ID列（parent_dataset）。入力順に並ぶ", "input_digests":
 "親Datasetの内容ダイジェスト列。input_dataset_idsと同じ長さ", "transformer_id": "使用した変換器ID",
 "transformer_version": "使用した変換器の版", "deterministic": "変換器契約の決定性フラグ", "parameters":
 "実行時に使ったパラメータ"}} */
struct DatasetProvenance {
    std::string derived_dataset_id;
    std::string derived_digest;
    std::vector<std::string> input_dataset_ids;
    std::vector<std::string> input_digests;
    std::string transformer_id;
    std::string transformer_version;
    bool deterministic = true;
    TransformerParameters parameters;
};

/*
{
  "責務": {
    "validate_provenance": "プロヴェナンスの識別子・ダイジェスト・親の対応が形式上正しいかを検証する"
  },
  "処理": [
    "派生IDと親IDが有効なDataset IDであることを確認する",
    "親が1件以上あり、親IDと親ダイジェストの件数が一致することを確認する",
    "全ダイジェストが小文字16進64桁であることを確認する",
    "変換器IDと版が形式に従うことを確認する"
  ],
  "引数": {
    "provenance": "検証するプロヴェナンス"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "形式が不正な場合"
  }
}
*/
void validate_provenance(const DatasetProvenance& provenance);

/*
{
  "責務": {
    "to_registry_metadata": "1段の派生プロヴェナンスを、DatasetRegistryへ登録するDatasetMetadataに変換する（親IDと世代を登録簿の規則に合わせる）"
  },
  "処理": [
    "validate_provenance で検証する",
    "親が1件であることを確認する（登録簿の parent_dataset_id は1件のみ）",
    "親の世代が上限なら拒否する",
    "派生Dataset IDを dataset_id に、親IDを parent_dataset_id に写し、source_type を derived にする",
    "世代を親世代+1として設定し、validate_metadata で最終検証する"
  ],
  "引数": {
    "provenance": "変換で作成した1段分のプロヴェナンス",
    "role": "派生Datasetの用途（パイプラインの出力用途）",
    "parent_generation": "親Datasetの登録済み世代（DatasetRegistry::get で取得した値）",
    "created_at": "UTC作成日時（YYYY-MM-DDTHH:MM:SSZ）",
    "license": "利用条件（空不可）"
  },
  "戻り値": {
    "metadata": "DatasetRegistry::add に渡せる派生Datasetのメタデータ"
  },
  "副作用": {
    "なし": "純粋関数であり、登録簿への書き込みは行わない（親の存在確認は DatasetRegistry::add が行う）"
  },
  "エラー": {
    "std::invalid_argument": "プロヴェナンスが不正、親が2件以上、世代が上限、またはメタデータが不正な場合"
  },
  "補足": {
    "記録しない項目": "派生ダイジェスト・変換器ID・版・パラメータは登録簿の項目にないため、プロヴェナンスJSONとして別に保存する"
  }
}
*/
[[nodiscard]] DatasetMetadata to_registry_metadata(const DatasetProvenance& provenance, DatasetRole role,
                                                   std::uint32_t parent_generation, const std::string& created_at,
                                                   const std::string& license);

/*
{
  "責務": {
    "to_recipe_catalog_entry": "1段の派生プロヴェナンスを、Recipe解決器のpoolに載せるDatasetCatalogEntryに変換する（#48 との接続）"
  },
  "処理": [
    "validate_provenance で検証する",
    "派生Dataset IDを dataset_id に、派生ダイジェストを digest に写す",
    "用途と件数は引数の値をそのまま設定する"
  ],
  "引数": {
    "provenance": "変換で作成した1段分のプロヴェナンス",
    "role": "派生Datasetの用途（パイプラインの出力用途）",
    "record_count": "派生Datasetのレコード数（呼び出し側が変換後の出力から数えた値）"
  },
  "戻り値": {
    "entry": "Recipe解決器の pool に渡せる派生Datasetの情報"
  },
  "副作用": {
    "なし": "純粋関数であり、pool や登録簿へは書き込まない"
  },
  "エラー": {
    "std::invalid_argument": "プロヴェナンスが不正な場合"
  },
  "補足": {
    "解決器との関係": "解決器の DatasetCatalogEntry を変更せず、その入力として使う。空のdigestは validate_provenance が拒否する"
  }
}
*/
[[nodiscard]] DatasetCatalogEntry to_recipe_catalog_entry(const DatasetProvenance& provenance, DatasetRole role,
                                                          std::uint64_t record_count);

/*
{
  "責務": {
    "serialize_provenance": "プロヴェナンスを schema 名と version 付きの1行JSONに直列化する"
  },
  "処理": [
    "検証を行い、不正なら直列化しない",
    "キーを固定順で出力し、パラメータは整列順で出力する",
    "文字列はJSONの規則に従ってエスケープする"
  ],
  "引数": {
    "provenance": "直列化するプロヴェナンス"
  },
  "戻り値": {
    "json": "schema名 kadoka.dataset_provenance と version 1 を含むJSON文字列"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "プロヴェナンスの検証に失敗した場合"
  }
}
*/
[[nodiscard]] std::string serialize_provenance(const DatasetProvenance& provenance);

/*
{
  "責務": {
    "parse_provenance": "schema 名と version を確認してプロヴェナンスJSONを読み込む"
  },
  "処理": [
    "JSON構文を解析する（対応するのはオブジェクト・配列・文字列・整数・真偽値）",
    "schema が kadoka.dataset_provenance であることを確認する",
    "version が 1 であることを確認する。それ以外は未知の版として拒否する",
    "未知のキーと重複キーを拒否し、必須キーの有無と型を確認する",
    "読み込んだ内容を validate_provenance で検証する"
  ],
  "引数": {
    "text": "読み込むJSON文字列"
  },
  "戻り値": {
    "provenance": "読み込んだプロヴェナンス"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "構文不正、schema名不一致、未知の版、未知キー、型不正のいずれか"
  }
}
*/
[[nodiscard]] DatasetProvenance parse_provenance(std::string_view text);

/*
    {
      "責務": {
        "DatasetTransformerRegistry": "変換器をIDと版の組で登録し、取り出す"
      },
      "フィールド": {
        "entries_": "(id, version) から変換器への写像。同じ組は1件だけ保持する"
      },
      "処理": [
        "登録時に契約とIDを検証する",
        "同じIDと版の重複登録を拒否する",
        "IDと版で変換器を取り出す"
      ]
    }
*/
class DatasetTransformerRegistry {
  public:
    /*
    {
      "責務": {
        "add": "変換器を契約検証付きで登録する"
      },
      "処理": [
        "変換器がnullでないことを確認する",
        "IDと版の形式を確認する",
        "契約を validate_contract で検証する",
        "同じIDと版が既に登録されていないことを確認して保存する"
      ],
      "引数": {
        "transformer": "登録する変換器"
      },
      "戻り値": {},
      "副作用": {
        "登録内容": "内部の写像に変換器を1件追加する"
      },
      "エラー": {
        "std::invalid_argument": "null、形式不正、契約不正、重複のいずれか"
      }
    }
    */
    void add(std::shared_ptr<const DatasetTransformer> transformer);

    /*
    {
      "責務": {
        "find": "IDと版の組に対応する変換器を取り出す"
      },
      "処理": [
        "IDと版の組で写像を検索する"
      ],
      "引数": {
        "id": "変換器ID",
        "version": "変換器の版"
      },
      "戻り値": {
        "transformer": "見つかった変換器。無ければnullptr"
      },
      "副作用": {
        "なし": "登録内容を変更しない"
      },
      "エラー": {
        "なし": "未登録の組はnullptrを返す"
      }
    }
    */
    [[nodiscard]] std::shared_ptr<const DatasetTransformer> find(const std::string& id,
                                                                 const std::string& version) const;

    /*
    {
      "責務": {
        "versions": "指定IDで登録されている版を昇順に列挙する"
      },
      "処理": [
        "IDの範囲を写像から取り出す",
        "版の文字列順に並んだ結果を返す"
      ],
      "引数": {
        "id": "変換器ID"
      },
      "戻り値": {
        "versions": "登録済みの版の列。無ければ空"
      },
      "副作用": {
        "なし": "登録内容を変更しない"
      },
      "エラー": {
        "なし": "未登録のIDは空配列を返す"
      }
    }
    */
    [[nodiscard]] std::vector<std::string> versions(const std::string& id) const;

    /*
    {
      "責務": {
        "size": "登録されている変換器の件数を返す"
      },
      "処理": [
        "内部の写像の件数を返す"
      ],
      "引数": {},
      "戻り値": {
        "count": "登録件数"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::size_t size() const;

  private:
    std::map<std::pair<std::string, std::string>, std::shared_ptr<const DatasetTransformer>> entries_;
};

/* {"責務": {"PipelineStep": "パイプラインの1手順（変換器の指定・パラメータ・派生Dataset ID）を表す"}, "フィールド":
 {"transformer_id": "使用する変換器ID", "transformer_version": "使用する変換器の版", "parameters":
 "変換器に渡すパラメータ", "derived_dataset_id": "この手順が生成する派生DatasetのID"}} */
struct PipelineStep {
    std::string transformer_id;
    std::string transformer_version;
    TransformerParameters parameters;
    std::string derived_dataset_id;
};

/* {"責務": {"PipelineResult": "パイプライン実行の最終Datasetと手順ごとのプロヴェナンスを表す"}, "フィールド":
 {"output": "最後の手順が生成したDataset。手順が空なら入力そのもの", "provenance":
 "手順の順に並んだプロヴェナンス。手順と同じ件数"}} */
struct PipelineResult {
    DatasetSnapshot output;
    std::vector<DatasetProvenance> provenance;
};

/* {"責務": {"DatasetTransformerPipeline": "変換器の列を順に適用し、各手順の契約を検査してプロヴェナンスを作る"},
 "フィールド": {"registry_": "変換器を解決する登録簿（参照のみ。このパイプラインより長く生存している必要がある）", "verify_determinism_":
 "決定的と宣言された変換器を2回実行して結果を比較するか"}, "処理": ["手順ごとに変換器を解決し、パラメータを検証する",
 "入力用途が契約のinput_rolesに含まれるか確認する", "変換後の用途が契約のoutput_rolesに含まれるか確認する",
 "必要なら決定性を再実行で確認する", "派生Datasetとプロヴェナンスを作って次の手順へ渡す"]} */
class DatasetTransformerPipeline {
  public:
    /*
    {
      "責務": {
        "DatasetTransformerPipeline": "登録簿を参照するパイプラインを準備する"
      },
      "引数": {
        "registry": "変換器を解決する登録簿。パイプラインの存続中有効であること",
        "verify_determinism": "決定的と宣言された変換器を2回実行して一致を確認するならtrue"
      },
      "戻り値": {},
      "副作用": {
        "なし": "登録簿を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    explicit DatasetTransformerPipeline(const DatasetTransformerRegistry& registry, bool verify_determinism = true);

    /*
    {
      "責務": {
        "run": "入力Datasetに手順を順に適用し、最終Datasetと各手順のプロヴェナンスを返す"
      },
      "処理": [
        "入力レコードを先に検証し、手順が空なら入力をそのまま返す",
        "各手順で変換器・パラメータ・入力用途・出力用途・レコードを検査する",
        "決定的と宣言された変換器は2回目の実行結果と比較する",
        "派生Datasetのダイジェストと親の情報からプロヴェナンスを作る"
      ],
      "引数": {
        "input": "最初の手順への入力Dataset",
        "steps": "適用する手順の列（順序に意味がある）"
      },
      "戻り値": {
        "result": "最終Datasetとプロヴェナンス列"
      },
      "副作用": {
        "なし": "登録簿と入力を変更せず、I/Oも行わない"
      },
      "エラー": {
        "std::invalid_argument": "未登録の変換器、パラメータ不正、入力用途・出力用途の不一致、レコードや派生IDの不正",
        "std::runtime_error": "決定的と宣言された変換器が同じ入力で異なる結果を返した場合"
      }
    }
    */
    [[nodiscard]] PipelineResult run(const DatasetSnapshot& input, const std::vector<PipelineStep>& steps) const;

  private:
    const DatasetTransformerRegistry& registry_;
    bool verify_determinism_;
};

/* {"責務": {"DedupeByKeyTransformer": "レコードキーが重複する場合に先頭または末尾の1件だけを残す参照変換器"},
 "フィールド": {}, "処理": ["keep パラメータ（first または last、既定はfirst）を読む", "入力順に従って重複キーを除く",
 "残したレコードの相対順序は入力順を保つ"], "補足":
 ["入力用途と出力用途は同じ用途（学習・検証・評価・リーグのいずれか）を返す"]} */
class DedupeByKeyTransformer final : public DatasetTransformer {
  public:
    /*
    {
      "責務": {
        "id": "参照変換器のID dedupe_by_key を返す"
      },
      "処理": [
        "固定のIDを返す"
      ],
      "引数": {},
      "戻り値": {
        "id": "dedupe_by_key"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": {
        "version": "参照変換器の版 1 を返す"
      },
      "処理": [
        "固定の版を返す"
      ],
      "引数": {},
      "戻り値": {
        "version": "1"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::string version() const override;

    /*
    {
      "責務": {
        "contract": "全用途を入出力とし、決定的で、keepパラメータだけを受け付ける契約を返す"
      },
      "処理": [
        "入出力用途に全4用途を設定する",
        "keep パラメータ（許容値 first, last）を宣言する"
      ],
      "引数": {},
      "戻り値": {
        "contract": "変換器の契約"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] TransformerContract contract() const override;

    /*
    {
      "責務": {
        "transform": "入力レコードから重複キーを除いたレコード列を作る"
      },
      "処理": [
        "keep の値を解釈する（first または last）",
        "先頭優先なら入力順に、末尾優先なら逆順に走査して初出のキーだけ残す",
        "末尾優先の結果は入力順に戻す"
      ],
      "引数": {
        "input": "入力Dataset",
        "parameters": "keep を含む検証済みパラメータ"
      },
      "戻り値": {
        "output": "入力と同じ用途とキー重複のないレコード列"
      },
      "副作用": {
        "なし": "入力を変更しない"
      },
      "エラー": {
        "std::invalid_argument": "keep が first と last 以外の場合"
      }
    }
    */
    [[nodiscard]] TransformOutput transform(const DatasetSnapshot& input,
                                            const TransformerParameters& parameters) const override;
};

/* {"責務": {"PredicateOp": "フィルタ条件の比較演算子を表す"}, "値": {"equals": "文字列として等しい", "not_equals":
 "文字列として等しくない", "at_least": "整数として以上（両辺が整数の場合のみ）", "at_most":
 "整数として以下（両辺が整数の場合のみ）"}} */
enum class PredicateOp : std::uint8_t { equals, not_equals, at_least, at_most };

/* {"責務": {"FieldPredicate": "1つのフィールド値に対する判定条件（フィールド名・演算子・比較値）を表す"}, "フィールド":
 {"field": "判定するフィールド名", "op": "比較演算子", "operand": "比較対象の値。整数比較では10進整数として解釈する"}}
 */
struct FieldPredicate {
    std::string field;
    PredicateOp op = PredicateOp::equals;
    std::string operand;

    /*
    {
      "責務": {
        "matches": "レコードがこの条件を満たすかを判定する"
      },
      "処理": [
        "フィールドがレコードに無ければ不一致とする",
        "equals と not_equals は文字列として比較する",
        "at_least と at_most は両辺を整数に変換して比較する。変換できない場合は不一致とする"
      ],
      "引数": {
        "record": "判定するレコード"
      },
      "戻り値": {
        "matched": "条件を満たす場合true"
      },
      "副作用": {
        "なし": "レコードを変更しない"
      },
      "エラー": {
        "なし": "変換できない値は例外ではなく不一致として扱う"
      }
    }
    */
    [[nodiscard]] bool matches(const DatasetRecord& record) const;
};

/*
{
  "責務": {
    "parse_field_predicate": "フィルタ変換器のパラメータから判定条件を組み立てる"
  },
  "処理": [
    "field・op・value パラメータを取り出す",
    "op を演算子に変換する（equals, not_equals, at_least, at_most のみ）",
    "at_least と at_most では value が整数であることを確認する"
  ],
  "引数": {
    "parameters": "検証済みのパラメータ"
  },
  "戻り値": {
    "predicate": "組み立てた判定条件"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "op が未知、または整数比較で value が整数でない場合"
  }
}
*/
[[nodiscard]] FieldPredicate parse_field_predicate(const TransformerParameters& parameters);

/* {"責務": {"FieldFilterTransformer": "フィールド値の判定条件を満たすレコードだけを残す参照変換器"}, "フィールド": {},
 "処理": ["field・op・value パラメータから判定条件を組み立てる", "条件を満たすレコードを入力順に残す"], "補足":
 ["入力用途と出力用途は同じ用途（学習・検証・評価・リーグのいずれか）を返す"]} */
class FieldFilterTransformer final : public DatasetTransformer {
  public:
    /*
    {
      "責務": {
        "id": "参照変換器のID field_filter を返す"
      },
      "処理": [
        "固定のIDを返す"
      ],
      "引数": {},
      "戻り値": {
        "id": "field_filter"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": {
        "version": "参照変換器の版 1 を返す"
      },
      "処理": [
        "固定の版を返す"
      ],
      "引数": {},
      "戻り値": {
        "version": "1"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::string version() const override;

    /*
    {
      "責務": {
        "contract": "全用途を入出力とし、field・op・value を必須で受け付ける契約を返す"
      },
      "処理": [
        "入出力用途に全4用途を設定する",
        "field（任意の文字列）、op（許容値 equals, not_equals, at_least, at_most）、value（任意の文字列）を必須で宣言する"
      ],
      "引数": {},
      "戻り値": {
        "contract": "変換器の契約"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] TransformerContract contract() const override;

    /*
    {
      "責務": {
        "transform": "判定条件を満たすレコードだけを入力順に残す"
      },
      "処理": [
        "parse_field_predicate で条件を組み立てる",
        "全レコードを条件で判定して残す"
      ],
      "引数": {
        "input": "入力Dataset",
        "parameters": "field・op・value を含む検証済みパラメータ"
      },
      "戻り値": {
        "output": "入力と同じ用途の絞り込み済みレコード列"
      },
      "副作用": {
        "なし": "入力を変更しない"
      },
      "エラー": {
        "std::invalid_argument": "op が未知、または整数比較で value が整数でない場合"
      }
    }
    */
    [[nodiscard]] TransformOutput transform(const DatasetSnapshot& input,
                                            const TransformerParameters& parameters) const override;
};

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_DATASET_TRANSFORMER_HPP
