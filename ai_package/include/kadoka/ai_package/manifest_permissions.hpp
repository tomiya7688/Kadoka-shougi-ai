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
    "kManifestPermissionsSchema": "AI Package manifestの権限・resource宣言のschema名を保持する"
  },
  "補足": [
    "schema名は固定で、version 1 のみを受け付ける"
  ]
}
*/
inline constexpr std::string_view kManifestPermissionsSchema = "kadoka.ai_package_manifest_permissions";

/*
{
  "責務": {
    "kManifestPermissionsVersion": "このschemaが対応する版番号を保持する"
  },
  "補足": [
    "未対応の版は deserialize 時に unsupported_version として拒否する"
  ]
}
*/
inline constexpr int kManifestPermissionsVersion = 1;

/*
{
  "責務": {
    "PermissionKind": "AI Packageが要求できる権限の種類を表す"
  },
  "処理": [
    "network / filesystem / child_process / native_library / environment / gpu の6種類を区別する"
  ]
}
*/
enum class PermissionKind {
    network,
    filesystem,
    child_process,
    native_library,
    environment,
    gpu,
};

/*
{
  "責務": {
    "ResourceKind": "AI Packageが要求できる計算資源の種類を表す"
  },
  "処理": [
    "cpu_cores / ram_mb / vram_mb は数量で表し、runtime は実行環境の名前で表す"
  ]
}
*/
enum class ResourceKind {
    cpu_cores,
    ram_mb,
    vram_mb,
    runtime,
};

/*
{
  "責務": {
    "ManifestIssueCode": "manifest検査で見つかった問題の種類を表す"
  },
  "処理": [
    "JSON構文、schema・version、未知の項目、権限・資源の値、テキストの不備を区別する"
  ]
}
*/
enum class ManifestIssueCode {
    invalid_json,
    unsupported_schema,
    unsupported_version,
    unknown_field,
    unknown_permission,
    unknown_resource,
    missing_field,
    invalid_type,
    missing_reason,
    invalid_target,
    invalid_text,
    invalid_resource_value,
    duplicate_entry,
};

/*
{
  "責務": {
    "ManifestIssue": "検査で見つかった1件の問題を、場所と理由つきで保持する"
  },
  "フィールド": {
    "code": "問題の種類",
    "path": "問題が起きたJSONの場所（例: $.permissions[0].reason）",
    "message": "人が読むための日本語の説明"
  }
}
*/
struct ManifestIssue {
    ManifestIssueCode code{ManifestIssueCode::invalid_json};
    std::string path{};
    std::string message{};
};

/*
{
  "責務": {
    "PermissionRequest": "1件の権限要求（種類・対象・理由）を保持する"
  },
  "フィールド": {
    "kind": "要求する権限の種類",
    "target": "対象（ホスト名、パス、プログラム名、ライブラリ名、環境変数名など）。gpuでは空で既定デバイスを指す",
    "reason": "その権限が必要な理由（空白のみは不可）"
  }
}
*/
struct PermissionRequest {
    PermissionKind kind{PermissionKind::network};
    std::string target{};
    std::string reason{};

    friend bool operator==(const PermissionRequest&, const PermissionRequest&) = default;
};

/*
{
  "責務": {
    "ResourceRequest": "1件の計算資源要求（種類・量または実行環境名・理由）を保持する"
  },
  "フィールド": {
    "kind": "要求する資源の種類",
    "amount": "cpu_cores / ram_mb / vram_mb の数量。runtime では 0 のまま使う",
    "runtime": "runtime の実行環境名（英小文字・数字・._- のみ）。runtime以外では空",
    "reason": "その資源が必要な理由（空白のみは不可）"
  }
}
*/
struct ResourceRequest {
    ResourceKind kind{ResourceKind::cpu_cores};
    std::uint64_t amount{0};
    std::string runtime{};
    std::string reason{};

    friend bool operator==(const ResourceRequest&, const ResourceRequest&) = default;
};

/*
{
  "責務": {
    "ManifestPermissions": "AI Package manifestが宣言する権限と計算資源の要求一覧を保持する"
  },
  "フィールド": {
    "permissions": "要求する権限の一覧（同じ種類と対象の重複は不可）",
    "resources": "要求する計算資源の一覧（同じ種類の重複は不可）"
  },
  "補足": [
    "空の一覧は有効で、何も要求しないことを表す"
  ]
}
*/
struct ManifestPermissions {
    std::vector<PermissionRequest> permissions{};
    std::vector<ResourceRequest> resources{};

