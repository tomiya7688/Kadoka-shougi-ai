#include "kadoka/model_registry/security_view.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::model_registry {

namespace {

/*
{
  "責務": {
    "kind_order": "権限の種類を並べ替え用の番号へ変換する"
  },
  "処理": [
    "1: 列挙値を整数へ変換する"
  ],
  "引数": {
    "kind": "変換する権限の種類"
  },
  "戻り値": {
    "order": "列挙の順序を表す番号"
  }
}
*/
int kind_order(ai_pkg::PermissionKind kind) noexcept {
    return static_cast<int>(kind);
}

/*
{
  "責務": {
    "resource_order": "資源の種類を並べ替え用の番号へ変換する"
  },
  "処理": [
    "1: 列挙値を整数へ変換する"
  ],
  "引数": {
    "kind": "変換する資源の種類"
  },
  "戻り値": {
    "order": "列挙の順序を表す番号"
  }
}
*/
int resource_order(ai_pkg::ResourceKind kind) noexcept {
    return static_cast<int>(kind);
}

/*
{
  "責務": {
    "resource_unit": "資源の数量の単位を表示用の文字列で返す"
  },
  "処理": [
    "1: 種類ごとの単位を返す。runtime は単位なし"
  ],
  "引数": {
    "kind": "単位を調べる資源の種類"
  },
  "戻り値": {
    "unit": "単位の文字列。runtime では空"
  }
}
*/
std::string_view resource_unit(ai_pkg::ResourceKind kind) noexcept {
    switch (kind) {
    case ai_pkg::ResourceKind::cpu_cores:
        return "コア";
    case ai_pkg::ResourceKind::ram_mb:
    case ai_pkg::ResourceKind::vram_mb:
        return "MiB";
    case ai_pkg::ResourceKind::runtime:
        return "";
    }
    return "";
}

/*
{
  "責務": {
    "is_kind_allowed": "権限の種類が利用者の許可一覧、または確認つきの一覧にあるかを判定する"
  },
  "処理": [
    "1: allowed_kinds と confirm_kinds を走査し、一致する種類があるかを調べる"
  ],
  "引数": {
    "profile": "利用者の許可方針",
    "kind": "判定する権限の種類"
  },
  "戻り値": {
    "allowed": "どちらかの一覧にあればtrue"
  }
}
*/
bool is_kind_allowed(const UserSecurityProfile& profile, ai_pkg::PermissionKind kind) noexcept {
    return std::find(profile.allowed_kinds.begin(), profile.allowed_kinds.end(), kind) != profile.allowed_kinds.end() ||
           std::find(profile.confirm_kinds.begin(), profile.confirm_kinds.end(), kind) != profile.confirm_kinds.end();
}

/*
{
  "責務": {
    "is_kind_confirmed": "権限の種類が利用のたびの確認つき（restricted）の一覧にあるかを判定する"
  },
  "処理": [
    "1: confirm_kinds を走査し、一致する種類があるかを調べる"
  ],
  "引数": {
    "profile": "利用者の許可方針",
    "kind": "判定する権限の種類"
  },
  "戻り値": {
    "confirmed": "確認つきの一覧にあればtrue"
  }
}
*/
bool is_kind_confirmed(const UserSecurityProfile& profile, ai_pkg::PermissionKind kind) noexcept {
    return std::find(profile.confirm_kinds.begin(), profile.confirm_kinds.end(), kind) != profile.confirm_kinds.end();
}

/*
{
  "責務": {
    "is_target_allowed": "権限の種類と対象の組が利用者の許可一覧にあるかを判定する"
  },
  "処理": [
    "1: allowed_targets を走査し、種類と対象が完全一致する組があるかを調べる"
  ],
  "引数": {
    "profile": "利用者の許可方針",
    "kind": "判定する権限の種類",
    "target": "判定する対象"
  },
  "戻り値": {
    "allowed": "一致する組があればtrue"
  }
}
*/
bool is_target_allowed(const UserSecurityProfile& profile, ai_pkg::PermissionKind kind, std::string_view target) {
    for (const PermissionGrant& grant : profile.allowed_targets) {
        if (grant.kind == kind && grant.target == target)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "is_runtime_allowed": "実行環境名が利用者の許可一覧にあるかを判定する"
  },
  "処理": [
    "1: allowed_runtimes を走査し、名前が完全一致するものがあるかを調べる"
  ],
  "引数": {
    "profile": "利用者の許可方針",
    "runtime": "判定する実行環境名"
  },
  "戻り値": {
    "allowed": "許可一覧にあればtrue"
  }
}
*/
bool is_runtime_allowed(const UserSecurityProfile& profile, std::string_view runtime) {
    for (const std::string& allowed : profile.allowed_runtimes) {
        if (allowed == runtime)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "limit_of": "数量を持つ資源の上限を利用者の方針から取り出す"
  },
  "処理": [
    "1: 種類に応じて上限の値を返す。runtime は上限を持たないので0を返す"
  ],
  "引数": {
    "profile": "利用者の許可方針",
    "kind": "上限を調べる資源の種類"
  },
  "戻り値": {
    "limit": "上限の値（runtime では意味を持たない0）"
  }
}
*/
std::uint64_t limit_of(const UserSecurityProfile& profile, ai_pkg::ResourceKind kind) noexcept {
    switch (kind) {
    case ai_pkg::ResourceKind::cpu_cores:
        return profile.limits.cpu_cores;
    case ai_pkg::ResourceKind::ram_mb:
        return profile.limits.ram_mb;
    case ai_pkg::ResourceKind::vram_mb:
        return profile.limits.vram_mb;
    case ai_pkg::ResourceKind::runtime:
        return 0;
    }
    return 0;
}

/*
{
  "責務": {
    "add_integrity_results": "整合性検査のErrorを拒否理由に、Warningを警告一覧に振り分ける"
  },
  "処理": [
    "1: Errorの指摘を入力順に拒否理由へ変換する",
    "2: Warningの指摘を警告一覧へ写す"
  ],
  "引数": {
    "integrity": "整合性検査の結果",
    "decision": "拒否理由を追加する判定結果",
    "warnings": "警告を追加する一覧"
  },
  "副作用": {
    "内部状態": "decision と warnings へ要素を追加する"
  }
}
*/
void add_integrity_results(const ai_pkg::IntegrityReport& integrity, SecurityDecision& decision,
                           std::vector<ai_pkg::IntegrityFinding>& warnings) {
    for (const ai_pkg::IntegrityFinding& finding : integrity.findings) {
        if (finding.severity == ai_pkg::IntegritySeverity::Warning) {
            warnings.push_back(finding);
            continue;
        }
        Denial denial;
        denial.code = DenialCode::integrity_error;
        denial.subject = finding.path;
        denial.message = std::string("整合性検査で不合格になりました（") +
                         std::string(ai_pkg::to_string(finding.code)) + "）: " + finding.message;
        denial.hint = "配布元からパッケージを取得し直すか、配布元に内容の確認を依頼してください。";
        decision.denials.push_back(std::move(denial));
    }
}

/*
{
  "責務": {
    "add_manifest_issues": "manifestの検査で見つかった問題を拒否理由へ変換する"
  },
  "処理": [
    "1: 問題を見つかった順に拒否理由へ変換する"
  ],
  "引数": {
    "manifest": "検査したmanifest",
    "decision": "拒否理由を追加する判定結果"
  },
  "副作用": {
    "内部状態": "decision へ拒否理由を追加する"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
void add_manifest_issues(const ai_pkg::ManifestPermissions& manifest, SecurityDecision& decision) {
    for (const ai_pkg::ManifestIssue& issue : ai_pkg::validate_manifest_permissions(manifest)) {
        Denial denial;
        denial.code = DenialCode::manifest_invalid;
        denial.subject = issue.path;
        denial.message = std::string("権限宣言に問題があります（") +
                         std::string(ai_pkg::manifest_issue_code_name(issue.code)) + "）: " + issue.message;
        denial.hint = "配布元に権限宣言の修正を依頼してください。";
        decision.denials.push_back(std::move(denial));
    }
}

/*
{
  "責務": {
    "build_permission_rows": "権限要求を表示用に並べ、許可の判定と拒否理由を作る"
  },
  "処理": [
    "1: 権限要求を種類の順、同じ種類では対象の昇順に並べる（安定ソート）",
    "2: 種類が許可されているかを判定し、許可されていなければ種類の拒否理由を作る",
    "3: 種類が許可されていれば対象の許可を判定し、なければ対象の拒否理由を作る"
  ],
  "引数": {
    "manifest": "権限要求を含むmanifest",
    "profile": "利用者の許可方針",
    "decision": "拒否理由を追加する判定結果"
  },
  "戻り値": {
    "rows": "表示用の権限要求一覧"
  },
  "副作用": {
    "内部状態": "decision へ拒否理由を追加する"
  },
  "エラー": {
    "std::bad_alloc": "一覧や文字列の確保に失敗した場合のみ送出する"
  }
}
*/
std::vector<DisplayPermission> build_permission_rows(const ai_pkg::ManifestPermissions& manifest,
                                                     const UserSecurityProfile& profile, SecurityDecision& decision) {
    std::vector<ai_pkg::PermissionRequest> sorted = manifest.permissions;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const ai_pkg::PermissionRequest& a, const ai_pkg::PermissionRequest& b) {
                         if (kind_order(a.kind) != kind_order(b.kind)) {
                             return kind_order(a.kind) < kind_order(b.kind);
                         }
                         return a.target < b.target;
                     });

    std::vector<DisplayPermission> rows;
    rows.reserve(sorted.size());
    for (const ai_pkg::PermissionRequest& request : sorted) {
        DisplayPermission row;
        row.kind = request.kind;
        row.kind_label = std::string(permission_kind_label(request.kind));
        row.target = request.target;
        row.reason = request.reason;

        // 種類が許可されていなければ、対象の判定はせず種類の拒否理由だけを作る。
        if (!is_kind_allowed(profile, request.kind)) {
            Denial denial;
            denial.code = DenialCode::permission_kind_not_allowed;
            denial.subject = std::string(ai_pkg::permission_kind_name(request.kind));
            denial.message = "「" + row.kind_label + "」（" + denial.subject + "）は利用者の設定で許可されていません。";
            denial.hint = "利用者設定で「" + row.kind_label + "」を許可し、対象も許可一覧へ加えてください。";
            decision.denials.push_back(std::move(denial));
            rows.push_back(std::move(row));
            continue;
        }

        // 種類は許可されているので、対象が許可一覧にあるかを判定する。
        if (!is_target_allowed(profile, request.kind, request.target)) {
            Denial denial;
            denial.code = DenialCode::permission_target_not_allowed;
            denial.subject = std::string(ai_pkg::permission_kind_name(request.kind)) + ":" + request.target;
            denial.message = "「" + row.kind_label + "」の対象「" + request.target + "」は許可一覧にありません。";
            denial.hint = "対象が本当に必要か確認し、必要な場合のみ許可一覧へ加えてください。";
            decision.denials.push_back(std::move(denial));
            rows.push_back(std::move(row));
            continue;
        }

        row.allowed = true;
        row.verdict = is_kind_confirmed(profile, request.kind) ? CheckVerdict::restricted : CheckVerdict::allow;
        rows.push_back(std::move(row));
    }
    return rows;
}

