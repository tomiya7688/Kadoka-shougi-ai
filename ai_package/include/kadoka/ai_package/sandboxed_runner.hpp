#pragma once

#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/ai_package/sandbox_backend.hpp"
#include "kadoka/ai_package/sandbox_policy.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "SandboxedRunnerState": "AI Package実行の進行段階（作成・準備・実行中・終了・強制終了・失敗）を表す"
  },
  "処理": [
    "created から始まり、backend が受理すれば prepared、起動すれば running へ進む",
    "running から exited（自分で終了）か killed（強制終了）へ進む",
    "拒否・起動失敗・設定不正は failed へ進む"
  ]
}
*/
enum class SandboxedRunnerState {
    created,
    prepared,
    running,
    exited,
    killed,
    failed,
};

/*
{
  "責務": {
    "RunnerOutcome": "実行の最終結果の種類を表す。報告の判定に使う"
  },
  "処理": [
    "completed は終了コード0、nonzero_exit は0以外の終了、crashed はシグナルによる終了",
    "timed_out と cancelled は強制終了、残りは起動前の拒否や失敗を表す"
  ]
}
*/
enum class RunnerOutcome {
    completed,
    nonzero_exit,
    crashed,
    timed_out,
    cancelled,
    policy_rejected,
    refused_by_backend,
    refused_unisolated,
    launch_failed,
    invalid_config,
    internal_error,
};

/*
{
  "責務": {
    "StreamKind": "子プロセスの出力の流れ（標準出力・標準エラー）を区別する"
  },
  "処理": [
    "stdout と stderr を別々に捕捉するための印として使う"
  ]
}
*/
enum class StreamKind {
    standard_output,
    standard_error,
};

/*
{
  "責務": {
    "OutputChunk": "子プロセスが出力した1かたまりのバイト列と、その流れを保持する"
  },
  "フィールド": {
    "stream": "出力の流れ（標準出力か標準エラー）",
    "bytes": "出力されたバイト列（UTF-8 とは限らない）"
  }
}
*/
struct OutputChunk {
    StreamKind stream{StreamKind::standard_output};
    std::string bytes{};

    friend bool operator==(const OutputChunk&, const OutputChunk&) = default;
};

/*
{
  "責務": {
    "ProcessExit": "子プロセスの終了情報（終了コードまたはシグナル）を保持する"
  },
  "フィールド": {
    "exit_code": "正常に終了した場合の終了コード。シグナルで止まった場合は空",
    "signal": "シグナルで止まった場合のシグナル番号。正常終了なら空"
  }
}
*/
struct ProcessExit {
    std::optional<int> exit_code{};
    std::optional<int> signal{};

    friend bool operator==(const ProcessExit&, const ProcessExit&) = default;
};

/*
{
  "責務": {
    "CapturedStream": "1つの出力の流れを、上限つきで捕捉した結果を保持する"
  },
  "フィールド": {
    "text": "上限までに捕捉したバイト列",
    "total_bytes": "実際に出力された総バイト数（上限を超えても数える）",
    "truncated": "総バイト数が上限を超えて、一部を捨てたかどうか",
    "limit_bytes": "捕捉する上限バイト数"
  }
}
*/
struct CapturedStream {
    std::string text{};
    std::size_t total_bytes{0};
    bool truncated{false};
    std::size_t limit_bytes{0};

    /*
    {
      "責務": {
        "append": "出力のかたまりを上限まで取り込み、超えた分は捨てて打ち切りを記録する"
      },
      "引数": {
        "bytes": "取り込むバイト列"
      },
      "処理": [
        "総バイト数を必ず加算する",
        "上限までの残り容量だけを text へ追加する",
        "総バイト数が上限を超えていれば truncated を立てる"
      ],
      "副作用": {
        "内部状態": "text・total_bytes・truncated を更新する"
      }
    }
    */
    void append(std::string_view bytes);

    friend bool operator==(const CapturedStream&, const CapturedStream&) = default;
};

/*
{
  "責務": {
    "ProcessSession": "起動済みの子プロセス1件を操作する抽象インターフェース（起動後の読み取り・待機・強制終了）"
  },
  "処理": [
    "drain_output で、前回から溜まった出力を取り出す（待たない）",
    "wait_for_exit で、最長 slice の間だけ終了を待つ",
    "request_kill で強制終了を要求する（終了は wait_for_exit で確認する）"
  ],
  "補足": [
    "テストでは偽実装を使い、実プロセスを生成しない。時間の進みは wait_for_exit の slice で表す"
  ]
}
*/
class ProcessSession {
  public:
    /*
    {
      "責務": {
        "~ProcessSession": "派生クラスを基底ポインタ経由で安全に破棄する"
      },
      "副作用": {
        "内部状態": "派生クラスの後始末（パイプの解放など）を行う"
      }
    }
    */
    virtual ~ProcessSession() = default;

