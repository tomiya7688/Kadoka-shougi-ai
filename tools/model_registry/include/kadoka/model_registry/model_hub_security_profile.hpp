#pragma once

#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/model_registry/security_view.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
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
    "Model Hub Security Profileの定数": "schema名・版・既定プロファイル名・上限値を固定する"
  },
  "処理": [
    "kSecurityProfileSchema は JSON の schema 欄に入る固定名",
    "kSecurityProfileVersion は v1 のみを受け付ける版番号",
    "kDefaultSecurityProfileName は既定で選ばれるプロファイル名（standard）",
    "上限値は入力の肥大化と無制限な登録を防ぐ",
    "kMaxSecurityProfileJsonBytes は件数上限まで登録した状態を保存・再読込できる大きさ（128 KiB）にする",
    "kMaxPackageOverrides は パッケージごとの上書きの件数上限（256件）で、AI Package 単位の少数を想定する"
  ],
  "補足": [
    "プロファイル名の文字種は validate_security_profile_name で検査する",
    "組み込みの strict / standard / permissive は make_builtin_security_profile の固定値で定義する"
  ]
}
*/
inline constexpr std::string_view kSecurityProfileSchema = "kadoka.model_hub_security_profile";
inline constexpr int kSecurityProfileVersion = 1;
inline constexpr std::string_view kStrictSecurityProfileName = "strict";
inline constexpr std::string_view kStandardSecurityProfileName = "standard";
inline constexpr std::string_view kPermissiveSecurityProfileName = "permissive";
inline constexpr std::string_view kDefaultSecurityProfileName = kStandardSecurityProfileName;
inline constexpr std::size_t kMaxSecurityProfileNameLength = 64;
inline constexpr std::size_t kMaxSecurityProfiles = 64;
inline constexpr std::size_t kMaxPackageOverrides = 256;
inline constexpr std::size_t kMaxSecurityProfileJsonBytes = std::size_t{128} * 1024U;

/*
{
  "責務": {
    "PermissionKind": "AI Packageの権限種別を再利用し、本機能でも同じ6種を扱う"
  },
  "補足": [
    "定義は ai_package の manifest_permissions.hpp にあり、本ヘッダではエイリアスとして使う",
    "JSON上の名前は permission_kind_key で network / filesystem / child_process / native_library / environment / gpu に変換する"
  ]
}
*/
using PermissionKind = kadoka::shogi::ai_package::PermissionKind;

/*
{
  "責務": {
    "ProfileDecision": "権限要求1種に対する判断（許可・拒否・都度確認）を表す"
  },
  "処理": [
    "allow は要求を自動で許可する",
    "deny は要求を自動で拒否する",
    "ask は実行のたびに利用者へ確認する"
  ]
}
*/
enum class ProfileDecision {
    allow,
    deny,
    ask,
};

/*
{
  "責務": {
    "SecurityProfileErrorCode": "プロファイル操作で発生した問題の種類を表す"
  },
  "処理": [
    "JSON構文、schema・version、未知の項目、未知の権限種別、判断値、型、必須項目、重複、名前、未登録プロファイル、ファイル入出力の失敗を区別する"
  ]
}
*/
enum class SecurityProfileErrorCode {
    invalid_json,
    unsupported_schema,
    unsupported_version,
    unknown_field,
    unknown_permission,
    invalid_decision,
    invalid_value,
    invalid_type,
    missing_field,
    incomplete_profile,
    duplicate_entry,
    unknown_profile,
    too_many_profiles,
    too_large,
    profile_in_use,
    too_many_overrides,
    io_error,
};

