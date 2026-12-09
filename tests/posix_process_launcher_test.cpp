// {
//   責務: [posix_process_launcher_test: POSIX launcher の出力分離・作業ディレクトリ・環境・強制終了・起動失敗をCTestで検査する],
//   依存: [kadoka_shogi_ai_package]
// }

#include "kadoka/ai_package/posix_process_launcher.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <chrono>
#include <csignal>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::shogi::ai_package;

// {
//   責務: [require: 条件が偽なら検査項目名を付けて例外を投げる],
//   引数: [condition: 満たすべき条件] [message: 検査項目名],
//   戻り値: []
//   エラー: [std::runtime_error: 条件が偽の場合]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("posix launcher check failed: " + message);
    }
}

// {
//   責務: [Collected: 子プロセスの出力と終了情報をまとめる],
//   フィールド: [standard_output: 標準出力の本文] [standard_error: 標準エラーの本文] [exit: 終了情報]
// }
struct Collected {
    std::string standard_output;
    std::string standard_error;
    ProcessExit exit;
};

// {
//   責務: [collect_until_exit: 子が終了するまで出力を取り出し、終了情報と合わせて返す],
//   処理: [1: 出力を取り出して溜める] [2: 終了を短く待つ] [3: 終了か期限切れまで繰り返す],
//   引数: [session: 起動済みのセッション] [limit: 最大待ち時間],
//   戻り値: [collected: 取り出した出力と終了情報],
//   エラー: [std::runtime_error: 期限内に終了しなかった場合]
// }
Collected collect_until_exit(ProcessSession& session, const std::chrono::seconds limit) {
    Collected collected;
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < deadline) {
        for (const OutputChunk& chunk : session.drain_output()) {
            if (chunk.stream == StreamKind::standard_output) {
                collected.standard_output += chunk.bytes;
            } else {
                collected.standard_error += chunk.bytes;
            }
        }
        if (const auto exit = session.wait_for_exit(std::chrono::milliseconds(10))) {
            for (const OutputChunk& chunk : session.drain_output()) {
                if (chunk.stream == StreamKind::standard_output) {
                    collected.standard_output += chunk.bytes;
                } else {
                    collected.standard_error += chunk.bytes;
                }
            }
            collected.exit = *exit;
            return collected;
        }
    }
    throw std::runtime_error("posix launcher check failed: child did not exit in time");
}

// {
//   責務: [test_outputs_and_exit_code: 標準出力と標準エラーを分けて捕まえ、終了コードを返すことを確かめる],
//   処理: [1: sh で両方へ書いて3で終える] [2: 出力の分離と終了コードを確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_outputs_and_exit_code() {
    PosixProcessLauncher launcher;
    SandboxLaunchConfig config;
    config.executable = "/bin/sh";
    config.arguments = {"-c", "echo out; echo err 1>&2; exit 3"};
    config.working_directory = "/";
    std::string error;
    auto session = launcher.launch(config, error);
    require(session != nullptr, "sh must launch: " + error);
    const Collected collected = collect_until_exit(*session, std::chrono::seconds(5));
    require(collected.standard_output == "out\n", "stdout must be captured separately");
    require(collected.standard_error == "err\n", "stderr must be captured separately");
    require(collected.exit.exit_code == 3 && !collected.exit.signal.has_value(), "exit code must be 3");
}

// {
//   責務: [test_working_directory_and_environment: 作業ディレクトリと環境変数だけが子に渡ることを確かめる],
//   処理: [1: pwd と環境変数を表示する] [2: 指定どおりの値が出ることを確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_working_directory_and_environment() {
    PosixProcessLauncher launcher;
    SandboxLaunchConfig config;
    config.executable = "/bin/sh";
    config.arguments = {"-c", "pwd; echo \"value=$KADOKA_LAUNCH_TEST\"; echo \"home=${HOME:-unset}\""};
    config.working_directory = "/";
    config.environment = {{"KADOKA_LAUNCH_TEST", "yes"}};
    std::string error;
    auto session = launcher.launch(config, error);
    require(session != nullptr, "sh must launch: " + error);
    const Collected collected = collect_until_exit(*session, std::chrono::seconds(5));
    require(collected.standard_output == "/\nvalue=yes\nhome=unset\n",
            "child must see only the given working directory and environment");
    require(collected.exit.exit_code == 0, "exit code must be 0");
}