    friend bool operator==(const ManifestPermissions&, const ManifestPermissions&) = default;
};

/*
{
  "責務": {
    "ManifestPermissionsError": "manifestの構文・schema・値の不備を、構造化された問題一覧つきで通知する"
  },
  "フィールド": {
    "issues": "見つかった問題の一覧（場所・種類・説明）"
  }
}
*/
class ManifestPermissionsError : public std::runtime_error {
  public:
    /*
    {
      "責務": {
        "ManifestPermissionsError": "メッセージと問題一覧から例外を作る"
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
    ManifestPermissionsError(std::string message, std::vector<ManifestIssue> issues)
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
    [[nodiscard]] const std::vector<ManifestIssue>& issues() const noexcept {
        return issues_;
    }

  private:
    std::vector<ManifestIssue> issues_;
};

/*
{
  "責務": {
    "permission_kind_name": "権限の種類をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "kind": "変換する権限の種類"
  },
  "戻り値": {
    "name": "network 等の固定名。未知の値では空文字列"
  },
  "処理": [
    "各enum値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view permission_kind_name(PermissionKind kind) noexcept;

/*
{
  "責務": {
    "resource_kind_name": "資源の種類をJSONに書く固定の名前へ変換する"
  },
  "引数": {
    "kind": "変換する資源の種類"
  },
  "戻り値": {
    "name": "cpu_cores 等の固定名。未知の値では空文字列"
  },
  "処理": [
    "各enum値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view resource_kind_name(ResourceKind kind) noexcept;

/*
{
  "責務": {
    "manifest_issue_code_name": "問題の種類を安定したcode文字列へ変換する"
  },
  "引数": {
    "code": "変換する問題の種類"
  },
  "戻り値": {
    "name": "invalid_json 等の固定名"
  }
}
*/
[[nodiscard]] std::string_view manifest_issue_code_name(ManifestIssueCode code) noexcept;

/*
{
  "責務": {
    "validate_manifest_permissions": "権限・資源の宣言を検査し、見つかった問題を全て返す"
  },
  "引数": {
    "manifest": "検査するmanifest"
  },
  "戻り値": {
    "issues": "問題一覧。問題がなければ空"
  },
  "処理": [
    "権限の対象と理由、重複、UTF-8と制御文字を検査する",
    "資源の数量の範囲、runtime名、理由、重複を検査する"
  ],
  "補足": [
    "gpuの対象は空でもよい。それ以外の権限の対象は必須"
  ]
}
*/
[[nodiscard]] std::vector<ManifestIssue> validate_manifest_permissions(const ManifestPermissions& manifest);

/*
{
  "責務": {
    "serialize_manifest_permissions": "検証済みのmanifestを固定の順序のJSONへ変換する"
  },
  "引数": {
    "manifest": "JSON化するmanifest"
  },
  "戻り値": {
    "json": "schema・version・permissions・resources を持つJSON文字列"
  },
  "処理": [
    "validate_manifest_permissions で検査する",
    "固定の順序でJSONを組み立てる"
  ],
  "エラー": {
    "ManifestPermissionsError": "検査で問題が見つかった場合"
  }
}
*/
[[nodiscard]] std::string serialize_manifest_permissions(const ManifestPermissions& manifest);

/*
{
  "責務": {
    "deserialize_manifest_permissions": "JSONからmanifestを復元し、構造と値を検査する"
  },
  "引数": {
    "json": "読み込むmanifest JSON"
  },
  "戻り値": {
    "manifest": "復元して検査済みのmanifest"
  },
  "処理": [
    "JSON構文を解析し、ルートがobjectであることを確認する",
    "schema名と版番号を確認し、未対応ならすぐに拒否する",
    "未知の項目、型、権限・資源の種類を検査しながら復元する",
    "復元したmanifestをvalidate_manifest_permissionsで検査する"
  ],
  "エラー": {
    "ManifestPermissionsError": "構文、schema、版、型、値、重複などの問題が1件でもある場合（issuesに全件を入れる）"
  },
  "補足": [
    "未知の権限の種類は無視せず unknown_permission として拒否する"
  ]
}
*/
[[nodiscard]] ManifestPermissions deserialize_manifest_permissions(std::string_view json);

} // namespace kadoka::shogi::ai_package