/*
{
  "責務": {
    "SecurityProfileError": "プロファイル操作の失敗を、問題の種類・場所・理由つきで伝える"
  },
  "フィールド": {
    "code": "問題の種類（SecurityProfileErrorCode）",
    "path": "問題が起きたJSONまたは引数の場所（例: $.profiles[0].decisions）",
    "message": "人が読むための日本語の説明"
  },
  "補足": [
    "std::runtime_error を継承するため、what() でも理由を取得できる"
  ]
}
*/
class SecurityProfileError : public std::runtime_error {
  public:
    /*
    {
      "責務": {
        "SecurityProfileError": "問題の種類・場所・理由を保持して例外を作る"
      },
      "処理": [
        "1: 引数を保持する",
        "2: 理由文を what() に渡す"
      ],
      "引数": {
        "code": "問題の種類",
        "path": "問題の場所",
        "message": "理由文"
      },
      "戻り値": {
        "error": "構造化された例外"
      },
      "副作用": {
        "なし": "内部状態の保持のみを行う"
      },
      "エラー": {
        "なし": "この関数自身は例外を投げない"
      }
    }
    */
    SecurityProfileError(SecurityProfileErrorCode code, std::string path, const std::string& message);

    /*
    {
      "責務": {
        "code": "問題の種類を返す"
      },
      "処理": [
        "1: 保持している問題の種類を返す"
      ],
      "引数": {},
      "戻り値": {
        "code": "SecurityProfileErrorCode"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] SecurityProfileErrorCode code() const noexcept;

    /*
    {
      "責務": {
        "path": "問題の場所を返す"
      },
      "処理": [
        "1: 保持している場所を返す"
      ],
      "引数": {},
      "戻り値": {
        "path": "JSONパスまたは引数名"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] const std::string& path() const noexcept;

  private:
    /*
    {
      "責務": {
        "code_": "問題の種類を保持する"
      },
      "補足": [
        "コンストラクタで設定し、以後変更しない"
      ]
    }
    */
    SecurityProfileErrorCode code_;

    /*
    {
      "責務": {
        "path_": "問題の場所を保持する"
      },
      "補足": [
        "コンストラクタで設定し、以後変更しない"
      ]
    }
    */
    std::string path_;
};

/*
{
  "責務": {
    "SecurityProfile": "名前つきの権限判断セット（6種の権限それぞれの allow / deny / ask）を保持する"
  },
  "フィールド": {
    "name": "プロファイル名（英数字で始まり、英数字・_・.・- からなる1〜64文字）",
    "decisions": "権限種別ごとの判断。6種すべてを必ず持つ",
    "limits": "利用者が設定した資源上限（CPUコア・RAM・VRAM）。未設定は nullopt で、組み込みの工場出荷時は未設定"
  }
}
*/
struct SecurityProfile {
    std::string name{};
    std::map<PermissionKind, ProfileDecision> decisions{};
    std::optional<ResourceLimits> limits{};
};