// {
//   責務: [test_kill_reports_signal: 強制終了が終了情報の signal に反映されることを確かめる],
//   処理: [1: 長く眠るプロセスを起動する] [2: 強制終了を要求する] [3: signal が SIGKILL であることを確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_kill_reports_signal() {
    PosixProcessLauncher launcher;
    SandboxLaunchConfig config;
    config.executable = "/bin/sleep";
    config.arguments = {"30"};
    config.working_directory = "/";
    std::string error;
    auto session = launcher.launch(config, error);
    require(session != nullptr, "sleep must launch: " + error);
    require(!session->wait_for_exit(std::chrono::milliseconds(20)).has_value(), "sleep must still be running");
    session->request_kill();
    const Collected collected = collect_until_exit(*session, std::chrono::seconds(5));
    require(collected.exit.signal == SIGKILL && !collected.exit.exit_code.has_value(), "signal must be SIGKILL");
}

// {
//   責務: [test_rejects_relative_and_missing_executables: 相対パスを拒否し、存在しない実行ファイルは終了コード127で報告することを確かめる],
//   処理: [1: 相対パスで起動して失敗を確かめる] [2: 存在しないパスで127を確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_rejects_relative_and_missing_executables() {
    PosixProcessLauncher launcher;
    SandboxLaunchConfig relative;
    relative.executable = "sh";
    std::string error;
    require(launcher.launch(relative, error) == nullptr && error == "executable must be an absolute path",
            "relative executable must be rejected");

    SandboxLaunchConfig missing;
    missing.executable = "/nonexistent/kadoka-launch-test";
    missing.working_directory = "/";
    auto session = launcher.launch(missing, error);
    require(session != nullptr, "fork must succeed even if exec fails");
    const Collected collected = collect_until_exit(*session, std::chrono::seconds(5));
    require(collected.exit.exit_code == 127, "failed exec must report exit code 127");
}

} // namespace

// {
//   責務: [test_large_output_with_periodic_drain_is_complete: 1周期に1回だけ取り出す監視でも、大きい出力が欠けず終わることを確かめる],
//   処理: [1: 約1MiBを出す子を起動する] [2: SandboxedRunner と同じく、待ちの後に1回だけ取り出す] [3: 全量が届き終了コードが0か確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_large_output_with_periodic_drain_is_complete() {
    PosixProcessLauncher launcher;
    SandboxLaunchConfig config;
    config.executable = "/bin/sh";
    config.arguments = {"-c", "head -c 1048576 /dev/zero"};
    config.working_directory = "/";
    std::string error;
    auto session = launcher.launch(config, error);
    require(session != nullptr, "sh must launch: " + error);
    std::size_t total = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < deadline) {
        if (const auto exit = session->wait_for_exit(std::chrono::milliseconds(50))) {
            for (const OutputChunk& chunk : session->drain_output()) {
                total += chunk.bytes.size();
            }
            require(total == 1048576, "all output must be captured");
            require(exit->exit_code == 0 && !exit->signal.has_value(), "child must exit 0");
            return;
        }
        for (const OutputChunk& chunk : session->drain_output()) {
            total += chunk.bytes.size();
        }
    }
    throw std::runtime_error("posix launcher check failed: large-output child did not exit in time");
}

// {
//   責務: [test_inherited_descriptor_is_not_passed: 親が開いたままの記述子を子に残さないことを確かめる],
//   処理: [1: 親で継承される記述子を開く] [2: 子で /proc/self/fd を列挙する] [3: その記述子番号が子に無いか確かめる],
//   引数: [なし],
//   戻り値: []
// }
void test_inherited_descriptor_is_not_passed() {
    // 子の sh が自分の用途で使いにくい番号（40）へ複製する。dup2 は CLOEXEC を外すので、継承される状態になる。
    const int opened = ::open("/dev/null", O_RDONLY);
    require(opened > STDERR_FILENO, "test descriptor must be above 2");
    const int leak_fd = 40;
    require(::dup2(opened, leak_fd) == leak_fd, "dup2 must place the descriptor at 40");
    ::close(opened);
    PosixProcessLauncher launcher;
    SandboxLaunchConfig config;
    config.executable = "/bin/sh";
    config.arguments = {"-c", "for f in /proc/self/fd/*; do echo ${f##*/}; done"};
    config.working_directory = "/";
    std::string error;
    auto session = launcher.launch(config, error);
    require(session != nullptr, "sh must launch: " + error);
    const Collected collected = collect_until_exit(*session, std::chrono::seconds(5));
    ::close(leak_fd);
    require(collected.exit.exit_code == 0, "fd listing must exit 0");
    require(collected.standard_output.find(std::to_string(leak_fd) + "\n") == std::string::npos,
            "descriptor opened by the parent must not reach the child");
}

int main() {
    try {
        test_outputs_and_exit_code();
        test_working_directory_and_environment();
        test_kill_reports_signal();
        test_rejects_relative_and_missing_executables();
        test_large_output_with_periodic_drain_is_complete();
        test_inherited_descriptor_is_not_passed();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
