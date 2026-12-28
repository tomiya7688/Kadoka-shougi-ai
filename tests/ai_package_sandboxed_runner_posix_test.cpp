/*
{
  "責務": {
    "ai_package_sandboxed_runner_posix_test": "SandboxedRunner と PosixProcessLauncher を組み合わせ、実プロセスで完了・timeout・クラッシュ隔離・キャンセル・起動失敗を検査する"
  },
  "依存": ["kadoka_shogi_ai_package"]
}
*/

#include "kadoka/ai_package/posix_process_launcher.hpp"
#include "kadoka/ai_package/sandbox_backend.hpp"
#include "kadoka/ai_package/sandbox_policy.hpp"
#include "kadoka/ai_package/sandboxed_runner.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <exception>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/types.h>
#include <thread>
#include <utility>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

/*
{
  "責務": {
    "require": "条件が偽なら検査項目名を付けて例外を投げる"
  },
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時に表示する検査項目名"
  },
  "戻り値": "なし",
  "エラー": "条件が偽なら std::runtime_error を投げる"
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("sandboxed runner posix check failed: " + message);
    }
}

/*
{
  "責務": {
    "make_launch": "実行ファイルと引数だけを指定した起動設定を作る"
  },
  "引数": {
    "executable": "起動する絶対パスの実行ファイル",
    "arguments": "実行ファイルへ渡す引数"
  },
  "戻り値": {
    "launch": "作業ディレクトリを / にした起動設定"
  }
}
*/
SandboxLaunchConfig make_launch(std::string executable, std::vector<std::string> arguments) {
    SandboxLaunchConfig launch;
    launch.executable = std::move(executable);
    launch.arguments = std::move(arguments);
    launch.working_directory = "/";
    return launch;
}

/*
{
  "責務": {
    "run_real": "未隔離を明示許可した NullSandboxBackend と実プロセス launcher で runner を1回実行する"
  },
  "処理": [
    "NullSandboxBackend を未隔離の明示許可つきで作る",
    "PosixProcessLauncher と既定拒否の空 manifest で SandboxedRunner を作る",
    "run を1回呼び、報告を返す"
  ],
  "引数": {
    "launch": "起動設定",
    "options": "timeout・poll・キャンセルなどの設定。allow_unisolated は本関数で真にする"
  },
  "戻り値": {
    "report": "runner の終了報告"
  },
  "副作用": "子プロセスを1つ起動し、終了まで待つ"
}
*/
SandboxedRunnerExitReport run_real(const SandboxLaunchConfig& launch, SandboxedRunnerOptions options) {
    const NullSandboxBackend backend(NullSandboxBackendOptions{true});
    PosixProcessLauncher launcher;
    options.allow_unisolated = true;
    SandboxedRunner runner(backend, launcher, ManifestPermissions{}, launch, options);
    return runner.run();
}

/*
{
  "責務": {
    "sample_options": "実プロセス検査用の既定オプション（timeout 2秒、poll 20ms）を作る"
  },
  "戻り値": {
    "options": "実プロセス検査用のオプション"
  }
}
*/
SandboxedRunnerOptions sample_options() {
    SandboxedRunnerOptions options;
    options.timeout = std::chrono::milliseconds(2000);
    options.poll_interval = std::chrono::milliseconds(20);
    return options;
}

