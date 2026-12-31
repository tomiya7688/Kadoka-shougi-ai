#include "kadoka/model_registry/package_security_checker.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::model_registry {
namespace {

/*
{
  "責務": {
    "decision_strength": "判定の強さを数値にして比べられるようにする"
  },
  "処理": [
    "1: allow は0、restricted は1、deny は2を返す"
  ],
  "引数": {
    "decision": "数値にする判定"
  },
  "戻り値": {
    "strength": "判定の強さ（大きいほど強く拒否する）"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
int decision_strength(CheckDecision decision) {
    switch (decision) {
    case CheckDecision::allow:
        return 0;
    case CheckDecision::restricted:
        return 1;
    case CheckDecision::deny:
        return 2;
    }
    return 2;
}

/*
{
  "責務": {
    "to_check_decision": "プロファイルの判断を判定の値へ写す"
  },
  "処理": [
    "1: allow は allow、ask は restricted、deny は deny に写す"
  ],
  "引数": {
    "decision": "Security Profile の判断"
  },
  "戻り値": {
    "decision": "対応する判定"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
CheckDecision to_check_decision(ProfileDecision decision) {
    switch (decision) {
    case ProfileDecision::allow:
        return CheckDecision::allow;
    case ProfileDecision::ask:
        return CheckDecision::restricted;
    case ProfileDecision::deny:
        return CheckDecision::deny;
    }
    return CheckDecision::deny;
}

/*
{
  "責務": {
    "add_reason": "理由を一覧へ、同じ理由が無い場合だけ追加する"
  },
  "処理": [
    "1: 同じ理由が既にあれば何もしない",
    "2: 無ければ末尾に追加する"
  ],
  "引数": {
    "reasons": "追加先の理由の一覧",
    "code": "追加する理由"
  },
  "副作用": {
    "内部状態": "reasons を更新する"
  }
}
*/
void add_reason(std::vector<CheckReasonCode>& reasons, CheckReasonCode code) {
    if (std::find(reasons.begin(), reasons.end(), code) == reasons.end()) {
        reasons.push_back(code);
    }
}

/*
{
  "責務": {
    "resource_key": "資源の種類を missing などに使う安定した英字の名前へ変換する"
  },
  "引数": {
    "kind": "変換する資源の種類"
  },
  "戻り値": {
    "key": "cpu_cores / ram_mb / vram_mb / runtime"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
std::string_view resource_key(ai_pkg::ResourceKind kind) {
    switch (kind) {
    case ai_pkg::ResourceKind::cpu_cores:
        return "cpu_cores";
    case ai_pkg::ResourceKind::ram_mb:
        return "ram_mb";
    case ai_pkg::ResourceKind::vram_mb:
        return "vram_mb";
    case ai_pkg::ResourceKind::runtime:
        return "runtime";
    }
    return "";
}

/*
{
  "責務": {
    "check_permission": "権限要求1件を、方針と信頼状態に照らして判定する"
  },
  "処理": [
    "1: 方針に種類の判断が無ければ deny とする（安全側の既定）",
    "2: 判断を allow / restricted / deny に写し、理由を付ける",
    "3: 信頼状態が blocked なら deny にし trust_blocked を付ける",
    "4: 信頼状態が unverified で allow なら restricted にし trust_unverified を付ける"
  ],
  "引数": {
    "request": "判定する権限要求",
    "trust": "パッケージの信頼状態",
    "profile": "利用者の Security Profile"
  },
  "戻り値": {
    "check": "権限要求の判定結果"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態を読み書きしない"
  }
}
*/
PermissionCheck check_permission(const ai_pkg::PermissionRequest& request, TrustLevel trust,
                                 const SecurityProfile& profile) {
    PermissionCheck check{};
    check.kind = request.kind;
    check.target = request.target;

    const auto found = profile.decisions.find(request.kind);
    if (found == profile.decisions.end()) {
        check.decision = CheckDecision::deny;
        add_reason(check.reasons, CheckReasonCode::permission_kind_denied);
    } else {
        check.decision = to_check_decision(found->second);
        if (found->second == ProfileDecision::deny) {
            add_reason(check.reasons, CheckReasonCode::permission_kind_denied);
        } else if (found->second == ProfileDecision::ask) {
            add_reason(check.reasons, CheckReasonCode::permission_kind_restricted);
        }
    }

    /* 信頼状態の規則: blocked は拒否、unverified は allow を制限付きに下げる */
    if (trust == TrustLevel::blocked) {
        check.decision = CheckDecision::deny;
        add_reason(check.reasons, CheckReasonCode::trust_blocked);
    } else if (trust == TrustLevel::unverified && check.decision == CheckDecision::allow) {
        check.decision = CheckDecision::restricted;
        add_reason(check.reasons, CheckReasonCode::trust_unverified);
    }
    return check;
}

/*
{
  "責務": {
    "check_resource": "資源要求1件を、上限と実行環境の許可一覧に照らして判定する"
  },
  "処理": [
    "1: cpu_cores・ram_mb・vram_mb は要求量が上限以下なら allow、超えれば deny にする",
    "2: runtime は許可一覧に名前があれば allow、無ければ deny にする",
    "3: 信頼状態が blocked なら deny にし trust_blocked を付ける"
  ],
  "引数": {
    "request": "判定する資源要求",
    "trust": "パッケージの信頼状態",
    "policy": "利用者の判定方針"
  },
  "戻り値": {
    "check": "資源要求の判定結果"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態を読み書きしない"
  }
}
*/
ResourceCheck check_resource(const ai_pkg::ResourceRequest& request, TrustLevel trust, const CheckPolicy& policy) {
    ResourceCheck check{};
    check.kind = request.kind;
    check.decision = CheckDecision::allow;

    switch (request.kind) {
    case ai_pkg::ResourceKind::cpu_cores:
        check.requested = request.amount;
        check.limit = policy.limits.cpu_cores;
        break;
    case ai_pkg::ResourceKind::ram_mb:
        check.requested = request.amount;
        check.limit = policy.limits.ram_mb;
        break;
    case ai_pkg::ResourceKind::vram_mb:
        check.requested = request.amount;
        check.limit = policy.limits.vram_mb;
        break;
    case ai_pkg::ResourceKind::runtime:
        check.runtime = request.runtime;
        break;
    }

    if (request.kind == ai_pkg::ResourceKind::runtime) {
        const bool allowed = std::find(policy.allowed_runtimes.begin(), policy.allowed_runtimes.end(),
                                       request.runtime) != policy.allowed_runtimes.end();
        if (!allowed) {
            check.decision = CheckDecision::deny;
            add_reason(check.reasons, CheckReasonCode::runtime_not_allowed);
        }
    } else if (check.requested > check.limit) {
        check.decision = CheckDecision::deny;
        add_reason(check.reasons, CheckReasonCode::resource_over_limit);
    }

    /* 信頼状態が blocked なら、資源も全て拒否する */
    if (trust == TrustLevel::blocked) {
        check.decision = CheckDecision::deny;
        add_reason(check.reasons, CheckReasonCode::trust_blocked);
    }
    return check;
}

/*
{
  "責務": {
    "json_quote": "文字列をJSONの文字列リテラルへ escape して囲む"
  },
  "処理": [
    "1: 引用符と反斜線を escape する",
    "2: 制御文字（0x00〜0x1F）は \\u00XX の形にする"
  ],
  "引数": {
    "text": "囲む文字列"
  },
  "戻り値": {
    "quoted": "引用符で囲んだJSON文字列"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
std::string json_quote(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (byte < 0x20U) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(byte));
            out += buffer;
        } else {
            out += c;
        }
    }
    out += '"';
    return out;
}

/*
{
  "責務": {
    "json_reason_array": "理由の一覧を固定名のJSON配列へ変換する"
  },
  "引数": {
    "reasons": "変換する理由の一覧"
  },
  "戻り値": {
    "json": "[\"permission_kind_denied\", ...] の形式の文字列"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
std::string json_reason_array(const std::vector<CheckReasonCode>& reasons) {
    std::string out = "[";
    for (std::size_t i = 0; i < reasons.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += json_quote(check_reason_code_name(reasons[i]));
    }
    out += "]";
    return out;
}

/*
{
  "責務": {
    "json_string_array": "文字列の一覧を JSON 配列へ変換する"
  },
  "引数": {
    "items": "変換する文字列の一覧"
  },
  "戻り値": {
    "json": "[\"a\", \"b\"] の形式の文字列"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
std::string json_string_array(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += json_quote(items[i]);
    }
    out += "]";
    return out;
}

/*
{
  "責務": {
    "append_block_array": "1件1行の JSON 配列を出力へ追記する"
  },
  "処理": [
    "1: 空なら [] と書く",
    "2: 空でなければ、1件ずつ字下げして書き、最後の件の後に閉じ括弧を置く"
  ],
  "引数": {
    "out": "追記先の文字列",
    "key": "キー名",
    "items": "1件ずつのJSON文字列"
  },
  "副作用": {
    "内部状態": "out に追記する"
  }
}
*/
void append_block_array(std::string& out, std::string_view key, const std::vector<std::string>& items) {
    out += "  ";
    out += json_quote(key);
    out += ": [";
    if (items.empty()) {
        out += "]";
        return;
    }
    out += "\n";
    for (std::size_t i = 0; i < items.size(); ++i) {
        out += "    ";
        out += items[i];
        if (i + 1 < items.size()) {
            out += ",";
        }
        out += "\n";
    }
    out += "  ]";
}

/*
{
  "責務": {
    "permission_subject": "権限要求を missing に使う安定した名前へ変換する"
  },
  "処理": [
    "1: 種類の英字名を書き、対象が空でなければ「:」の後に対象を続ける"
  ],
  "引数": {
    "kind": "権限の種類",
    "target": "対象"
  },
  "戻り値": {
    "subject": "例: network:api.example.com、gpu"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
std::string permission_subject(ai_pkg::PermissionKind kind, const std::string& target) {
    std::string subject{permission_kind_key(kind)};
    if (!target.empty()) {
        subject += ":";
        subject += target;
    }
    return subject;
}

/*
{
  "責務": {
    "resource_subject": "資源要求を missing に使う安定した名前へ変換する"
  },
  "処理": [
    "1: runtime は runtime:名前 の形、数量の資源は種類の英字名にする"
  ],
  "引数": {
    "check": "資源要求の判定結果"
  },
  "戻り値": {
    "subject": "例: cpu_cores、runtime:onnxruntime-1.18"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  }
}
*/
std::string resource_subject(const ResourceCheck& check) {
    if (check.kind == ai_pkg::ResourceKind::runtime) {
        return "runtime:" + check.runtime;
    }
    return std::string{resource_key(check.kind)};
}

} /* namespace */

