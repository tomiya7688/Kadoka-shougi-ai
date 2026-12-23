#include "kadoka/model_registry/model_hub_security_checker.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::model_registry {

using kadoka::shogi::ai_package::permission_kind_name;
using kadoka::shogi::ai_package::resource_kind_name;
using kadoka::shogi::ai_package::ResourceKind;

namespace {

/*
{
  "責務": {
    "kAllPermissionKinds": "権限の種類を定義順に並べた一覧を保持する"
  },
  "補足": [
    "不足権限の列挙を定義順にそろえるために使う"
  ]
}
*/
constexpr std::array<PermissionKind, 6> kAllPermissionKinds{
    PermissionKind::network,        PermissionKind::filesystem,  PermissionKind::child_process,
    PermissionKind::native_library, PermissionKind::environment, PermissionKind::gpu,
};

/*
{
  "責務": {
    "verdict_severity": "判定の厳しさを順位（allow < restricted < deny）で返す"
  },
  "引数": {
    "verdict": "順位を求める判定"
  },
  "戻り値": {
    "severity": "厳しさの順位。大きいほど厳しい"
  }
}
*/
int verdict_severity(CheckVerdict verdict) noexcept {
    switch (verdict) {
    case CheckVerdict::allow:
        return 0;
    case CheckVerdict::restricted:
        return 1;
    case CheckVerdict::deny:
        return 2;
    }
    return 2;
}

/*
{
  "責務": {
    "decision_to_verdict": "方針の判断を、信頼状態を考慮しない判定へ対応付ける"
  },
  "処理": [
    "1: allow は allow とする",
    "2: ask は restricted とし、利用者の確認を必要とする",
    "3: deny は deny とする"
  ],
  "引数": {
    "decision": "方針の判断"
  },
  "戻り値": {
    "verdict": "対応する判定"
  }
}
*/
CheckVerdict decision_to_verdict(ProfileDecision decision) noexcept {
    switch (decision) {
    case ProfileDecision::allow:
        return CheckVerdict::allow;
    case ProfileDecision::ask:
        return CheckVerdict::restricted;
    case ProfileDecision::deny:
        return CheckVerdict::deny;
    }
    return CheckVerdict::deny;
}

/*
{
  "責務": {
    "decision_reason": "方針の判断から、信頼状態を考慮しない理由を決める"
  },
  "引数": {
    "decision": "方針の判断"
  },
  "戻り値": {
    "reason": "allow なら granted、ask なら profile_requires_confirmation、deny なら profile_denied"
  }
}
*/
SecurityReasonCode decision_reason(ProfileDecision decision) noexcept {
    switch (decision) {
    case ProfileDecision::allow:
        return SecurityReasonCode::granted;
    case ProfileDecision::ask:
        return SecurityReasonCode::profile_requires_confirmation;
    case ProfileDecision::deny:
        return SecurityReasonCode::profile_denied;
    }
    return SecurityReasonCode::profile_denied;
}

/*
{
  "責務": {
    "json_escape": "文字列をJSONの文字列として安全な形へ escape する"
  },
  "処理": [
    "1: 二重引用符と反斜線を escape する",
    "2: 制御文字は \\u00XX の形へ変換する",
    "3: それ以外のバイト（UTF-8 の多バイト文字を含む）はそのまま残す"
  ],
  "引数": {
    "text": "escape する文字列"
  },
  "戻り値": {
    "escaped": "二重引用符を含まない escape 済みの文字列（前後の引用符は付けない）"
  }
}
*/
std::string json_escape(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        if (ch == '"') {
            escaped += "\\\"";
        } else if (ch == '\\') {
            escaped += "\\\\";
        } else if (byte < 0x20U) {
            std::array<char, 8> buffer{};
            std::snprintf(buffer.data(), buffer.size(), "\\u%04x", static_cast<unsigned int>(byte));
            escaped += buffer.data();
        } else {
            escaped += ch;
        }
    }
    return escaped;
}

/*
{
  "責務": {
    "quoted": "escape 済みの文字列を前後の引用符つきで返す"
  },
  "引数": {
    "text": "引用符で囲む文字列"
  },
  "戻り値": {
    "json": "JSON の文字列リテラル"
  }
}
*/
std::string quoted(std::string_view text) {
    return "\"" + json_escape(text) + "\"";
}

} // namespace