    /*
    {
      "責務": {
        "drain_output": "前回の呼び出し以降に溜まった出力を、発生順に取り出す"
      },
      "戻り値": {
        "chunks": "取り出した出力のかたまり。無ければ空"
      },
      "副作用": {
        "内部状態": "取り出した出力は内部から除く"
      }
    }
    */
    [[nodiscard]] virtual std::vector<OutputChunk> drain_output() = 0;

    /*
    {
      "責務": {
        "wait_for_exit": "最長 slice の間だけ終了を待ち、終了していれば終了情報を返す"
      },
      "引数": {
        "slice": "待つ最長時間。正の値"
      },
      "戻り値": {
        "exit": "終了していれば終了情報、まだなら空"
      }
    }
    */
    [[nodiscard]] virtual std::optional<ProcessExit> wait_for_exit(std::chrono::milliseconds slice) = 0;

    /*
    {
      "責務": {
        "request_kill": "子プロセスの強制終了を要求する"
      },
      "処理": [
        "終了の確認は行わない。確認は wait_for_exit で行う"
      ],
      "副作用": {
        "プロセス": "子プロセスへ終了シグナルを送る"
      }
    }
    */
    virtual void request_kill() = 0;
};

/*
{
  "責務": {
    "ProcessLauncher": "子プロセスを起動する唯一の入口を定める抽象インターフェース（注入して差し替える）"
  },
  "処理": [
    "起動してよいと判定された設定だけを受け取る",
    "起動に成功すれば ProcessSession を返し、失敗すれば空を返して理由を error へ入れる"
  ],
  "補足": [
    "本番では OS の子プロセス生成を行う派生クラス、テストでは偽の派生クラスを使う"
  ]
}
*/
class ProcessLauncher {
  public:
    /*
    {
      "責務": {
        "~ProcessLauncher": "派生クラスを基底ポインタ経由で安全に破棄する"
      },
      "副作用": {
        "内部状態": "派生クラスの後始末を行う"
      }
    }
    */
    virtual ~ProcessLauncher() = default;

    /*
    {
      "責務": {
        "launch": "設定に従って子プロセスを起動する"
      },
      "引数": {
        "launch": "起動する実行ファイル・引数・作業ディレクトリ・環境変数",
        "error": "起動に失敗した場合の理由を書き込む出力先"
      },
      "戻り値": {
        "session": "起動できた子プロセスの操作口。失敗時は空"
      },
      "副作用": {
        "プロセス": "子プロセスを生成する",
        "内部状態": "失敗時は error に理由を書く"
      }
    }
    */
    [[nodiscard]] virtual std::unique_ptr<ProcessSession> launch(const SandboxLaunchConfig& launch,
                                                                 std::string& error) = 0;
};

/*
{
  "責務": {
    "SandboxedRunnerOptions": "実行の時間・出力の上限・例外的な許可・キャンセルの設定を保持する"
  },
  "フィールド": {
    "timeout": "実行を強制終了するまでの最長時間。正の値",
    "poll_interval": "出力の取り出しと終了確認を行う間隔。正の値で timeout 以下",
    "stdout_limit_bytes": "標準出力の捕捉上限（バイト）",
    "stderr_limit_bytes": "標準エラーの捕捉上限（バイト）",
    "kill_grace_polls": "強制終了後に終了を確認する回数",
    "allow_unisolated": "隔離が必要な方針でも、未隔離で動く起動（隔離を提供しない backend、または強制できない項目を残した受理）を許すか。既定は拒否",
    "cancel_requested": "呼ばれるたびに中止要求の有無を返す関数。空なら中止しない"
  },
  "補足": [
    "既定値は保守的な値で、呼び出し側が必要に応じて変える"
  ]
}
*/
struct SandboxedRunnerOptions {
    std::chrono::milliseconds timeout{10000};
    std::chrono::milliseconds poll_interval{50};
    std::size_t stdout_limit_bytes{65536};
    std::size_t stderr_limit_bytes{65536};
    std::size_t kill_grace_polls{4};
    bool allow_unisolated{false};
    std::function<bool()> cancel_requested{};
};

