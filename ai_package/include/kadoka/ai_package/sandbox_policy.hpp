#pragma once

#include "kadoka/ai_package/manifest_permissions.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "SandboxFeature": "サンドボックスが強制すべき項目（拒否または制限）の種類を表す"
  },
  "処理": [
    "ネットワーク・ファイル読み書き・子プロセス・ネイティブライブラリ・環境変数・GPUの拒否と、CPU・RAM・VRAMの上限を区別する"
  ]
}
*/
enum class SandboxFeature {
    network,
    filesystem_read,
    filesystem_write,
    child_process,
    native_library,
    environment,
    gpu,
    cpu_limit,
    memory_limit,
    vram_limit,
    // 許可一覧の中身（ホスト名・読み取りパス・プログラム名・ライブラリ・環境変数名）を項目ごとに強制する
    allowlist_contents,
};

/*
{
  "責務": {
    "NetworkPolicy": "ネットワークアクセスの許可と、許可するホスト名の一覧を保持する"
  },
  "フィールド": {
    "allowed": "ネットワークを許可するかどうか。既定は拒否",
    "allowed_hosts": "許可するホスト名の一覧。allowed が false のときは空"
  }
}
*/
struct NetworkPolicy {
    bool allowed{false};
    std::vector<std::string> allowed_hosts{};

    friend bool operator==(const NetworkPolicy&, const NetworkPolicy&) = default;
};

/*
{
  "責務": {
    "FilesystemPolicy": "読み取りと書き込みを許すルートディレクトリの一覧を保持する"
  },
  "フィールド": {
    "read_roots": "読み取りを許すパスの一覧。空なら読み取りを許さない",
    "write_roots": "書き込みを許すパスの一覧。manifest に書き込みの権限が無いため、現状は常に空"
  }
}
*/
struct FilesystemPolicy {
    std::vector<std::string> read_roots{};
    std::vector<std::string> write_roots{};

    friend bool operator==(const FilesystemPolicy&, const FilesystemPolicy&) = default;
};

/*
{
  "責務": {
    "ChildProcessPolicy": "子プロセスの起動の許可と、起動を許すプログラム名の一覧を保持する"
  },
  "フィールド": {
    "allowed": "子プロセスの起動を許可するかどうか。既定は拒否",
    "allowed_programs": "起動を許すプログラム名の一覧。allowed が false のときは空"
  }
}
*/
struct ChildProcessPolicy {
    bool allowed{false};
    std::vector<std::string> allowed_programs{};

    friend bool operator==(const ChildProcessPolicy&, const ChildProcessPolicy&) = default;
};

/*
{
  "責務": {
    "NativeLibraryPolicy": "ネイティブライブラリの読み込みの許可と、対象の一覧を保持する"
  },
  "フィールド": {
    "allowed": "読み込みを許可するかどうか。既定は拒否",
    "libraries": "読み込みを許すライブラリ名の一覧。allowed が false のときは空"
  }
}
*/
struct NativeLibraryPolicy {
    bool allowed{false};
    std::vector<std::string> libraries{};

    friend bool operator==(const NativeLibraryPolicy&, const NativeLibraryPolicy&) = default;
};

/*
{
  "責務": {
    "EnvironmentPolicy": "子プロセスへ渡してよい環境変数名の許可一覧を保持する"
  },
  "フィールド": {
    "allowlist": "渡してよい環境変数名の一覧。空なら環境変数を渡さない"
  }
}
*/
struct EnvironmentPolicy {
    std::vector<std::string> allowlist{};

    friend bool operator==(const EnvironmentPolicy&, const EnvironmentPolicy&) = default;
};

/*
{
  "責務": {
    "GpuPolicy": "GPUの利用の許可と、対象デバイスを保持する"
  },
  "フィールド": {
    "allowed": "GPUの利用を許可するかどうか。既定は拒否",
    "device": "対象デバイス。空は既定デバイスを表す"
  }
}
*/
struct GpuPolicy {
    bool allowed{false};
    std::string device{};

    friend bool operator==(const GpuPolicy&, const GpuPolicy&) = default;
};

