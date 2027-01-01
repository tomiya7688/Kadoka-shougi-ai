#pragma once

#include "kadoka/ai_package/integrity_checker.hpp"
#include "kadoka/ai_package/manifest_permissions.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::model_registry {

// 短い別名。ヘッダー内でAI Packageの型を参照するために使う。
namespace ai_pkg = kadoka::shogi::ai_package;

/*
{
  "責務": {
    "DenialCode": "インストールや起動が拒否された理由の種類を、安定した機械可読のコードで表す"
  },
  "処理": [
    "コード名は denial_code_name で固定の英字名に変換する",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class DenialCode : std::uint8_t {
    integrity_error,
    manifest_invalid,
    permission_kind_not_allowed,
    permission_target_not_allowed,
    resource_over_limit,
    runtime_not_allowed,
};

/*
{
  "責務": {
    "PermissionGrant": "利用者が許可する権限1件（種類と対象）を表す"
  },
  "フィールド": {
    "kind": "許可する権限の種類",
    "target": "許可する対象。manifestの target と完全一致で比べる（gpu は空文字で既定デバイス）"
  }
}
*/
struct PermissionGrant {
    ai_pkg::PermissionKind kind{ai_pkg::PermissionKind::network};
    std::string target{};

    friend bool operator==(const PermissionGrant&, const PermissionGrant&) = default;
};

/*
{
  "責務": {
    "ResourceLimits": "利用者が許す計算資源の上限を表す"
  },
  "フィールド": {
    "cpu_cores": "CPUコア数の上限。0 はCPUコアの利用を許さないことを表す",
    "ram_mb": "メモリ（MiB）の上限。0 は利用を許さないことを表す",
    "vram_mb": "GPUメモリ（MiB）の上限。0 は利用を許さないことを表す"
  }
}
*/
struct ResourceLimits {
    std::uint64_t cpu_cores{0};
    std::uint64_t ram_mb{0};
    std::uint64_t vram_mb{0};

    friend bool operator==(const ResourceLimits&, const ResourceLimits&) = default;
};

/*
{
  "責務": {
    "UserSecurityProfile": "利用者が設定した、権限と資源の許可方針を保持する"
  },
  "フィールド": {
    "allowed_kinds": "許可する権限の種類の一覧",
    "allowed_targets": "種類ごとに許可する対象の一覧",
    "limits": "計算資源の上限",
    "allowed_runtimes": "許可する実行環境名の一覧"
  },
  "補足": [
    "既定値は何も許可しない安全側の設定である",
    "権限の種類が許可されていても、対象が一覧になければ拒否する"
  ]
}
*/
struct UserSecurityProfile {
    std::vector<ai_pkg::PermissionKind> allowed_kinds{};
    std::vector<PermissionGrant> allowed_targets{};
    ResourceLimits limits{};
    std::vector<std::string> allowed_runtimes{};

    friend bool operator==(const UserSecurityProfile&, const UserSecurityProfile&) = default;
};

/*
{
  "責務": {
    "Denial": "拒否理由1件を、機械可読のコードと人が読む説明つきで表す"
  },
  "フィールド": {
    "code": "拒否理由の種類コード",
    "subject": "拒否の対象を表す安定した文字列（例: network:api.example.com、cpu_cores、パス）",
    "message": "人が読むための日本語の説明",
    "hint": "利用者が取れる対応の日本語の案内"
  }
}
*/
struct Denial {
    DenialCode code{DenialCode::integrity_error};
    std::string subject{};
    std::string message{};
    std::string hint{};

    friend bool operator==(const Denial&, const Denial&) = default;
};

/*
{
  "責務": {
    "SecurityDecision": "インストール・起動の可否と、拒否理由の一覧を保持する"
  },
  "フィールド": {
    "allowed": "拒否理由が1件も無ければtrue",
    "denials": "拒否理由の一覧（判定順に並ぶ）"
  }
}
*/
struct SecurityDecision {
    bool allowed{false};
    std::vector<Denial> denials{};

    friend bool operator==(const SecurityDecision&, const SecurityDecision&) = default;
};

/*
{
  "責務": {
    "DisplayPermission": "表示用に整えた権限要求1件を保持する"
  },
  "フィールド": {
    "kind": "権限の種類",
    "kind_label": "権限の種類の日本語名",
    "target": "対象",
    "reason": "要求の理由（manifestの記述をそのまま使う）",
    "allowed": "利用者の許可方針で許可されるならtrue"
  }
}
*/
struct DisplayPermission {
    ai_pkg::PermissionKind kind{ai_pkg::PermissionKind::network};
    std::string kind_label{};
    std::string target{};
    std::string reason{};
    bool allowed{false};