/*
{
  "責務": {
    "decision_name": "判断値をJSON上の語へ変換する"
  },
  "処理": [
    "1: allow / deny / ask のいずれかを返す",
    "2: 未知の値は空文字を返す"
  ],
  "引数": {
    "decision": "判断値"
  },
  "戻り値": {
    "name": "allow / deny / ask、未知の値は空文字"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::string_view decision_name(ProfileDecision decision) noexcept;

/*
{
  "責務": {
    "parse_decision": "JSON上の語を判断値へ変換する"
  },
  "処理": [
    "1: allow / deny / ask を判断値へ対応させる",
    "2: それ以外は無効として空を返す"
  ],
  "引数": {
    "text": "JSON上の判断語"
  },
  "戻り値": {
    "decision": "対応する判断値、無効なら nullopt"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::optional<ProfileDecision> parse_decision(std::string_view text) noexcept;

/*
{
  "責務": {
    "permission_kind_key": "権限種別をJSON上のキー名へ変換する"
  },
  "処理": [
    "1: network / filesystem / child_process / native_library / environment / gpu のいずれかを返す",
    "2: 未知の値は空文字を返す"
  ],
  "引数": {
    "kind": "権限種別"
  },
  "戻り値": {
    "key": "JSON上のキー名、未知の値は空文字"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::string_view permission_kind_key(PermissionKind kind) noexcept;

/*
{
  "責務": {
    "parse_permission_kind": "JSON上のキー名を権限種別へ変換する"
  },
  "処理": [
    "1: 6種のキー名と完全一致するものだけを対応させる",
    "2: それ以外は無効として空を返す"
  ],
  "引数": {
    "text": "JSON上のキー名"
  },
  "戻り値": {
    "kind": "対応する権限種別、無効なら nullopt"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::optional<PermissionKind> parse_permission_kind(std::string_view text) noexcept;

/*
{
  "責務": {
    "all_permission_kinds": "6種の権限種別を、定義順の固定順序で返す"
  },
  "処理": [
    "1: network・filesystem・child_process・native_library・environment・gpu の順に返す"
  ],
  "引数": {},
  "戻り値": {
    "kinds": "権限種別の固定順リスト"
  },
  "副作用": {
    "なし": "静的な一覧を返す"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] const std::vector<PermissionKind>& all_permission_kinds() noexcept;

/*
{
  "責務": {
    "is_builtin_security_profile": "名前が組み込みプロファイル（strict / standard / permissive）かを判定する"
  },
  "処理": [
    "1: 3つの組み込み名と完全一致するかを返す"
  ],
  "引数": {
    "name": "プロファイル名"
  },
  "戻り値": {
    "builtin": "組み込みならtrue"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] bool is_builtin_security_profile(std::string_view name) noexcept;

/*
{
  "責務": {
    "make_builtin_security_profile": "組み込みプロファイルの工場出荷時の内容を返す"
  },
  "処理": [
    "1: 名前が組み込みか確認する",
    "2: strict / standard / permissive の固定判断表から内容を作る"
  ],
  "引数": {
    "name": "strict / standard / permissive のいずれか"
  },
  "戻り値": {
    "profile": "工場出荷時の内容"
  },
  "副作用": {
    "なし": "固定値から新しいオブジェクトを作る"
  },
  "エラー": {
    "unknown_profile": "組み込み名以外の場合に投げる"
  }
}
*/
[[nodiscard]] SecurityProfile make_builtin_security_profile(std::string_view name);

/*
{
  "責務": {
    "security_profile_error_name": "問題の種類を固定のJSON語で返す"
  },
  "処理": [
    "1: 各 SecurityProfileErrorCode に対応する snake_case の名前を返す"
  ],
  "引数": {
    "code": "問題の種類"
  },
  "戻り値": {
    "name": "固定の名前"
  },
  "副作用": {
    "なし": "静的な文字列を返す"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
[[nodiscard]] std::string_view security_profile_error_name(SecurityProfileErrorCode code) noexcept;

/*
{
  "責務": {
    "validate_security_profile_name": "プロファイル名が安全な文字種・長さかを検査する"
  },
  "処理": [
    "1: 1〜64文字であることを確認する",
    "2: 先頭が英数字であることを確認する",
    "3: 英数字・_・.・- だけであることを確認する"
  ],
  "引数": {
    "name": "検査するプロファイル名"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検査のみを行う"
  },
  "エラー": {
    "invalid_value": "文字数または文字種が不正な場合に投げる"
  }
}
*/
void validate_security_profile_name(std::string_view name);

/*
{
  "責務": {
    "validate_security_profile": "プロファイルの名前と判断が完全かつ有効かを検査する"
  },
  "処理": [
    "1: 名前を検査する",
    "2: 権限種別キーが6種のいずれかであることを確認する",
    "3: 判断値が allow / deny / ask のいずれかであることを確認する",
    "4: 6種すべての判断が揃っていることを確認する"
  ],
  "引数": {
    "profile": "検査するプロファイル"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検査のみを行う"
  },
  "エラー": {
    "invalid_value": "名前が不正な場合に投げる",
    "unknown_permission": "未知の権限種別が含まれる場合に投げる",
    "invalid_decision": "無効な判断値が含まれる場合に投げる",
    "incomplete_profile": "権限種別が欠けている場合に投げる"
  }
}
*/
void validate_security_profile(const SecurityProfile& profile);