/*
{
  "責務": {
    "test_completed_with_output": "正常終了する子の出力と終了コード0を捕捉できることを確かめる"
  },
  "処理": [
    "標準出力と標準エラーへ書いて0で終わる子を起動する",
    "完了の報告と捕捉された出力を確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_completed_with_output() {
    const SandboxedRunnerExitReport report =
        run_real(make_launch("/bin/sh", {"-c", "echo out; echo err >&2; exit 0"}), sample_options());
    require(report.outcome == RunnerOutcome::completed, "normal child must be completed");
    require(report.state == SandboxedRunnerState::exited, "completed child must end in exited");
    require(report.exit_code == std::optional<int>(0), "exit code must be 0");
    require(report.standard_output.text == "out\n", "stdout must be captured");
    require(report.standard_error.text == "err\n", "stderr must be captured");
}

/*
{
  "責務": {
    "test_nonzero_exit_is_reported": "0以外の終了コードを nonzero_exit として報告することを確かめる"
  },
  "処理": [
    "3で終わる子を起動する",
    "nonzero_exit と終了コード3を確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_nonzero_exit_is_reported() {
    const SandboxedRunnerExitReport report = run_real(make_launch("/bin/sh", {"-c", "exit 3"}), sample_options());
    require(report.outcome == RunnerOutcome::nonzero_exit, "exit 3 must be nonzero_exit");
    require(report.exit_code == std::optional<int>(3), "exit code must be 3");
    require(!report.signal.has_value(), "normal exit must not report a signal");
}

/*
{
  "責務": {
    "test_timeout_kills_child": "自分では終わらない子を timeout で強制終了し、SIGKILL を報告することを確かめる"
  },
  "処理": [
    "10秒眠る子を起動し、timeout を300msにする",
    "timed_out・killed・SIGKILL（9）と経過時間を確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_timeout_kills_child() {
    SandboxedRunnerOptions options = sample_options();
    options.timeout = std::chrono::milliseconds(300);
    const SandboxedRunnerExitReport report = run_real(make_launch("/bin/sleep", {"10"}), options);
    require(report.outcome == RunnerOutcome::timed_out, "sleeping child must time out");
    require(report.state == SandboxedRunnerState::killed, "timed out child must end in killed");
    require(report.signal == std::optional<int>(9), "timeout kill must report SIGKILL");
    require(!report.exit_code.has_value(), "killed child must not report an exit code");
    require(report.elapsed >= std::chrono::milliseconds(300), "elapsed must reach the timeout");
}

/*
{
  "責務": {
    "test_crash_is_isolated": "子がシグナルで落ちても runner が報告を返し、呼び出し側のプロセスが残ることを確かめる"
  },
  "処理": [
    "子が自分に SIGSEGV を送って落ちる起動をする",
    "crashed と SIGSEGV（11）、exited の状態を確かめる",
    "続けて正常な子を別の runner で動かし、隔離後も実行できることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_crash_is_isolated() {
    const SandboxedRunnerExitReport crashed =
        run_real(make_launch("/bin/sh", {"-c", "kill -s SEGV $$"}), sample_options());
    require(crashed.outcome == RunnerOutcome::crashed, "self-SIGSEGV child must be crashed");
    require(crashed.state == SandboxedRunnerState::exited, "crashed child must end in exited");
    require(crashed.signal == std::optional<int>(11), "crash must report SIGSEGV");
    require(!crashed.exit_code.has_value(), "crashed child must not report an exit code");

    const SandboxedRunnerExitReport after =
        run_real(make_launch("/bin/sh", {"-c", "echo still-alive"}), sample_options());
    require(after.outcome == RunnerOutcome::completed, "runner must work after a crash");
    require(after.standard_output.text == "still-alive\n", "output after a crash must be captured");
}

/*
{
  "責務": {
    "test_cancel_kills_child": "キャンセル要求で子を強制終了し、cancelled として報告することを確かめる"
  },
  "処理": [
    "長く眠る子を起動し、3回目の確認からキャンセルを要求する",
    "cancelled・killed・SIGKILL（9）を確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_cancel_kills_child() {
    SandboxedRunnerOptions options = sample_options();
    auto calls = std::make_shared<int>(0);
    options.cancel_requested = [calls]() {
        ++*calls;
        return *calls >= 3;
    };
    const SandboxedRunnerExitReport report = run_real(make_launch("/bin/sleep", {"10"}), options);
    require(report.outcome == RunnerOutcome::cancelled, "cancel request must end as cancelled");
    require(report.state == SandboxedRunnerState::killed, "cancelled child must end in killed");
    require(report.signal == std::optional<int>(9), "cancel must report SIGKILL");
}

/*
{
  "責務": {
    "test_launch_failure_is_reported": "相対パスの実行ファイルは起動に失敗として報告し、例外を投げないことを確かめる"
  },
  "処理": [
    "相対パスの実行ファイルで起動する",
    "launch_failed と failed の状態を確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_launch_failure_is_reported() {
    const SandboxedRunnerExitReport report = run_real(make_launch("relative-bot", {}), sample_options());
    require(report.outcome == RunnerOutcome::launch_failed, "relative executable must fail to launch");
    require(report.state == SandboxedRunnerState::failed, "launch failure must end in failed");
}

/*
{
  "責務": {
    "process_is_gone": "指定の pid が終了した（存在しないか zombie）ことを、期限つきで確かめる"
  },
  "引数": {
    "pid": "確かめるプロセス"
  },
  "戻り値": {
    "gone": "2秒以内に終了を確認できれば true"
  }
}
*/
bool process_is_gone(const pid_t pid) {
    for (int attempt = 0; attempt < 200; ++attempt) {
        if (::kill(pid, 0) != 0 && errno == ESRCH) {
            return true;
        }
        // 回収待ちの zombie は実行していないので、終了として扱う。
        std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
        std::string line;
        if (std::getline(stat, line) && line.find(") Z") != std::string::npos) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

/*
{
  "責務": {
    "test_descendants_are_killed": "timeout と正常終了のどちらでも、子が起こした孫プロセスが残らないことを確かめる"
  },
  "処理": [
    "孫の pid を出力して待つ子を timeout させ、孫の終了を確かめる",
    "孫を残して正常終了する子を実行し、孫の終了を確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし"
}
*/
void test_descendants_are_killed() {
    SandboxedRunnerOptions options = sample_options();
    options.timeout = std::chrono::milliseconds(300);
    const SandboxedRunnerExitReport timed_out =
        run_real(make_launch("/bin/sh", {"-c", "/bin/sleep 10 & echo $!; wait"}), options);
    require(timed_out.outcome == RunnerOutcome::timed_out, "waiting shell must time out");
    require(!timed_out.standard_output.text.empty(), "grandchild pid must be captured");
    require(process_is_gone(std::stoi(timed_out.standard_output.text)), "grandchild must die on timeout");

    const SandboxedRunnerExitReport completed =
        run_real(make_launch("/bin/sh", {"-c", "/bin/sleep 10 >/dev/null 2>&1 & echo $!"}), sample_options());
    require(completed.outcome == RunnerOutcome::completed, "shell leaving a grandchild must be completed");
    require(process_is_gone(std::stoi(completed.standard_output.text)), "leftover grandchild must be killed");
}

} // namespace

/*
{
  "責務": {
    "main": "実プロセス検査を順に実行し、全て通れば0を返す"
  },
  "戻り値": {
    "exit_code": "全検査が通れば0、失敗があれば1"
  },
  "エラー": "検査の失敗は標準エラーに説明を出して1を返す"
}
*/
int main() {
    try {
        test_completed_with_output();
        test_nonzero_exit_is_reported();
        test_timeout_kills_child();
        test_crash_is_isolated();
        test_cancel_kills_child();
        test_descendants_are_killed();
        test_launch_failure_is_reported();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