/*
{
  "責務": {
    "check_decision_name": "判定を機械可読の固定名へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する allow / restricted / deny を返す"
  ],
  "引数": {
    "decision": "変換する判定"
  },
  "戻り値": {
    "name": "allow / restricted / deny。未知の値では空文字列"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string_view check_decision_name(CheckDecision decision) noexcept {
    switch (decision) {
    case CheckDecision::allow:
        return "allow";
    case CheckDecision::restricted:
        return "restricted";
    case CheckDecision::deny:
        return "deny";
    }
    return "";
}

/*
{
  "責務": {
    "check_reason_code_name": "判定の理由を機械可読の固定名へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する英字の固定名を返す"
  ],
  "引数": {
    "code": "変換する理由コード"
  },
  "戻り値": {
    "name": "permission_kind_denied 等の固定名。未知の値では空文字列"
  },
  "副作用": {
    "なし": "読み取りのみを行う"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string_view check_reason_code_name(CheckReasonCode code) noexcept {
    switch (code) {
    case CheckReasonCode::permission_kind_denied:
        return "permission_kind_denied";
    case CheckReasonCode::permission_kind_restricted:
        return "permission_kind_restricted";
    case CheckReasonCode::trust_blocked:
        return "trust_blocked";
    case CheckReasonCode::trust_unverified:
        return "trust_unverified";
    case CheckReasonCode::resource_over_limit:
        return "resource_over_limit";
    case CheckReasonCode::runtime_not_allowed:
        return "runtime_not_allowed";
    }
    return "";
}

/*
{
  "責務": {
    "check_package_security": "AI Packageの要求権限・資源を、利用者の方針と信頼状態に照らして判定する"
  },
  "処理": [
    "1: 信頼状態が blocked なら、パッケージ全体を trust_blocked で拒否し、以降の判定も全て拒否とする",
    "2: 権限要求を種類の列挙順・対象の昇順に並べ、プロファイルの判断を allow / restricted / deny に写す",
    "3: 信頼状態が unverified なら、allow を restricted に下げ trust_unverified を付ける",
    "4: 資源要求を種類の順に並べ、数量は上限以下か、実行環境は許可一覧にあるかを判定する",
    "5: 拒否が1件でもあれば deny、制限付きが1件でもあれば restricted、無ければ allow とする",
    "6: allow でない要求の名前を missing に集める"
  ],
  "引数": {
    "requested": "AI Packageが要求する権限と資源（検査済みの manifest の内容）",
    "trust": "パッケージの信頼状態",
    "policy": "利用者の判定方針"
  },
  "戻り値": {
    "result": "判定、権限・資源の判定一覧、不足の一覧"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "文字列や一覧の確保に失敗した場合のみ送出する"
  },
  "補足": [
    "プロファイルに無い権限の種類は deny とする（安全側の既定）",
    "同じ入力には常に同じ結果を返す"
  ]
}
*/
PackageSecurityCheck check_package_security(const ai_pkg::ManifestPermissions& requested, TrustLevel trust,
                                            const CheckPolicy& policy) {
    PackageSecurityCheck result{};
    result.trust = trust;
    result.policy = policy.profile.name;

    if (trust == TrustLevel::blocked) {
        add_reason(result.package_reasons, CheckReasonCode::trust_blocked);
    }

    /* 権限は種類の列挙順・対象の昇順に並べる（安定ソート） */
    std::vector<ai_pkg::PermissionRequest> permissions = requested.permissions;
    std::stable_sort(permissions.begin(), permissions.end(),
                     [](const ai_pkg::PermissionRequest& a, const ai_pkg::PermissionRequest& b) {
                         if (a.kind != b.kind) {
                             return static_cast<int>(a.kind) < static_cast<int>(b.kind);
                         }
                         return a.target < b.target;
                     });
    for (const auto& request : permissions) {
        result.permissions.push_back(check_permission(request, trust, policy.profile));
    }

    /* 資源は種類の列挙順に並べる（安定ソート） */
    std::vector<ai_pkg::ResourceRequest> resources = requested.resources;
    std::stable_sort(resources.begin(), resources.end(),
                     [](const ai_pkg::ResourceRequest& a, const ai_pkg::ResourceRequest& b) {
                         return static_cast<int>(a.kind) < static_cast<int>(b.kind);
                     });
    for (const auto& request : resources) {
        result.resources.push_back(check_resource(request, trust, policy));
    }

    /* 判定の強さの最大を、パッケージ全体の判定とする */
    int strength = 0;
    for (const auto& check : result.permissions) {
        strength = std::max(strength, decision_strength(check.decision));
    }
    for (const auto& check : result.resources) {
        strength = std::max(strength, decision_strength(check.decision));
    }
    if (!result.package_reasons.empty()) {
        strength = decision_strength(CheckDecision::deny);
    }
    result.verdict = strength >= 2   ? CheckDecision::deny
                     : strength == 1 ? CheckDecision::restricted
                                     : CheckDecision::allow;

    /* 許可されなかった要求の名前を集める */
    for (const auto& check : result.permissions) {
        if (check.decision != CheckDecision::allow) {
            result.missing.push_back(permission_subject(check.kind, check.target));
        }
    }
    for (const auto& check : result.resources) {
        if (check.decision != CheckDecision::allow) {
            result.missing.push_back(resource_subject(check));
        }
    }
    return result;
}

