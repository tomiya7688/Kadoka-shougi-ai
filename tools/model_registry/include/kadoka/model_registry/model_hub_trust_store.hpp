#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::model_registry {

/*
{
  "責務": {
    "kModelHubTrustStoreSchema": "信頼状態ストアのJSON schema名を保持する"
  },
  "補足": [
    "schema名は固定で、version 1 のみを受け付ける"
  ]
}
*/
inline constexpr std::string_view kModelHubTrustStoreSchema = "kadoka.model_hub_trust_store";

/*
{
  "責務": {
    "kModelHubTrustStoreVersion": "このschemaが対応する版番号を保持する"
  },
  "補足": [
    "未対応の版は deserialize 時に unsupported_version として拒否する"
  ]
}
*/
inline constexpr int kModelHubTrustStoreVersion = 1;

/*
{
  "責務": {
    "kMaxModelHubTrustStoreJsonBytes": "信頼状態ストアのJSON入力サイズ上限（64KiB）を保持する"
  },
  "補足": [
    "解析の前に大きさを確認し、超過は too_large で拒否する",
    "値は security profile の kMaxSecurityProfileJsonBytes と揃えている"
  ]
}
*/
inline constexpr std::size_t kMaxModelHubTrustStoreJsonBytes = std::size_t{64} * 1024U;

/*
{
  "責務": {
    "TrustLevel": "AI Packageの版ごとの信頼状態を表す"
  },
  "処理": [
    "official: 公式配布元が発行し、署名参照と発行元参照を持つ",
    "verified: 発行元の確認が済んでおり、発行元参照を持つ",
    "unverified: 確認が済んでいない",
    "blocked: 失効または遮断された。同じ版では信頼状態を戻せない"
  ],
  "補足": [
    "JSONでは official / verified / unverified / blocked の小文字で書く"
  ]
}
*/
enum class TrustLevel : std::uint8_t {
    official,
    verified,
    unverified,
    blocked,
};

/*
{
  "責務": {
    "TrustStoreErrorCode": "信頼状態ストアの失敗の種類を安定したコードで表す"
  },
  "補足": [
    "コードの名前は trust_store_error_code_name で安定した文字列にする",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class TrustStoreErrorCode : std::uint8_t {
    invalid_package_id,
    invalid_package_version,
    invalid_content_hash,
    invalid_timestamp,
    invalid_text,
    missing_reason,
    missing_publisher_reference,
    missing_signature_reference,
    content_hash_mismatch,
    revoked_locked,
    not_found,
    invalid_json,
    unsupported_schema,
    unsupported_version,
    unknown_trust_level,
    unknown_field,
    duplicate_field,
    missing_field,
    invalid_type,
    duplicate_record,
    too_large,
    file_read_failed,
    file_write_failed,
};

/*
{
  "責務": {
    "TrustRecord": "AI Packageの版1件の信頼状態と監査情報を保持する"
  },
  "フィールド": {
    "package_id": "パッケージID（英数字で始まり、英数字・ . _ - のみ）",
    "package_version": "パッケージの版（package_id と同じ文字種）",
    "content_sha256": "配布物の SHA-256 を小文字16進64桁で表す。版の内容に束縛される",
    "level": "信頼状態",
    "publisher_ref": "発行元の参照（official / verified では必須、空白のみは不可）",
    "signature_ref": "署名の参照（official では必須、空白のみは不可）",
    "reason": "この状態にした理由（監査用、必須、1行）",
    "updated_at": "更新時刻（UTCの YYYY-MM-DDTHH:MM:SSZ）。呼び出し側が与える"
  },
  "補足": [
    "キーは package_id と package_version の組である"
  ]
}
*/
struct TrustRecord {
    std::string package_id{};
    std::string package_version{};
    std::string content_sha256{};
    TrustLevel level{TrustLevel::unverified};
    std::string publisher_ref{};
    std::string signature_ref{};
    std::string reason{};
    std::string updated_at{};

