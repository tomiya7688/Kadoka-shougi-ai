#include "kadoka/model_registry/model_hub_package_detail.hpp"

#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace kadoka::model_registry;
namespace ai_pkg = kadoka::shogi::ai_package;

namespace {

int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "expect": "条件を1件の検証として数え、失敗を行番号付きで報告する"
  },
  "処理": [
    "1: 検証件数を増やす",
    "2: 条件が偽なら失敗件数を増やし、式と行番号を標準エラーへ出す"
  ],
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void expect(bool condition, const char* text, int line) {
    ++g_assertions;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << text << "\n";
    }
}

#define EXPECT(condition) expect((condition), #condition, __LINE__)

/*
{
  "責務": {
    "valid_hash": "テスト用の正しい形式のSHA-256文字列を作る"
  },
  "引数": {
    "c": "64桁を埋める16進小文字1文字"
  },
  "戻り値": {
    "hash": "64桁の文字列"
  }
}
*/
std::string valid_hash(char c) {
    return std::string(64, c);
}

/*
{
  "責務": {
    "make_profile": "網のホストとGPU、資源上限、実行環境を許可する利用者の方針を作る"
  },
  "処理": [
    "1: 権限の種類と対象の許可を並べる",
    "2: 上限と実行環境を設定する"
  ],
  "戻り値": {
    "profile": "テスト用の許可方針"
  }
}
*/
UserSecurityProfile make_profile() {
    UserSecurityProfile profile;
    profile.allowed_kinds = {ai_pkg::PermissionKind::network, ai_pkg::PermissionKind::gpu};
    profile.allowed_targets = {
        PermissionGrant{ai_pkg::PermissionKind::network, "api.example.com"},
        PermissionGrant{ai_pkg::PermissionKind::gpu, ""},
    };
    profile.limits = ResourceLimits{4, 4096, 8192};
    profile.allowed_runtimes = {"onnxruntime"};
    return profile;
}

/*
{
  "責務": {
    "make_manifest": "権限と資源を宣言するmanifestを作る"
  },
  "処理": [
    "1: 網とGPUの権限を理由つきで並べる",
    "2: CPU・RAM・VRAM・実行環境の要求を並べる"
  ],
  "引数": {
    "cpu": "CPUコア数",
    "ram": "メモリMiB",
    "vram": "GPUメモリMiB"
  },
  "戻り値": {
    "manifest": "テスト用のmanifest"
  }
}
*/
ai_pkg::ManifestPermissions make_manifest(std::uint64_t cpu, std::uint64_t ram, std::uint64_t vram) {
    ai_pkg::ManifestPermissions manifest;
    manifest.permissions = {
        ai_pkg::PermissionRequest{ai_pkg::PermissionKind::network, "api.example.com", "モデルの更新を確認するため"},
        ai_pkg::PermissionRequest{ai_pkg::PermissionKind::gpu, "", "推論をGPUで実行するため"},
    };
    manifest.resources = {
        ai_pkg::ResourceRequest{ai_pkg::ResourceKind::cpu_cores, cpu, "", "前処理のスレッドのため"},
        ai_pkg::ResourceRequest{ai_pkg::ResourceKind::ram_mb, ram, "", "盤面の履歴を保持するため"},
        ai_pkg::ResourceRequest{ai_pkg::ResourceKind::vram_mb, vram, "", "重みを載せるため"},
        ai_pkg::ResourceRequest{ai_pkg::ResourceKind::runtime, 0, "onnxruntime", "推論の実行環境のため"},
    };
    return manifest;
}

/*
{
  "責務": {
    "make_record": "検査を通るパッケージ記録を作る"
  },
  "処理": [
    "1: 識別情報と既定の宣言を設定する",
    "2: 署名の記録は引数のものを使う"
  ],
  "引数": {
    "signature": "署名の記録（無ければ空）"
  },
  "戻り値": {
    "record": "テスト用のパッケージ記録"
  }
}
*/
PackageRecord make_record(std::optional<SignatureEvidence> signature) {
    PackageRecord record;
    record.package_id = "kadoka.model.alpha";
    record.package_version = "1.2.0";
    record.content_sha256 = valid_hash('a');
    record.manifest = make_manifest(2, 1024, 4096);
    record.signature = std::move(signature);
    return record;
}

/*
{
  "責務": {
    "make_machine": "利用者が申告する機器情報を作る"
  },
  "戻り値": {
    "machine": "CPU 4コア、RAM 8192MiB、VRAM 8192MiB、onnxruntime を持つ機器"
  }
}
*/
MachineSpec make_machine() {
    MachineSpec machine;
    machine.limits = ResourceLimits{4, 8192, 8192};
    machine.runtimes = {"onnxruntime"};
    return machine;
}