/*
{
  "責務": {
    "serialize_package_security_check": "判定結果を機械可読のJSON文字列へ変換する"
  },
  "処理": [
    "1: schema と version を先頭に置き、キーの順序を固定する",
    "2: 権限・資源の一覧を、判定の並びどおりに1件1行で書く",
    "3: 文字列は JSON の規則どおりに escape する"
  ],
  "引数": {
    "result": "直列化する判定結果"
  },
  "戻り値": {
    "json": "kadoka.model_hub_package_security_check の version 1 形式の文字列"
  },
  "副作用": {
    "なし": "表示や外部状態へ書き出さない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
std::string serialize_package_security_check(const PackageSecurityCheck& result) {
    std::vector<std::string> permission_lines;
    for (const auto& check : result.permissions) {
        std::string line = "{\"kind\": ";
        line += json_quote(permission_kind_key(check.kind));
        line += ", \"target\": " + json_quote(check.target);
        line += ", \"decision\": " + json_quote(check_decision_name(check.decision));
        line += ", \"reasons\": " + json_reason_array(check.reasons) + "}";
        permission_lines.push_back(line);
    }

    std::vector<std::string> resource_lines;
    for (const auto& check : result.resources) {
        std::string line = "{\"kind\": " + json_quote(resource_key(check.kind));
        if (check.kind == ai_pkg::ResourceKind::runtime) {
            line += ", \"runtime\": " + json_quote(check.runtime);
        } else {
            line += ", \"requested\": " + std::to_string(check.requested);
            line += ", \"limit\": " + std::to_string(check.limit);
        }
        line += ", \"decision\": " + json_quote(check_decision_name(check.decision));
        line += ", \"reasons\": " + json_reason_array(check.reasons) + "}";
        resource_lines.push_back(line);
    }

    std::string out = "{\n";
    out += "  \"schema\": " + json_quote(kPackageSecurityCheckSchema) + ",\n";
    out += "  \"version\": " + std::to_string(kPackageSecurityCheckVersion) + ",\n";
    out += "  \"policy\": " + json_quote(result.policy) + ",\n";
    out += "  \"trust_level\": " + json_quote(trust_level_name(result.trust)) + ",\n";
    out += "  \"verdict\": " + json_quote(check_decision_name(result.verdict)) + ",\n";
    out += "  \"package_reasons\": " + json_reason_array(result.package_reasons) + ",\n";
    append_block_array(out, "permissions", permission_lines);
    out += ",\n";
    append_block_array(out, "resources", resource_lines);
    out += ",\n";
    out += "  \"missing\": " + json_string_array(result.missing) + "\n";
    out += "}";
    return out;
}

} /* namespace kadoka::model_registry */