/*
{
  "責務": {
    "SecurityProfileStore": "複数の名前つきプロファイルと既定の選択を保持し、取得・設定・初期化・JSON保存を行う"
  },
  "フィールド": {
    "profiles_": "名前からプロファイルへの写像（名前順に並ぶ）",
    "default_name_": "既定プロファイルの名前",
    "package_overrides_": "パッケージ識別子から適用するプロファイル名への写像"
  },
  "補足": [
    "組み込みの strict / standard / permissive は常に存在する状態から始まる",
    "既定プロファイルは必ず profiles_ に存在する",
    "ファイルへの入出力は行わず、文字列との変換だけを担当する"
  ]
}
*/
class SecurityProfileStore {
  public:
    /*
    {
      "責務": {
        "SecurityProfileStore": "工場出荷時の状態（組み込み3種・既定 standard）で作成する"
      },
      "処理": [
        "1: 組み込み3種を登録する",
        "2: 既定を standard にする"
      ],
      "引数": {},
      "戻り値": {
        "store": "初期化済みのストア"
      },
      "副作用": {
        "なし": "メモリ上の状態のみを作る"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    SecurityProfileStore();

    /*
    {
      "責務": {
        "set_profile": "プロファイルを検査したうえで追加または置き換える"
      },
      "処理": [
        "1: validate_security_profile で検査する",
        "2: 同名が無ければ件数上限を確認する",
        "3: 同名のプロファイルを置き換える"
      ],
      "引数": {
        "profile": "登録する内容（名前で識別する）"
      },
      "戻り値": {},
      "副作用": {
        "状態変更": "プロファイル集合を更新する"
      },
      "エラー": {
        "invalid_value": "名前が不正な場合に投げる",
        "unknown_permission": "未知の権限種別が含まれる場合に投げる",
        "invalid_decision": "無効な判断値が含まれる場合に投げる",
        "incomplete_profile": "権限種別が欠けている場合に投げる",
        "too_many_profiles": "件数上限を超える場合に投げる"
      }
    }
    */
    void set_profile(const SecurityProfile& profile);

    /*
    {
      "責務": {
        "get_profile": "名前を指定してプロファイルの内容を返す"
      },
      "処理": [
        "1: 名前で検索する",
        "2: 見つかった内容を複製して返す"
      ],
      "引数": {
        "name": "プロファイル名"
      },
      "戻り値": {
        "profile": "プロファイルの複製"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "unknown_profile": "登録されていない名前の場合に投げる"
      }
    }
    */
    [[nodiscard]] SecurityProfile get_profile(std::string_view name) const;

    /*
    {
      "責務": {
        "list_profiles": "登録済みプロファイルを名前順に列挙する"
      },
      "処理": [
        "1: 名前順に並んだ内容を複製して返す"
      ],
      "引数": {},
      "戻り値": {
        "profiles": "全プロファイルの一覧"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::vector<SecurityProfile> list_profiles() const;

    /*
    {
      "責務": {
        "reset_profile": "組み込みは工場出荷時の内容に戻し、利用者作成のプロファイルは削除する"
      },
      "処理": [
        "1: 組み込み名なら工場出荷時の内容で置き換える",
        "2: 利用者作成のプロファイルなら、パッケージ上書きに使われていないか確認する",
        "3: 削除する",
        "4: 削除した名前が既定だった場合は既定を standard に戻す"
      ],
      "引数": {
        "name": "対象プロファイル名"
      },
      "戻り値": {},
      "副作用": {
        "状態変更": "プロファイル集合と既定を更新する"
      },
      "エラー": {
        "unknown_profile": "登録されていない名前の場合に投げる",
        "profile_in_use": "パッケージ上書きに使われている利用者作成のプロファイルを削除しようとした場合に投げる（上書きを先に外すか付け替える）"
      }
    }
    */
    void reset_profile(std::string_view name);

