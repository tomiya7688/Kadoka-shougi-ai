#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ai_package {

// 既定の合計サイズ上限（64 MiB）。
inline constexpr std::uint64_t kIntegrityDefaultMaxTotalBytes = 64ULL * 1024ULL * 1024ULL;
// 既定の単一ファイルサイズ上限（16 MiB）。
inline constexpr std::uint64_t kIntegrityDefaultMaxEntryBytes = 16ULL * 1024ULL * 1024ULL;
// 既定のエントリ数上限。
inline constexpr std::size_t kIntegrityDefaultMaxEntries = 4096;

/*
{
  "責務": {
    "IntegrityEntryKind": "アーカイブ内エントリの種別（通常ファイル・シンボリックリンク・ディレクトリ）を表す"
  },
  "補足": [
    "列挙値は検査の入力であり、アーカイブ実体を表さない"
  ]
}
*/
enum class IntegrityEntryKind : std::uint8_t {
    Regular,
    Symlink,
    Directory,
};

/*
{
  "責務": {
    "IntegritySeverity": "検査指摘の重大度を表す"
  },
  "補足": [
    "Errorが1件でもあればパッケージは不合格とする",
    "Warningは記録のみで合否に影響しない"
  ]
}
*/
enum class IntegritySeverity : std::uint8_t {
    Warning,
    Error,
};

/*
{
  "責務": {
    "IntegrityFindingCode": "検査指摘の安定した種別コードを表す"
  },
  "補足": [
    "コードの名前はto_stringで安定した文字列にする",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class IntegrityFindingCode : std::uint8_t {
    HashMismatch,
    SizeMismatch,
    MissingFile,
    UndeclaredFile,
    KindMismatch,
    PathTraversal,
    AbsolutePath,
    UnsafePath,
    SymlinkEscape,
    SymlinkInsideRoot,
    SizeLimitExceeded,
    ApiVersionMismatch,
    DuplicatePath,
    InvalidDigest,
};

/*
{
  "責務": {
    "IntegrityArchiveEntry": "アーカイブ内の1エントリを、展開前の事実として表す"
  },
  "フィールド": {
    "path": "ルートからの相対パス",
    "kind": "エントリの種別",
    "symlink_target": "シンボリックリンクの参照先（symlink以外では空）",
    "size_bytes": "通常ファイルのバイト数",
    "sha256_hex": "呼び出し側が計算済みのSHA-256の16進文字列（64桁）"
  },
  "補足": [
    "SHA-256はこの検査器では計算しない",
    "ハッシュ文字列は呼び出し側が与える"
  ]
}
*/
struct IntegrityArchiveEntry {
    std::string path{};
    IntegrityEntryKind kind{IntegrityEntryKind::Regular};
    std::string symlink_target{};
    std::uint64_t size_bytes{0};
    std::string sha256_hex{};
};

/*
{
  "責務": {
    "IntegrityManifestEntry": "マニフェストが宣言する通常ファイルまたはシンボリックリンク1件を表す"
  },
  "フィールド": {
    "path": "宣言されたルートからの相対パス",
    "sha256_hex": "期待するSHA-256の16進文字列（64桁）。シンボリックリンクでは使わない",
    "size_bytes": "期待するバイト数。シンボリックリンクでは使わない",
    "kind": "宣言する種別。通常ファイル（Regular）またはシンボリックリンク（Symlink）のみ有効"
  },
  "補足": [
    "シンボリックリンクの参照先は宣言に含めず、脱出の検査は宣言の有無に関係なく行う"
  ]
}
*/
struct IntegrityManifestEntry {
    std::string path{};
    std::string sha256_hex{};
    std::uint64_t size_bytes{0};
    IntegrityEntryKind kind{IntegrityEntryKind::Regular};
};

/*
{
  "責務": {
    "IntegrityLimits": "パッケージ全体と個々のエントリに対するサイズ・件数の上限を表す"
  },
  "フィールド": {
    "max_total_bytes": "通常ファイルの合計バイト数の上限",
    "max_entry_bytes": "通常ファイル1件のバイト数の上限",
    "max_entries": "エントリ数の上限"
  }
}
*/
struct IntegrityLimits {
    std::uint64_t max_total_bytes{kIntegrityDefaultMaxTotalBytes};
    std::uint64_t max_entry_bytes{kIntegrityDefaultMaxEntryBytes};
    std::size_t max_entries{kIntegrityDefaultMaxEntries};
};

