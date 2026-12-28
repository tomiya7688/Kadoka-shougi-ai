#pragma once

#include "kadoka/ai_package/integrity_checker.hpp"
#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/model_registry/model_hub_security_profile.hpp"
#include "kadoka/model_registry/model_hub_trust_store.hpp"

#include <cstdint>
#include <optional>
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
    trust_blocked,
};

/*
{
  "責務": {
    "CheckVerdict": "権限の判定結果を allow（許可）・restricted（利用者の確認つきで許可）・deny（拒否）の3段階で表す"
  },
  "処理": [
    "deny は拒否理由がある場合、restricted は確認つきの権限（ask）または未確認（unverified）の配布元の場合、allow はそれ以外を表す",
    "総合判定は deny を最優先し、次に restricted、最後に allow とする"
  ]
}
*/
enum class CheckVerdict : std::uint8_t {
    allow,
    restricted,
    deny,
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
    "allowed_runtimes": "許可する実行環境名の一覧",
    "confirm_kinds": "利用のたびに利用者の確認が必要な権限の種類の一覧（判定は restricted）。許可済みの種類と同様に対象の判定も行う"
  },
  "補足": [
    "既定値は何も許可しない安全側の設定である",
    "権限の種類が許可されていても、対象が一覧になければ拒否する",
    "confirm_kinds の種類は allowed_kinds に無くても使用可能とみなす（確認つき）"
  ]
}
*/
struct UserSecurityProfile {
    std::vector<ai_pkg::PermissionKind> allowed_kinds{};
    std::vector<PermissionGrant> allowed_targets{};
    ResourceLimits limits{};
    std::vector<std::string> allowed_runtimes{};
    std::vector<ai_pkg::PermissionKind> confirm_kinds{};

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
    "allowed": "利用者の許可方針で許可されるならtrue",
    "verdict": "判定。拒否なら deny、確認つきの種類なら restricted、それ以外は allow"
  }
}
*/
struct DisplayPermission {
    ai_pkg::PermissionKind kind{ai_pkg::PermissionKind::network};
    std::string kind_label{};
    std::string target{};
    std::string reason{};
    bool allowed{false};
    CheckVerdict verdict{CheckVerdict::deny};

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
    "verdict": "総合判定。拒否理由があれば deny、確認つきの権限があるか配布元が unverified なら restricted、それ以外は allow",
    "trust_level": "判定に使った配布元の信頼状態。信頼状態なしで判定した場合は空"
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
    CheckVerdict verdict{CheckVerdict::deny};
    std::optional<TrustLevel> trust_level{};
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
    "build_security_view": "信頼状態つきの版。配布元の信頼状態による拒否を加えて判定する"
  },
  "処理": [
    "1: 信頼状態が blocked なら trust_blocked を最初の拒否理由にする",
    "2: 以降は build_security_view（信頼状態なし）と同じ順で判定する",
    "3: 信頼状態が unverified で拒否理由が無ければ、許可する権限と総合判定を restricted にする"
  ],
  "引数": {
    "manifest": "AI Packageの権限・資源の宣言",
    "integrity": "整合性検査の結果（指摘の一覧）",
    "trust": "利用者が登録した配布元の信頼状態（official / verified / unverified / blocked）",
    "profile": "利用者の許可方針"
  },
  "戻り値": {
    "view": "判定、表示用の権限・資源一覧、必要資源、警告、総合判定"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "文字列や一覧の確保に失敗した場合のみ送出する"
  },
  "補足": [
    "official / verified は方針どおりに判定する。unverified は拒否せず、確認を必要にする（権限が無いパッケージも restricted）"
  ]
}
*/
[[nodiscard]] SecurityView build_security_view(const ai_pkg::ManifestPermissions& manifest,
                                               const ai_pkg::IntegrityReport& integrity, TrustLevel trust,
                                               const UserSecurityProfile& profile);

/*
{
  "責務": {
    "apply_security_policy": "名前つき方針（strict / standard / permissive / custom）の判断を、利用者の許可一覧へ写す"
  },
  "処理": [
    "1: 判断が allow の種類を allowed_kinds にし、ask の種類を confirm_kinds にする",
    "2: deny の種類はどちらにも入れない",
    "3: 対象・上限・実行環境は grants の値をそのまま引き継ぐ"
  ],
  "引数": {
    "policy": "名前つき方針（6種の権限それぞれの allow / deny / ask）",
    "grants": "対象・上限・実行環境の許可一覧。種類の許可は無視する"
  },
  "戻り値": {
    "profile": "判定に使う利用者の許可方針"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "なし": "例外を投げない（方針の6種は SecurityProfile の不変条件で保証される）"
  }
}
*/
[[nodiscard]] UserSecurityProfile apply_security_policy(const SecurityProfile& policy,
                                                        const UserSecurityProfile& grants);

/*
{
  "責務": {
    "check_verdict_name": "判定の種類を機械可読の固定名へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する固定名を返す"
  ],
  "引数": {
    "verdict": "変換する判定"
  },
  "戻り値": {
    "name": "allow / restricted / deny のいずれか。未知の値では空文字列"
  }
}
*/
[[nodiscard]] std::string_view check_verdict_name(CheckVerdict verdict) noexcept;

/*
{
  "責務": {
    "serialize_security_view": "判定結果を機械可読のJSON文字列へ変換する"
  },
  "処理": [
    "1: 総合判定・可否・信頼状態・拒否理由・権限・資源・必要資源・警告を固定の順序で書く",
    "2: 文字列は引用符・反斜線・制御文字だけを escape する"
  ],
  "引数": {
    "view": "JSON化する判定結果"
  },
  "戻り値": {
    "json": "verdict / allowed / trust_level / denials / permissions / resources / requirements / warnings を持つJSON文字列。信頼状態なしの trust_level は null"
  },
  "副作用": {
    "なし": "表示や外部状態へ書き出さない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
[[nodiscard]] std::string serialize_security_view(const SecurityView& view);

} // namespace kadoka::model_registry