    friend bool operator==(const DisplayPermission&, const DisplayPermission&) = default;
};

/*
{
  "責務": {
    "DisplayResource": "表示用に整えた計算資源の要求1件を保持する"
  },
  "フィールド": {
    "kind": "資源の種類",
    "kind_label": "資源の種類の日本語名",
    "amount": "数量（runtime では 0）",
    "runtime": "実行環境名（runtime 以外では空）",
    "reason": "要求の理由",
    "allowed": "上限内・許可済みの実行環境ならtrue"
  }
}
*/
struct DisplayResource {
    ai_pkg::ResourceKind kind{ai_pkg::ResourceKind::cpu_cores};
    std::string kind_label{};
    std::uint64_t amount{0};
    std::string runtime{};
    std::string reason{};
    bool allowed{false};

    friend bool operator==(const DisplayResource&, const DisplayResource&) = default;
};

/*
{
  "責務": {
    "ResourceRequirements": "パッケージが必要とする計算資源の合計を保持する"
  },
  "フィールド": {
    "cpu_cores": "必要なCPUコア数",
    "ram_mb": "必要なメモリ（MiB）",
    "vram_mb": "必要なGPUメモリ（MiB）",
    "runtime": "必要な実行環境名（未指定なら空）"
  }
}
*/
struct ResourceRequirements {
    std::uint64_t cpu_cores{0};
    std::uint64_t ram_mb{0};
    std::uint64_t vram_mb{0};
    std::string runtime{};

    friend bool operator==(const ResourceRequirements&, const ResourceRequirements&) = default;
};

/*
{
  "責務": {
    "SecurityView": "判定・表示用の権限一覧・資源要求・警告を1つにまとめて返す"
  },
  "フィールド": {
    "decision": "可否と拒否理由",
    "permissions": "権限要求の表示一覧（種類の順、同じ種類では対象の昇順）",
    "resources": "資源要求の表示一覧（種類の順）",
    "requirements": "必要な資源の合計",
    "warnings": "合否に影響しない警告（Warning重大度の指摘）",
    "profile": "判定に使った利用者の許可方針（現在の方針として表示する）"
  },
  "補足": [
    "同じ入力には常に同じ結果を返す"
  ]
}
*/
struct SecurityView {
    SecurityDecision decision{};
    std::vector<DisplayPermission> permissions{};
    std::vector<DisplayResource> resources{};
    ResourceRequirements requirements{};
    std::vector<ai_pkg::IntegrityFinding> warnings{};
    UserSecurityProfile profile{};
};

/*
{
  "責務": {
    "ResourceLimitChange": "資源の上限が引き上げられたことを、種類と変更前後の値で表す"
  },
  "フィールド": {
    "kind": "上限が変わった資源の種類（cpu_cores・ram_mb・vram_mb のいずれか）",
    "before": "変更前の上限",
    "after": "変更後の上限（before より大きい）"
  }
}
*/
struct ResourceLimitChange {
    ai_pkg::ResourceKind kind{ai_pkg::ResourceKind::cpu_cores};
    std::uint64_t before{0};
    std::uint64_t after{0};

    friend bool operator==(const ResourceLimitChange&, const ResourceLimitChange&) = default;
};

/*
{
  "責務": {
    "ProfileRelaxation": "利用者の許可方針を緩めたとき、新たに許可される内容の一覧を保持する"
  },
  "フィールド": {
    "added_kinds": "新たに許可される権限の種類（列挙順）",
    "added_targets": "新たに許可される種類と対象の組（種類の列挙順、同じ種類では対象の昇順）",
    "raised_limits": "上限が引き上げられた資源（種類の順）",
    "added_runtimes": "新たに許可される実行環境名（昇順、重複なし）"
  },
  "補足": [
    "種類・対象・実行環境の削除や上限の引き下げは緩和ではないため含めない",
    "全てのフィールドが空なら、方針の緩和は無い"
  ]
}
*/
struct ProfileRelaxation {
    std::vector<ai_pkg::PermissionKind> added_kinds{};
    std::vector<PermissionGrant> added_targets{};
    std::vector<ResourceLimitChange> raised_limits{};
    std::vector<std::string> added_runtimes{};

    friend bool operator==(const ProfileRelaxation&, const ProfileRelaxation&) = default;
};

/*
{
  "責務": {
    "denial_code_name": "拒否理由の種類を安定した英字の名前へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する固定名を返す"
  ],
  "引数": {
    "code": "変換する拒否理由の種類"
  },
  "戻り値": {
    "name": "integrity_error 等の固定名。未知の値では空文字列"
  }
}
*/
[[nodiscard]] std::string_view denial_code_name(DenialCode code) noexcept;

