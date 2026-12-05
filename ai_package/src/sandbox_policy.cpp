#include "kadoka/ai_package/sandbox_policy.hpp"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": {
    "unknown_kind_issue": "未知の種類の要求を、場所つきの検査問題へ変換する"
  },
  "引数": {
    "path": "問題が起きたJSON相当の場所",
    "code": "問題の種類（未知の権限なら unknown_permission、資源なら unknown_resource）"
  },
  "戻り値": {
    "issue": "場所・種類・説明を持つ1件の問題"
  }
}
*/
ManifestIssue unknown_kind_issue(std::string path, ManifestIssueCode code) {
    // 説明は人が読むための日本語。種類の値そのものは持たない（列挙値として解釈できないため）
    return ManifestIssue{code, std::move(path), "未知の種類はサンドボックスポリシーへ変換できません"};
}

/*
{
  "責務": {
    "apply_permission": "1件の権限要求を、ポリシーの該当項目へ反映する"
  },
  "引数": {
    "policy": "反映先のポリシー",
    "request": "反映する権限の要求"
  },
  "副作用": {
    "policy": "要求の種類に対応する項目を許可し、対象を追加する"
  },
  "処理": [
    "種類ごとに対応する方針を選ぶ",
    "対象（ホスト名、パス、プログラム名など）を一覧へ追加する"
  ],
  "補足": [
    "filesystem は読み取りのルートとして扱い、書き込みは許可しない"
  ]
}
*/
void apply_permission(SandboxPolicy& policy, const PermissionRequest& request) {
    switch (request.kind) {
    case PermissionKind::network:
        // 対象はホスト名。許可一覧へ追加する
        policy.network.allowed = true;
        policy.network.allowed_hosts.push_back(request.target);
        return;
    case PermissionKind::filesystem:
        // manifest に読み書きの区別が無いので、読み取りだけを許す
        policy.filesystem.read_roots.push_back(request.target);
        return;
    case PermissionKind::child_process:
        policy.child_process.allowed = true;
        policy.child_process.allowed_programs.push_back(request.target);
        return;
    case PermissionKind::native_library:
        policy.native_library.allowed = true;
        policy.native_library.libraries.push_back(request.target);
        return;
    case PermissionKind::environment:
        // 対象は渡してよい環境変数名
        policy.environment.allowlist.push_back(request.target);
        return;
    case PermissionKind::gpu:
        // 対象が空なら既定デバイス
        policy.gpu.allowed = true;
        policy.gpu.device = request.target;
        return;
    }
}

/*
{
  "責務": {
    "apply_resource": "1件の資源要求を、ポリシーの上限と実行環境名へ反映する"
  },
  "引数": {
    "limits": "反映先の上限",
    "request": "反映する資源の要求"
  },
  "副作用": {
    "limits": "要求の種類に対応する上限または実行環境名を設定する"
  },
  "処理": [
    "資源の種類ごとに対応する項目へ数量か名前を入れる"
  ],
  "補足": [
    "同じ種類の重複は validate_manifest_permissions で拒否済みのため、上書きで問題ない"
  ]
}
*/
void apply_resource(ResourceLimits& limits, const ResourceRequest& request) {
    switch (request.kind) {
    case ResourceKind::cpu_cores:
        limits.cpu_cores = request.amount;
        return;
    case ResourceKind::ram_mb:
        limits.memory_mb = request.amount;
        return;
    case ResourceKind::vram_mb:
        limits.vram_mb = request.amount;
        return;
    case ResourceKind::runtime:
        // runtime の実行環境名は数量ではなく名前として扱う
        limits.runtime = request.runtime;
        return;
    }
}

/*
{
  "責務": {
    "add_if_required": "強制が必要な項目を一覧へ加える"
  },
  "引数": {
    "required": "強制必要の一覧",
    "feature": "加える項目",
    "denied": "この項目が強制必要（拒否・上限指定）かどうか"
  },
  "副作用": {
    "required": "denied が true のとき項目を末尾へ加える"
  }
}
*/
void add_if_required(std::vector<SandboxFeature>& required, SandboxFeature feature, bool denied) {
    if (denied)
        required.push_back(feature);
}

} // namespace

