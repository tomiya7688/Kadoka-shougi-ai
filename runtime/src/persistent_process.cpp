#include "persistent_process.hpp"

#include <algorithm>
#include <cstdint>
#include <thread>

#ifndef _WIN32
#include <cerrno>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kadoka::shogi::runtime::internal_process {
namespace {

#ifdef _WIN32

// {
//   責務: [quote_windows_arg: Windows のコマンドライン用に引数を引用する],
//   処理: [1: 空白と引用符が無ければそのまま返す] [2: 引用符と逆斜線を退避する],
//   引数: [value: 引数],
//   戻り値: [quoted: 引用した引数]
// }
std::string quote_windows_arg(const std::string& value) {
    if (value.find_first_of(" \t\"") == std::string::npos)
        return value;

    std::string result = "\"";
    std::size_t backslashes = 0;
    for (const char ch : value) {
        if (ch == '\\') {
            ++backslashes;
            continue;
        }
        if (ch == '"') {
            result.append(backslashes * 2 + 1, '\\');
            result.push_back('"');
            backslashes = 0;
            continue;
        }
        result.append(backslashes, '\\');
        backslashes = 0;
        result.push_back(ch);
    }
    result.append(backslashes * 2, '\\');
    result.push_back('"');
    return result;
}

#else

// {
//   責務: [write_without_sigpipe: SIGPIPE を発生させずに書き込む],
//   処理: [1: SIGPIPE を一時的に遮断する] [2: write し、生じた SIGPIPE を回収する],
//   引数: [fd: 書込み先] [data: データ] [size: バイト数],
//   戻り値: [result: write の戻り値（errno を保持）]
// }
ssize_t write_without_sigpipe(int fd, const void* data, std::size_t size) {
    sigset_t blocked{};
    sigset_t old_mask{};
    sigset_t pending{};
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);

    const int mask_result = pthread_sigmask(SIG_BLOCK, &blocked, &old_mask);
    bool sigpipe_was_pending = false;
    if (mask_result == 0 && sigpending(&pending) == 0) {
        sigpipe_was_pending = sigismember(&pending, SIGPIPE) == 1;
    }

    const ssize_t result = ::write(fd, data, size);
    const int saved_errno = errno;

    if (result < 0 && saved_errno == EPIPE && mask_result == 0 && !sigpipe_was_pending) {
        timespec no_wait{};
        while (::sigtimedwait(&blocked, nullptr, &no_wait) < 0 && errno == EINTR) {
        }
    }

    if (mask_result == 0) {
        (void)pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
    }
    errno = saved_errno;
    return result;
}

#endif

} // namespace

// {
//   責務: [PersistentProcess: 子プロセスを起動する],
//   処理: [1: start を呼ぶ],
//   引数: [executable: 実行ファイル] [arguments: 引数],
//   戻り値: [なし]
// }
PersistentProcess::PersistentProcess(const std::string& executable, const std::vector<std::string>& arguments) {
    start(executable, arguments);
}

// {
//   責務: [~PersistentProcess: 子プロセスを停止する],
//   処理: [1: stop を呼ぶ],
//   引数: [なし],
//   戻り値: [なし]
// }
PersistentProcess::~PersistentProcess() {
    stop();
}