    friend bool operator==(const TrustRecord&, const TrustRecord&) = default;
};

/*
{
  "責務": {
    "TrustStoreError": "信頼状態ストアの失敗を、安定したコードと場所つきで通知する"
  },
  "フィールド": {
    "code": "失敗の種類",
    "path": "問題が起きた場所（例: $.records[0].reason）"
  },
  "補足": [
    "what() は人が読むための日本語の説明を返す"
  ]
}
*/
class TrustStoreError : public std::runtime_error {
  public:
    /*
    {
      "責務": {
        "TrustStoreError": "コード・場所・説明から例外を作る"
      },
      "引数": {
        "code": "失敗の種類",
        "path": "問題が起きた場所",
        "message": "人が読むための説明"
      },
      "副作用": {
        "内部状態": "場所の文字列を例外オブジェクトへ移動する"
      }
    }
    */
    TrustStoreError(TrustStoreErrorCode code, std::string path, std::string message)
        : std::runtime_error(std::move(message)), code_(code), path_(std::move(path)) {}

    /*
    {
      "責務": {
        "code": "失敗の種類を返す"
      },
      "戻り値": {
        "code": "コードの値"
      }
    }
    */
    [[nodiscard]] TrustStoreErrorCode code() const noexcept {
        return code_;
    }

    /*
    {
      "責務": {
        "path": "問題が起きた場所を返す"
      },
      "戻り値": {
        "path": "場所の文字列への参照"
      }
    }
    */
    [[nodiscard]] const std::string& path() const noexcept {
        return path_;
    }

  private:
    TrustStoreErrorCode code_;
    std::string path_;
};

/*
{
  "責務": {
    "trust_level_name": "信頼状態をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "level": "変換する信頼状態"
  },
  "戻り値": {
    "name": "official 等の固定名"
  },
  "処理": [
    "各enum値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view trust_level_name(TrustLevel level) noexcept;

/*
{
  "責務": {
    "parse_trust_level": "JSONの文字列を信頼状態へ変換する"
  },
  "引数": {
    "name": "読み取った文字列"
  },
  "戻り値": {
    "level": "対応する信頼状態。未知の文字列では std::nullopt"
  },
  "補足": [
    "大文字・小文字を区別する。未知の値は呼び出し側が unknown_trust_level として扱う"
  ]
}
*/
[[nodiscard]] std::optional<TrustLevel> parse_trust_level(std::string_view name) noexcept;

/*
{
  "責務": {
    "trust_store_error_code_name": "失敗の種類を安定したコード文字列へ変換する"
  },
  "引数": {
    "code": "変換する失敗の種類"
  },
  "戻り値": {
    "name": "invalid_json 等の固定名"
  }
}
*/
[[nodiscard]] std::string_view trust_store_error_code_name(TrustStoreErrorCode code) noexcept;

/*
{
  "責務": {
    "ModelHubTrustStore": "AI Packageの版ごとの信頼状態を、メモリ上で保持し直列化する"
  },
  "フィールド": {
    "records_": "キー（package_id, package_version）の順に並んだ信頼状態の表"
  },
  "処理": [
    "set で登録・更新し、get と list で参照する",
    "revoke で blocked にし、同じ版の信頼状態は戻せないようにする",
    "serialize と deserialize で決定的なJSONとして往復させる"
  ],
  "補足": [
    "ストア自体はファイルに触れない。ファイルへの保存・読み込みは save_model_hub_trust_store_file と load_model_hub_trust_store_file が行う"
  ]
}
*/
class ModelHubTrustStore {
  public:
    /*
    {
      "責務": {
        "ModelHubTrustStore": "空の信頼状態ストアを作る"
      },
      "副作用": {
        "内部状態": "空の表を用意する"
      }
    }
    */
    ModelHubTrustStore() = default;