/*
{
  "責務": {
    "check_verdict_name": "判定をJSONに書く固定の名前へ変換する"
  },
  "処理": [
    "1: allow / restricted / deny の固定名を返す",
    "2: 未知の値は空文字列を返す"
  ],
  "引数": {
    "verdict": "変換する判定"
  },
  "戻り値": {
    "name": "固定名。未知の値では空文字列"
  }
}
*/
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
    "security_reason_code_name": "理由の種類をJSONに書く固定の名前へ変換する"
  },
  "処理": [
    "1: 各理由の固定名を返す",
    "2: 未知の値は空文字列を返す"
  ],
  "引数": {
    "reason": "変換する理由の種類"
  },
  "戻り値": {
    "name": "固定名。未知の値では空文字列"
  }
}
*/
std::string_view security_reason_code_name(SecurityReasonCode reason) noexcept {
    switch (reason) {
    case SecurityReasonCode::granted:
        return "granted";
    case SecurityReasonCode::profile_requires_confirmation:
        return "profile_requires_confirmation";
    case SecurityReasonCode::profile_denied:
        return "profile_denied";
    case SecurityReasonCode::unverified_downgraded:
        return "unverified_downgraded";
    case SecurityReasonCode::blocked_package:
        return "blocked_package";
    case SecurityReasonCode::resource_exceeds_limit:
        return "resource_exceeds_limit";
    case SecurityReasonCode::runtime_unavailable:
        return "runtime_unavailable";
    }
    return "";
}

/*
{
  "責務": {
    "check_security": "AI Packageの要求権限と資源を、信頼状態・方針・利用可能資源に照らして判定する"
  },
  "処理": [
    "1: 方針名で SecurityProfileStore から方針を取り出す（未登録なら SecurityProfileError）",
    "2: 権限要求ごとに、上書きを優先して方針の判断を決める。方針に無い権限は deny とする",
    "3: 判断が allow なら許可、ask なら restricted、deny なら拒否とする",
    "4: 信頼状態が unverified なら allow を restricted へ格下げする（#24 の既定値）",
    "5: 信頼状態が blocked なら全要求を拒否する（#24 の既定値）",
    "6: 資源要求を利用可能量と実行環境名に照らし、超過や未提供を拒否する",
    "7: 個別判定の最も厳しいものを全体判定とし、許可されなかった権限を定義順に列挙する"
  ],
  "引数": {
    "request": "判定の入力",
    "store": "方針を保持する SecurityProfileStore"
  },
  "戻り値": {
    "result": "全体判定、個別判定、不足権限の一覧"
  },
  "副作用": {
    "内部状態": "なし。request と store を読むだけで、どちらも変更しない"
  },
  "エラー": {
    "SecurityProfileError": "方針名が未登録の場合（code は unknown_profile）"
  },
  "補足": [
    "学習は行わない。方針と入力が同じなら、常に同じ結果を返す",
    "格下げと blocked の扱いは #24 で仕様が未確定のため、安全側の既定値として置く"
  ]
}
*/
SecurityCheckResult check_security(const SecurityCheckRequest& request, const SecurityProfileStore& store) {
    const SecurityProfile profile = store.get_profile(request.profile_name);
    const bool blocked = request.trust == TrustLevel::blocked;
    const bool unverified = request.trust == TrustLevel::unverified;

    SecurityCheckResult result;
    result.profile_name = profile.name;
    result.trust = request.trust;

    // 権限要求ごとの判定（入力と同じ順）
    for (const auto& requested : request.requested.permissions) {
        PermissionVerdict verdict;
        verdict.kind = requested.kind;
        verdict.target = requested.target;

        // 上書きを優先し、方針に無い権限は deny とする（安全側）
        ProfileDecision decision = ProfileDecision::deny;
        if (const auto override_it = request.overrides.find(requested.kind); override_it != request.overrides.end()) {
            decision = override_it->second;
        } else if (const auto profile_it = profile.decisions.find(requested.kind);
                   profile_it != profile.decisions.end()) {
            decision = profile_it->second;
        }
        verdict.decision = decision;
        verdict.verdict = decision_to_verdict(decision);
        verdict.reason = decision_reason(decision);

        // 未検証は許可を制限付きへ格下げする（#24 の既定値）
        if (unverified && verdict.verdict == CheckVerdict::allow) {
            verdict.verdict = CheckVerdict::restricted;
            verdict.reason = SecurityReasonCode::unverified_downgraded;
        }
        // blocked は方針に関係なく全要求を拒否する（#24 の既定値）
        if (blocked) {
            verdict.verdict = CheckVerdict::deny;
            verdict.reason = SecurityReasonCode::blocked_package;
        }
        result.permissions.push_back(std::move(verdict));
    }

    // 資源要求ごとの判定（入力と同じ順）
    for (const auto& requested : request.requested.resources) {
        ResourceVerdict verdict;
        verdict.kind = requested.kind;
        verdict.runtime = requested.runtime;
        verdict.verdict = CheckVerdict::allow;
        verdict.reason = SecurityReasonCode::granted;

        if (requested.kind == ResourceKind::runtime) {
            // 実行環境名は利用可能な一覧に含まれる必要がある
            const bool available_runtime = std::find(request.capacity.runtimes.begin(), request.capacity.runtimes.end(),
                                                     requested.runtime) != request.capacity.runtimes.end();
            if (!available_runtime) {
                verdict.verdict = CheckVerdict::deny;
                verdict.reason = SecurityReasonCode::runtime_unavailable;
            }
        } else {
            // 数量資源は利用可能量を超えてはならない
            verdict.requested_amount = requested.amount;
            switch (requested.kind) {
            case ResourceKind::cpu_cores:
                verdict.available_amount = request.capacity.cpu_cores;
                break;
            case ResourceKind::ram_mb:
                verdict.available_amount = request.capacity.ram_mb;
                break;
            case ResourceKind::vram_mb:
                verdict.available_amount = request.capacity.vram_mb;
                break;
            case ResourceKind::runtime:
                break;
            }
            if (requested.amount > verdict.available_amount) {
                verdict.verdict = CheckVerdict::deny;
                verdict.reason = SecurityReasonCode::resource_exceeds_limit;
            }
        }
        // blocked は資源要求も拒否する（#24 の既定値）
        if (blocked) {
            verdict.verdict = CheckVerdict::deny;
            verdict.reason = SecurityReasonCode::blocked_package;
        }
        result.resources.push_back(std::move(verdict));
    }

    // 全体判定は個別判定の最も厳しいものとし、要求が無ければ許可とする
    result.overall = CheckVerdict::allow;
    for (const auto& verdict : result.permissions) {
        if (verdict_severity(verdict.verdict) > verdict_severity(result.overall))
            result.overall = verdict.verdict;
    }
    for (const auto& verdict : result.resources) {
        if (verdict_severity(verdict.verdict) > verdict_severity(result.overall))
            result.overall = verdict.verdict;
    }

    // 許可されなかった権限を定義順に重複なしで列挙する
    for (const auto kind : kAllPermissionKinds) {
        const bool not_granted =
            std::any_of(result.permissions.begin(), result.permissions.end(), [kind](const PermissionVerdict& verdict) {
                return verdict.kind == kind && verdict.verdict != CheckVerdict::allow;
            });
        if (not_granted)
            result.not_granted_permissions.push_back(kind);
    }
    return result;
}

