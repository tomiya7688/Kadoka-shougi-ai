#include "kadoka/model_registry/security_view.hpp"

#include <algorithm>
#include <cstddef>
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
    "is_kind_allowed": "権限の種類が利用者の許可一覧にあるかを判定する"
  },
  "処理": [
    "1: allowed_kinds を走査し、一致する種類があるかを調べる"
  ],
  "引数": {
    "profile": "利用者の許可方針",
    "kind": "判定する権限の種類"
  },
  "戻り値": {
    "allowed": "許可一覧にあればtrue"
  }
}
*/
bool is_kind_allowed(const UserSecurityProfile& profile, ai_pkg::PermissionKind kind) noexcept {
    return std::find(profile.allowed_kinds.begin(), profile.allowed_kinds.end(), kind) != profile.allowed_kinds.end();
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

/*
{
  "責務": {
    "join_items": "文字列の一覧を区切り文字でつなぐ"
  },
  "処理": [
    "1: 要素を入力順に区切り文字で連結する"
  ],
  "引数": {
    "items": "連結する文字列の一覧",
    "separator": "要素の間に入れる区切り文字"
  },
  "戻り値": {
    "joined": "連結した文字列。一覧が空なら空文字列"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
std::string join_items(const std::vector<std::string>& items, std::string_view separator) {
    std::string joined;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0)
            joined.append(separator);
        joined.append(items[i]);
    }
    return joined;
}

/*
{
  "責務": {
    "target_label": "対象の表示名を作る。空の対象は既定デバイスとして表す"
  },
  "処理": [
    "1: 対象が空なら既定デバイスの文言を返す",
    "2: それ以外は対象の文字列をそのまま返す"
  ],
  "引数": {
    "target": "表示する対象"
  },
  "戻り値": {
    "label": "表示用の対象の文字列"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
std::string target_label(std::string_view target) {
    return target.empty() ? std::string("既定デバイス") : std::string(target);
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

    add_integrity_results(integrity, view.decision, view.warnings);
    add_manifest_issues(manifest, view.decision);
    view.permissions = build_permission_rows(manifest, profile, view.decision);
    view.resources = build_resource_rows(manifest, profile, view.decision, view.requirements);
    view.profile = profile;

    view.decision.allowed = view.decision.denials.empty();
    return view;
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
            append_line(text, "- " + row.kind_label + " 対象: " + target + " 理由: " + row.reason + " （" +
                                  (row.allowed ? "許可" : "不許可") + "）");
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

    append_line(text, "現在の許可方針:");
    std::vector<std::string> kind_labels;
    for (const ai_pkg::PermissionKind kind : view.profile.allowed_kinds)
        kind_labels.push_back(std::string(permission_kind_label(kind)));
    append_line(text, "- 許可する権限: " + (kind_labels.empty() ? std::string("なし") : join_items(kind_labels, "、")));

    std::vector<std::string> target_labels;
    for (const PermissionGrant& grant : view.profile.allowed_targets) {
        target_labels.push_back(std::string(permission_kind_label(grant.kind)) +
                                " 対象: " + target_label(grant.target));
    }
    append_line(text,
                "- 許可する対象: " + (target_labels.empty() ? std::string("なし") : join_items(target_labels, "、")));

    append_line(text, "- 計算資源の上限: CPUコア数 " + std::to_string(view.profile.limits.cpu_cores) +
                          " コア、メモリ " + std::to_string(view.profile.limits.ram_mb) + " MiB、GPUメモリ " +
                          std::to_string(view.profile.limits.vram_mb) + " MiB");

    append_line(text, "- 許可する実行環境: " + (view.profile.allowed_runtimes.empty()
                                                    ? std::string("なし")
                                                    : join_items(view.profile.allowed_runtimes, "、")));

    return text;
}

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
ProfileRelaxation build_profile_relaxation(const UserSecurityProfile& before, const UserSecurityProfile& after) {
    ProfileRelaxation relaxation;

    for (const ai_pkg::PermissionKind kind : after.allowed_kinds) {
        if (!is_kind_allowed(before, kind))
            relaxation.added_kinds.push_back(kind);
    }
    std::sort(relaxation.added_kinds.begin(), relaxation.added_kinds.end(),
              [](ai_pkg::PermissionKind lhs, ai_pkg::PermissionKind rhs) { return kind_order(lhs) < kind_order(rhs); });
    relaxation.added_kinds.erase(std::unique(relaxation.added_kinds.begin(), relaxation.added_kinds.end()),
                                 relaxation.added_kinds.end());

    for (const PermissionGrant& grant : after.allowed_targets) {
        if (!is_target_allowed(before, grant.kind, grant.target))
            relaxation.added_targets.push_back(grant);
    }
    std::sort(relaxation.added_targets.begin(), relaxation.added_targets.end(),
              [](const PermissionGrant& lhs, const PermissionGrant& rhs) {
                  if (lhs.kind != rhs.kind)
                      return kind_order(lhs.kind) < kind_order(rhs.kind);
                  return lhs.target < rhs.target;
              });
    relaxation.added_targets.erase(std::unique(relaxation.added_targets.begin(), relaxation.added_targets.end()),
                                   relaxation.added_targets.end());

    const ai_pkg::ResourceKind limit_kinds[] = {
        ai_pkg::ResourceKind::cpu_cores,
        ai_pkg::ResourceKind::ram_mb,
        ai_pkg::ResourceKind::vram_mb,
    };
    for (const ai_pkg::ResourceKind kind : limit_kinds) {
        const std::uint64_t old_limit = limit_of(before, kind);
        const std::uint64_t new_limit = limit_of(after, kind);
        if (new_limit > old_limit)
            relaxation.raised_limits.push_back(ResourceLimitChange{kind, old_limit, new_limit});
    }

    for (const std::string& runtime : after.allowed_runtimes) {
        if (!is_runtime_allowed(before, runtime))
            relaxation.added_runtimes.push_back(runtime);
    }
    std::sort(relaxation.added_runtimes.begin(), relaxation.added_runtimes.end());
    relaxation.added_runtimes.erase(std::unique(relaxation.added_runtimes.begin(), relaxation.added_runtimes.end()),
                                    relaxation.added_runtimes.end());

    return relaxation;
}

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
std::string format_profile_relaxation(const ProfileRelaxation& relaxation) {
    std::string text;

    if (relaxation.added_kinds.empty() && relaxation.added_targets.empty() && relaxation.raised_limits.empty() &&
        relaxation.added_runtimes.empty()) {
        append_line(text, "方針の緩和はありません。");
        return text;
    }

    append_line(text, "方針の緩和で新たに許可される内容:");
    for (const ai_pkg::PermissionKind kind : relaxation.added_kinds)
        append_line(text, "- 権限: " + std::string(permission_kind_label(kind)));
    for (const PermissionGrant& grant : relaxation.added_targets) {
        append_line(text, "- 対象: " + std::string(permission_kind_label(grant.kind)) +
                              " 対象: " + target_label(grant.target));
    }
    for (const ResourceLimitChange& change : relaxation.raised_limits) {
        append_line(text, "- 上限: " + std::string(resource_kind_label(change.kind)) + " " +
                              std::to_string(change.before) + " → " + std::to_string(change.after) + " " +
                              std::string(resource_unit(change.kind)));
    }
    for (const std::string& runtime : relaxation.added_runtimes)
        append_line(text, "- 実行環境: " + runtime);

    return text;
}

} // namespace kadoka::model_registry