    /*
    {
      "責務": {
        "set": "版の信頼状態を登録または更新する"
      },
      "処理": [
        "1: 識別子・内容のハッシュ・理由・時刻・参照を検査する",
        "2: 同じ版が既にあれば内容のハッシュが一致することを確認する",
        "3: blocked の版は blocked のままにしか更新しない",
        "4: 表へ登録する"
      ],
      "引数": {
        "record": "登録する信頼状態（理由は必須）"
      },
      "戻り値": {},
      "副作用": {
        "内部状態": "表の該当キーを置き換える"
      },
      "エラー": {
        "invalid_package_id / invalid_package_version / invalid_content_hash": "識別子・ハッシュの形式が不正",
        "missing_reason": "理由が空または空白のみ",
        "invalid_timestamp": "時刻の形式が不正",
        "missing_publisher_reference / missing_signature_reference": "level に必要な参照がない",
        "content_hash_mismatch": "同じ版に別の内容のハッシュを登録しようとした",
        "revoked_locked": "blocked の版を別の信頼状態へ戻そうとした。新しい版が必要"
      }
    }
    */
    void set(const TrustRecord& record);

    /*
    {
      "責務": {
        "get": "版の信頼状態を探す"
      },
      "引数": {
        "package_id": "パッケージID",
        "package_version": "パッケージの版"
      },
      "戻り値": {
        "record": "見つかった信頼状態。無ければ std::nullopt"
      },
      "補足": [
        "例外は投げない。不正な識別子は見つからないものとして扱う"
      ]
    }
    */
    [[nodiscard]] std::optional<TrustRecord> get(std::string_view package_id, std::string_view package_version) const;

    /*
    {
      "責務": {
        "list": "信頼状態の一覧を、キー順で返す"
      },
      "引数": {
        "level": "指定があればその信頼状態だけを返す"
      },
      "戻り値": {
        "records": "条件に合う信頼状態の一覧（package_id, package_version の順）"
      }
    }
    */
    [[nodiscard]] std::vector<TrustRecord> list(std::optional<TrustLevel> level = std::nullopt) const;

    /*
    {
      "責務": {
        "revoke": "版を blocked にし、理由と時刻を監査用に上書きする"
      },
      "処理": [
        "1: 識別子・理由・時刻を検査する",
        "2: 版を探し、無ければ not_found で拒否する",
        "3: level を blocked にし、理由と時刻を置き換える。内容のハッシュと参照は残す"
      ],
      "引数": {
        "package_id": "パッケージID",
        "package_version": "パッケージの版",
        "reason": "失効させる理由（必須）",
        "updated_at": "更新時刻（UTCの YYYY-MM-DDTHH:MM:SSZ）"
      },
      "戻り値": {},
      "副作用": {
        "内部状態": "該当する版の level・reason・updated_at を変える"
      },
      "エラー": {
        "not_found": "指定の版が登録されていない",
        "missing_reason": "理由が空または空白のみ",
        "invalid_timestamp": "時刻の形式が不正"
      }
    }
    */
    void revoke(std::string_view package_id, std::string_view package_version, std::string_view reason,
                std::string_view updated_at);

