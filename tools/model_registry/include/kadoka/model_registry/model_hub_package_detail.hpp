#pragma once

// Model Hub のパッケージ詳細画面が表示する情報の純粋な view model。
// 識別情報・権限（#64 の表示 API）・信頼状態・ハッシュ状態・署名状態・計算資源の比較を、
// 機械可読な構造体と日本語テキストの両方で返す。
// ファイル入出力・時刻・乱数には依存せず、同じ入力には常に同じ結果を返す。

#include "kadoka/ai_package/integrity_checker.hpp"
#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/model_registry/model_hub_trust_store.hpp"
#include "kadoka/model_registry/security_view.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::model_registry {

/*
{
  "責務": {
    "SignatureVerification": "パッケージ署名の暗号学的な検証結果を表す"
  },
  "処理": [
    "valid は署名が配布物と一致したこと、invalid は一致しないか壊れていることを表す"
  ],
  "補足": [
    "署名者が信頼されているかは別の情報（SignatureEvidence::signer_trusted）で表す"
  ]
}
*/
enum class SignatureVerification : std::uint8_t {
    valid,
    invalid,
};

/*
{
  "責務": {
    "SignatureStatus": "詳細画面に表示する署名の状態を表す"
  },
  "処理": [
    "verified: 署名が有効で、署名者も信頼されている",
    "untrusted: 署名は有効だが、署名者が信頼一覧にない",
    "missing: 署名の記録が無い",
    "invalid: 署名が無効、または署名者IDが無い不正な記録"
  ],
  "補足": [
    "コードの追加は末尾に限る"
  ]
}
*/
enum class SignatureStatus : std::uint8_t {
    verified,
    untrusted,
    missing,
    invalid,
};

/*
{
  "責務": {
    "ResourceFit": "要求する計算資源が利用者の環境に収まるかの判定を表す"
  },
  "処理": [
    "not_required: 要求が無い（数量0、実行環境名が空）",
    "fits: 利用者の上限内、または対応する実行環境がある",
    "exceeds: 上限を超える、または対応する実行環境が無い",
    "unknown: 利用者の環境が入力されていないため判定できない"
  ]
}
*/
enum class ResourceFit : std::uint8_t {
    not_required,
    fits,
    exceeds,
    unknown,
};

/*
{
  "責務": {
    "TrustMatch": "信頼状態の記録が、表示中のパッケージに対応するかを表す"
  },
  "処理": [
    "matched: パッケージID・版・内容ハッシュがすべて一致する",
    "unregistered: 記録が渡されていない",
    "other_package: 記録のパッケージIDまたは版が違う",
    "hash_mismatch: IDと版は一致するが、内容ハッシュが違う"
  ]
}
*/
enum class TrustMatch : std::uint8_t {
    matched,
    unregistered,
    other_package,
    hash_mismatch,
};

/*
{
  "責務": {
    "HashStatus": "詳細画面に表示する内容ハッシュの状態を表す"
  },
  "処理": [
    "malformed: SHA-256 の形式が不正",
    "content_mismatch: 整合性検査がハッシュの不一致または不正なダイジェストを指摘した",
    "trust_mismatch: 信頼状態の記録のハッシュと異なる",
    "no_mismatch: 上のいずれの不一致も指摘されていない"
  ],
  "補足": [
    "整合性検査の未実施は区別できないため、検証済みとは表示しない"
  ]
}
*/
enum class HashStatus : std::uint8_t {
    malformed,
    content_mismatch,
    trust_mismatch,
    no_mismatch,
};

/*
{
  "責務": {
    "SignatureEvidence": "パッケージに付いていた署名の記録と、その検証結果を保持する"
  },
  "フィールド": {
    "signer_id": "署名者の識別子（空の場合は不正な記録として扱う）",
    "verification": "暗号学的な検証結果",
    "signer_trusted": "署名者が利用者の信頼一覧にあるならtrue"
  }
}
*/
struct SignatureEvidence {
    std::string signer_id{};
    SignatureVerification verification{SignatureVerification::invalid};
    bool signer_trusted{false};