/*
{
  "責務": {
    "SandboxedRunnerExitReport": "実行の最終状態・結果・終了情報・捕捉した出力を、構造化して保持する"
  },
  "フィールド": {
    "state": "最終的な進行段階",
    "outcome": "実行の最終結果の種類",
    "backend_name": "使った backend の識別名",
    "provides_isolation": "backend が OS レベルの隔離を提供するか",
    "unisolated": "隔離を伴わずに起動したか",
    "unsupported_features": "backend が強制できなかった項目",
    "exit_code": "終了コード。取れなければ空",
    "signal": "シグナル番号。取れなければ空",
    "elapsed": "実行に使った時間（論理時間。poll_interval の積み上げ）",
    "standard_output": "標準出力の捕捉結果",
    "standard_error": "標準エラーの捕捉結果",
    "message": "人が読むための日本語の理由"
  }
}
*/
struct SandboxedRunnerExitReport {
    SandboxedRunnerState state{SandboxedRunnerState::created};
    RunnerOutcome outcome{RunnerOutcome::invalid_config};
    std::string backend_name{};
    bool provides_isolation{false};
    bool unisolated{false};
    std::vector<SandboxFeature> unsupported_features{};
    std::optional<int> exit_code{};
    std::optional<int> signal{};
    std::chrono::milliseconds elapsed{0};
    CapturedStream standard_output{};
    CapturedStream standard_error{};
    std::string message{};
};

/*
{
  "責務": {
    "sandboxed_runner_state_name": "進行段階を固定の英小文字の名前へ変換する"
  },
  "引数": {
    "state": "変換する進行段階"
  },
  "戻り値": {
    "name": "created 等の固定名"
  },
  "処理": [
    "各 enum 値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view sandboxed_runner_state_name(SandboxedRunnerState state) noexcept;

/*
{
  "責務": {
    "runner_outcome_name": "実行結果の種類を固定の英小文字の名前へ変換する"
  },
  "引数": {
    "outcome": "変換する結果の種類"
  },
  "戻り値": {
    "name": "completed 等の固定名"
  },
  "処理": [
    "各 enum 値を固定の名前に対応付ける"
  ]
}
*/
[[nodiscard]] std::string_view runner_outcome_name(RunnerOutcome outcome) noexcept;

/*
{
  "責務": {
    "sandboxed_runner_transition_allowed": "進行段階の遷移が許されるかを判定する（状態機械の定義）"
  },
  "引数": {
    "from": "現在の段階",
    "to": "移りたい段階"
  },
  "戻り値": {
    "allowed": "許される遷移なら true"
  },
  "処理": [
    "created → prepared・failed",
    "prepared → running・failed",
    "running → exited・killed・failed",
    "exited・killed・failed からは遷移しない"
  ]
}
*/
[[nodiscard]] bool sandboxed_runner_transition_allowed(SandboxedRunnerState from, SandboxedRunnerState to) noexcept;

/*
{
  "責務": {
    "SandboxedRunner": "manifest から方針を作り、backend の判定を経てから AI プロセスを起動・監視・報告する"
  },
  "処理": [
    "オプションと起動設定を検査し、不正なら起動せず failed にする",
    "PolicyBuilder で方針を作り、SandboxBackend::prepare で判定する",
    "隔離が必要な方針で隔離を提供しない backend なら、明示の許可が無い限り起動しない",
    "起動の直前に SandboxBackend::apply_to_launch へ起動設定の複製を渡し、反映に失敗したら起動しない",
    "判定が通った後だけ ProcessLauncher で起動し、出力を上限つきで捕捉しながら終了を待つ",
    "timeout・キャンセルでは強制終了し、結果を構造化された報告として返す"
  ],
  "補足": [
    "1つの runner につき run は1回だけ呼べる。2回目は std::logic_error"
  ]
}
*/
class SandboxedRunner {
  public:
    /*
    {
      "責務": {
        "SandboxedRunner": "実行に必要な依存と設定を受け取り、未実行の runner を作る"
      },
      "引数": {
        "backend": "隔離の判定と能力報告を行う backend（参照を保持するので寿命は呼び出し側が守る）",
        "launcher": "子プロセスを起動する注入口（同じく寿命は呼び出し側が守る）",
        "manifest": "AI Package が要求する権限と資源",
        "launch": "起動するプロセスの設定",
        "options": "時間・出力の上限・例外的な許可・キャンセルの設定"
      },
      "副作用": {
        "内部状態": "依存と設定を保持し、状態を created にする"
      }
    }
    */
    SandboxedRunner(const SandboxBackend& backend, ProcessLauncher& launcher, ManifestPermissions manifest,
                    SandboxLaunchConfig launch, SandboxedRunnerOptions options = {});