// {
//   責務: [start: 子プロセスと pipe を作る],
//   処理: [1: pipe を作る] [2: 起動し、子側の端を閉じる],
//   引数: [executable: 実行ファイル] [arguments: 引数],
//   戻り値: [なし。失敗は ProcessError]
// }
void PersistentProcess::start(const std::string& executable, const std::vector<std::string>& arguments) {
#ifdef _WIN32
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE child_stdin_read = nullptr;
    HANDLE child_stdout_write = nullptr;
    if (!CreatePipe(&child_stdin_read, &stdin_write_, &security, 0)) {
        throw ProcessError(ProcessError::Kind::Exit, "failed to create process AI stdin pipe");
    }
    if (!SetHandleInformation(stdin_write_, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(child_stdin_read);
        CloseHandle(stdin_write_);
        stdin_write_ = nullptr;
        throw ProcessError(ProcessError::Kind::Exit, "failed to configure process AI stdin pipe");
    }
    if (!CreatePipe(&stdout_read_, &child_stdout_write, &security, 0)) {
        CloseHandle(child_stdin_read);
        CloseHandle(stdin_write_);
        stdin_write_ = nullptr;
        throw ProcessError(ProcessError::Kind::Exit, "failed to create process AI stdout pipe");
    }
    if (!SetHandleInformation(stdout_read_, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(child_stdin_read);
        CloseHandle(stdin_write_);
        CloseHandle(stdout_read_);
        CloseHandle(child_stdout_write);
        stdin_write_ = nullptr;
        stdout_read_ = nullptr;
        throw ProcessError(ProcessError::Kind::Exit, "failed to configure process AI stdout pipe");
    }

    std::string command = quote_windows_arg(executable);
    for (const std::string& argument : arguments) {
        command += ' ';
        command += quote_windows_arg(argument);
    }
    std::vector<char> command_buffer(command.begin(), command.end());
    command_buffer.push_back('\0');

    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_stdin_read;
    startup.hStdOutput = child_stdout_write;
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    PROCESS_INFORMATION process_info{};
    const BOOL created = CreateProcessA(nullptr, command_buffer.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                        nullptr, nullptr, &startup, &process_info);

    CloseHandle(child_stdin_read);
    CloseHandle(child_stdout_write);
    if (!created) {
        CloseHandle(stdin_write_);
        CloseHandle(stdout_read_);
        stdin_write_ = nullptr;
        stdout_read_ = nullptr;
        throw ProcessError(ProcessError::Kind::Exit, "failed to start process AI");
    }

    process_ = process_info.hProcess;
    CloseHandle(process_info.hThread);
#else
    int child_stdin[2]{};
    int child_stdout[2]{};
    if (::pipe(child_stdin) != 0) {
        throw ProcessError(ProcessError::Kind::Exit, "failed to create process AI stdin pipe");
    }
    if (::pipe(child_stdout) != 0) {
        ::close(child_stdin[0]);
        ::close(child_stdin[1]);
        throw ProcessError(ProcessError::Kind::Exit, "failed to create process AI stdout pipe");
    }

    const pid_t child = ::fork();
    if (child < 0) {
        ::close(child_stdin[0]);
        ::close(child_stdin[1]);
        ::close(child_stdout[0]);
        ::close(child_stdout[1]);
        throw ProcessError(ProcessError::Kind::Exit, "failed to fork process AI");
    }

    if (child == 0) {
        ::dup2(child_stdin[0], STDIN_FILENO);
        ::dup2(child_stdout[1], STDOUT_FILENO);
        ::close(child_stdin[0]);
        ::close(child_stdin[1]);
        ::close(child_stdout[0]);
        ::close(child_stdout[1]);

        std::vector<std::string> storage;
        storage.reserve(arguments.size() + 1);
        storage.push_back(executable);
        storage.insert(storage.end(), arguments.begin(), arguments.end());

        std::vector<char*> argv;
        argv.reserve(storage.size() + 1);
        for (std::string& item : storage)
            argv.push_back(item.data());
        argv.push_back(nullptr);
        ::execvp(executable.c_str(), argv.data());
        ::_exit(127);
    }

    // 後から起動する子が親側の端を引き継ぐと EOF が届かないため、exec で閉じる。
    (void)::fcntl(child_stdin[1], F_SETFD, FD_CLOEXEC);
    (void)::fcntl(child_stdout[0], F_SETFD, FD_CLOEXEC);
    pid_ = child;
    stdin_fd_ = child_stdin[1];
    stdout_fd_ = child_stdout[0];
    ::close(child_stdin[0]);
    ::close(child_stdout[1]);
#endif
}

// {
//   責務: [stop: 子プロセスを停止して pipe を閉じる],
//   処理: [1: stdin を閉じて待つ] [2: SIGTERM、最後に SIGKILL（Windows は TerminateProcess）],
//   引数: [なし],
//   戻り値: [なし]
// }
void PersistentProcess::stop() noexcept {
#ifdef _WIN32
    if (stdin_write_ != nullptr) {
        CloseHandle(stdin_write_);
        stdin_write_ = nullptr;
    }
    if (process_ != nullptr) {
        if (WaitForSingleObject(process_, 100) == WAIT_TIMEOUT) {
            TerminateProcess(process_, 1);
            WaitForSingleObject(process_, 1000);
        }
        CloseHandle(process_);
        process_ = nullptr;
    }
    if (stdout_read_ != nullptr) {
        CloseHandle(stdout_read_);
        stdout_read_ = nullptr;
    }
#else
    if (stdin_fd_ >= 0) {
        ::close(stdin_fd_);
        stdin_fd_ = -1;
    }
    if (pid_ > 0) {
        int status = 0;
        for (int attempt = 0; attempt < 10; ++attempt) {
            const pid_t result = ::waitpid(pid_, &status, WNOHANG);
            if (result == pid_ || (result < 0 && errno == ECHILD)) {
                pid_ = -1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (pid_ > 0) {
            ::kill(pid_, SIGTERM);
            for (int attempt = 0; attempt < 10; ++attempt) {
                if (::waitpid(pid_, &status, WNOHANG) == pid_) {
                    pid_ = -1;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            // SIGTERM を無視する子でも破棄が止まらないようにする。
            if (pid_ > 0) {
                ::kill(pid_, SIGKILL);
                (void)::waitpid(pid_, &status, 0);
                pid_ = -1;
            }
        }
    }
    if (stdout_fd_ >= 0) {
        ::close(stdout_fd_);
        stdout_fd_ = -1;
    }
#endif
}

// {
//   責務: [write_all: 全データを子へ書く],
//   処理: [1: 書き切るまで繰り返す],
//   引数: [data: データ],
//   戻り値: [なし。失敗は ProcessError]
// }
void PersistentProcess::write_all(const std::string& data) {
#ifdef _WIN32
    std::size_t offset = 0;
    while (offset < data.size()) {
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(data.size() - offset, 1U << 20));
        if (!WriteFile(stdin_write_, data.data() + offset, chunk, &written, nullptr) || written == 0) {
            throw ProcessError(ProcessError::Kind::Exit, "failed to write process AI request");
        }
        offset += written;
    }
#else
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t written = write_without_sigpipe(stdin_fd_, data.data() + offset, data.size() - offset);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EPIPE) {
                throw ProcessError(ProcessError::Kind::Exit, "process AI closed stdin");
            }
            throw ProcessError(ProcessError::Kind::Exit, "failed to write process AI request");
        }
        if (written == 0) {
            throw ProcessError(ProcessError::Kind::Exit, "process AI stdin closed");
        }
        offset += static_cast<std::size_t>(written);
    }
#endif
}

// {
//   責務: [read_line: 期限と上限つきで1行読む],
//   処理: [1: 改行まで受信する] [2: 上限・期限・切断を検査する],
//   引数: [timeout: 期限] [max_bytes: 上限],
//   戻り値: [line: 読んだ行]
// }
std::string PersistentProcess::read_line(std::chrono::milliseconds timeout, std::size_t max_bytes) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const std::size_t newline = read_buffer_.find('\n');
        if ((newline == std::string::npos ? read_buffer_.size() : newline) > max_bytes) {
            throw ProcessError(ProcessError::Kind::Protocol, "process AI response line is too long");
        }
        if (newline != std::string::npos) {
            std::string line = read_buffer_.substr(0, newline);
            read_buffer_.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            return line;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            throw ProcessError(ProcessError::Kind::Timeout, "process AI response timed out");
        }

#ifdef _WIN32
        DWORD available = 0;
        if (!PeekNamedPipe(stdout_read_, nullptr, 0, nullptr, &available, nullptr)) {
            throw ProcessError(ProcessError::Kind::Exit, "process AI stdout pipe closed");
        }
        if (available == 0) {
            if (WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) {
                throw ProcessError(ProcessError::Kind::Exit, "process AI exited before response completed");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        char buffer[4096];
        const DWORD wanted = std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer)));
        DWORD read = 0;
        if (!ReadFile(stdout_read_, buffer, wanted, &read, nullptr) || read == 0) {
            throw ProcessError(ProcessError::Kind::Exit, "failed to read process AI response");
        }
        read_buffer_.append(buffer, buffer + read);
#else
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        pollfd descriptor{};
        descriptor.fd = stdout_fd_;
        descriptor.events = POLLIN | POLLHUP;
        const int wait_ms = static_cast<int>(std::max<std::int64_t>(1, remaining.count()));
        const int poll_result = ::poll(&descriptor, 1, wait_ms);
        if (poll_result < 0) {
            if (errno == EINTR)
                continue;
            throw ProcessError(ProcessError::Kind::Exit, "failed while waiting for process AI response");
        }
        if (poll_result == 0)
            continue;

        char buffer[4096];
        const ssize_t read = ::read(stdout_fd_, buffer, sizeof(buffer));
        if (read < 0) {
            if (errno == EINTR)
                continue;
            throw ProcessError(ProcessError::Kind::Exit, "failed to read process AI response");
        }
        if (read == 0) {
            throw ProcessError(ProcessError::Kind::Exit, "process AI exited before response completed");
        }
        read_buffer_.append(buffer, static_cast<std::size_t>(read));
#endif
    }
}

// {
//   責務: [has_pending_input: 要求前に届いている未消費の出力を調べる],
//   処理: [1: バッファが空でなければ true] [2: 待たずに pipe のデータ有無を確かめる],
//   引数: [なし],
//   戻り値: [pending: 未消費の出力の有無]
// }
bool PersistentProcess::has_pending_input() {
    if (!read_buffer_.empty())
        return true;
#ifdef _WIN32
    DWORD available = 0;
    return PeekNamedPipe(stdout_read_, nullptr, 0, nullptr, &available, nullptr) && available > 0;
#else
    pollfd descriptor{};
    descriptor.fd = stdout_fd_;
    descriptor.events = POLLIN;
    if (::poll(&descriptor, 1, 0) <= 0 || (descriptor.revents & POLLIN) == 0)
        return false;
    char buffer[256];
    const ssize_t read = ::read(stdout_fd_, buffer, sizeof(buffer));
    if (read <= 0)
        return false;
    read_buffer_.append(buffer, static_cast<std::size_t>(read));
    return true;
#endif
}

} // namespace kadoka::shogi::runtime::internal_process
