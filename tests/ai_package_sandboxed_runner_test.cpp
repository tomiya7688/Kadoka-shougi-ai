#include "kadoka/ai_package/sandbox_backend.hpp"
#include "kadoka/ai_package/sandbox_policy.hpp"
#include "kadoka/ai_package/sandboxed_runner.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

// 実行したチェックの件数と失敗件数。main の終了コードに使う。
int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "条件を1件検査し、失敗なら場所と説明を表示する"
  },
  "引数": {
    "ok": "検査する条件の結果",
    "expression": "条件の文字列（表示用）",
    "line": "検査の行番号"
  },
  "副作用": {
    "標準出力": "失敗時に場所を表示する",
    "内部状態": "件数を加算する"
  }
}
*/
void check(bool ok, const char* expression, int line) {
    ++g_assertions;
    if (!ok) {
        ++g_failures;
        std::printf("FAILED line %d: %s\n", line, expression);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/*
{
  "責務": {
    "FakeStats": "偽の子プロセスが起動・強制終了された回数と、最後の起動設定を記録する"
  },
  "フィールド": {
    "launches": "launch が呼ばれた回数",
    "kills": "request_kill が呼ばれた回数",
    "last_launch": "最後に渡された起動設定"
  }
}
*/
struct FakeStats {
    int launches{0};
    int kills{0};
    SandboxLaunchConfig last_launch{};
};

/*
{
  "責務": {
    "FakeScript": "偽の子プロセスの振る舞い（いつ終了するか、どの出力をいつ出すか）を定める"
  },
  "フィールド": {
    "exit_at_poll": "wait_for_exit が何回目の呼び出しで終了を返すか（1始まり）。空なら自分では終了しない",
    "exit_code": "自分で終了するときの終了コード",
    "signal": "自分で終了するときのシグナル番号",
    "exit_on_kill": "強制終了の要求の後、次の待機で終了シグナル9を返すか",
    "output_at_poll": "drain_output が呼ばれたときの待機回数ごとの出力"
  },
  "補足": [
    "時間は待機回数で表すので、実時計を使わずに決定的に検査できる"
  ]
}
*/
struct FakeScript {
    std::optional<std::size_t> exit_at_poll{};
    std::optional<int> exit_code{0};
    std::optional<int> signal{};
    bool exit_on_kill{true};
    std::map<std::size_t, std::vector<OutputChunk>> output_at_poll{};
};

/*
{
  "責務": {
    "FakeSession": "スクリプトに従って振る舞う偽の子プロセス（実プロセスは生成しない）"
  },
  "処理": [
    "drain_output は現在の待機回数に予約された出力を1回だけ返す",
    "wait_for_exit は待機回数を1増やし、スクリプトの終了点または強制終了後の終了を返す"
  ],
  "フィールド": {
    "script_": "振る舞いのスクリプト",
    "stats_": "起動と強制終了の記録（呼び出し側が所有する）",
    "polls_": "wait_for_exit が呼ばれた回数",
    "killed_": "強制終了が要求されたか"
  }
}
*/
class FakeSession final : public ProcessSession {
  public:
    /*
    {
      "責務": {
        "FakeSession": "スクリプトと記録先から偽の子プロセスを作る"
      },
      "引数": {
        "script": "振る舞いのスクリプト",
        "stats": "記録先"
      },
      "副作用": {
        "内部状態": "スクリプトを保持する"
      }
    }
    */
    FakeSession(FakeScript script, FakeStats& stats) : script_(std::move(script)), stats_(stats) {}

    /*
    {
      "責務": {
        "drain_output": "現在の待機回数に予約された出力を1回だけ返す"
      },
      "戻り値": {
        "chunks": "予約された出力。無ければ空"
      },
      "副作用": {
        "内部状態": "返した予約は削除する"
      }
    }
    */
    [[nodiscard]] std::vector<OutputChunk> drain_output() override {
        std::vector<OutputChunk> out;
        const auto it = script_.output_at_poll.find(polls_);
        if (it != script_.output_at_poll.end()) {
            out = std::move(it->second);
            script_.output_at_poll.erase(it);
        }
        return out;
    }

    /*
    {
      "責務": {
        "wait_for_exit": "待機回数を進め、終了点に達していれば終了情報を返す"
      },
      "引数": {
        "slice": "待つ時間（偽実装では使わない）"
      },
      "戻り値": {
        "exit": "終了していれば終了情報、まだなら空"
      },
      "副作用": {
        "内部状態": "待機回数を1増やす"
      }
    }
    */
    [[nodiscard]] std::optional<ProcessExit> wait_for_exit(std::chrono::milliseconds) override {
        ++polls_;
        if (killed_ && script_.exit_on_kill) {
            return ProcessExit{std::nullopt, 9};
        }
        if (script_.exit_at_poll && polls_ == *script_.exit_at_poll) {
            return ProcessExit{script_.exit_code, script_.signal};
        }
        return std::nullopt;
    }

    /*
    {
      "責務": {
        "request_kill": "強制終了が要求されたことを記録する"
      },
      "副作用": {
        "内部状態": "killed_ を立て、記録先の kills を加算する"
      }
    }
    */
    void request_kill() override {
        if (!killed_) {
            ++stats_.kills;
        }
        killed_ = true;
    }

  private:
    FakeScript script_;
    FakeStats& stats_;
    std::size_t polls_{0};
    bool killed_{false};
};

/*
{
  "責務": {
    "FakeLauncher": "起動要求を記録し、偽の子プロセスを返す注入用の launcher"
  },
  "処理": [
    "起動の失敗を指定されていれば、理由を書いて空を返す",
    "そうでなければ FakeSession を作って返す"
  ],
  "フィールド": {
    "script_": "起動される偽の子プロセスの振る舞い",
    "stats_": "記録先",
    "fail_launch_": "起動を失敗させるか"
  }
}
*/
class FakeLauncher final : public ProcessLauncher {
  public:
    /*
    {
      "責務": {
        "FakeLauncher": "振る舞いと記録先を受け取り、偽の launcher を作る"
      },
      "引数": {
        "script": "起動される偽の子プロセスの振る舞い",
        "stats": "記録先",
        "fail_launch": "起動を失敗させるなら true"
      },
      "副作用": {
        "内部状態": "振る舞いと設定を保持する"
      }
    }
    */
    FakeLauncher(FakeScript script, FakeStats& stats, bool fail_launch = false)
        : script_(std::move(script)), stats_(stats), fail_launch_(fail_launch) {}

    /*
    {
      "責務": {
        "launch": "起動要求を記録し、偽の子プロセスを返す"
      },
      "引数": {
        "launch": "起動設定",
        "error": "失敗時の理由の出力先"
      },
      "戻り値": {
        "session": "偽の子プロセス。失敗時は空"
      },
      "副作用": {
        "内部状態": "起動回数と最後の起動設定を記録する"
      }
    }
    */
    [[nodiscard]] std::unique_ptr<ProcessSession> launch(const SandboxLaunchConfig& launch,
                                                         std::string& error) override {
        ++stats_.launches;
        stats_.last_launch = launch;
        if (fail_launch_) {
            error = "実行ファイルが見つかりません";
            return nullptr;
        }
        return std::make_unique<FakeSession>(script_, stats_);
    }

  private:
    FakeScript script_;
    FakeStats& stats_;
    bool fail_launch_{false};
};

/*
{
  "責務": {
    "FakeIsolatedBackend": "隔離を提供すると報告し、指定の項目だけを強制できる偽の backend"
  },
  "フィールド": {
    "features_": "強制できると報告する項目の一覧"
  }
}
*/
class FakeIsolatedBackend final : public SandboxBackend {
  public:
    /*
    {
      "責務": {
        "FakeIsolatedBackend": "強制できる項目の一覧から偽の backend を作る"
      },
      "引数": {
        "features": "強制できると報告する項目"
      },
      "副作用": {
        "内部状態": "項目の一覧を保持する"
      }
    }
    */
    explicit FakeIsolatedBackend(std::vector<SandboxFeature> features) : features_(std::move(features)) {}

    /*
    {
      "責務": {
        "name": "偽 backend の識別名を返す"
      },
      "戻り値": {
        "name": "fake-isolated"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "fake-isolated";
    }

    /*
    {
      "責務": {
        "capabilities": "隔離を提供すると報告し、強制できる項目を返す"
      },
      "戻り値": {
        "report": "provides_isolation=true と指定の項目"
      }
    }
    */
    [[nodiscard]] SandboxCapabilityReport capabilities() const override {
        SandboxCapabilityReport report{};
        report.backend_name = name();
        report.provides_isolation = true;
        report.enforceable_features = features_;
        return report;
    }

  private:
    std::vector<SandboxFeature> features_;
};

/*
{
  "責務": {
    "all_features": "全ての強制項目の一覧を返す（隔離を全部強制できる backend の模擬に使う）"
  },
  "戻り値": {
    "features": "SandboxFeature の全種類"
  }
}
*/
std::vector<SandboxFeature> all_features() {
    return {
        SandboxFeature::network,       SandboxFeature::filesystem_read,    SandboxFeature::filesystem_write,
        SandboxFeature::child_process, SandboxFeature::native_library,     SandboxFeature::environment,
        SandboxFeature::gpu,           SandboxFeature::cpu_limit,          SandboxFeature::memory_limit,
        SandboxFeature::vram_limit,    SandboxFeature::allowlist_contents,
    };
}

/*
{
  "責務": {
    "PartialIsolatedBackend": "隔離を提供するが一部の項目だけ強制でき、未隔離の受理を明示で許す偽 backend を作る"
  },
  "引数": {
    "features": "強制できると報告する項目"
  },
  "副作用": {
    "内部状態": "項目の一覧を保持する"
  }
}
*/
class PartialIsolatedBackend final : public SandboxBackend {
  public:
    explicit PartialIsolatedBackend(std::vector<SandboxFeature> features) : features_(std::move(features)) {}

    /*
    {
      "責務": {
        "name": "偽 backend の識別名を返す"
      },
      "戻り値": {
        "name": "partial-isolated"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "partial-isolated";
    }

    /*
    {
      "責務": {
        "capabilities": "隔離を提供すると報告し、強制できる項目を返す"
      },
      "戻り値": {
        "report": "provides_isolation=true と指定の項目"
      }
    }
    */
    [[nodiscard]] SandboxCapabilityReport capabilities() const override {
        SandboxCapabilityReport report{};
        report.backend_name = name();
        report.provides_isolation = true;
        report.enforceable_features = features_;
        return report;
    }

    /*
    {
      "責務": {
        "allows_unenforced_policy": "強制できない項目の未隔離での受理を許可する（明示の許可を模擬する）"
      },
      "戻り値": {
        "allowed": "常にtrue"
      }
    }
    */
    [[nodiscard]] bool allows_unenforced_policy() const noexcept override {
        return true;
    }

  private:
    std::vector<SandboxFeature> features_;
};

/*
{
  "責務": {
    "ApplyingBackend": "apply_to_launch で起動設定を書き換える、または失敗する偽の backend"
  },
  "フィールド": {
    "succeed_": "反映を成功させるか"
  }
}
*/
class ApplyingBackend final : public SandboxBackend {
  public:
    /*
    {
      "責務": {
        "ApplyingBackend": "反映の成否を指定して偽の backend を作る"
      },
      "引数": {
        "succeed": "反映を成功させるなら true"
      }
    }
    */
    explicit ApplyingBackend(bool succeed) : succeed_(succeed) {}

    /*
    {
      "責務": {
        "name": "偽 backend の識別名を返す"
      },
      "戻り値": {
        "name": "fake-applying"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "fake-applying";
    }

    /*
    {
      "責務": {
        "capabilities": "隔離を提供し、全項目を強制できると報告する"
      },
      "戻り値": {
        "report": "全項目を含む能力の報告"
      }
    }
    */
    [[nodiscard]] SandboxCapabilityReport capabilities() const override {
        return SandboxCapabilityReport{name(),
                                       true,
                                       {SandboxFeature::network, SandboxFeature::filesystem_read,
                                        SandboxFeature::filesystem_write, SandboxFeature::child_process,
                                        SandboxFeature::native_library, SandboxFeature::environment,
                                        SandboxFeature::gpu, SandboxFeature::cpu_limit, SandboxFeature::memory_limit,
                                        SandboxFeature::vram_limit, SandboxFeature::allowlist_contents}};
    }

    /*
    {
      "責務": {
        "apply_to_launch": "成功指定なら引数を1つ足し、失敗指定なら理由を書いて false を返す"
      },
      "引数": {
        "policy": "使わない",
        "launch": "書き換える起動設定",
        "error": "理由の出力先"
      },
      "戻り値": {
        "applied": "成功指定なら true"
      }
    }
    */
    [[nodiscard]] bool apply_to_launch(const SandboxPolicy&, SandboxLaunchConfig& launch,
                                       std::string& error) const override {
        if (!succeed_) {
            error = "limit unavailable";
            return false;
        }
        launch.arguments.push_back("--limited");
        return true;
    }

  private:
    bool succeed_;
};

/*
{
  "責務": {
    "ThrowingBackend": "name または capabilities のどちらかで例外を投げる偽 backend を作る"
  },
  "引数": {
    "throw_in_name": "true なら name()、false なら capabilities() で例外を投げる"
  },
  "副作用": {
    "内部状態": "例外を投げる場所を保持する"
  }
}
*/
class ThrowingBackend final : public SandboxBackend {
  public:
    explicit ThrowingBackend(bool throw_in_name) : throw_in_name_(throw_in_name) {}

    /*
    {
      "責務": {
        "name": "名前を返す。throw_in_name のときは例外を投げる"
      },
      "戻り値": {
        "name": "throwing"
      },
      "エラー": {
        "std::runtime_error": "throw_in_name が true の場合"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        if (throw_in_name_)
            throw std::runtime_error("name が失敗しました");
        return "throwing";
    }

    /*
    {
      "責務": {
        "capabilities": "能力を返す。throw_in_name が false のときは例外を投げる"
      },
      "戻り値": {
        "report": "隔離を提供すると報告する能力"
      },
      "エラー": {
        "std::runtime_error": "throw_in_name が false の場合"
      }
    }
    */
    [[nodiscard]] SandboxCapabilityReport capabilities() const override {
        if (!throw_in_name_)
            throw std::runtime_error("capabilities が失敗しました");
        SandboxCapabilityReport report{};
        report.backend_name = "throwing";
        report.provides_isolation = true;
        report.enforceable_features = all_features();
        return report;
    }

  private:
    bool throw_in_name_;
};

/*
{
  "責務": {
    "sample_launch": "テスト用の起動設定を作る"
  },
  "戻り値": {
    "launch": "実行ファイル・引数・作業ディレクトリ・環境変数を持つ起動設定"
  }
}
*/
SandboxLaunchConfig sample_launch() {
    SandboxLaunchConfig launch{};
    launch.executable = "/opt/ai/bot";
    launch.arguments = {"--stdio"};
    launch.working_directory = "/opt/ai";
    launch.environment = {{"LANG", "C"}};
    return launch;
}

/*
{
  "責務": {
    "sample_options": "テスト用の既定オプションを作る（timeout 500ms、poll 100ms）"
  },
  "戻り値": {
    "options": "検査の既定の設定"
  }
}
*/
SandboxedRunnerOptions sample_options() {
    SandboxedRunnerOptions options{};
    options.timeout = std::chrono::milliseconds(500);
    options.poll_interval = std::chrono::milliseconds(100);
    options.kill_grace_polls = 2;
    return options;
}

/*
{
  "責務": {
    "network_manifest": "ネットワークを1件要求する有効なmanifestを作る"
  },
  "戻り値": {
    "manifest": "権限を1件含むmanifest"
  }
}
*/
ManifestPermissions network_manifest() {
    ManifestPermissions manifest{};
    manifest.permissions = {
        {PermissionKind::network, "api.example.com", "モデル配布元から重みを取得するため"},
    };
    return manifest;
}

/*
{
  "責務": {
    "run_case": "backend・launcher・manifest・オプションから runner を作って実行する"
  },
  "引数": {
    "backend": "判定に使う backend",
    "launcher": "起動に使う偽の launcher",
    "manifest": "要求する権限と資源",
    "options": "実行の設定",
    "launch": "起動設定"
  },
  "戻り値": {
    "report": "実行の最終報告"
  }
}
*/
SandboxedRunnerExitReport run_case(const SandboxBackend& backend, ProcessLauncher& launcher,
                                   ManifestPermissions manifest, SandboxedRunnerOptions options = sample_options(),
                                   SandboxLaunchConfig launch = sample_launch()) {
    SandboxedRunner runner(backend, launcher, std::move(manifest), std::move(launch), std::move(options));
    return runner.run();
}

} // namespace

int main() {
    // 1. 状態機械の遷移表：許される遷移と、終了後に戻れないことを確かめる
    {
        CHECK(sandboxed_runner_transition_allowed(SandboxedRunnerState::created, SandboxedRunnerState::prepared));
        CHECK(sandboxed_runner_transition_allowed(SandboxedRunnerState::prepared, SandboxedRunnerState::running));
        CHECK(sandboxed_runner_transition_allowed(SandboxedRunnerState::running, SandboxedRunnerState::exited));
        CHECK(sandboxed_runner_transition_allowed(SandboxedRunnerState::running, SandboxedRunnerState::killed));
        CHECK(sandboxed_runner_transition_allowed(SandboxedRunnerState::created, SandboxedRunnerState::failed));
        CHECK(!sandboxed_runner_transition_allowed(SandboxedRunnerState::created, SandboxedRunnerState::running));
        CHECK(!sandboxed_runner_transition_allowed(SandboxedRunnerState::exited, SandboxedRunnerState::running));
        CHECK(!sandboxed_runner_transition_allowed(SandboxedRunnerState::killed, SandboxedRunnerState::exited));
        CHECK(!sandboxed_runner_transition_allowed(SandboxedRunnerState::failed, SandboxedRunnerState::prepared));
        CHECK(sandboxed_runner_state_name(SandboxedRunnerState::killed) == "killed");
    }

    // 2. 結果の名前は固定の文字列で返る
    {
        CHECK(runner_outcome_name(RunnerOutcome::timed_out) == "timed_out");
        CHECK(runner_outcome_name(RunnerOutcome::refused_by_backend) == "refused_by_backend");
    }

    // 3. 出力の捕捉器：上限までは取り込み、超えた分は捨てて打ち切りを記録する
    {
        CapturedStream stream{};
        stream.limit_bytes = 5;
        stream.append("abc");
        CHECK(stream.text == "abc");
        CHECK(!stream.truncated);
        stream.append("defgh");
        CHECK(stream.text == "abcde");
        CHECK(stream.truncated);
        CHECK(stream.total_bytes == 8);
    }

    // 4. 正常終了：全項目を強制できる backend なら、既定拒否の方針でも起動し、出力を捕捉する
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 3;
        script.exit_code = 0;
        script.output_at_poll[1] = {{StreamKind::standard_output, "hello"}};
        script.output_at_poll[3] = {{StreamKind::standard_error, "warn"}};
        FakeLauncher launcher(script, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{});
        CHECK(report.outcome == RunnerOutcome::completed);
        CHECK(report.state == SandboxedRunnerState::exited);
        CHECK(report.exit_code == std::optional<int>(0));
        CHECK(report.standard_output.text == "hello");
        CHECK(report.standard_error.text == "warn");
        CHECK(report.elapsed == std::chrono::milliseconds(300));
        CHECK(stats.launches == 1);
        CHECK(report.backend_name == "fake-isolated");
        CHECK(report.provides_isolation);
        CHECK(!report.unisolated);
        CHECK(stats.last_launch.executable == "/opt/ai/bot");
    }

    // 5. null backend で隔離が必要な要求は backend が拒否し、プロセスは起動しない
    {
        const NullSandboxBackend backend{};
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, network_manifest());
        CHECK(report.outcome == RunnerOutcome::refused_by_backend);
        CHECK(report.state == SandboxedRunnerState::failed);
        CHECK(stats.launches == 0);
        // 許可した network は強制対象外。拒否の child_process が未対応として挙がる
        CHECK(std::find(report.unsupported_features.begin(), report.unsupported_features.end(),
                        SandboxFeature::child_process) != report.unsupported_features.end());
        CHECK(report.backend_name == "null-sandbox");
    }

    // 5b. 既定拒否の方針は強制項目を持つので、空の manifest でも null backend は拒否する
    {
        const NullSandboxBackend backend{};
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{});
        CHECK(report.outcome == RunnerOutcome::refused_by_backend);
        CHECK(stats.launches == 0);
    }

    // 6. 未隔離の明示許可があっても、隔離が必要な方針は runner が起動を拒否する
    {
        NullSandboxBackendOptions backend_options{};
        backend_options.allow_unenforced_policy = true;
        const NullSandboxBackend backend(backend_options);
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, network_manifest());
        CHECK(report.outcome == RunnerOutcome::refused_unisolated);
        CHECK(report.state == SandboxedRunnerState::failed);
        CHECK(stats.launches == 0);
    }

    // 7. 未隔離の明示許可を runner でも与えると、未隔離のまま起動し、その事実を報告する
    {
        NullSandboxBackendOptions backend_options{};
        backend_options.allow_unenforced_policy = true;
        const NullSandboxBackend backend(backend_options);
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 2;
        FakeLauncher launcher(script, stats);

        SandboxedRunnerOptions options = sample_options();
        options.allow_unisolated = true;
        const SandboxedRunnerExitReport report = run_case(backend, launcher, network_manifest(), options);
        CHECK(report.outcome == RunnerOutcome::completed);
        CHECK(report.unisolated);
        CHECK(stats.launches == 1);
    }

    // 8. 全項目を強制できる隔離 backend なら、要求された方針でも起動する
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 1;
        FakeLauncher launcher(script, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, network_manifest());
        CHECK(report.outcome == RunnerOutcome::completed);
        CHECK(report.provides_isolation);
        CHECK(!report.unisolated);
    }

    // 9. 隔離 backend が要求項目を強制できなければ、未対応の項目つきで拒否する
    {
        const FakeIsolatedBackend backend({SandboxFeature::gpu});
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, network_manifest());
        CHECK(report.outcome == RunnerOutcome::refused_by_backend);
        CHECK(stats.launches == 0);
    }

    // 10. timeout：自分では終わらないプロセスを強制終了し、終了シグナルを報告する
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{});
        CHECK(report.outcome == RunnerOutcome::timed_out);
        CHECK(report.state == SandboxedRunnerState::killed);
        CHECK(stats.kills == 1);
        CHECK(report.elapsed >= std::chrono::milliseconds(500));
        CHECK(report.signal == std::optional<int>(9));
        CHECK(!report.exit_code.has_value());
    }

    // 11. クラッシュ：シグナルで止まったプロセスは crashed と報告し、runner は落ちない
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 2;
        script.exit_code = std::nullopt;
        script.signal = 11;
        FakeLauncher launcher(script, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{});
        CHECK(report.outcome == RunnerOutcome::crashed);
        CHECK(report.state == SandboxedRunnerState::exited);
        CHECK(report.signal == std::optional<int>(11));
        CHECK(!report.exit_code.has_value());
    }

    // 12. 0以外の終了コードは nonzero_exit と報告する
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 1;
        script.exit_code = 3;
        FakeLauncher launcher(script, stats);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{});
        CHECK(report.outcome == RunnerOutcome::nonzero_exit);
        CHECK(report.exit_code == std::optional<int>(3));
    }

    // 13. キャンセル：中止要求を受けたら強制終了し、経過時間は待った分だけになる
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        int calls = 0;
        SandboxedRunnerOptions options = sample_options();
        options.cancel_requested = [&calls]() {
            ++calls;
            return calls >= 3;
        };
        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{}, options);
        CHECK(report.outcome == RunnerOutcome::cancelled);
        CHECK(report.state == SandboxedRunnerState::killed);
        CHECK(stats.kills == 1);
        CHECK(report.elapsed == std::chrono::milliseconds(300));
    }

    // 14. 起動失敗：launcher が失敗を返したら launch_failed とし、理由を残す
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats, true);

        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{});
        CHECK(report.outcome == RunnerOutcome::launch_failed);
        CHECK(report.state == SandboxedRunnerState::failed);
        CHECK(stats.launches == 1);
        CHECK(report.message.find("起動に失敗") != std::string::npos);
    }

    // 15. 設定の不正は起動前に拒否する（timeout が0、poll が timeout 超え、作業ディレクトリが空）
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        SandboxedRunnerOptions zero_timeout = sample_options();
        zero_timeout.timeout = std::chrono::milliseconds(0);
        const SandboxedRunnerExitReport a = run_case(backend, launcher, ManifestPermissions{}, zero_timeout);
        CHECK(a.outcome == RunnerOutcome::invalid_config);

        SandboxedRunnerOptions long_poll = sample_options();
        long_poll.poll_interval = std::chrono::milliseconds(1000);
        const SandboxedRunnerExitReport b = run_case(backend, launcher, ManifestPermissions{}, long_poll);
        CHECK(b.outcome == RunnerOutcome::invalid_config);

        SandboxLaunchConfig no_dir = sample_launch();
        no_dir.working_directory.clear();
        const SandboxedRunnerExitReport c =
            run_case(backend, launcher, ManifestPermissions{}, sample_options(), no_dir);
        CHECK(c.outcome == RunnerOutcome::invalid_config);
        CHECK(c.state == SandboxedRunnerState::failed);
        CHECK(stats.launches == 0);
    }

    // 16. 方針を作れない manifest（理由が空）は policy_rejected とし、起動しない
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeLauncher launcher(FakeScript{}, stats);

        ManifestPermissions bad{};
        bad.permissions = {{PermissionKind::network, "api.example.com", ""}};
        const SandboxedRunnerExitReport report = run_case(backend, launcher, bad);
        CHECK(report.outcome == RunnerOutcome::policy_rejected);
        CHECK(stats.launches == 0);
    }

    // 17. 上限つきの捕捉：上限を超えた出力は切り詰め、総バイト数は数え続ける
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 3;
        script.output_at_poll[1] = {{StreamKind::standard_output, "abcdef"}};
        script.output_at_poll[2] = {{StreamKind::standard_output, "gh"}};
        FakeLauncher launcher(script, stats);

        SandboxedRunnerOptions options = sample_options();
        options.stdout_limit_bytes = 4;
        const SandboxedRunnerExitReport report = run_case(backend, launcher, ManifestPermissions{}, options);
        CHECK(report.standard_output.text == "abcd");
        CHECK(report.standard_output.truncated);
        CHECK(report.standard_output.total_bytes == 8);
    }

    // 18. run は1つの runner につき1回だけ。2回目は logic_error
    {
        const FakeIsolatedBackend backend(all_features());
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 1;
        FakeLauncher launcher(script, stats);

        SandboxedRunner runner(backend, launcher, ManifestPermissions{}, sample_launch(), sample_options());
        const SandboxedRunnerExitReport first = runner.run();
        CHECK(first.outcome == RunnerOutcome::completed);
        bool threw = false;
        try {
            (void)runner.run();
        } catch (const std::logic_error&) {
            threw = true;
        }
        CHECK(threw);
    }

    // 19. 要約 JSON は固定の順序で、引用符や改行をエスケープし、本文を含めない
    {
        SandboxedRunnerExitReport report{};
        report.state = SandboxedRunnerState::killed;
        report.outcome = RunnerOutcome::timed_out;
        report.backend_name = "null-sandbox";
        report.unsupported_features = {SandboxFeature::network};
        report.message = "a\"b\n";
        report.standard_output.text = "secret-body";
        report.standard_output.total_bytes = 11;
        report.standard_output.limit_bytes = 64;

        const std::string json = summarize_sandboxed_runner_report(report);
        CHECK(json.find("\"outcome\":\"timed_out\"") != std::string::npos);
        CHECK(json.find("a\\\"b\\n") != std::string::npos);
        CHECK(json.find("\"unsupported_features\":[\"network\"]") != std::string::npos);
        CHECK(json.find("\"exit_code\":null") != std::string::npos);
        CHECK(json.find("secret-body") == std::string::npos);
    }

    // 20. 強制できない項目を未隔離で受理した場合（provides_isolation=true でも）、未隔離として報告する
    {
        const PartialIsolatedBackend backend({SandboxFeature::gpu});
        FakeStats stats{};
        FakeScript script{};
        script.exit_at_poll = 1;
        FakeLauncher launcher(script, stats);

        // 既定の同意（allow_unisolated=false）では、未隔離の受理でも起動しない
        {
            FakeStats refused_stats{};
            FakeLauncher refused_launcher(script, refused_stats);
            const SandboxedRunnerExitReport refused = run_case(backend, refused_launcher, network_manifest());
            CHECK(refused.outcome == RunnerOutcome::refused_unisolated);
            CHECK(refused_stats.launches == 0);
        }

        // runner の同意を明示した場合だけ、未隔離として起動する
        SandboxedRunnerOptions options = sample_options();
        options.allow_unisolated = true;
        const SandboxedRunnerExitReport report = run_case(backend, launcher, network_manifest(), options);
        CHECK(report.outcome == RunnerOutcome::completed);
        CHECK(report.provides_isolation);
        CHECK(report.unisolated);
        // 読み取り範囲が空の方針では filesystem_read が必須で、強制できないため未対応の一覧に残る
        CHECK(std::find(report.unsupported_features.begin(), report.unsupported_features.end(),
                        SandboxFeature::filesystem_read) != report.unsupported_features.end());
        CHECK(stats.launches == 1);
    }

    // 21. backend の name・capabilities が例外を投げても run() は漏らさず、internal_error として報告し、起動しない
    {
        for (const bool throw_in_name : {true, false}) {
            const ThrowingBackend backend(throw_in_name);
            FakeStats stats{};
            FakeLauncher launcher(FakeScript{}, stats);

            SandboxedRunnerExitReport report{};
            bool escaped = false;
            try {
                report = run_case(backend, launcher, network_manifest());
            } catch (const std::exception&) {
                escaped = true;
            }
            CHECK(!escaped);
            CHECK(report.outcome == RunnerOutcome::internal_error);
            CHECK(report.state == SandboxedRunnerState::failed);
            CHECK(stats.launches == 0);
        }
    }

    // 22. apply_to_launch の書き換えは起動へ反映し、失敗したら起動しない
    {
        for (const bool succeed : {true, false}) {
            const ApplyingBackend backend(succeed);
            FakeStats stats{};
            FakeScript script{};
            script.exit_at_poll = 1;
            script.exit_code = 0;
            FakeLauncher launcher(script, stats);

            const SandboxedRunnerExitReport report = run_case(backend, launcher, network_manifest());
            if (succeed) {
                CHECK(report.outcome == RunnerOutcome::completed);
                CHECK(stats.launches == 1);
                CHECK(!stats.last_launch.arguments.empty() && stats.last_launch.arguments.back() == "--limited");
            } else {
                CHECK(report.outcome == RunnerOutcome::refused_by_backend);
                CHECK(report.state == SandboxedRunnerState::failed);
                CHECK(report.message.find("limit unavailable") != std::string::npos);
                CHECK(stats.launches == 0);
            }
        }
    }

    std::printf("assertions: %d, failures: %d\n", g_assertions, g_failures);
    return g_failures == 0 ? 0 : 1;
}