/*
{
  "責務": {
    "ResourceLimits": "要求された計算資源の上限と実行環境名を保持する"
  },
  "フィールド": {
    "cpu_cores": "CPUコア数の上限。未要求なら空",
    "memory_mb": "RAMの上限（MB）。未要求なら空",
    "vram_mb": "VRAMの上限（MB）。未要求なら空",
    "runtime": "実行環境名。未要求なら空文字列"
  },
  "補足": [
    "上限の既定値は決めない。未要求の上限は backend が既定値を選ぶ"
  ]
}
*/
struct ResourceLimits {
    std::optional<std::uint64_t> cpu_cores{};
    std::optional<std::uint64_t> memory_mb{};
    std::optional<std::uint64_t> vram_mb{};
    std::string runtime{};

    friend bool operator==(const ResourceLimits&, const ResourceLimits&) = default;
};

/*
{
  "責務": {
    "SandboxPolicy": "AI Packageの実行を隔離するための、拒否と許可の方針を保持する"
  },
  "フィールド": {
    "network": "ネットワークの方針",
    "filesystem": "ファイルシステムの方針",
    "child_process": "子プロセスの方針",
    "native_library": "ネイティブライブラリの方針",
    "environment": "環境変数の許可一覧",
    "gpu": "GPUの方針",
    "limits": "CPU・RAM・VRAMの上限と実行環境名"
  },
  "補足": [
    "既定値は全て拒否（空・false）。manifest が要求したものだけを許可する"
  ]
}
*/
struct SandboxPolicy {
    NetworkPolicy network{};
    FilesystemPolicy filesystem{};
    ChildProcessPolicy child_process{};
    NativeLibraryPolicy native_library{};
    EnvironmentPolicy environment{};
    GpuPolicy gpu{};
    ResourceLimits limits{};

    friend bool operator==(const SandboxPolicy&, const SandboxPolicy&) = default;
};

/*
{
  "責務": {
    "SandboxPolicyError": "manifestからポリシーを作れないとき、問題の一覧つきで通知する"
  },
  "フィールド": {
    "issues": "見つかった問題の一覧（場所・種類・説明）"
  }
}
*/
class SandboxPolicyError : public std::runtime_error {
  public:
    /*
    {
      "責務": {
        "SandboxPolicyError": "メッセージと問題一覧から例外を作る"
      },
      "引数": {
        "message": "例外の要約メッセージ",
        "issues": "見つかった問題の一覧"
      },
      "副作用": {
        "内部状態": "問題一覧を例外オブジェクトへ移動する"
      }
    }
    */
    SandboxPolicyError(std::string message, std::vector<ManifestIssue> issues)
        : std::runtime_error(std::move(message)), issues_(std::move(issues)) {}

    /*
    {
      "責務": {
        "issues": "見つかった問題の一覧を返す"
      },
      "戻り値": {
        "issues": "問題一覧への参照"
      }
    }
    */
    [[nodiscard]] const std::vector<ManifestIssue>& issues() const noexcept {
        return issues_;
    }

  private:
    std::vector<ManifestIssue> issues_;
};

/*
{
  "責務": {
    "PolicyBuilder": "検証済みのmanifest権限から、サンドボックスポリシーを作る"
  },
  "処理": [
    "未知の権限・資源の種類を拒否する（fail closed）",
    "validate_manifest_permissions で検査する",
    "既定で全て拒否したポリシーへ、要求された項目だけを反映する"
  ],
  "補足": [
    "filesystem の対象は読み取りとして扱う。書き込みの宣言は manifest に無い"
  ]
}
*/
class PolicyBuilder {
  public:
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
    [[nodiscard]] SandboxPolicy build(const ManifestPermissions& manifest) const;
};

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
[[nodiscard]] std::string_view sandbox_feature_name(SandboxFeature feature) noexcept;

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
    "許可一覧の中身（ホスト名や読み取りパス）の強制は、今後のbackendの責務で、この関数の対象外"
  ]
}
*/
[[nodiscard]] std::vector<SandboxFeature> required_enforcement(const SandboxPolicy& policy);

} // namespace kadoka::shogi::ai_package
