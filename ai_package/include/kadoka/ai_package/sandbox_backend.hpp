#pragma once

#include "kadoka/ai_package/sandbox_policy.hpp"

#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "SandboxCapabilityReport": "backendが実際に強制できる項目と、隔離の有無を報告する"
  },
  "フィールド": {
    "backend_name": "backendの識別名（例: null-sandbox）",
    "provides_isolation": "OSレベルの隔離を提供するかどうか",
    "enforceable_features": "強制できる項目の一覧"
  },
  "補足": [
    "報告は能力の宣言であり、実行時の成功を保証しない"
  ]
}
*/
struct SandboxCapabilityReport {
    std::string backend_name{};
    bool provides_isolation{false};
    std::vector<SandboxFeature> enforceable_features{};

    /*
    {
      "責務": {
        "can_enforce": "指定の項目を強制できるかを判定する"
      },
      "引数": {
        "feature": "判定する項目"
      },
      "戻り値": {
        "enforceable": "強制できる項目の一覧に含まれていればtrue"
      }
    }
    */
    [[nodiscard]] bool can_enforce(SandboxFeature feature) const noexcept;

    friend bool operator==(const SandboxCapabilityReport&, const SandboxCapabilityReport&) = default;
};

/*
{
  "責務": {
    "SandboxLaunchConfig": "サンドボックス内で起動するAI Packageプロセスの起動設定を保持する"
  },
  "フィールド": {
    "executable": "起動する実行ファイル（空は不可）",
    "arguments": "実行ファイルへ渡す引数",
    "working_directory": "作業ディレクトリ",
    "environment": "子プロセスへ渡す環境変数（名前と値の組）。許可一覧での絞り込みは backend の責務"
  }
}
*/
struct SandboxLaunchConfig {
    std::string executable{};
    std::vector<std::string> arguments{};
    std::string working_directory{};
    std::vector<std::pair<std::string, std::string>> environment{};

    friend bool operator==(const SandboxLaunchConfig&, const SandboxLaunchConfig&) = default;
};

/*
{
  "責務": {
    "LaunchConfigIssueCode": "起動設定の形式の問題の種類を表す"
  },
  "処理": [
    "empty_executable は実行ファイルが空",
    "nul_character は文字列にNUL文字が含まれる（OSへ渡すとき文字列が切れるため）",
    "empty_environment_name は環境変数名が空",
    "environment_name_has_equals は環境変数名に '=' が含まれる",
    "duplicate_environment_name は環境変数名が重複する"
  ]
}
*/
enum class LaunchConfigIssueCode {
    empty_executable,
    nul_character,
    empty_environment_name,
    environment_name_has_equals,
    duplicate_environment_name,
};

/*
{
  "責務": {
    "LaunchConfigIssue": "起動設定の形式の問題1件を、場所と理由つきで保持する"
  },
  "フィールド": {
    "code": "問題の種類",
    "path": "問題のある場所（例: $.environment[1].name）",
    "message": "人が読むための日本語の理由"
  }
}
*/
struct LaunchConfigIssue {
    LaunchConfigIssueCode code{LaunchConfigIssueCode::empty_executable};
    std::string path{};
    std::string message{};

    friend bool operator==(const LaunchConfigIssue&, const LaunchConfigIssue&) = default;
};

/*
{
  "責務": {
    "validate_launch_config": "起動設定の形式を検査し、問題の一覧を返す（起動はしない）"
  },
  "処理": [
    "実行ファイルが空なら問題にする",
    "実行ファイル・引数・作業ディレクトリ・環境変数の名前と値にNUL文字があれば問題にする",
    "環境変数名の空・'='の混入・重複を問題にする",
    "作業ディレクトリが空の場合は既定（runner または backend が決める）として扱い、検査しない"
  ],
  "引数": {
    "launch": "検査する起動設定"
  },
  "戻り値": {
    "issues": "見つかった問題の一覧。空なら形式は正しい"
  },
  "副作用": {
    "内部状態": "なし。プロセスは起動しない"
  }
}
*/
[[nodiscard]] std::vector<LaunchConfigIssue> validate_launch_config(const SandboxLaunchConfig& launch);

/*
{
  "責務": {
    "SandboxPrepareStatus": "起動前の判定結果（受理・未隔離での受理・拒否）を表す"
  },
  "処理": [
    "accepted は要求された全項目を強制できる",
    "accepted_unisolated は未隔離で受理するという明示の許可があった場合",
    "refused は起動を拒否する"
  ]
}
*/
enum class SandboxPrepareStatus {
    accepted,
    accepted_unisolated,
    refused,
};

/*
{
  "責務": {
    "SandboxPrepareResult": "起動前の判定結果、強制できなかった項目、理由を保持する"
  },
  "フィールド": {
    "status": "判定の結果",
    "unsupported_features": "必要だが強制できなかった項目の一覧",
    "message": "人が読むための日本語の理由"
  }
}
*/
struct SandboxPrepareResult {
    SandboxPrepareStatus status{SandboxPrepareStatus::refused};
    std::vector<SandboxFeature> unsupported_features{};
    std::string message{};