    /*
    {
      "責務": {
        "size": "登録されている版の件数を返す"
      },
      "戻り値": {
        "count": "件数"
      }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept {
        return records_.size();
    }

    /*
    {
      "責務": {
        "serialize": "信頼状態ストアを決定的なJSON文字列へ変換する"
      },
      "処理": [
        "1: schema と version を先頭に書く",
        "2: records をキー順に、各項目を固定の順序で書く",
        "3: 空白・改行・インデントは固定の形式で書く"
      ],
      "戻り値": {
        "json": "UTF-8のJSON文字列。末尾は改行1つ"
      },
      "補足": [
        "同じ内容なら常に同じバイト列になる"
      ]
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": {
        "deserialize": "serialize が出力したJSONから信頼状態ストアを復元する"
      },
      "処理": [
        "1: JSON構文を厳格に読む（重複キー・末尾の余分な文字は拒否）",
        "2: 未知の項目・必須項目の欠落を確認する",
        "3: schema と version を確認する（version は 1 のみ受け付ける）",
        "4: 各 records の trust_level を確認し、set と同じ規則で検査する",
        "5: 同じキーが2回あれば duplicate_record で拒否する"
      ],
      "引数": {
        "json": "読み込むJSON文字列"
      },
      "戻り値": {
        "store": "復元した信頼状態ストア"
      },
      "エラー": {
        "invalid_json": "JSON構文が不正",
        "unsupported_schema": "schema 名が違う",
        "unsupported_version": "未対応の version",
        "unknown_trust_level": "未知の trust_level 文字列",
        "unknown_field / missing_field / duplicate_field / invalid_type": "項目の形式が不正",
        "duplicate_record": "同じ版が2回書かれている"
      }
    }
    */
    [[nodiscard]] static ModelHubTrustStore deserialize(std::string_view json);

  private:
    /*
    {
      "責務": {
        "Key": "信頼状態の表のキー（package_id と package_version の組）を表す"
      },
      "補足": [
        "std::pair の比較により、package_id、次に package_version の順に並ぶ"
      ]
    }
    */
    using Key = std::pair<std::string, std::string>;

    /*
    {
      "責務": {
        "records_": "キー順に並んだ信頼状態の表を保持する"
      },
      "補足": [
        "キーの順序が serialize の出力順を決める"
      ]
    }
    */
    std::map<Key, TrustRecord> records_{};
};

/*
{
  "責務": {
    "save_model_hub_trust_store_file": "信頼状態ストアを決定的なJSONとしてファイルへ保存する"
  },
  "処理": [
    "1: serialize で JSON 文字列を作る",
    "2: path に .tmp を付けた一時ファイルへ書き、閉じて書き込みの成否を確認する",
    "3: 一時ファイルを path へ rename で置き換える",
    "4: 書き込み後の失敗では一時ファイルを消す"
  ],
  "引数": {
    "store": "保存する信頼状態ストア",
    "path": "保存先のファイルパス"
  },
  "副作用": {
    "ファイル": "path を置き換える。途中で一時ファイル path.tmp を作る",
    "内部状態": "store は変えない"
  },
  "エラー": {
    "file_write_failed": "一時ファイルの作成・書き込み・閉じる・置換のいずれかに失敗した。path の既存ファイルは残る"
  },
  "補足": [
    "path.tmp が既に存在するとそれを上書きする。path.tmp を作れない（ディレクトリ等）場合は既存の path に触れずに失敗する",
    "fsync は行わない。電源断時の耐久性は保証しない"
  ]
}
*/
void save_model_hub_trust_store_file(const ModelHubTrustStore& store, const std::filesystem::path& path);

/*
{
  "責務": {
    "load_model_hub_trust_store_file": "ファイルから信頼状態ストアを厳格に復元する"
  },
  "処理": [
    "1: 通常のファイルとして開けることを確認する",
    "2: 上限（kMaxModelHubTrustStoreJsonBytes）より1バイト多く読み、超えていれば too_large で拒否する",
    "3: deserialize で厳格に復元する"
  ],
  "引数": {
    "path": "読み込むファイルのパス"
  },
  "戻り値": {
    "store": "復元した信頼状態ストア。失敗時は例外を投げ、呼び出し側の状態は変わらない"
  },
  "副作用": {
    "ファイル": "読み取りのみ"
  },
  "エラー": {
    "file_read_failed": "通常のファイルでない、開けない、読み取りに失敗した",
    "too_large": "ファイルが上限を超える",
    "deserialize のエラー": "中身が不正（invalid_json 等）"
  }
}
*/
[[nodiscard]] ModelHubTrustStore load_model_hub_trust_store_file(const std::filesystem::path& path);

} // namespace kadoka::model_registry