/*
{
  "責務": {
    "make_error_finding": "エラーの整合性指摘を作る"
  },
  "戻り値": {
    "finding": "HashMismatch の Error 指摘"
  }
}
*/
ai_pkg::IntegrityFinding make_error_finding() {
    return ai_pkg::IntegrityFinding{ai_pkg::IntegrityFindingCode::HashMismatch, ai_pkg::IntegritySeverity::Error,
                                    "model.bin", "配布物のハッシュが宣言と一致しません"};
}

/*
{
  "責務": {
    "make_warning_finding": "警告の整合性指摘を作る"
  },
  "戻り値": {
    "finding": "UndeclaredFile の Warning 指摘"
  }
}
*/
ai_pkg::IntegrityFinding make_warning_finding() {
    return ai_pkg::IntegrityFinding{ai_pkg::IntegrityFindingCode::UndeclaredFile, ai_pkg::IntegritySeverity::Warning,
                                    "notes.txt", "マニフェストに宣言されていないファイルです"};
}

/*
{
  "責務": {
    "contains_text": "テキストに部分文字列が含まれるかを返す"
  },
  "処理": [
    "1: find で部分文字列を探す"
  ],
  "引数": {
    "text": "検索対象",
    "part": "探す文字列"
  },
  "戻り値": {
    "found": "含まれていればtrue"
  }
}
*/
bool contains_text(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

} // namespace