    /*
    {
      "責務": {
        "can_launch": "起動してよい判定かを返す"
      },
      "戻り値": {
        "launchable": "accepted または accepted_unisolated なら true"
      }
    }
    */
    [[nodiscard]] bool can_launch() const noexcept {
        // 拒否以外は起動してよい（未隔離は明示の許可が前提）
        return status != SandboxPrepareStatus::refused;
    }
};

/*
{
  "責務": {
    "SandboxBackend": "OS別サンドボックス実装の共通インターフェースを定める抽象クラス"
  },
  "処理": [
    "backendの名前と能力の報告を、派生クラスが提供する",
    "prepare で、ポリシーが要求する項目を backend が強制できるか判定する",
    "未隔離での実行は派生クラスが明示的に許可した場合だけ受理する"
  ],
  "補足": [
    "この批では Linux seccomp・Windows job object の実装は含まない（将来の派生クラスとして同じ境界に載せる）",
    "prepare は起動しない。プロセスの生成は今後の runner の責務"
  ]
}
*/
class SandboxBackend {
  public:
    /*
    {
      "責務": {
        "~SandboxBackend": "派生クラスを基底ポインタ経由で安全に破棄する"
      },
      "副作用": {
        "内部状態": "派生クラスの後始末を行う"
      }
    }
    */
    virtual ~SandboxBackend() = default;

    /*
    {
      "責務": {
        "name": "backendの識別名を返す"
      },
      "戻り値": {
        "name": "backendの識別名"
      }
    }
    */
    [[nodiscard]] virtual std::string name() const = 0;

    /*
    {
      "責務": {
        "capabilities": "backendが強制できる項目と隔離の有無を報告する"
      },
      "戻り値": {
        "report": "能力の報告"
      }
    }
    */
    [[nodiscard]] virtual SandboxCapabilityReport capabilities() const = 0;

    /*
    {
      "責務": {
        "allows_unenforced_policy": "強制できない項目を未隔離で受理してよいかを返す"
      },
      "戻り値": {
        "allowed": "既定はfalse。明示の許可を持つ派生クラスだけtrueを返す"
      },
      "補足": [
        "trueでも受理の結果は accepted_unisolated になり、未隔離であることが残る"
      ]
    }
    */
    [[nodiscard]] virtual bool allows_unenforced_policy() const noexcept {
        return false;
    }

    /*
    {
      "責務": {
        "prepare": "ポリシーと起動設定を検査し、起動してよいかを判定する"
      },
      "処理": [
        "validate_launch_config で起動設定の形式に問題があれば拒否する（実行ファイルが空を含む）",
        "ポリシーの要求項目を required_enforcement で求める",
        "capabilities の報告に無い要求項目を未対応として集める",
        "未対応が無ければ accepted、あれば allows_unenforced_policy の許可に応じて判定する"
      ],
      "引数": {
        "policy": "判定するサンドボックスポリシー",
        "launch": "起動しようとするプロセスの設定"
      },
      "戻り値": {
        "result": "判定の結果、未対応の項目、理由"
      },
      "副作用": {
        "内部状態": "なし。プロセスは起動しない"
      }
    }
    */
    [[nodiscard]] SandboxPrepareResult prepare(const SandboxPolicy& policy, const SandboxLaunchConfig& launch) const;
};

/*
{
  "責務": {
    "NullSandboxBackendOptions": "NullSandboxBackendの明示の許可を保持する"
  },
  "フィールド": {
    "allow_unenforced_policy": "強制できない項目を未隔離で受理するか。既定は拒否"
  },
  "補足": [
    "開発・テスト用の明示の逃げ道。本番の隔離としては使わない"
  ]
}
*/
struct NullSandboxBackendOptions {
    bool allow_unenforced_policy{false};
};

/*
{
  "責務": {
    "NullSandboxBackend": "隔離を一切強制しないことを報告する、開発・テスト用のbackend"
  },
  "処理": [
    "能力として隔離なし（provides_isolation=false）と、強制できる項目が空であることを報告する",
    "拒否の項目がある要求は、オプションで許可されていない限り受理しない"
  ],
  "フィールド": {
    "options": "明示の許可などの設定"
  }
}
*/
class NullSandboxBackend final : public SandboxBackend {
  public:
    /*
    {
      "責務": {
        "NullSandboxBackend": "オプションつきの未隔離backendを作る"
      },
      "引数": {
        "options": "明示の許可などの設定。既定は全て拒否"
      },
      "副作用": {
        "内部状態": "オプションを保持する"
      }
    }
    */
    explicit NullSandboxBackend(NullSandboxBackendOptions options = {});

    /*
    {
      "責務": {
        "name": "backendの識別名（null-sandbox）を返す"
      },
      "戻り値": {
        "name": "固定の識別名"
      }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": {
        "capabilities": "隔離なし、強制できる項目なしを報告する"
      },
      "戻り値": {
        "report": "provides_isolation=false、enforceable_features は空"
      }
    }
    */
    [[nodiscard]] SandboxCapabilityReport capabilities() const override;

    /*
    {
      "責務": {
        "allows_unenforced_policy": "未隔離での受理を明示の許可に従って返す"
      },
      "戻り値": {
        "allowed": "オプションで許可された場合のみtrue"
      }
    }
    */
    [[nodiscard]] bool allows_unenforced_policy() const noexcept override;

  private:
    NullSandboxBackendOptions options_{};
};

} // namespace kadoka::shogi::ai_package