    /*
    {
      "責務": {
        "reset_all": "全体を工場出荷時の状態（組み込み3種・既定 standard）に戻す"
      },
      "処理": [
        "1: 利用者作成のプロファイルとパッケージ上書きを消す",
        "2: 組み込み3種を工場出荷時の内容に戻す",
        "3: 既定を standard にする"
      ],
      "引数": {},
      "戻り値": {},
      "副作用": {
        "状態変更": "ストア全体を初期化する"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    void reset_all();

    /*
    {
      "責務": {
        "set_default_profile": "既定プロファイルを選び直す"
      },
      "処理": [
        "1: 名前が登録済みか確認する",
        "2: 既定の名前を更新する"
      ],
      "引数": {
        "name": "新しい既定のプロファイル名"
      },
      "戻り値": {},
      "副作用": {
        "状態変更": "既定の名前を更新する"
      },
      "エラー": {
        "unknown_profile": "登録されていない名前の場合に投げる"
      }
    }
    */
    void set_default_profile(std::string_view name);

    /*
    {
      "責務": {
        "default_profile_name": "既定プロファイルの名前を返す"
      },
      "処理": [
        "1: 保持している既定名を返す"
      ],
      "引数": {},
      "戻り値": {
        "name": "既定プロファイル名"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] const std::string& default_profile_name() const noexcept;

    /*
    {
      "責務": {
        "default_profile": "既定プロファイルの内容を複製して返す"
      },
      "処理": [
        "1: 既定名で検索する",
        "2: 内容を複製して返す"
      ],
      "引数": {},
      "戻り値": {
        "profile": "既定プロファイルの複製"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "既定が必ず存在する不変条件に従い、通常は例外を投げない"
      }
    }
    */
    [[nodiscard]] SecurityProfile default_profile() const;

    /*
    {
      "責務": {
        "set_package_override": "パッケージに既定とは別のプロファイルを割り当てる（同じパッケージは置き換える）"
      },
      "処理": [
        "1: package_id の文字種と長さを検査する（プロファイル名と同じ規則）",
        "2: profile_name が登録済みか確認する",
        "3: 新規のパッケージなら上書きの件数上限を確認する",
        "4: 同じパッケージの割り当てを置き換える"
      ],
      "引数": {
        "package_id": "対象の AI Package の識別子",
        "profile_name": "割り当てるプロファイル名"
      },
      "戻り値": {},
      "副作用": {
        "状態変更": "パッケージ上書きの集合を更新する"
      },
      "エラー": {
        "invalid_value": "package_id の文字数または文字種が不正な場合に投げる",
        "unknown_profile": "profile_name が登録されていない場合に投げる",
        "too_many_overrides": "新規の割り当てで件数上限を超える場合に投げる"
      }
    }
    */
    void set_package_override(std::string_view package_id, std::string_view profile_name);

    /*
    {
      "責務": {
        "clear_package_override": "パッケージの上書きを外し、既定のプロファイルに従わせる"
      },
      "処理": [
        "1: 上書きがあれば削除する",
        "2: 上書きが無ければ何もしない"
      ],
      "引数": {
        "package_id": "対象の AI Package の識別子"
      },
      "戻り値": {},
      "副作用": {
        "状態変更": "パッケージ上書きの集合から1件を削除する（無ければ変化なし）"
      },
      "エラー": {
        "なし": "未登録のパッケージでも例外を投げない（冪等）"
      }
    }
    */
    void clear_package_override(std::string_view package_id);