    friend bool operator==(const SignatureEvidence&, const SignatureEvidence&) = default;
};

/*
{
  "責務": {
    "MachineSpec": "利用者が申告した、自分の機器の計算資源と実行環境を保持する"
  },
  "フィールド": {
    "limits": "CPUコア数・メモリ・GPUメモリの申告値（0 は持たないことを表す）",
    "runtimes": "利用可能な実行環境名の一覧"
  }
}
*/
struct MachineSpec {
    ResourceLimits limits{};
    std::vector<std::string> runtimes{};

    friend bool operator==(const MachineSpec&, const MachineSpec&) = default;
};

/*
{
  "責務": {
    "PackageRecord": "詳細画面の入力となる、1つのパッケージの記録一式を保持する"
  },
  "フィールド": {
    "package_id": "パッケージの安定ID",
    "package_version": "パッケージの版",
    "content_sha256": "配布物の内容のSHA-256（16進64桁の文字列）",
    "manifest": "権限と計算資源の宣言",
    "integrity": "整合性検査の結果",
    "signature": "署名の記録。付いていなければ空（missing として扱う）",
    "trust": "信頼状態の記録。呼び出し側が #78 の信頼ストアから引いて渡す。無ければ空"
  },
  "補足": [
    "値として完結し、レジストリやファイルを参照しない"
  ]
}
*/
struct PackageRecord {
    std::string package_id{};
    std::string package_version{};
    std::string content_sha256{};
    ai_pkg::ManifestPermissions manifest{};
    ai_pkg::IntegrityReport integrity{};
    std::optional<SignatureEvidence> signature{};
    std::optional<TrustRecord> trust{};
};

/*
{
  "責務": {
    "DetailIdentity": "識別情報の表示行を保持する"
  },
  "フィールド": {
    "package_id": "パッケージID",
    "package_version": "版",
    "content_sha256": "内容のSHA-256（入力をそのまま使う）",
    "hash_well_formed": "SHA-256が16進小文字64桁ならtrue"
  }
}
*/
struct DetailIdentity {
    std::string package_id{};
    std::string package_version{};
    std::string content_sha256{};
    bool hash_well_formed{false};

    friend bool operator==(const DetailIdentity&, const DetailIdentity&) = default;
};

/*
{
  "責務": {
    "DetailSignature": "署名の表示内容を保持する"
  },
  "フィールド": {
    "status": "署名の状態",
    "status_label": "署名の状態の日本語ラベル",
    "signer_id": "署名者ID（記録が無ければ空）",
    "note": "利用者への補足の日本語の説明"
  }
}
*/
struct DetailSignature {
    SignatureStatus status{SignatureStatus::missing};
    std::string status_label{};
    std::string signer_id{};
    std::string note{};

    friend bool operator==(const DetailSignature&, const DetailSignature&) = default;
};

/*
{
  "責務": {
    "DetailTrust": "信頼状態の表示内容を保持する"
  },
  "フィールド": {
    "level": "表示に適用する信頼レベル",
    "level_label": "信頼レベルの日本語ラベル",
    "match": "記録とパッケージの対応",
    "publisher_ref": "発行者の参照（適用する記録が無ければ空）",
    "signature_ref": "署名の参照（適用する記録が無ければ空）",
    "reason": "記録の理由（適用する記録が無ければ空）",
    "updated_at": "記録の更新日時（適用する記録が無ければ空）",
    "note": "利用者への補足の日本語の説明"
  }
}
*/
struct DetailTrust {
    TrustLevel level{TrustLevel::unverified};
    std::string level_label{};
    TrustMatch match{TrustMatch::unregistered};
    std::string publisher_ref{};
    std::string signature_ref{};
    std::string reason{};
    std::string updated_at{};
    std::string note{};

    friend bool operator==(const DetailTrust&, const DetailTrust&) = default;
};

/*
{
  "責務": {
    "DetailHash": "内容ハッシュの状態の表示内容を保持する"
  },
  "フィールド": {
    "status": "ハッシュの状態",
    "status_label": "状態の日本語ラベル"
  }
}
*/
struct DetailHash {
    HashStatus status{HashStatus::malformed};
    std::string status_label{};