/*
{
  "責務": {
    "build": "manifestの権限と資源の要求から、既定拒否のポリシーを作る"
  },
  "処理": [
    "未知の種類を検査して、あれば SandboxPolicyError を投げる",
    "validate_manifest_permissions の問題があれば SandboxPolicyError を投げる",
    "権限を種類ごとにポリシーへ反映する",
    "資源の上限と実行環境名をポリシーへ反映する"
  ],
  "引数": {
    "manifest": "変換する権限と資源の要求"
  },
  "戻り値": {
    "policy": "要求された項目だけを許可したサンドボックスポリシー"
  },
  "エラー": {
    "SandboxPolicyError": "未知の種類、または manifest の検査で問題が見つかった場合（issuesに全件を入れる）"
  }
}
*/
SandboxPolicy PolicyBuilder::build(const ManifestPermissions& manifest) const {
    // 未知の種類は列挙値として扱えないため、validate より先に全件を拒否する
    std::vector<ManifestIssue> unknown;
    for (std::size_t i = 0; i < manifest.permissions.size(); ++i) {
        if (permission_kind_name(manifest.permissions[i].kind).empty()) {
            unknown.push_back(unknown_kind_issue("$.permissions[" + std::to_string(i) + "].kind",
                                                 ManifestIssueCode::unknown_permission));
        }
    }
    for (std::size_t i = 0; i < manifest.resources.size(); ++i) {
        if (resource_kind_name(manifest.resources[i].kind).empty()) {
            unknown.push_back(
                unknown_kind_issue("$.resources[" + std::to_string(i) + "].kind", ManifestIssueCode::unknown_resource));
        }
    }
    if (!unknown.empty()) {
        throw SandboxPolicyError("未知の権限・資源の種類があるため、ポリシーを作れません", std::move(unknown));
    }

    // 値の検査（理由の欠落、重複、範囲など）は manifest 側の検査へ任せる
    std::vector<ManifestIssue> issues = validate_manifest_permissions(manifest);
    if (!issues.empty()) {
        throw SandboxPolicyError("manifest の検査に失敗したため、ポリシーを作れません", std::move(issues));
    }

    // 既定は全て拒否（SandboxPolicy の既定値）。要求されたものだけを反映する
    SandboxPolicy policy{};
    for (const PermissionRequest& request : manifest.permissions) {
        apply_permission(policy, request);
    }
    for (const ResourceRequest& request : manifest.resources) {
        apply_resource(policy.limits, request);
    }
    return policy;
}

/*
{
  "責務": {
    "sandbox_feature_name": "サンドボックス項目の種類を固定の名前へ変換する"
  },
  "引数": {
    "feature": "変換する項目の種類"
  },
  "戻り値": {
    "name": "network 等の固定名"
  },
  "処理": [
    "各enum値を固定の名前に対応付ける"
  ]
}
*/
std::string_view sandbox_feature_name(SandboxFeature feature) noexcept {
    switch (feature) {
    case SandboxFeature::network:
        return "network";
    case SandboxFeature::filesystem_read:
        return "filesystem_read";
    case SandboxFeature::filesystem_write:
        return "filesystem_write";
    case SandboxFeature::child_process:
        return "child_process";
    case SandboxFeature::native_library:
        return "native_library";
    case SandboxFeature::environment:
        return "environment";
    case SandboxFeature::gpu:
        return "gpu";
    case SandboxFeature::cpu_limit:
        return "cpu_limit";
    case SandboxFeature::memory_limit:
        return "memory_limit";
    case SandboxFeature::vram_limit:
        return "vram_limit";
    case SandboxFeature::allowlist_contents:
        return "allowlist_contents";
    }
    return "";
}

/*
{
  "責務": {
    "required_enforcement": "ポリシーが拒否または上限を要求している項目の一覧を返す"
  },
  "引数": {
    "policy": "判定するポリシー"
  },
  "戻り値": {
    "features": "強制が必要な項目の一覧（固定の順序）。空なら強制不要"
  },
  "処理": [
    "拒否（許可されていない・許可一覧が空）の項目を集める",
    "上限が指定された資源を集める",
    "固定の順序で返す"
  ],
  "補足": [
    "許可一覧の中身は allowlist_contents として要求する（一覧が空なら要求しない）"
  ]
}
*/
std::vector<SandboxFeature> required_enforcement(const SandboxPolicy& policy) {
    std::vector<SandboxFeature> required;
    // 拒否の項目（許可されていないものは backend が止める必要がある）
    add_if_required(required, SandboxFeature::network, !policy.network.allowed);
    add_if_required(required, SandboxFeature::filesystem_read, policy.filesystem.read_roots.empty());
    add_if_required(required, SandboxFeature::filesystem_write, policy.filesystem.write_roots.empty());
    add_if_required(required, SandboxFeature::child_process, !policy.child_process.allowed);
    add_if_required(required, SandboxFeature::native_library, !policy.native_library.allowed);
    add_if_required(required, SandboxFeature::environment, policy.environment.allowlist.empty());
    add_if_required(required, SandboxFeature::gpu, !policy.gpu.allowed);
    // 許可一覧の中身は、項目ごとに強制できる backend だけが受理できる（一覧が1つでもあれば必要）。
    // 強制できない backend は、一覧を無視して隔離済みとして受理しないよう、ここで拒否に回す。
    const bool has_allowlist = !policy.network.allowed_hosts.empty() || !policy.filesystem.read_roots.empty() ||
                               !policy.filesystem.write_roots.empty() ||
                               !policy.child_process.allowed_programs.empty() ||
                               !policy.native_library.libraries.empty() || !policy.environment.allowlist.empty();
    add_if_required(required, SandboxFeature::allowlist_contents, has_allowlist);
    // 上限の項目（指定されたものだけ強制が必要）
    add_if_required(required, SandboxFeature::cpu_limit, policy.limits.cpu_cores.has_value());
    add_if_required(required, SandboxFeature::memory_limit, policy.limits.memory_mb.has_value());
    add_if_required(required, SandboxFeature::vram_limit, policy.limits.vram_mb.has_value());
    return required;
}

} // namespace kadoka::shogi::ai_package