    /*
    {
      "責務": {
        "run": "方針の作成・判定・起動・監視・報告を一度だけ行い、最終結果を返す"
      },
      "処理": [
        "オプション検査、方針作成、backend の判定、隔離の要否の判定の順に進む",
        "判定を通った後だけ起動し、poll_interval ごとに出力を捕捉して終了を確認する",
        "timeout・キャンセルでは強制終了し、grace の間だけ終了を待つ"
      ],
      "戻り値": {
        "report": "構造化された最終報告。失敗でも必ず返す"
      },
      "エラー": {
        "std::logic_error": "2回目以降の呼び出し（状態機械の不正な遷移を含む）"
      },
      "副作用": {
        "プロセス": "判定を通れば子プロセスを起動し、必要なら強制終了する",
        "内部状態": "状態を進める"
      }
    }
    */
    [[nodiscard]] SandboxedRunnerExitReport run();

    /*
    {
      "責務": {
        "state": "現在の進行段階を返す"
      },
      "戻り値": {
        "state": "現在の段階"
      }
    }
    */
    [[nodiscard]] SandboxedRunnerState state() const noexcept;

  private:
    /*
    {
      "責務": {
        "transition_to": "進行段階を遷移させ、許されない遷移なら例外にする"
      },
      "引数": {
        "next": "移る先の段階"
      },
      "エラー": {
        "std::logic_error": "状態機械で許されない遷移の場合"
      },
      "副作用": {
        "内部状態": "state_ を更新する"
      }
    }
    */
    void transition_to(SandboxedRunnerState next);

    /*
    {
      "責務": {
        "finish_failed": "失敗の結果を報告へ入れて、failed へ遷移させる"
      },
      "引数": {
        "report": "途中までの報告",
        "outcome": "失敗の種類",
        "message": "理由"
      },
      "戻り値": {
        "report": "失敗として確定した報告"
      },
      "副作用": {
        "内部状態": "state_ を failed にする"
      }
    }
    */
    [[nodiscard]] SandboxedRunnerExitReport finish_failed(SandboxedRunnerExitReport report, RunnerOutcome outcome,
                                                          std::string message);

    /*
    {
      "責務": {
        "drive": "起動済みの子プロセスを、終了・timeout・キャンセルまで監視する"
      },
      "引数": {
        "session": "監視する子プロセス",
        "report": "途中までの報告"
      },
      "戻り値": {
        "report": "監視結果を入れた報告"
      },
      "処理": [
        "出力を取り出し、キャンセル要求を確認し、poll_interval だけ終了を待つ",
        "終了していれば結果を確定し、超えた時間が timeout 以上なら強制終了する"
      ],
      "副作用": {
        "プロセス": "必要なら子プロセスを強制終了する",
        "内部状態": "状態を進める"
      }
    }
    */
    [[nodiscard]] SandboxedRunnerExitReport drive(ProcessSession& session, SandboxedRunnerExitReport& report);

    /*
    {
      "責務": {
        "stop": "子プロセスを強制終了し、grace の間だけ終了を確認して報告を確定する"
      },
      "引数": {
        "session": "強制終了する子プロセス",
        "report": "途中までの報告",
        "outcome": "強制終了の理由（timed_out か cancelled）",
        "message": "理由の説明"
      },
      "戻り値": {
        "report": "強制終了後の報告"
      },
      "副作用": {
        "プロセス": "終了シグナルを送る",
        "内部状態": "状態を killed にする"
      }
    }
    */
    [[nodiscard]] SandboxedRunnerExitReport stop(ProcessSession& session, SandboxedRunnerExitReport report,
                                                 RunnerOutcome outcome, std::string message);

    const SandboxBackend& backend_;
    ProcessLauncher& launcher_;
    ManifestPermissions manifest_;
    SandboxLaunchConfig launch_;
    SandboxedRunnerOptions options_;
    SandboxedRunnerState state_{SandboxedRunnerState::created};
    bool started_{false};
};

/*
{
  "責務": {
    "summarize_sandboxed_runner_report": "報告の要約を、固定の順序のJSON文字列へ変換する（捕捉した本文は含めない）"
  },
  "引数": {
    "report": "要約する報告"
  },
  "戻り値": {
    "json": "state・outcome・終了情報・出力の大きさ・理由を持つJSON文字列"
  },
  "処理": [
    "文字列は JSON の規則に従ってエスケープする",
    "捕捉した出力の本文は含めず、バイト数と打ち切りの有無だけを書く"
  ]
}
*/
[[nodiscard]] std::string summarize_sandboxed_runner_report(const SandboxedRunnerExitReport& report);

} // namespace kadoka::shogi::ai_package