/*
{
  "責務": {
    "permission_kind_label": "権限の種類を利用者向けの日本語名へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する日本語名を返す"
  ],
  "引数": {
    "kind": "変換する権限の種類"
  },
  "戻り値": {
    "label": "例: ネットワーク接続。未知の値では空文字列"
  }
}
*/
[[nodiscard]] std::string_view permission_kind_label(ai_pkg::PermissionKind kind) noexcept;

/*
{
  "責務": {
    "resource_kind_label": "資源の種類を利用者向けの日本語名へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する日本語名を返す"
  ],
  "引数": {
    "kind": "変換する資源の種類"
  },
  "戻り値": {
    "label": "例: CPUコア数。未知の値では空文字列"
  }
}
*/
[[nodiscard]] std::string_view resource_kind_label(ai_pkg::ResourceKind kind) noexcept;

/*
{
  "責務": {
    "build_security_view": "manifestの権限・資源、整合性検査の結果、利用者の方針から可否と表示情報を作る"
  },
  "処理": [
    "1: 整合性検査のErrorを拒否理由にする（入力順）",
    "2: manifestの検査問題を拒否理由にする",
    "3: 権限を種類と対象の順に並べ、種類と対象の許可を判定する",
    "4: 資源を種類の順に並べ、上限と実行環境の許可を判定する",
    "5: 拒否理由が無ければ許可とする"
  ],
  "引数": {
    "manifest": "AI Packageの権限・資源の宣言",
    "integrity": "整合性検査の結果（指摘の一覧）",
    "profile": "利用者の許可方針"
  },
  "戻り値": {
    "view": "判定、表示用の権限・資源一覧、必要資源、警告"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "文字列や一覧の確保に失敗した場合のみ送出する"
  },
  "補足": [
    "manifestが不正でも表示用の一覧は作る",
    "既定の利用者方針では、資源を要求するパッケージは拒否される"
  ]
}
*/
[[nodiscard]] SecurityView build_security_view(const ai_pkg::ManifestPermissions& manifest,
                                               const ai_pkg::IntegrityReport& integrity,
                                               const UserSecurityProfile& profile);

/*
{
  "責務": {
    "format_security_view": "判定結果を利用者が読む日本語の複数行テキストへ整える"
  },
  "処理": [
    "1: 判定（許可・拒否）と拒否理由をコード付きで並べる",
    "2: 権限要求を理由つきで並べ、許可の有無を付ける",
    "3: 資源要求と警告を並べる"
  ],
  "引数": {
    "view": "整形する判定結果"
  },
  "戻り値": {
    "text": "改行区切りの日本語テキスト"
  },
  "副作用": {
    "なし": "表示や外部状態へ書き出さない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
[[nodiscard]] std::string format_security_view(const SecurityView& view);

/*
{
  "責務": {
    "build_profile_relaxation": "利用者の許可方針の変更前後を比べ、新たに許可される内容だけを一覧にする"
  },
  "処理": [
    "1: 許可された権限の種類のうち、変更前に無かったものを列挙順に集める",
    "2: 許可された種類と対象の組のうち、変更前に無かったものを種類と対象の順に集める",
    "3: 上限が変更前より大きい資源を種類の順に集める",
    "4: 許可された実行環境名のうち、変更前に無かったものを昇順に集める"
  ],
  "引数": {
    "before": "変更前の利用者の許可方針",
    "after": "変更後の利用者の許可方針"
  },
  "戻り値": {
    "relaxation": "新たに許可される内容の一覧。緩和が無ければ全て空"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "一覧の確保に失敗した場合のみ送出する"
  },
  "補足": [
    "変更後で許可を外した項目や、上限を下げた項目は含めない",
    "同じ入力には常に同じ結果を返す"
  ]
}
*/
[[nodiscard]] ProfileRelaxation build_profile_relaxation(const UserSecurityProfile& before,
                                                         const UserSecurityProfile& after);

/*
{
  "責務": {
    "format_profile_relaxation": "方針の緩和内容を利用者が読む日本語の複数行テキストへ整える"
  },
  "処理": [
    "1: 緩和が無ければその旨を1行で返す",
    "2: 緩和がある項目を、権限・対象・上限・実行環境の順に並べる"
  ],
  "引数": {
    "relaxation": "整形する緩和内容の一覧"
  },
  "戻り値": {
    "text": "改行区切りの日本語テキスト"
  },
  "副作用": {
    "なし": "表示や外部状態へ書き出さない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
[[nodiscard]] std::string format_profile_relaxation(const ProfileRelaxation& relaxation);

} // namespace kadoka::model_registry
