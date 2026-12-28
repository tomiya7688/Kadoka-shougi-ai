#include "kadoka/model_registry/model_hub_package_detail.hpp"

#include "kadoka/model_registry/model_hub_security_profile.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::model_registry {

namespace {

/*
{
  "責務": {
    "append_line": "テキストへ1行を改行つきで追加する"
  },
  "処理": [
    "1: 行を追加する",
    "2: 末尾に改行を付ける"
  ],
  "引数": {
    "text": "追加先のテキスト",
    "line": "追加する1行"
  },
  "副作用": {
    "内部状態": "text へ文字列を追加する"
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
    "is_hex_lower": "文字が 0-9 または a-f かを判定する"
  },
  "処理": [
    "1: 数字と小文字の16進文字の範囲を調べる"
  ],
  "引数": {
    "c": "判定する文字"
  },
  "戻り値": {
    "ok": "16進小文字ならtrue"
  }
}
*/
bool is_hex_lower(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

/*
{
  "責務": {
    "resource_unit": "数量の資源の単位を表示用の文字列で返す"
  },
  "処理": [
    "1: CPUは コア、メモリとGPUメモリは MiB を返す",
    "2: runtime は単位を持たないので空を返す"
  ],
  "引数": {
    "kind": "単位を調べる資源の種類"
  },
  "戻り値": {
    "unit": "単位の文字列"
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
    "compare_amount": "数量の資源について、要求が利用者の申告値に収まるかを判定する"
  },
  "処理": [
    "1: 要求が0なら not_required とする",
    "2: 申告値が無ければ unknown とする",
    "3: 要求が申告値以下なら fits、超えるなら exceeds とする"
  ],
  "引数": {
    "required": "要求する数量",
    "machine": "利用者の申告値（無ければ std::nullopt）"
  },
  "戻り値": {
    "fit": "判定の種類"
  }
}
*/
ResourceFit compare_amount(std::uint64_t required, const std::optional<std::uint64_t>& machine) noexcept {
    if (required == 0)
        return ResourceFit::not_required;
    if (!machine.has_value())
        return ResourceFit::unknown;
    return required <= *machine ? ResourceFit::fits : ResourceFit::exceeds;
}

/*
{
  "責務": {
    "compare_runtime": "要求する実行環境が利用者の申告一覧にあるかを判定する"
  },
  "処理": [
    "1: 要求が空なら not_required とする",
    "2: 申告が無ければ unknown とする",
    "3: 申告一覧に名前が完全一致すれば fits、無ければ exceeds とする"
  ],
  "引数": {
    "required": "要求する実行環境名",
    "machine": "利用者の申告一覧（無ければ std::nullopt）"
  },
  "戻り値": {
    "fit": "判定の種類"
  }
}
*/
ResourceFit compare_runtime(std::string_view required, const std::optional<std::vector<std::string>>& machine) {
    if (required.empty())
        return ResourceFit::not_required;
    if (!machine.has_value())
        return ResourceFit::unknown;
    const bool supported =
        std::any_of(machine->begin(), machine->end(), [required](const std::string& name) { return name == required; });
    return supported ? ResourceFit::fits : ResourceFit::exceeds;
}

/*
{
  "責務": {
    "make_resource_row": "資源1種類分の要求と申告値の比較行を作る"
  },
  "処理": [
    "1: 種類ごとに要求と申告値を取り出す",
    "2: 数量なら数量の比較、runtime なら実行環境の比較で判定する",
    "3: 判定の日本語ラベルを付ける"
  ],
  "引数": {
    "kind": "資源の種類",
    "requirements": "パッケージの資源の合計",
    "machine": "利用者の申告機器（無ければ std::nullopt）"
  },
  "戻り値": {
    "row": "比較行"
  }
}
*/
DetailResource make_resource_row(ai_pkg::ResourceKind kind, const ResourceRequirements& requirements,
                                 const std::optional<MachineSpec>& machine) {
    DetailResource row;
    row.kind = kind;
    row.kind_label = std::string(resource_kind_label(kind));
    switch (kind) {
    case ai_pkg::ResourceKind::cpu_cores:
        row.required_amount = requirements.cpu_cores;
        if (machine)
            row.machine_amount = machine->limits.cpu_cores;
        row.fit = compare_amount(row.required_amount, row.machine_amount);
        break;
    case ai_pkg::ResourceKind::ram_mb:
        row.required_amount = requirements.ram_mb;
        if (machine)
            row.machine_amount = machine->limits.ram_mb;
        row.fit = compare_amount(row.required_amount, row.machine_amount);
        break;
    case ai_pkg::ResourceKind::vram_mb:
        row.required_amount = requirements.vram_mb;
        if (machine)
            row.machine_amount = machine->limits.vram_mb;
        row.fit = compare_amount(row.required_amount, row.machine_amount);
        break;
    case ai_pkg::ResourceKind::runtime: {
        row.required_runtime = requirements.runtime;
        std::optional<std::vector<std::string>> runtimes;
        if (machine)
            runtimes = machine->runtimes;
        row.fit = compare_runtime(row.required_runtime, runtimes);
        break;
    }
    }
    row.fit_label = std::string(resource_fit_label(row.fit));
    return row;
}

/*
{
  "責務": {
    "signature_note": "署名の状態に応じて利用者への補足の文を選ぶ"
  },
  "処理": [
    "1: 状態ごとの固定の日本語の文を返す"
  ],
  "引数": {
    "status": "署名の状態"
  },
  "戻り値": {
    "note": "補足の日本語の文"
  }
}
*/
std::string signature_note(SignatureStatus status) {
    switch (status) {
    case SignatureStatus::verified:
        return "署名者が信頼一覧にあり、配布物の署名が一致しています。";
    case SignatureStatus::untrusted:
        return "署名は一致しますが、署名者が信頼一覧にありません。署名者を確認してから利用してください。";
    case SignatureStatus::missing:
        return "署名が付いていません。配布元の身元を確認できません。";
    case SignatureStatus::invalid:
        return "署名が一致しないか不正です。改ざんの可能性があります。この状態は判定（許可・拒否）を変えません。";
    }
    return "";
}

/*
{
  "責務": {
    "format_resource_line": "資源の比較行を1行の日本語へ整える"
  },
  "処理": [
    "1: 要求の数量または実行環境名を書く",
    "2: 申告値があれば申告値と判定を書く",
    "3: 申告値が無ければ判定を書く"
  ],
  "引数": {
    "row": "整形する比較行"
  },
  "戻り値": {
    "line": "1行の文字列"
  }
}
*/
std::string format_resource_line(const DetailResource& row) {
    std::string line = "- " + row.kind_label + ": ";
    if (row.kind == ai_pkg::ResourceKind::runtime) {
        if (row.fit == ResourceFit::not_required) {
            return line + "要求なし";
        }
        line += "要求 " + row.required_runtime;
        if (row.fit == ResourceFit::unknown) {
            line += "（申告なしのため判定不可）";
        } else {
            line += row.fit == ResourceFit::exceeds ? "（申告の環境に無い）" : "（申告の環境にあり）";
        }
        return line;
    }
    // 単位は数量の後ろに空白を入れて書く（例: 2 コア、4096 MiB）。
    const std::string unit = std::string(resource_unit(row.kind));
    const std::string amount_suffix = unit.empty() ? std::string() : " " + unit;
    line += "要求 " + std::to_string(row.required_amount) + amount_suffix;
    if (row.machine_amount.has_value()) {
        line += " / 申告 " + std::to_string(*row.machine_amount) + amount_suffix;
    }
    line += "（" + row.fit_label + "）";
    return line;
}

/*
{
  "責務": {
    "make_trust": "信頼状態の記録をパッケージと照合し、表示内容を作る"
  },
  "処理": [
    "1: 記録が無い、または別のパッケージ・版なら unverified とし、記録の内容は使わない",
    "2: ハッシュが違えば、blocked の記録は blocked のまま、それ以外は unverified に下げる",
    "3: すべて一致すれば記録のレベルを使う"
  ],
  "引数": {
    "record": "パッケージの記録一式"
  },
  "戻り値": {
    "trust": "信頼状態の表示内容"
  },
  "補足": [
    "ブロックは安全側に残し、信頼の付与は内容が一致する場合だけにする"
  ]
}
*/
DetailTrust make_trust(const PackageRecord& record) {
    DetailTrust trust;
    if (!record.trust.has_value()) {
        trust.note = "信頼状態の登録がありません。";
    } else if (record.trust->package_id != record.package_id ||
               record.trust->package_version != record.package_version) {
        trust.match = TrustMatch::other_package;
        trust.note = "渡された記録は別のパッケージまたは版のものなので、適用しません。";
    } else {
        const TrustRecord& found = *record.trust;
        trust.publisher_ref = found.publisher_ref;
        trust.signature_ref = found.signature_ref;
        trust.reason = found.reason;
        trust.updated_at = found.updated_at;
        if (found.content_sha256 == record.content_sha256) {
            trust.match = TrustMatch::matched;
            trust.level = found.level;
            trust.note = found.level == TrustLevel::blocked ? "この版はブロックされています。"
                                                            : "登録内容とパッケージが一致しています。";
        } else {
            trust.match = TrustMatch::hash_mismatch;
            if (found.level == TrustLevel::blocked) {
                trust.level = TrustLevel::blocked;
                trust.note = "内容のハッシュは登録と異なりますが、この版のブロックは維持します。";
            } else {
                trust.note = "内容のハッシュが登録と異なるため、未検証として扱います。";
            }
        }
    }
    trust.level_label = std::string(trust_level_label(trust.level));
    return trust;
}

/*
{
  "責務": {
    "classify_hash": "形式、整合性検査の指摘、信頼状態の照合からハッシュの状態を決める"
  },
  "処理": [
    "1: 形式が不正なら malformed とする",
    "2: 整合性検査に HashMismatch か InvalidDigest があれば content_mismatch とする",
    "3: 信頼状態の照合がハッシュ不一致なら trust_mismatch とする",
    "4: それ以外は no_mismatch とする"
  ],
  "引数": {
    "well_formed": "SHA-256の形式が正しいか",
    "integrity": "整合性検査の結果",
    "match": "信頼状態の照合結果"
  },
  "戻り値": {
    "status": "ハッシュの状態"
  }
}
*/
HashStatus classify_hash(bool well_formed, const ai_pkg::IntegrityReport& integrity, TrustMatch match) noexcept {
    if (!well_formed)
        return HashStatus::malformed;
    if (integrity.contains(ai_pkg::IntegrityFindingCode::HashMismatch) ||
        integrity.contains(ai_pkg::IntegrityFindingCode::InvalidDigest))
        return HashStatus::content_mismatch;
    if (match == TrustMatch::hash_mismatch)
        return HashStatus::trust_mismatch;
    return HashStatus::no_mismatch;
}

} // namespace

/*
{
  "責務": {
    "trust_level_label": "信頼レベルを日本語のラベルへ変換する"
  },
  "処理": [
    "1: 列挙値に対応する日本語ラベルを返す"
  ],
  "引数": {
    "level": "変換する信頼レベル"
  },
  "戻り値": {
    "label": "例: 公式。未知の値では空文字列"
  }
}
*/
std::string_view trust_level_label(TrustLevel level) noexcept {
    switch (level) {
    case TrustLevel::official:
        return "公式";
    case TrustLevel::verified:
        return "検証済み";
    case TrustLevel::unverified:
        return "未検証";
    case TrustLevel::blocked:
        return "ブロック";
    }
    return "";
}

/*
{
  "責務": {
    "hash_status_label": "ハッシュの状態を日本語のラベルへ変換する"
  },
  "処理": [
    "1: 列挙値に対応する日本語ラベルを返す"
  ],
  "引数": {
    "status": "変換する状態"
  },
  "戻り値": {
    "label": "例: ハッシュの不一致なし。未知の値では空文字列"
  }
}
*/
std::string_view hash_status_label(HashStatus status) noexcept {
    switch (status) {
    case HashStatus::malformed:
        return "ハッシュの形式が不正";
    case HashStatus::content_mismatch:
        return "配布物のハッシュが不一致";
    case HashStatus::trust_mismatch:
        return "信頼状態の登録とハッシュが不一致";
    case HashStatus::no_mismatch:
        return "ハッシュの不一致なし";
    }
    return "";
}

/*
{
  "責務": {
    "signature_status_label": "署名の状態を日本語のラベルへ変換する"
  },
  "処理": [
    "1: 列挙値に対応する日本語ラベルを返す"
  ],
  "引数": {
    "status": "変換する署名の状態"
  },
  "戻り値": {
    "label": "例: 署名検証済み。未知の値では空文字列"
  }
}
*/
std::string_view signature_status_label(SignatureStatus status) noexcept {
    switch (status) {
    case SignatureStatus::verified:
        return "署名検証済み";
    case SignatureStatus::untrusted:
        return "署名者が未信頼";
    case SignatureStatus::missing:
        return "署名なし";
    case SignatureStatus::invalid:
        return "署名が無効";
    }
    return "";
}

/*
{
  "責務": {
    "resource_fit_label": "資源の判定を日本語のラベルへ変換する"
  },
  "処理": [
    "1: 列挙値に対応する日本語ラベルを返す"
  ],
  "引数": {
    "fit": "変換する判定"
  },
  "戻り値": {
    "label": "例: 上限内。未知の値では空文字列"
  }
}
*/
std::string_view resource_fit_label(ResourceFit fit) noexcept {
    switch (fit) {
    case ResourceFit::not_required:
        return "要求なし";
    case ResourceFit::fits:
        return "上限内";
    case ResourceFit::exceeds:
        return "上限超過";
    case ResourceFit::unknown:
        return "申告なしのため判定不可";
    }
    return "";
}

/*
{
  "責務": {
    "is_well_formed_sha256": "文字列がSHA-256の16進小文字64桁の形式かを判定する"
  },
  "処理": [
    "1: 長さが64であることを確認する",
    "2: 各文字が 0-9 と a-f であることを確認する"
  ],
  "引数": {
    "hash": "判定する文字列"
  },
  "戻り値": {
    "well_formed": "形式が正しければtrue"
  }
}
*/
bool is_well_formed_sha256(std::string_view hash) noexcept {
    if (hash.size() != 64)
        return false;
    return std::all_of(hash.begin(), hash.end(), is_hex_lower);
}

/*
{
  "責務": {
    "classify_signature": "署名の記録の有無と検証結果から、表示する署名の状態を決める"
  },
  "処理": [
    "1: 記録が無ければ missing とする",
    "2: 署名者IDが空、または検証が invalid なら invalid とする",
    "3: 署名者が信頼されていれば verified、いなければ untrusted とする"
  ],
  "引数": {
    "signature": "署名の記録（無ければ空）"
  },
  "戻り値": {
    "status": "表示する署名の状態"
  }
}
*/
SignatureStatus classify_signature(const std::optional<SignatureEvidence>& signature) noexcept {
    if (!signature.has_value())
        return SignatureStatus::missing;
    if (signature->signer_id.empty() || signature->verification != SignatureVerification::valid) {
        return SignatureStatus::invalid;
    }
    return signature->signer_trusted ? SignatureStatus::verified : SignatureStatus::untrusted;
}

/*
{
  "責務": {
    "build_package_detail": "パッケージの記録、利用者の許可方針、申告した機器情報から詳細画面の view model を作る"
  },
  "処理": [
    "1: 識別情報と SHA-256 の形式を確認する",
    "2: build_security_view で #64 の判定・権限一覧・資源の合計を作る",
    "3: 署名の記録から署名の状態と補足を決める",
    "4: CPU・RAM・VRAM・実行環境の順に、要求と申告値を比較する",
    "5: 権限要求から推奨プロファイルを決める",
    "6: 信頼状態の記録を照合し、ハッシュの状態と、拒否状態（install_allowed）を決める"
  ],
  "引数": {
    "record": "パッケージの記録一式",
    "profile": "利用者の許可方針",
    "machine": "利用者が申告した機器情報。入力が無ければ std::nullopt"
  },
  "戻り値": {
    "view": "詳細画面の全セクション"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "文字列や一覧の確保に失敗した場合のみ送出する"
  },
  "補足": [
    "申告値が無い資源は unknown とし、判定を推測しない"
  ]
}
*/
PackageDetailView build_package_detail(const PackageRecord& record, const UserSecurityProfile& profile,
                                       const std::optional<MachineSpec>& machine) {
    PackageDetailView view;

    view.identity.package_id = record.package_id;
    view.identity.package_version = record.package_version;
    view.identity.content_sha256 = record.content_sha256;
    view.identity.hash_well_formed = is_well_formed_sha256(record.content_sha256);

    view.security = build_security_view(record.manifest, record.integrity, profile);

    view.signature.status = classify_signature(record.signature);
    view.signature.status_label = std::string(signature_status_label(view.signature.status));
    if (record.signature.has_value())
        view.signature.signer_id = record.signature->signer_id;
    view.signature.note = signature_note(view.signature.status);

    const ResourceRequirements& requirements = view.security.requirements;
    view.resources.reserve(4);
    view.resources.push_back(make_resource_row(ai_pkg::ResourceKind::cpu_cores, requirements, machine));
    view.resources.push_back(make_resource_row(ai_pkg::ResourceKind::ram_mb, requirements, machine));
    view.resources.push_back(make_resource_row(ai_pkg::ResourceKind::vram_mb, requirements, machine));
    view.resources.push_back(make_resource_row(ai_pkg::ResourceKind::runtime, requirements, machine));

    view.recommended = recommend_security_profile(record.manifest);

    view.machine_stated = machine.has_value();

    view.trust = make_trust(record);
    view.hash.status = classify_hash(view.identity.hash_well_formed, record.integrity, view.trust.match);
    view.hash.status_label = std::string(hash_status_label(view.hash.status));
    view.install_allowed = view.security.decision.allowed && view.trust.level != TrustLevel::blocked;
    return view;
}

/*
{
  "責務": {
    "format_package_detail": "詳細画面の view model を日本語の複数行テキストへ整える"
  },
  "処理": [
    "1: 識別情報を並べ、SHA-256 の形式不備があれば注記する",
    "2: 判定（許可・拒否）と拒否理由を、信頼状態のブロックも含めて並べる",
    "3: 信頼状態とハッシュの状態をセキュリティ欄に並べる",
    "4: 権限要求を理由つきで並べ、許可の有無を付ける",
    "5: 署名の状態を日本語ラベルで示す",
    "6: 資源の比較を固定順に並べる",
    "7: 推奨プロファイルを名前と理由つきで示す",
    "8: 警告を最後に並べる"
  ],
  "引数": {
    "view": "整形する詳細画面の view model"
  },
  "戻り値": {
    "text": "改行区切りの日本語テキスト（同じ入力には同じ文字列を返す）"
  },
  "副作用": {
    "なし": "表示や外部状態へ書き出さない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  }
}
*/
std::string format_package_detail(const PackageDetailView& view) {
    std::string text;

    // 1: 識別情報。空のIDは未設定と表示する。
    append_line(text, "■ 識別情報");
    append_line(text, "- パッケージID: " +
                          (view.identity.package_id.empty() ? std::string("（未設定）") : view.identity.package_id));
    append_line(text, "- 版: " + (view.identity.package_version.empty() ? std::string("（未設定）")
                                                                        : view.identity.package_version));
    append_line(text, "- ハッシュ（SHA-256）: " + view.identity.content_sha256);
    if (!view.identity.hash_well_formed) {
        append_line(text, "  注意: ハッシュの形式が不正です（16進小文字64桁が必要です）。");
    }

    // 2: 判定。拒否の場合は拒否理由を全件、コードと案内つきで並べる。
    append_line(text, "");
    append_line(text, "■ 判定");
    if (view.install_allowed) {
        append_line(text, "- 結果: 許可（インストール・起動できます）");
    } else {
        append_line(text, "- 結果: 拒否（インストール・起動できません）");
        if (view.trust.level == TrustLevel::blocked) {
            append_line(text, "- 拒否理由 [trust_blocked] " + view.identity.package_id + "@" +
                                  view.identity.package_version + ": " + view.trust.reason);
            append_line(text, "  対応: この版は使わず、ブロックされていない版を選んでください。");
        }
        for (const Denial& denial : view.security.decision.denials) {
            append_line(text, "- 拒否理由 [" + std::string(denial_code_name(denial.code)) + "] " + denial.subject +
                                  ": " + denial.message);
            if (!denial.hint.empty())
                append_line(text, "  対応: " + denial.hint);
        }
    }

    // 信頼状態とハッシュ。適用する記録が無い項目は行を出さない。
    append_line(text, "");
    append_line(text, "■ セキュリティ");
    append_line(text, "- 信頼状態: " + view.trust.level_label);
    if (!view.trust.publisher_ref.empty())
        append_line(text, "- 発行者: " + view.trust.publisher_ref);
    if (!view.trust.signature_ref.empty())
        append_line(text, "- 署名の参照: " + view.trust.signature_ref);
    if (!view.trust.reason.empty())
        append_line(text, "- 理由: " + view.trust.reason);
    if (!view.trust.updated_at.empty())
        append_line(text, "- 更新日時: " + view.trust.updated_at);
    append_line(text, "- 補足: " + view.trust.note);
    append_line(text, "- ハッシュの状態: " + view.hash.status_label);

    // 3: 権限。要求の理由と、利用者の許可方針での可否を並べる。
    append_line(text, "");
    append_line(text, "■ 要求する権限");
    if (view.security.permissions.empty()) {
        append_line(text, "- 権限の要求はありません。");
    }
    for (const DisplayPermission& permission : view.security.permissions) {
        append_line(text, "- " + permission.kind_label + " 対象: " + permission.target +
                              " / 理由: " + permission.reason + " / " + (permission.allowed ? "許可" : "不許可"));
    }

    // 4: 署名。状態のラベルと署名者、補足を示す。
    append_line(text, "");
    append_line(text, "■ 署名");
    append_line(text, "- 状態: " + view.signature.status_label);
    if (!view.signature.signer_id.empty()) {
        append_line(text, "- 署名者: " + view.signature.signer_id);
    }
    append_line(text, "- 補足: " + view.signature.note);

    // 5: 計算資源。申告がない場合は、その旨を機器情報の欄で示す。
    append_line(text, "");
    append_line(text, "■ 計算資源");
    if (!view.machine_stated) {
        append_line(text, "- 利用者の機器情報が未入力のため、上限との比較はできません。");
    }
    for (const DetailResource& row : view.resources) {
        append_line(text, format_resource_line(row));
    }

    append_line(text, "");
    append_line(text, "■ 推奨プロファイル");
    append_line(text, "- 推奨: " + view.recommended.name + "（" + view.recommended.reason + "）");

    if (!view.security.warnings.empty()) {
        append_line(text, "");
        append_line(text, "■ 警告");
        for (const ai_pkg::IntegrityFinding& finding : view.security.warnings) {
            std::string line = "- [" + std::string(ai_pkg::to_string(finding.code)) + "] ";
            if (!finding.path.empty())
                line += finding.path + ": ";
            line += finding.message;
            append_line(text, line);
        }
    }
    return text;
}

/*
{
  "責務": {
    "recommend_security_profile": "権限要求の種類から、拒否されない最も厳しい組み込みプロファイルを推奨する"
  },
  "処理": [
    "1: 権限要求が無ければ strict を推奨する",
    "2: strict、standard、permissive の順に、要求された権限のいずれも deny でないものを選ぶ",
    "3: permissive は deny を含まないため、通常はここで必ず選ばれる"
  ],
  "引数": {
    "permissions": "パッケージの manifest の権限宣言"
  },
  "戻り値": {
    "recommended": "推奨する組み込みプロファイルの名前と理由"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "文字列の確保に失敗した場合のみ送出する"
  },
  "補足": [
    "機器情報と資源の要求は見ない。判定（許可・拒否）も変えない"
  ]
}
*/
RecommendedProfile recommend_security_profile(const ai_pkg::ManifestPermissions& permissions) {
    if (permissions.permissions.empty()) {
        return RecommendedProfile{std::string(kStrictSecurityProfileName),
                                  "権限の要求が無いため、最も厳しいプロファイルを推奨します"};
    }

    const std::string_view candidates[] = {kStrictSecurityProfileName, kStandardSecurityProfileName,
                                           kPermissiveSecurityProfileName};
    for (const std::string_view name : candidates) {
        const SecurityProfile profile = make_builtin_security_profile(name);
        bool denied = false;
        for (const ai_pkg::PermissionRequest& request : permissions.permissions) {
            const auto found = profile.decisions.find(request.kind);
            if (found != profile.decisions.end() && found->second == ProfileDecision::deny) {
                denied = true;
                break;
            }
        }
        if (!denied)
            return RecommendedProfile{std::string(name), "要求された権限を拒否しない、最も厳しいプロファイルです"};
    }

    return RecommendedProfile{std::string(kPermissiveSecurityProfileName),
                              "要求された権限を拒否しない組み込みプロファイルです"};
}

} // namespace kadoka::model_registry