/*
{
  "責務": {
    "build_resource_rows": "資源要求を表示用に並べ、上限と実行環境の判定、必要資源の合計を作る"
  },
  "処理": [
    "1: 資源要求を種類の順に並べる（安定ソート）",
    "2: 数量の資源は上限を超えていないかを判定し、超えていれば拒否理由を作る",
    "3: runtime は許可一覧にあるかを判定し、なければ拒否理由を作る",
    "4: 同じ要求を必要資源の合計へ加える"
  ],
  "引数": {
    "manifest": "資源要求を含むmanifest",
    "profile": "利用者の許可方針",
    "decision": "拒否理由を追加する判定結果",
    "requirements": "必要資源の合計を加算する先"
  },
  "戻り値": {
    "rows": "表示用の資源要求一覧"
  },
  "副作用": {
    "内部状態": "decision へ拒否理由を、requirements へ合計を加算する"
  },
  "エラー": {
    "std::bad_alloc": "一覧や文字列の確保に失敗した場合のみ送出する"
  }
}
*/
std::vector<DisplayResource> build_resource_rows(const ai_pkg::ManifestPermissions& manifest,
                                                 const UserSecurityProfile& profile, SecurityDecision& decision,
                                                 ResourceRequirements& requirements) {
    std::vector<ai_pkg::ResourceRequest> sorted = manifest.resources;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const ai_pkg::ResourceRequest& a, const ai_pkg::ResourceRequest& b) {
                         return resource_order(a.kind) < resource_order(b.kind);
                     });

    std::vector<DisplayResource> rows;
    rows.reserve(sorted.size());
    for (const ai_pkg::ResourceRequest& request : sorted) {
        DisplayResource row;
        row.kind = request.kind;
        row.kind_label = std::string(resource_kind_label(request.kind));
        row.amount = request.amount;
        row.runtime = request.runtime;
        row.reason = request.reason;

        if (request.kind == ai_pkg::ResourceKind::runtime) {
            // 実行環境は数量ではなく名前で判定する。
            if (is_runtime_allowed(profile, request.runtime)) {
                row.allowed = true;
            } else {
                Denial denial;
                denial.code = DenialCode::runtime_not_allowed;
                denial.subject = request.runtime;
                denial.message = "実行環境「" + request.runtime + "」は許可されていません。";
                denial.hint = "利用者設定の許可一覧に実行環境を加えると、この要求を受け入れられます。";
                decision.denials.push_back(std::move(denial));
            }
            requirements.runtime = request.runtime;
        } else {
            // 数量の資源は上限以下であれば許可する。
            const std::uint64_t limit = limit_of(profile, request.kind);
            if (request.amount <= limit) {
                row.allowed = true;
            } else {
                Denial denial;
                denial.code = DenialCode::resource_over_limit;
                denial.subject = std::string(ai_pkg::resource_kind_name(request.kind));
                denial.message = "「" + row.kind_label + "」の要求 " + std::to_string(request.amount) + " " +
                                 std::string(resource_unit(request.kind)) + " は利用者の上限 " + std::to_string(limit) +
                                 " " + std::string(resource_unit(request.kind)) + " を超えています。";
                denial.hint = "上限を引き上げるか、配布元に要求量の引き下げを依頼してください。";
                decision.denials.push_back(std::move(denial));
            }
            // 合計の桁あふれを検査する。あふれる要求は拒否し、合計へは加えない。
            const auto add_to_total = [&row, &decision, &request](std::uint64_t& total) {
                if (request.amount > std::numeric_limits<std::uint64_t>::max() - total) {
                    row.allowed = false;
                    Denial denial;
                    denial.code = DenialCode::resource_over_limit;
                    denial.subject = std::string(ai_pkg::resource_kind_name(request.kind));
                    denial.message = "「" + row.kind_label + "」の合計が計算できる範囲を超えました。";
                    denial.hint = "要求量の宣言を見直してください。";
                    decision.denials.push_back(std::move(denial));
                    return;
                }
                total += request.amount;
            };
            switch (request.kind) {
            case ai_pkg::ResourceKind::cpu_cores:
                add_to_total(requirements.cpu_cores);
                break;
            case ai_pkg::ResourceKind::ram_mb:
                add_to_total(requirements.ram_mb);
                break;
            case ai_pkg::ResourceKind::vram_mb:
                add_to_total(requirements.vram_mb);
                break;
            case ai_pkg::ResourceKind::runtime:
                break;
            }
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

/*
{
  "責務": {
    "append_line": "テキストへ1行を改行つきで追加する"
  },
  "処理": [
    "1: 行の内容と改行を末尾へ連結する"
  ],
  "引数": {
    "text": "追加先の文字列",
    "line": "追加する1行"
  },
  "副作用": {
    "内部状態": "text の末尾へ連結する"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
void append_line(std::string& text, std::string_view line) {
    text.append(line);
    text.push_back('\n');
}

} // namespace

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
std::string_view denial_code_name(DenialCode code) noexcept {
    switch (code) {
    case DenialCode::integrity_error:
        return "integrity_error";
    case DenialCode::manifest_invalid:
        return "manifest_invalid";
    case DenialCode::permission_kind_not_allowed:
        return "permission_kind_not_allowed";
    case DenialCode::permission_target_not_allowed:
        return "permission_target_not_allowed";
    case DenialCode::resource_over_limit:
        return "resource_over_limit";
    case DenialCode::runtime_not_allowed:
        return "runtime_not_allowed";
    case DenialCode::trust_blocked:
        return "trust_blocked";
    }
    return "";
}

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
std::string_view permission_kind_label(ai_pkg::PermissionKind kind) noexcept {
    switch (kind) {
    case ai_pkg::PermissionKind::network:
        return "ネットワーク接続";
    case ai_pkg::PermissionKind::filesystem:
        return "ファイルアクセス";
    case ai_pkg::PermissionKind::child_process:
        return "外部プログラムの起動";
    case ai_pkg::PermissionKind::native_library:
        return "ネイティブライブラリの読み込み";
    case ai_pkg::PermissionKind::environment:
        return "環境変数の参照";
    case ai_pkg::PermissionKind::gpu:
        return "GPUの利用";
    }
    return "";
}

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
std::string_view resource_kind_label(ai_pkg::ResourceKind kind) noexcept {
    switch (kind) {
    case ai_pkg::ResourceKind::cpu_cores:
        return "CPUコア数";
    case ai_pkg::ResourceKind::ram_mb:
        return "メモリ（RAM）";
    case ai_pkg::ResourceKind::vram_mb:
        return "GPUメモリ（VRAM）";
    case ai_pkg::ResourceKind::runtime:
        return "実行環境";
    }
    return "";
}

namespace {

/*
{
  "責務": {
    "add_trust_denial": "配布元の信頼状態が blocked なら trust_blocked の拒否理由を加える"
  },
  "処理": [
    "1: trust が blocked でなければ何もしない",
    "2: blocked なら trust_level を対象とする拒否理由を末尾へ加える"
  ],
  "引数": {
    "trust": "配布元の信頼状態",
    "decision": "拒否理由を加える判定結果"
  },
  "副作用": {
    "内部状態": "decision の拒否理由へ要素を追加する場合がある"
  },
  "エラー": {
    "std::bad_alloc": "文字列や一覧の確保に失敗した場合のみ送出する"
  }
}
*/
void add_trust_denial(TrustLevel trust, SecurityDecision& decision) {
    if (trust != TrustLevel::blocked)
        return;
    Denial denial;
    denial.code = DenialCode::trust_blocked;
    denial.subject = "trust_level";
    denial.message = "配布元の信頼状態が blocked のため、このAI Packageは拒否されます。";
    denial.hint = "blocked の版は信頼状態を戻せません。配布元の新しい版を入手してください。";
    decision.denials.push_back(std::move(denial));
}

/*
{
  "責務": {
    "compute_verdict": "拒否理由と権限の判定から総合判定を決める"
  },
  "処理": [
    "1: 拒否理由があれば deny とする",
    "2: 確認つきの権限（restricted）が1件でもあれば restricted とする",
    "3: それ以外は allow とする"
  ],
  "引数": {
    "decision": "可否と拒否理由",
    "permissions": "権限要求の表示一覧（判定つき）"
  },
  "戻り値": {
    "verdict": "総合判定"
  }
}
*/
CheckVerdict compute_verdict(const SecurityDecision& decision,
                             const std::vector<DisplayPermission>& permissions) noexcept {
    if (!decision.allowed)
        return CheckVerdict::deny;
    for (const DisplayPermission& row : permissions) {
        if (row.verdict == CheckVerdict::restricted)
            return CheckVerdict::restricted;
    }
    return CheckVerdict::allow;
}

/*
{
  "責務": {
    "restrict_unverified": "未確認の配布元のパッケージを、利用者の確認が必要な判定へ下げる"
  },
  "処理": [
    "1: unverified 以外、または総合判定が deny なら何もしない",
    "2: allow の権限と総合判定を restricted にする"
  ],
  "引数": {
    "trust": "配布元の信頼状態",
    "view": "判定済みの結果"
  },
  "戻り値": {
    "なし": "view を直接更新する"
  },
  "副作用": {
    "view": "総合判定と権限ごとの判定を書き換える。deny は緩めない"
  }
}
*/
void restrict_unverified(TrustLevel trust, SecurityView& view) noexcept {
    if (trust != TrustLevel::unverified || view.verdict == CheckVerdict::deny)
        return;
    for (DisplayPermission& row : view.permissions) {
        if (row.verdict == CheckVerdict::allow)
            row.verdict = CheckVerdict::restricted;
    }
    view.verdict = CheckVerdict::restricted;
}

/*
{
  "責務": {
    "fill_security_view": "権限・資源・整合性の判定を view へ追記し、可否と総合判定を決める"
  },
  "処理": [
    "1: 整合性検査のErrorを拒否理由にする（入力順）",
    "2: manifestの検査問題を拒否理由にする",
    "3: 権限を種類と対象の順に並べ、種類と対象の許可と確認の要否を判定する",
    "4: 資源を種類の順に並べ、上限と実行環境の許可を判定する",
    "5: 拒否理由が無ければ許可とし、総合判定を決める"
  ],
  "引数": {
    "manifest": "AI Packageの権限・資源の宣言",
    "integrity": "整合性検査の結果（指摘の一覧）",
    "profile": "利用者の許可方針",
    "view": "追記先の判定結果。呼び出し前に拒否理由を入れてよい"
  },
  "副作用": {
    "内部状態": "view の拒否理由・警告・権限・資源・必要資源・可否・総合判定を更新する"
  },
  "エラー": {
    "std::bad_alloc": "文字列や一覧の確保に失敗した場合のみ送出する"
  }
}
*/
void fill_security_view(const ai_pkg::ManifestPermissions& manifest, const ai_pkg::IntegrityReport& integrity,
                        const UserSecurityProfile& profile, SecurityView& view) {
    add_integrity_results(integrity, view.decision, view.warnings);
    add_manifest_issues(manifest, view.decision);
    view.permissions = build_permission_rows(manifest, profile, view.decision);
    view.resources = build_resource_rows(manifest, profile, view.decision, view.requirements);

    view.decision.allowed = view.decision.denials.empty();
    view.verdict = compute_verdict(view.decision, view.permissions);
}

} // namespace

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
SecurityView build_security_view(const ai_pkg::ManifestPermissions& manifest, const ai_pkg::IntegrityReport& integrity,
                                 const UserSecurityProfile& profile) {
    SecurityView view;
    fill_security_view(manifest, integrity, profile, view);
    return view;
}

/*
{
  "責務": {
    "build_security_view": "信頼状態つきの版。配布元の信頼状態による拒否を加えて判定する"
  },
  "処理": [
    "1: 信頼状態が blocked なら trust_blocked を最初の拒否理由にする",
    "2: 以降は信頼状態なしの版と同じ順で判定し、総合判定を決める"
  ],
  "引数": {
    "manifest": "AI Packageの権限・資源の宣言",
    "integrity": "整合性検査の結果（指摘の一覧）",
    "trust": "利用者が登録した配布元の信頼状態",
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
  }
}
*/
SecurityView build_security_view(const ai_pkg::ManifestPermissions& manifest, const ai_pkg::IntegrityReport& integrity,
                                 TrustLevel trust, const UserSecurityProfile& profile) {
    SecurityView view;
    view.trust_level = trust;
    add_trust_denial(trust, view.decision);
    fill_security_view(manifest, integrity, profile, view);
    restrict_unverified(trust, view);
    return view;
}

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
UserSecurityProfile apply_security_policy(const SecurityProfile& policy, const UserSecurityProfile& grants) {
    UserSecurityProfile profile = grants;
    profile.allowed_kinds.clear();
    profile.confirm_kinds.clear();
    for (const auto& entry : policy.decisions) {
        if (entry.second == ProfileDecision::allow)
            profile.allowed_kinds.push_back(entry.first);
        else if (entry.second == ProfileDecision::ask)
            profile.confirm_kinds.push_back(entry.first);
    }
    return profile;
}

std::string_view check_verdict_name(CheckVerdict verdict) noexcept {
    switch (verdict) {
    case CheckVerdict::allow:
        return "allow";
    case CheckVerdict::restricted:
        return "restricted";
    case CheckVerdict::deny:
        return "deny";
    }
    return "";
}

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
std::string format_security_view(const SecurityView& view) {
    std::string text;

    append_line(text, std::string("判定: ") + (view.decision.allowed ? "許可" : "拒否"));
    append_line(text, "総合判定: " + std::string(check_verdict_name(view.verdict)));

    if (!view.decision.denials.empty()) {
        append_line(text, "拒否理由:");
        for (const Denial& denial : view.decision.denials) {
            append_line(text, "- [" + std::string(denial_code_name(denial.code)) + "] " + denial.message);
            append_line(text, "  対応: " + denial.hint);
        }
    }

    if (!view.permissions.empty()) {
        append_line(text, "要求する権限:");
        for (const DisplayPermission& row : view.permissions) {
            const std::string target = row.target.empty() ? "既定デバイス" : row.target;
            const std::string status =
                row.verdict == CheckVerdict::restricted ? "利用のたびに確認" : (row.allowed ? "許可" : "不許可");
            append_line(text,
                        "- " + row.kind_label + " 対象: " + target + " 理由: " + row.reason + " （" + status + "）");
        }
    }

    if (!view.resources.empty()) {
        append_line(text, "要求する資源:");
        for (const DisplayResource& row : view.resources) {
            const std::string status = row.allowed ? "許可" : "不許可";
            if (row.kind == ai_pkg::ResourceKind::runtime) {
                append_line(text, "- " + row.kind_label + ": " + row.runtime + " 理由: " + row.reason + " （" + status +
                                      "）");
            } else {
                append_line(text, "- " + row.kind_label + ": " + std::to_string(row.amount) + " " +
                                      std::string(resource_unit(row.kind)) + " 理由: " + row.reason + " （" + status +
                                      "）");
            }
        }
    }

    if (!view.warnings.empty()) {
        append_line(text, "警告:");
        for (const ai_pkg::IntegrityFinding& warning : view.warnings) {
            append_line(text, "- [" + std::string(ai_pkg::to_string(warning.code)) + "] " + warning.message);
        }
    }

    return text;
}

namespace {

/*
{
  "責務": {
    "json_string": "文字列をJSONの文字列リテラルへ変換する"
  },
  "引数": {
    "value": "変換する文字列"
  },
  "戻り値": {
    "literal": "両端の引用符と必要な escape を付けた文字列"
  },
  "処理": [
    "引用符・反斜線・制御文字だけを escape し、他のUTF-8はそのまま書く"
  ]
}
*/
std::string json_string(std::string_view value) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('"');
    for (const char raw : value) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20U) {
                out += "\\u00";
                out.push_back(hex[c >> 4U]);
                out.push_back(hex[c & 0x0FU]);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

/*
{
  "責務": {
    "json_bool": "真偽値をJSONの語へ変換する"
  },
  "引数": {
    "value": "変換する真偽値"
  },
  "戻り値": {
    "literal": "true または false"
  }
}
*/
std::string json_bool(bool value) {
    return value ? "true" : "false";
}

} // namespace

/*
{
  "責務": {
    "serialize_security_view": "判定結果を機械可読のJSON文字列へ変換する"
  },
  "処理": [
    "1: 総合判定・拒否理由・権限・資源・必要資源・警告を固定の順序で書く",
    "2: 文字列は引用符・反斜線・制御文字だけを escape する"
  ],
  "引数": {
    "view": "JSON化する判定結果"
  },
  "戻り値": {
    "json": "verdict / allowed / denials / permissions / resources / requirements / warnings を持つJSON文字列"
  },
  "副作用": {
    "なし": "表示や外部状態へ書き出さない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
std::string serialize_security_view(const SecurityView& view) {
    std::string out;
    out += "{\"verdict\":" + json_string(check_verdict_name(view.verdict));
    out += ",\"allowed\":" + json_bool(view.decision.allowed);
    out += ",\"trust_level\":" +
           (view.trust_level ? json_string(trust_level_name(*view.trust_level)) : std::string("null"));

    out += ",\"denials\":[";
    for (std::size_t i = 0; i < view.decision.denials.size(); ++i) {
        const Denial& denial = view.decision.denials[i];
        if (i > 0)
            out += ",";
        out += "{\"code\":" + json_string(denial_code_name(denial.code)) +
               ",\"subject\":" + json_string(denial.subject) + ",\"message\":" + json_string(denial.message) +
               ",\"hint\":" + json_string(denial.hint) + "}";
    }
    out += "]";

    out += ",\"permissions\":[";
    for (std::size_t i = 0; i < view.permissions.size(); ++i) {
        const DisplayPermission& row = view.permissions[i];
        if (i > 0)
            out += ",";
        out += "{\"kind\":" + json_string(ai_pkg::permission_kind_name(row.kind)) +
               ",\"target\":" + json_string(row.target) + ",\"reason\":" + json_string(row.reason) +
               ",\"allowed\":" + json_bool(row.allowed) +
               ",\"verdict\":" + json_string(check_verdict_name(row.verdict)) + "}";
    }
    out += "]";

    out += ",\"resources\":[";
    for (std::size_t i = 0; i < view.resources.size(); ++i) {
        const DisplayResource& row = view.resources[i];
        if (i > 0)
            out += ",";
        out += "{\"kind\":" + json_string(ai_pkg::resource_kind_name(row.kind)) +
               ",\"amount\":" + std::to_string(row.amount) + ",\"runtime\":" + json_string(row.runtime) +
               ",\"reason\":" + json_string(row.reason) + ",\"allowed\":" + json_bool(row.allowed) + "}";
    }
    out += "]";

    out += ",\"requirements\":{\"cpu_cores\":" + std::to_string(view.requirements.cpu_cores) +
           ",\"ram_mb\":" + std::to_string(view.requirements.ram_mb) +
           ",\"vram_mb\":" + std::to_string(view.requirements.vram_mb) +
           ",\"runtime\":" + json_string(view.requirements.runtime) + "}";

    out += ",\"warnings\":[";
    for (std::size_t i = 0; i < view.warnings.size(); ++i) {
        const ai_pkg::IntegrityFinding& warning = view.warnings[i];
        if (i > 0)
            out += ",";
        out += "{\"code\":" + json_string(ai_pkg::to_string(warning.code)) + ",\"path\":" + json_string(warning.path) +
               ",\"message\":" + json_string(warning.message) + "}";
    }
    out += "]}";
    return out;
}

} // namespace kadoka::model_registry