    friend bool operator==(const DetailHash&, const DetailHash&) = default;
};

/*
{
  "責務": {
    "DetailResource": "計算資源1種類について、要求と利用者の環境の比較を保持する"
  },
  "フィールド": {
    "kind": "資源の種類（cpu_cores / ram_mb / vram_mb / runtime）",
    "kind_label": "資源の日本語名",
    "required_amount": "要求する数量（runtime では 0）",
    "required_runtime": "要求する実行環境名（runtime 以外では空）",
    "machine_amount": "利用者の申告値（未入力、または runtime では空）",
    "fit": "判定の種類",
    "fit_label": "判定の日本語ラベル"
  }
}
*/
struct DetailResource {
    ai_pkg::ResourceKind kind{ai_pkg::ResourceKind::cpu_cores};
    std::string kind_label{};
    std::uint64_t required_amount{0};
    std::string required_runtime{};
    std::optional<std::uint64_t> machine_amount{};
    ResourceFit fit{ResourceFit::not_required};
    std::string fit_label{};

    friend bool operator==(const DetailResource&, const DetailResource&) = default;
};

/*
{
  "責務": {
    "RecommendedProfile": "権限要求から推奨する組み込みプロファイルの名前と理由を保持する"
  },
  "フィールド": {
    "name": "推奨するプロファイル名（strict / standard / permissive のいずれか）",
    "reason": "推奨の理由（日本語）"
  },
  "補足": [
    "推奨は表示のみに使い、利用者の許可方針や判定を変えない"
  ]
}
*/
struct RecommendedProfile {
    std::string name{};
    std::string reason{};

    friend bool operator==(const RecommendedProfile&, const RecommendedProfile&) = default;
};

/*
{
  "責務": {
    "PackageDetailView": "パッケージ詳細画面の全セクションを、機械可読な構造体として保持する"
  },
  "フィールド": {
    "identity": "識別情報",
    "security": "#64 の判定結果（拒否理由、権限一覧、資源の合計、警告）",
    "signature": "署名の状態",
    "resources": "計算資源の比較（CPU・RAM・VRAM・実行環境の固定順）",
    "recommended": "権限要求から推奨する組み込みプロファイル（名前と理由）",
    "machine_stated": "利用者の機器情報が入力されていればtrue",
    "trust": "信頼状態",
    "hash": "内容ハッシュの状態",
    "install_allowed": "#64 の判定が許可で、信頼レベルが blocked でなければtrue。画面の拒否状態はこれを使う"
  },
  "補足": [
    "security.decision は #64 の判定のまま。署名とハッシュの状態は表示のみに使う"
  ]
}
*/
struct PackageDetailView {
    DetailIdentity identity{};
    SecurityView security{};
    DetailSignature signature{};
    std::vector<DetailResource> resources{};
    RecommendedProfile recommended{};
    bool machine_stated{false};
    DetailTrust trust{};
    DetailHash hash{};
    bool install_allowed{false};
};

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
[[nodiscard]] std::string_view trust_level_label(TrustLevel level) noexcept;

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
[[nodiscard]] std::string_view hash_status_label(HashStatus status) noexcept;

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
[[nodiscard]] std::string_view signature_status_label(SignatureStatus status) noexcept;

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
[[nodiscard]] std::string_view resource_fit_label(ResourceFit fit) noexcept;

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
[[nodiscard]] bool is_well_formed_sha256(std::string_view hash) noexcept;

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
[[nodiscard]] SignatureStatus classify_signature(const std::optional<SignatureEvidence>& signature) noexcept;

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
[[nodiscard]] PackageDetailView build_package_detail(const PackageRecord& record, const UserSecurityProfile& profile,
                                                     const std::optional<MachineSpec>& machine);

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
[[nodiscard]] RecommendedProfile recommend_security_profile(const ai_pkg::ManifestPermissions& permissions);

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
[[nodiscard]] std::string format_package_detail(const PackageDetailView& view);

} // namespace kadoka::model_registry