/*
{
  "責務": {
    "serialize_security_check_result": "判定結果を機械可読な決定的JSON文字列へ直列化する"
  },
  "処理": [
    "1: schema と version を先頭に書く",
    "2: 方針名、信頼状態、全体判定、権限の判定、資源の判定、不足権限の順に書く",
    "3: 文字列は JSON の規則に従って escape する"
  ],
  "引数": {
    "result": "直列化する判定結果"
  },
  "戻り値": {
    "json": "2 個の空白で字下げした JSON 文字列"
  },
  "補足": [
    "同じ結果からは常に同じ文字列を作る"
  ]
}
*/
std::string serialize_security_check_result(const SecurityCheckResult& result) {
    std::string out;
    out += "{\n";
    out += "  \"schema\": " + quoted(kSecurityCheckSchema) + ",\n";
    out += "  \"version\": " + std::to_string(kSecurityCheckVersion) + ",\n";
    out += "  \"profile\": " + quoted(result.profile_name) + ",\n";
    out += "  \"trust\": " + quoted(trust_level_name(result.trust)) + ",\n";
    out += "  \"overall\": " + quoted(check_verdict_name(result.overall)) + ",\n";

    out += "  \"permissions\": [";
    for (std::size_t i = 0; i < result.permissions.size(); ++i) {
        const auto& item = result.permissions[i];
        out += (i == 0 ? "\n" : ",\n");
        out += "    {\n";
        out += "      \"kind\": " + quoted(permission_kind_name(item.kind)) + ",\n";
        out += "      \"target\": " + quoted(item.target) + ",\n";
        out += "      \"decision\": " + quoted(decision_name(item.decision)) + ",\n";
        out += "      \"verdict\": " + quoted(check_verdict_name(item.verdict)) + ",\n";
        out += "      \"reason\": " + quoted(security_reason_code_name(item.reason)) + "\n";
        out += "    }";
    }
    out += result.permissions.empty() ? "],\n" : "\n  ],\n";

    out += "  \"resources\": [";
    for (std::size_t i = 0; i < result.resources.size(); ++i) {
        const auto& item = result.resources[i];
        out += (i == 0 ? "\n" : ",\n");
        out += "    {\n";
        out += "      \"kind\": " + quoted(resource_kind_name(item.kind)) + ",\n";
        out += "      \"requested\": " + std::to_string(item.requested_amount) + ",\n";
        out += "      \"available\": " + std::to_string(item.available_amount) + ",\n";
        out += "      \"runtime\": " + quoted(item.runtime) + ",\n";
        out += "      \"verdict\": " + quoted(check_verdict_name(item.verdict)) + ",\n";
        out += "      \"reason\": " + quoted(security_reason_code_name(item.reason)) + "\n";
        out += "    }";
    }
    out += result.resources.empty() ? "],\n" : "\n  ],\n";

    out += "  \"not_granted_permissions\": [";
    for (std::size_t i = 0; i < result.not_granted_permissions.size(); ++i) {
        if (i != 0)
            out += ", ";
        out += quoted(permission_kind_name(result.not_granted_permissions[i]));
    }
    out += "]\n";
    out += "}\n";
    return out;
}

} // namespace kadoka::model_registry