    /*
    {
      "責務": {
        "package_override": "パッケージに割り当てられたプロファイル名を返す"
      },
      "処理": [
        "1: パッケージ識別子で検索する",
        "2: 見つかればプロファイル名を返し、無ければ std::nullopt を返す"
      ],
      "引数": {
        "package_id": "対象の AI Package の識別子"
      },
      "戻り値": {
        "profile_name": "割り当てられたプロファイル名。上書きが無ければ std::nullopt"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::optional<std::string> package_override(std::string_view package_id) const;

    /*
    {
      "責務": {
        "list_package_overrides": "パッケージ上書きを、パッケージ識別子の順に列挙する"
      },
      "処理": [
        "1: パッケージ識別子の順に並べた組を複製して返す"
      ],
      "引数": {},
      "戻り値": {
        "overrides": "（パッケージ識別子, プロファイル名）の一覧"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> list_package_overrides() const;

    /*
    {
      "責務": {
        "effective_profile_name": "パッケージに実際に適用されるプロファイル名を返す（上書きが既定より優先）"
      },
      "処理": [
        "1: パッケージの上書きがあればそのプロファイル名を返す",
        "2: 上書きが無ければ既定のプロファイル名を返す"
      ],
      "引数": {
        "package_id": "対象の AI Package の識別子"
      },
      "戻り値": {
        "profile_name": "適用されるプロファイル名"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "既定が必ず存在する不変条件に従い、例外を投げない"
      }
    }
    */
    [[nodiscard]] std::string effective_profile_name(std::string_view package_id) const;

    /*
    {
      "責務": {
        "effective_profile": "パッケージに実際に適用されるプロファイルの内容を複製して返す"
      },
      "処理": [
        "1: effective_profile_name で適用されるプロファイル名を求める",
        "2: その名前の内容を複製して返す"
      ],
      "引数": {
        "package_id": "対象の AI Package の識別子"
      },
      "戻り値": {
        "profile": "適用されるプロファイルの複製"
      },
      "副作用": {
        "なし": "読み取りのみを行う"
      },
      "エラー": {
        "なし": "不変条件（上書き先と既定が必ず登録済み）に従い、通常は例外を投げない"
      }
    }
    */
    [[nodiscard]] SecurityProfile effective_profile(std::string_view package_id) const;

    /*
    {
      "責務": {
        "serialize": "ストア全体を決定的なJSON文字列へ変換する"
      },
      "処理": [
        "1: schema・version・既定・プロファイルを固定の順序で出力する",
        "2: プロファイルは名前順、権限種別は定義順に並べる",
        "3: 空白は2つのスペースによる固定の字下げを用いる"
      ],
      "引数": {},
      "戻り値": {
        "json": "UTF-8のJSON文字列"
      },
      "副作用": {
        "なし": "文字列を作るのみで、ファイルには触れない"
      },
      "エラー": {
        "なし": "保持している内容は検査済みのため、通常は例外を投げない"
      }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": {
        "save": "ストア全体を設定ファイルへ保存する"
      },
      "処理": [
        "1: serialize の結果を同じディレクトリの一時ファイル（path + .tmp）へ書く",
        "2: 書き込みに成功した場合だけ path へ rename して置き換える",
        "3: 失敗時は一時ファイルを消し、既存の設定ファイルを残す"
      ],
      "引数": {
        "path": "保存先の設定ファイル。親ディレクトリが無ければ作る"
      },
      "戻り値": {},
      "副作用": {
        "ファイル書き込み": "path を置き換える。単一の書き手を前提とし、fsync はしない"
      },
      "エラー": {
        "io_error": "ディレクトリ作成・書き込み・置き換えに失敗した場合に投げる"
      }
    }
    */
    void save(const std::filesystem::path& path) const;

    /*
    {
      "責務": {
        "load": "設定ファイルからストアを再読込する"
      },
      "処理": [
        "1: ファイルが存在しなければ工場出荷時の状態を返す（初回起動）",
        "2: 通常ファイルを上限の大きさまで読む",
        "3: deserialize で厳格に復元する。壊れた内容は既定値へ置き換えず拒否する"
      ],
      "引数": {
        "path": "読み込む設定ファイル"
      },
      "戻り値": {
        "store": "復元したストア"
      },
      "副作用": {
        "なし": "ファイルを読むのみ"
      },
      "エラー": {
        "io_error": "確認・読み取りに失敗した場合や通常ファイルでない場合に投げる",
        "too_large": "ファイルが上限を超える場合に投げる",
        "その他": "内容の不正は deserialize と同じ SecurityProfileError を投げる"
      }
    }
    */
    [[nodiscard]] static SecurityProfileStore load(const std::filesystem::path& path);