/*
{
  "責務": {
    "IntegrityPackageInput": "検査対象パッケージの、展開前に記述された入力一式を保持する"
  },
  "フィールド": {
    "entries": "アーカイブ内のエントリ一覧（入力順に検査する）",
    "manifest": "マニフェストが宣言する通常ファイル一覧",
    "api_version": "パッケージが宣言するAPIバージョン",
    "supported_api_version": "ホストが対応するAPIバージョン",
    "limits": "サイズ・件数の上限"
  },
  "補足": [
    "入力は値として完結し、ファイルシステムや外部状態を参照しない"
  ]
}
*/
struct IntegrityPackageInput {
    std::vector<IntegrityArchiveEntry> entries{};
    std::vector<IntegrityManifestEntry> manifest{};
    std::string api_version{};
    std::string supported_api_version{};
    IntegrityLimits limits{};
};

/*
{
  "責務": {
    "IntegrityFinding": "検査で見つかった1件の指摘を構造化して表す"
  },
  "フィールド": {
    "code": "指摘の種別コード",
    "severity": "重大度",
    "path": "対象のパス（パッケージ全体の指摘は空）",
    "message": "人が読むための説明（日本語）"
  }
}
*/
struct IntegrityFinding {
    IntegrityFindingCode code{IntegrityFindingCode::UnsafePath};
    IntegritySeverity severity{IntegritySeverity::Error};
    std::string path{};
    std::string message{};
};

/*
{
  "責務": {
    "IntegrityReport": "検査結果の指摘一覧と合否判定を保持する"
  },
  "フィールド": {
    "findings": "検査順に並んだ指摘一覧"
  },
  "補足": [
    "指摘の順序は入力順に決まり、同じ入力には同じ結果を返す"
  ]
}
*/
struct IntegrityReport {
    std::vector<IntegrityFinding> findings{};

    /*
    {
      "責務": {
        "error_count": "Error重大度の指摘数を数える"
      },
      "処理": [
        "1: findingsを走査し、Errorの件数を数える"
      ],
      "戻り値": {
        "count": "Errorの指摘数"
      }
    }
    */
    [[nodiscard]] std::size_t error_count() const noexcept;

    /*
    {
      "責務": {
        "passed": "パッケージが検査に合格したかを返す"
      },
      "処理": [
        "1: Errorの指摘が0件かを判定する"
      ],
      "戻り値": {
        "passed": "Errorが無ければtrue"
      }
    }
    */
    [[nodiscard]] bool passed() const noexcept;

    /*
    {
      "責務": {
        "contains": "指定コードの指摘が含まれるかを返す"
      },
      "処理": [
        "1: findingsを走査し、一致するcodeがあるかを調べる"
      ],
      "引数": {
        "code": "検索する指摘コード"
      },
      "戻り値": {
        "found": "一致する指摘があればtrue"
      }
    }
    */
    [[nodiscard]] bool contains(IntegrityFindingCode code) const noexcept;
};

/*
{
  "責務": {
    "check_package_integrity": "展開前の記述からパッケージの整合性を静的に検査し、構造化された指摘を返す"
  },
  "処理": [
    "1: APIバージョンとエントリ数の上限を検査する",
    "2: 各エントリのパスを字句的に検査し、重複を検出する",
    "3: シンボリックリンクの参照先と親ディレクトリの経路がルート内に収まるかを解決する",
    "4: 通常ファイルのサイズ上限とハッシュ文字列の形式を検査する",
    "5: マニフェストとエントリを突き合わせ、欠落・未宣言・ハッシュ不一致・サイズ不一致を検出する",
    "6: 合計サイズの上限を検査する"
  ],
  "引数": {
    "input": "検査対象の入力一式"
  },
  "戻り値": {
    "report": "入力順に並んだ指摘一覧と合否判定"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "指摘の記録にメモリが足りない場合のみ送出する"
  },
  "補足": [
    "実行時サンドボックスではなく、インストール時の静的検査である",
    "SHA-256の計算は行わず、与えられた16進文字列を比較する"
  ]
}
*/
[[nodiscard]] IntegrityReport check_package_integrity(const IntegrityPackageInput& input);

/*
{
  "責務": {
    "to_string(IntegrityFindingCode)": "指摘コードを安定した英字の名前へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する名前を返す"
  ],
  "引数": {
    "code": "変換する指摘コード"
  },
  "戻り値": {
    "name": "指摘コードの名前（例: HashMismatch）"
  }
}
*/
[[nodiscard]] std::string_view to_string(IntegrityFindingCode code) noexcept;

/*
{
  "責務": {
    "to_string(IntegritySeverity)": "重大度を英字の名前へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する名前を返す"
  ],
  "引数": {
    "severity": "変換する重大度"
  },
  "戻り値": {
    "name": "重大度の名前（Warning または Error）"
  }
}
*/
[[nodiscard]] std::string_view to_string(IntegritySeverity severity) noexcept;

} // namespace kadoka::shogi::ai_package