int main() {
    // 署名の状態の分類（4状態と記録なし、署名者IDの欠落）
    {
        EXPECT(classify_signature(std::nullopt) == SignatureStatus::missing);
        EXPECT(classify_signature(SignatureEvidence{"signer:lab", SignatureVerification::valid, true}) ==
               SignatureStatus::verified);
        EXPECT(classify_signature(SignatureEvidence{"signer:other", SignatureVerification::valid, false}) ==
               SignatureStatus::untrusted);
        EXPECT(classify_signature(SignatureEvidence{"signer:lab", SignatureVerification::invalid, true}) ==
               SignatureStatus::invalid);
        EXPECT(classify_signature(SignatureEvidence{"", SignatureVerification::valid, true}) ==
               SignatureStatus::invalid);
    }

    // 署名の日本語ラベル
    {
        EXPECT(signature_status_label(SignatureStatus::verified) == "署名検証済み");
        EXPECT(signature_status_label(SignatureStatus::untrusted) == "署名者が未信頼");
        EXPECT(signature_status_label(SignatureStatus::missing) == "署名なし");
        EXPECT(signature_status_label(SignatureStatus::invalid) == "署名が無効");
    }

    // SHA-256 の形式判定
    {
        EXPECT(is_well_formed_sha256(valid_hash('b')));
        EXPECT(!is_well_formed_sha256(std::string(64, 'B'))); // 大文字は不可
        EXPECT(!is_well_formed_sha256(std::string(63, 'a'))); // 短い
        EXPECT(!is_well_formed_sha256(std::string(64, 'g'))); // 16進以外
    }

    // 資源の判定ラベル
    {
        EXPECT(resource_fit_label(ResourceFit::fits) == "上限内");
        EXPECT(resource_fit_label(ResourceFit::exceeds) == "上限超過");
    }

    // 識別情報と判定（許可）
    const PackageDetailView allowed_view =
        build_package_detail(make_record(SignatureEvidence{"signer:lab", SignatureVerification::valid, true}),
                             make_profile(), make_machine());
    {
        EXPECT(allowed_view.identity.package_id == "kadoka.model.alpha");
        EXPECT(allowed_view.identity.package_version == "1.2.0");
        EXPECT(allowed_view.identity.content_sha256 == valid_hash('a'));
        EXPECT(allowed_view.identity.hash_well_formed);
        EXPECT(allowed_view.security.decision.allowed);
        EXPECT(allowed_view.security.decision.denials.empty());
    }

    // 権限の表示（理由と許可の有無）
    {
        EXPECT(allowed_view.security.permissions.size() == 2);
        EXPECT(allowed_view.security.permissions[0].reason == "モデルの更新を確認するため");
        EXPECT(allowed_view.security.permissions[0].allowed);
        EXPECT(allowed_view.security.permissions[1].allowed);
    }

    // 資源の比較（申告内の固定順、全4行）
    {
        EXPECT(allowed_view.resources.size() == 4);
        EXPECT(allowed_view.resources[0].kind == ai_pkg::ResourceKind::cpu_cores);
        EXPECT(allowed_view.resources[3].kind == ai_pkg::ResourceKind::runtime);
        EXPECT(allowed_view.resources[0].fit == ResourceFit::fits);
        EXPECT(allowed_view.resources[1].fit == ResourceFit::fits);
        EXPECT(allowed_view.resources[3].fit == ResourceFit::fits);
        EXPECT(allowed_view.machine_stated);
    }

    // 上限超過と申告なし
    {
        MachineSpec small = make_machine();
        small.limits.ram_mb = 512;
        small.runtimes = {};
        const PackageDetailView view = build_package_detail(make_record(std::nullopt), make_profile(), small);
        EXPECT(view.resources[1].fit == ResourceFit::exceeds);
        EXPECT(view.resources[3].fit == ResourceFit::exceeds);
        EXPECT(view.resources[0].fit == ResourceFit::fits);
    }
    {
        const PackageDetailView view = build_package_detail(make_record(std::nullopt), make_profile(), std::nullopt);
        EXPECT(!view.machine_stated);
        EXPECT(view.resources[0].fit == ResourceFit::unknown);
        EXPECT(!view.resources[0].machine_amount.has_value());
        EXPECT(view.resources[3].fit == ResourceFit::unknown);
    }

    // 要求0の資源は、申告の有無にかかわらず要求なし
    {
        PackageRecord record = make_record(std::nullopt);
        record.manifest = make_manifest(0, 0, 0);
        record.manifest.resources.pop_back(); // runtime の要求を外す
        const PackageDetailView view = build_package_detail(record, make_profile(), make_machine());
        EXPECT(view.resources[0].fit == ResourceFit::not_required);
        EXPECT(view.resources[2].fit == ResourceFit::not_required);
        EXPECT(view.resources[3].fit == ResourceFit::not_required);
    }

    // 実行環境の判定（申告に無い環境は上限超過）
    {
        PackageRecord record = make_record(std::nullopt);
        record.manifest.resources.back().runtime = "tensorrt";
        const PackageDetailView view = build_package_detail(record, make_profile(), make_machine());
        EXPECT(view.resources[3].required_runtime == "tensorrt");
        EXPECT(view.resources[3].fit == ResourceFit::exceeds);
    }

    // 署名の表示（記録あり・未信頼・無効・なし）
    {
        EXPECT(allowed_view.signature.status == SignatureStatus::verified);
        EXPECT(allowed_view.signature.signer_id == "signer:lab");
        EXPECT(allowed_view.signature.status_label == "署名検証済み");
        const PackageDetailView none = build_package_detail(make_record(std::nullopt), make_profile(), std::nullopt);
        EXPECT(none.signature.status == SignatureStatus::missing);
        EXPECT(none.signature.signer_id.empty());
        const PackageDetailView bad =
            build_package_detail(make_record(SignatureEvidence{"signer:lab", SignatureVerification::invalid, true}),
                                 make_profile(), std::nullopt);
        EXPECT(bad.signature.status == SignatureStatus::invalid);
        EXPECT(bad.signature.status_label == "署名が無効");
    }

    // 拒否状態の表示（整合性のErrorを拒否理由にする）
    {
        ai_pkg::IntegrityReport integrity;
        integrity.findings = {make_error_finding(), make_warning_finding()};
        PackageRecord record = make_record(std::nullopt);
        record.integrity = integrity;
        const PackageDetailView view = build_package_detail(record, make_profile(), make_machine());
        EXPECT(!view.security.decision.allowed);
        EXPECT(view.security.decision.denials.size() == 1);
        EXPECT(view.security.decision.denials[0].code == DenialCode::integrity_error);
        EXPECT(view.security.warnings.size() == 1);

        const std::string text = format_package_detail(view);
        EXPECT(contains_text(text, "結果: 拒否"));
        EXPECT(contains_text(text, "[integrity_error]"));
        EXPECT(contains_text(text, "model.bin"));
        EXPECT(contains_text(text, "UndeclaredFile"));
    }

    // 不許可の権限は不許可と表示する（対象が一覧に無い）
    {
        UserSecurityProfile profile = make_profile();
        profile.allowed_targets.clear();
        const PackageDetailView view = build_package_detail(make_record(std::nullopt), profile, make_machine());
        EXPECT(!view.security.permissions[0].allowed);
        EXPECT(contains_text(format_package_detail(view), "不許可"));
    }

    // 整形テキストの見出しと決定性
    {
        const std::string text = format_package_detail(allowed_view);
        EXPECT(contains_text(text, "■ 識別情報"));
        EXPECT(contains_text(text, "■ 判定"));
        EXPECT(contains_text(text, "■ 要求する権限"));
        EXPECT(contains_text(text, "■ 署名"));
        EXPECT(contains_text(text, "■ 計算資源"));
        EXPECT(contains_text(text, "署名検証済み"));
        EXPECT(text == format_package_detail(allowed_view));
    }

    // 未入力の機器情報と上限超過の文言
    {
        const PackageDetailView view = build_package_detail(make_record(std::nullopt), make_profile(), std::nullopt);
        EXPECT(contains_text(format_package_detail(view), "未入力"));
        MachineSpec small = make_machine();
        small.limits.vram_mb = 1;
        const PackageDetailView over = build_package_detail(make_record(std::nullopt), make_profile(), small);
        EXPECT(contains_text(format_package_detail(over), "上限超過"));
    }

    // 形式不正なハッシュの注記
    {
        PackageRecord record = make_record(std::nullopt);
        record.content_sha256 = "abc";
        const PackageDetailView view = build_package_detail(record, make_profile(), std::nullopt);
        EXPECT(!view.identity.hash_well_formed);
        EXPECT(contains_text(format_package_detail(view), "ハッシュの形式が不正"));
    }

    // 署名の状態は判定を変えない（表示のみ）。
    // invalid の署名があっても、署名なしと同じ判定になり、署名は表示だけに出る。
    {
        const PackageDetailView unsigned_view =
            build_package_detail(make_record(std::nullopt), make_profile(), make_machine());
        const PackageDetailView invalid_view =
            build_package_detail(make_record(SignatureEvidence{"signer:other", SignatureVerification::invalid, false}),
                                 make_profile(), make_machine());
        EXPECT(invalid_view.signature.status == SignatureStatus::invalid);
        EXPECT(invalid_view.security.decision.allowed);
        EXPECT(invalid_view.security.decision.allowed == unsigned_view.security.decision.allowed);
        EXPECT(invalid_view.security.decision.denials.size() == unsigned_view.security.decision.denials.size());
        const std::string text = format_package_detail(invalid_view);
        EXPECT(contains_text(text, "結果: 許可"));
        EXPECT(contains_text(text, "署名が無効"));
    }

    // 拒否の判定は、署名が invalid でも覆らない（拒否理由は整合性のまま）
    {
        ai_pkg::IntegrityReport integrity;
        integrity.findings = {make_error_finding()};
        PackageRecord valid_signed = make_record(SignatureEvidence{"signer:lab", SignatureVerification::valid, true});
        valid_signed.integrity = integrity;
        PackageRecord invalid_signed =
            make_record(SignatureEvidence{"signer:other", SignatureVerification::invalid, false});
        invalid_signed.integrity = integrity;
        const PackageDetailView valid_view = build_package_detail(valid_signed, make_profile(), make_machine());
        const PackageDetailView invalid_view = build_package_detail(invalid_signed, make_profile(), make_machine());
        EXPECT(!invalid_view.security.decision.allowed);
        EXPECT(invalid_view.security.decision.allowed == valid_view.security.decision.allowed);
        EXPECT(invalid_view.security.decision.denials.size() == 1);
        EXPECT(invalid_view.security.decision.denials[0].code == DenialCode::integrity_error);
        EXPECT(contains_text(format_package_detail(invalid_view), "結果: 拒否"));
    }

    // 同じ入力からは同じ view が得られる
    {
        const PackageDetailView again =
            build_package_detail(make_record(SignatureEvidence{"signer:lab", SignatureVerification::valid, true}),
                                 make_profile(), make_machine());
        EXPECT(format_package_detail(again) == format_package_detail(allowed_view));
    }

    {
        ai_pkg::ManifestPermissions none;
        EXPECT(recommend_security_profile(none).name == "strict");

        EXPECT(recommend_security_profile(make_manifest(0, 0, 0)).name == "standard");

        ai_pkg::ManifestPermissions gpu_only;
        gpu_only.permissions = {ai_pkg::PermissionRequest{ai_pkg::PermissionKind::gpu, "", "推論をGPUで行うため"}};
        EXPECT(recommend_security_profile(gpu_only).name == "strict");

        ai_pkg::ManifestPermissions child;
        child.permissions = {
            ai_pkg::PermissionRequest{ai_pkg::PermissionKind::child_process, "tool", "補助プログラムを起動するため"}};
        const RecommendedProfile child_rec = recommend_security_profile(child);
        EXPECT(child_rec.name == "permissive");
        EXPECT(!child_rec.reason.empty());

        const PackageDetailView view = build_package_detail(make_record(std::nullopt), make_profile(), make_machine());
        EXPECT(view.recommended.name == "standard");
        const std::string text = format_package_detail(view);
        EXPECT(contains_text(text, "■ 推奨プロファイル"));
        EXPECT(contains_text(text, "- 推奨: standard"));

        ai_pkg::IntegrityReport integrity;
        integrity.findings = {make_error_finding()};
        PackageRecord denied_record = make_record(std::nullopt);
        denied_record.integrity = integrity;
        const PackageDetailView denied_view = build_package_detail(denied_record, make_profile(), std::nullopt);
        EXPECT(!denied_view.security.decision.allowed);
        EXPECT(denied_view.recommended.name == "standard");
        EXPECT(contains_text(format_package_detail(denied_view), "- 推奨: standard"));
    }

    // 信頼状態: 一致・登録なし・別の版・ハッシュ不一致・ブロックの拒否表示
    {
        const auto view_with = [](TrustLevel level, const std::string& version, char hash) {
            PackageRecord record = make_record(std::nullopt);
            record.trust = TrustRecord{record.package_id, version, valid_hash(hash), level,
                                       "pub:x",           "sig:x", "テスト用の理由", "2026-12-01T00:00:00Z"};
            return build_package_detail(record, make_profile(), make_machine());
        };

        const PackageDetailView official = view_with(TrustLevel::official, "1.2.0", 'a');
        EXPECT(official.trust.match == TrustMatch::matched);
        EXPECT(official.trust.level == TrustLevel::official);
        EXPECT(official.trust.level_label == "公式");
        EXPECT(official.hash.status == HashStatus::no_mismatch);
        EXPECT(official.install_allowed);
        EXPECT(contains_text(format_package_detail(official), "- 信頼状態: 公式"));

        const PackageDetailView none = build_package_detail(make_record(std::nullopt), make_profile(), std::nullopt);
        EXPECT(none.trust.match == TrustMatch::unregistered);
        EXPECT(none.trust.level == TrustLevel::unverified);
        EXPECT(none.install_allowed);

        const PackageDetailView other = view_with(TrustLevel::blocked, "9.9.9", 'a');
        EXPECT(other.trust.match == TrustMatch::other_package);
        EXPECT(other.trust.level == TrustLevel::unverified);
        EXPECT(other.trust.reason.empty());
        EXPECT(other.install_allowed);

        const PackageDetailView changed = view_with(TrustLevel::verified, "1.2.0", 'b');
        EXPECT(changed.trust.match == TrustMatch::hash_mismatch);
        EXPECT(changed.trust.level == TrustLevel::unverified);
        EXPECT(changed.hash.status == HashStatus::trust_mismatch);

        EXPECT(!view_with(TrustLevel::blocked, "1.2.0", 'b').install_allowed);

        const PackageDetailView blocked = view_with(TrustLevel::blocked, "1.2.0", 'a');
        EXPECT(!blocked.install_allowed);
        EXPECT(blocked.security.decision.allowed); // #64 の判定は変えない
        const std::string text = format_package_detail(blocked);
        EXPECT(contains_text(text, "結果: 拒否"));
        EXPECT(!contains_text(text, "結果: 許可"));
        EXPECT(contains_text(text, "[trust_blocked]"));
        EXPECT(contains_text(text, "テスト用の理由"));
        EXPECT(contains_text(text, "■ セキュリティ"));
    }

    // ハッシュの状態: 配布物の不一致と形式不正。整合性のErrorでは install_allowed も false
    {
        PackageRecord record = make_record(std::nullopt);
        record.integrity.findings = {make_error_finding()};
        const PackageDetailView view = build_package_detail(record, make_profile(), std::nullopt);
        EXPECT(view.hash.status == HashStatus::content_mismatch);
        EXPECT(!view.install_allowed);
        EXPECT(contains_text(format_package_detail(view), "配布物のハッシュが不一致"));
        record.content_sha256 = "abc";
        EXPECT(build_package_detail(record, make_profile(), std::nullopt).hash.status == HashStatus::malformed);
    }

    if (g_failures == 0) {
        std::cout << "PASS model_hub_package_detail_test: " << g_assertions << " checks\n";
        return 0;
    }
    std::cerr << "FAILED model_hub_package_detail_test: " << g_failures << " of " << g_assertions << " checks\n";
    return 1;
}