    /*
    {
      "責務": {
        "deserialize": "JSON文字列からストアを厳格に復元する"
      },
      "処理": [
        "1: 入力の大きさを確認する",
        "2: JSON構文を読み、重複キーを拒否する",
        "3: schema と version を確認する",
        "4: 未知の項目・未知の権限種別・判断値・型・必須項目を検査する",
        "5: 名前の重複・件数上限・既定の存在を確認する",
        "6: package_overrides があれば、パッケージ識別子・割り当て先のプロファイル・件数上限を確認する"
      ],
      "引数": {
        "json": "serialize で作られたJSON文字列"
      },
      "戻り値": {
        "store": "復元したストア"
      },
      "副作用": {
        "なし": "文字列を読むのみで、ファイルには触れない"
      },
      "エラー": {
        "invalid_json": "JSON構文が不正な場合に投げる",
        "unsupported_schema": "schema名が違う場合に投げる",
        "unsupported_version": "versionが1以外の場合に投げる",
        "unknown_field": "未知の項目がある場合に投げる",
        "unknown_permission": "未知の権限種別がある場合に投げる",
        "invalid_decision": "判断値が allow / deny / ask 以外の場合に投げる",
        "invalid_value": "名前や大きさなどの値が不正な場合に投げる",
        "invalid_type": "値の型が違う場合に投げる",
        "missing_field": "必須項目が無い場合に投げる",
        "incomplete_profile": "権限種別が欠けている場合に投げる",
        "duplicate_entry": "キーやプロファイル名が重複する場合に投げる",
        "unknown_profile": "既定が一覧に無い場合に投げる",
        "too_many_profiles": "件数上限を超える場合に投げる",
        "too_large": "入力が上限を超える場合に投げる",
        "too_many_overrides": "パッケージ上書きの件数が上限を超える場合に投げる"
      }
    }
    */
    [[nodiscard]] static SecurityProfileStore deserialize(std::string_view json);

  private:
    /*
    {
      "責務": {
        "SecurityProfileStore": "既に検査済みの内容から、ストアを直接組み立てる"
      },
      "処理": [
        "1: 渡された写像と既定名を保持する"
      ],
      "引数": {
        "profiles": "検査済みのプロファイル写像",
        "default_name": "既定プロファイル名（写像に存在すること）"
      },
      "戻り値": {
        "store": "組み立てたストア"
      },
      "副作用": {
        "なし": "メモリ上の状態のみを作る"
      },
      "エラー": {
        "なし": "呼び出し側が検査済みであることを前提とする"
      }
    }
    */
    SecurityProfileStore(std::map<std::string, SecurityProfile, std::less<>> profiles, std::string default_name,
                         std::map<std::string, std::string, std::less<>> package_overrides);

    /*
    {
      "責務": {
        "profiles_": "名前からプロファイルへの写像を保持する"
      },
      "補足": [
        "キーは名前、比較は透過的な std::less<> を使う"
      ]
    }
    */
    std::map<std::string, SecurityProfile, std::less<>> profiles_{};

    /*
    {
      "責務": {
        "default_name_": "既定プロファイルの名前を保持する"
      },
      "補足": [
        "profiles_ の中に必ず存在する名前を指す"
      ]
    }
    */
    std::string default_name_{};

    /*
    {
      "責務": {
        "package_overrides_": "パッケージ識別子から適用するプロファイル名への写像を保持する"
      },
      "補足": [
        "キーはパッケージ識別子、値は profiles_ に登録済みのプロファイル名",
        "空の写像は直列化で省略し、旧版の保存内容と同じバイト列になるようにする"
      ]
    }
    */
    std::map<std::string, std::string, std::less<>> package_overrides_{};
};

} // namespace kadoka::model_registry
