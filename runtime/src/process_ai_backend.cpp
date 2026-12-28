#include "kadoka/runtime/process_ai_backend.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <ctime>
#include <poll.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kadoka::shogi::runtime {
namespace {

std::string build_request(std::size_t request_id, const Position& position, const SearchLimits& limits) {
    std::ostringstream out;
    out << "request " << request_id << '\n';
    out << "sfen " << position.to_sfen() << '\n';
    out << "time_ms ";
    if (limits.time_limit.has_value()) {
        out << limits.time_limit->count();
    } else {
        out << -1;
    }
    out << '\n';

    out << "nodes ";
    if (limits.node_limit.has_value()) {
        out << *limits.node_limit;
    } else {
        out << -1;
    }
    out << '\n';

    out << "depth ";
    if (limits.depth_limit.has_value()) {
        out << *limits.depth_limit;
    } else {
        out << -1;
    }
    out << '\n';
    out << "end\n";
    return out.str();
}

std::string build_mutual_impasse_offer_request(std::size_t request_id, const Position& position) {
    std::ostringstream out;
    out << "request " << request_id << '\n';
    out << "interaction mutual_impasse_offer\n";
    out << "sfen " << position.to_sfen() << '\n';
    out << "end\n";
    return out.str();
}

Square checked_square(int file, int rank) {
    if (file < 1 || file > 9 || rank < 1 || rank > 9) {
        throw std::runtime_error("external AI response contains out-of-range square");
    }
    return Square{
        static_cast<std::uint8_t>(file),
        static_cast<std::uint8_t>(rank),
    };
}

PieceType parse_drop_piece(const std::string& code) {
    if (code == "P")
        return PieceType::Pawn;
    if (code == "L")
        return PieceType::Lance;
    if (code == "N")
        return PieceType::Knight;
    if (code == "S")
        return PieceType::Silver;
    if (code == "G")
        return PieceType::Gold;
    if (code == "B")
        return PieceType::Bishop;
    if (code == "R")
        return PieceType::Rook;
    throw std::runtime_error("external AI response contains invalid drop piece");
}

SearchResult parse_response(std::size_t expected_request_id, const std::vector<std::string>& lines) {
    if (lines.empty()) {
        throw std::runtime_error("external AI returned an empty response");
    }

    {
        std::istringstream first(lines.front());
        std::string kind;
        std::size_t request_id = 0;
        if (!(first >> kind >> request_id) || kind != "result" || request_id != expected_request_id) {
            throw std::runtime_error("external AI response has invalid request id");
        }
    }

    SearchResult result;
    bool has_decision = false;

    for (std::size_t index = 1; index < lines.size(); ++index) {
        std::istringstream parser(lines[index]);
        std::string kind;
        parser >> kind;
        if (kind.empty())
            continue;

        if (kind == "move") {
            if (has_decision) {
                throw std::runtime_error("external AI response contains multiple decisions");
            }

            std::string move_kind;
            if (!(parser >> move_kind)) {
                throw std::runtime_error("external AI response contains malformed move");
            }

            if (move_kind == "normal") {
                int from_file = 0;
                int from_rank = 0;
                int to_file = 0;
                int to_rank = 0;
                int promote = 0;
                if (!(parser >> from_file >> from_rank >> to_file >> to_rank >> promote) ||
                    (promote != 0 && promote != 1)) {
                    throw std::runtime_error("external AI response contains malformed normal move");
                }
                result.best_move.from = checked_square(from_file, from_rank);
                result.best_move.to = checked_square(to_file, to_rank);
                result.best_move.drop_piece = PieceType::None;
                result.best_move.promote = promote != 0;
            } else if (move_kind == "drop") {
                std::string piece;
                int to_file = 0;
                int to_rank = 0;
                if (!(parser >> piece >> to_file >> to_rank)) {
                    throw std::runtime_error("external AI response contains malformed drop move");
                }
                result.best_move.from.reset();
                result.best_move.to = checked_square(to_file, to_rank);
                result.best_move.drop_piece = parse_drop_piece(piece);
                result.best_move.promote = false;
            } else {
                throw std::runtime_error("external AI response contains unknown move kind");
            }
            result.action = EngineAction::Move;
            has_decision = true;
        } else if (kind == "action") {
            if (has_decision) {
                throw std::runtime_error("external AI response contains multiple decisions");
            }

            std::string action;
            if (!(parser >> action)) {
                throw std::runtime_error("external AI response contains malformed action");
            }
            if (action == "resign") {
                result.action = EngineAction::Resign;
            } else if (action == "declare_entering_king") {
                result.action = EngineAction::DeclareEnteringKing;
            } else if (action == "offer_mutual_impasse") {
                result.action = EngineAction::OfferMutualImpasse;
            } else {
                throw std::runtime_error("external AI response contains unknown action");
            }
            has_decision = true;
        } else if (kind == "score_cp") {
            long long value = 0;
            if (!(parser >> value) || value < std::numeric_limits<std::int32_t>::min() ||
                value > std::numeric_limits<std::int32_t>::max()) {
                throw std::runtime_error("external AI response contains malformed score_cp");
            }
            result.score_cp = static_cast<std::int32_t>(value);
        } else if (kind == "nodes") {
            std::uint64_t value = 0;
            if (!(parser >> value)) {
                throw std::runtime_error("external AI response contains malformed nodes");
            }
            result.nodes = value;
        } else if (kind == "depth") {
            unsigned value = 0;
            if (!(parser >> value)) {
                throw std::runtime_error("external AI response contains malformed depth");
            }
            result.depth = value;
        } else if (kind == "info") {
            std::getline(parser, result.info);
            if (!result.info.empty() && result.info.front() == ' ') {
                result.info.erase(result.info.begin());
            }
        } else {
            throw std::runtime_error("external AI response contains unknown record: " + kind);
        }
    }

    if (!has_decision) {
        throw std::runtime_error("external AI response does not contain a decision");
    }
    return result;
}

MutualImpasseResponse parse_mutual_impasse_response(std::size_t expected_request_id,
                                                    const std::vector<std::string>& lines) {
    if (lines.empty()) {
        throw std::runtime_error("external AI returned an empty agreement response");
    }

    {
        std::istringstream first(lines.front());
        std::string kind;
        std::size_t request_id = 0;
        if (!(first >> kind >> request_id) || kind != "result" || request_id != expected_request_id) {
            throw std::runtime_error("external AI agreement response has invalid request id");
        }
    }

    bool has_response = false;
    MutualImpasseResponse response = MutualImpasseResponse::Decline;
    for (std::size_t index = 1; index < lines.size(); ++index) {
        std::istringstream parser(lines[index]);
        std::string kind;
        parser >> kind;
        if (kind.empty())
            continue;

        if (kind != "agreement" || has_response) {
            throw std::runtime_error("external AI agreement response contains invalid record");
        }

        std::string value;
        if (!(parser >> value)) {
            throw std::runtime_error("external AI agreement response is malformed");
        }
        if (value == "accept") {
            response = MutualImpasseResponse::Accept;
        } else if (value == "decline") {
            response = MutualImpasseResponse::Decline;
        } else {
            throw std::runtime_error("external AI agreement response has unknown value");
        }
        has_response = true;
    }

    if (!has_response) {
        throw std::runtime_error("external AI agreement response is missing");
    }
    return response;
}

#ifdef _WIN32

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

class PersistentProcessAIBackend::Impl {
  public:
    explicit Impl(PersistentProcessBackendConfig config) : config_(std::move(config)) {
        if (config_.executable.empty()) {
            throw std::invalid_argument("process AI executable must not be empty");
        }
        if (config_.kind != AIBackendKind::ExternalProcess && config_.kind != AIBackendKind::Script) {
            throw std::invalid_argument("PersistentProcessAIBackend kind must be external_process or script");
        }
        config_.arguments.push_back("--kadoka-session");
        start();
    }

    ~Impl() {
        stop();
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    /*
    {
      "責務": { "decide": "着手の要求を送り、応答を解析する" },
      "引数": { "request_id": "要求番号", "position": "局面", "limits": "制限", "context": "期限と中断要求" },
      "戻り値": { "result": "決定" }
    }
    */
    SearchResult decide(std::size_t request_id, const Position& position, const SearchLimits& limits,
                        const InteractionContext& context) {
        return parse_response(request_id, exchange(request_id, build_request(request_id, position, limits), context));
    }

    /*
    {
      "責務": { "respond_to_mutual_impasse_offer": "合意持将棋の要求を送り、応答を解析する" },
      "引数": { "request_id": "要求番号", "position": "局面", "context": "期限と中断要求" },
      "戻り値": { "response": "承諾または拒否" }
    }
    */
    MutualImpasseResponse respond_to_mutual_impasse_offer(std::size_t request_id, const Position& position,
                                                          const InteractionContext& context) {
        return parse_mutual_impasse_response(
            request_id, exchange(request_id, build_mutual_impasse_offer_request(request_id, position), context));
    }

  private:
    /*
    {
      "責務": { "exchange": "1回の要求と応答枠の受信を、応答全体の期限つきで行う" },
      "処理": [
        "中断が要求済みなら何も送らない",
        "停止済みの子プロセスは起動し直す",
        "送受信に失敗したら子プロセスを強制終了し、遅れた応答が次の対話へ混ざらないようにする"
      ],
      "引数": { "request_id": "要求番号", "request": "要求の本文", "context": "期限と中断要求" },
      "戻り値": { "lines": "応答枠の行" },
      "エラー": { "std::runtime_error": "超過、中断、切断、不正な応答枠" }
    }
    */
    std::vector<std::string> exchange(std::size_t request_id, const std::string& request,
                                      const InteractionContext& context) {
        if (context.cancelled()) {
            throw InteractionCancelledError("process AI request cancelled");
        }
        if (!running_)
            start();

        auto deadline = std::chrono::steady_clock::now() + config_.response_timeout;
        if (context.deadline.has_value()) {
            deadline = std::min(deadline, *context.deadline);
        }
        try {
            write_all(request);
            return read_response(request_id, deadline, context);
        } catch (...) {
            abort_process();
            throw;
        }
    }

    /*
    {
      "責務": { "read_response": "result 行から end までを1つの期限で読む" },
      "引数": { "request_id": "要求番号", "deadline": "応答全体の期限", "context": "中断要求" },
      "戻り値": { "lines": "end を除く行" }
    }
    */
    std::vector<std::string> read_response(std::size_t request_id, std::chrono::steady_clock::time_point deadline,
                                           const InteractionContext& context) {
        std::vector<std::string> lines;
        const std::string expected = "result " + std::to_string(request_id);
        const std::string first = read_line(deadline, context);
        if (first != expected) {
            throw std::runtime_error("external AI response does not begin with expected result frame");
        }
        lines.push_back(first);

        while (true) {
            const std::string line = read_line(deadline, context);
            if (line == "end")
                break;
            lines.push_back(line);
        }
        return lines;
    }

    /*
    {
      "責務": { "abort_process": "応答が信用できなくなった子プロセスを直ちに強制終了する" },
      "副作用": { "プロセス": "子プロセスを終了して回収し、受信バッファを捨てる" },
      "補足": ["スレッドは止めない。子が起動した孫プロセスは対象外"]
    }
    */
    void abort_process() noexcept {
#ifdef _WIN32
        if (process_ != nullptr) {
            TerminateProcess(process_, 1);
        }
#else
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
        }
#endif
        stop();
    }

    /*
    { "責務": { "start": "子プロセスを起動して標準入出力を接続する" }, "副作用": { "running_": "起動に成功したら true にする" }, "エラー": { "std::runtime_error": "起動失敗" } }
    */
    void start() {
#ifdef _WIN32
        SECURITY_ATTRIBUTES security{};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;

        HANDLE child_stdin_read = nullptr;
        HANDLE child_stdout_write = nullptr;
        if (!CreatePipe(&child_stdin_read, &stdin_write_, &security, 0)) {
            throw std::runtime_error("failed to create process AI stdin pipe");
        }
        if (!SetHandleInformation(stdin_write_, HANDLE_FLAG_INHERIT, 0)) {
            CloseHandle(child_stdin_read);
            CloseHandle(stdin_write_);
            stdin_write_ = nullptr;
            throw std::runtime_error("failed to configure process AI stdin pipe");
        }
        if (!CreatePipe(&stdout_read_, &child_stdout_write, &security, 0)) {
            CloseHandle(child_stdin_read);
            CloseHandle(stdin_write_);
            stdin_write_ = nullptr;
            throw std::runtime_error("failed to create process AI stdout pipe");
        }
        if (!SetHandleInformation(stdout_read_, HANDLE_FLAG_INHERIT, 0)) {
            CloseHandle(child_stdin_read);
            CloseHandle(stdin_write_);
            CloseHandle(stdout_read_);
            CloseHandle(child_stdout_write);
            stdin_write_ = nullptr;
            stdout_read_ = nullptr;
            throw std::runtime_error("failed to configure process AI stdout pipe");
        }

        std::string command = quote_windows_arg(config_.executable);
        for (const std::string& argument : config_.arguments) {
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
            throw std::runtime_error("failed to start process AI");
        }

        process_ = process_info.hProcess;
        CloseHandle(process_info.hThread);
#else
        int child_stdin[2]{};
        int child_stdout[2]{};
        if (::pipe(child_stdin) != 0) {
            throw std::runtime_error("failed to create process AI stdin pipe");
        }
        if (::pipe(child_stdout) != 0) {
            ::close(child_stdin[0]);
            ::close(child_stdin[1]);
            throw std::runtime_error("failed to create process AI stdout pipe");
        }

        const pid_t child = ::fork();
        if (child < 0) {
            ::close(child_stdin[0]);
            ::close(child_stdin[1]);
            ::close(child_stdout[0]);
            ::close(child_stdout[1]);
            throw std::runtime_error("failed to fork process AI");
        }

        if (child == 0) {
            ::dup2(child_stdin[0], STDIN_FILENO);
            ::dup2(child_stdout[1], STDOUT_FILENO);
            ::close(child_stdin[0]);
            ::close(child_stdin[1]);
            ::close(child_stdout[0]);
            ::close(child_stdout[1]);

            std::vector<std::string> storage;
            storage.reserve(config_.arguments.size() + 1);
            storage.push_back(config_.executable);
            storage.insert(storage.end(), config_.arguments.begin(), config_.arguments.end());

            std::vector<char*> argv;
            argv.reserve(storage.size() + 1);
            for (std::string& item : storage)
                argv.push_back(item.data());
            argv.push_back(nullptr);
            ::execvp(config_.executable.c_str(), argv.data());
            ::_exit(127);
        }

        pid_ = child;
        stdin_fd_ = child_stdin[1];
        stdout_fd_ = child_stdout[0];
        ::close(child_stdin[0]);
        ::close(child_stdout[1]);
#endif
        running_ = true;
    }

    /*
    { "責務": { "stop": "子プロセスを停止して回収し、受信バッファを捨てる" }, "副作用": { "running_": "false にする" } }
    */
    void stop() noexcept {
        running_ = false;
        read_buffer_.clear();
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
                // SIGTERM を無視する子でも必ず回収できるように SIGKILL を使う
                ::kill(pid_, SIGKILL);
                while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
                }
                pid_ = -1;
            }
        }
        if (stdout_fd_ >= 0) {
            ::close(stdout_fd_);
            stdout_fd_ = -1;
        }
#endif
    }

    void write_all(const std::string& data) {
#ifdef _WIN32
        std::size_t offset = 0;
        while (offset < data.size()) {
            DWORD written = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(data.size() - offset, 1U << 20));
            if (!WriteFile(stdin_write_, data.data() + offset, chunk, &written, nullptr) || written == 0) {
                throw std::runtime_error("failed to write process AI request");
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
                    throw std::runtime_error("process AI closed stdin");
                }
                throw std::runtime_error("failed to write process AI request");
            }
            if (written == 0) {
                throw std::runtime_error("process AI stdin closed");
            }
            offset += static_cast<std::size_t>(written);
        }
#endif
    }

    /*
    {
      "責務": { "read_line": "期限と中断要求を確認しながら1行を読む" },
      "引数": { "deadline": "応答全体の期限", "context": "中断要求" },
      "戻り値": { "line": "改行を除く1行" },
      "エラー": { "InteractionTimeoutError": "期限超過", "InteractionCancelledError": "中断", "std::runtime_error": "切断" }
    }
    */
    std::string read_line(std::chrono::steady_clock::time_point deadline, const InteractionContext& context) {
        while (true) {
            if (context.cancelled()) {
                throw InteractionCancelledError("process AI request cancelled");
            }
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                throw InteractionTimeoutError("process AI response timed out");
            }

            const std::size_t newline = read_buffer_.find('\n');
            if (newline != std::string::npos) {
                std::string line = read_buffer_.substr(0, newline);
                read_buffer_.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                return line;
            }

#ifdef _WIN32
            DWORD available = 0;
            if (!PeekNamedPipe(stdout_read_, nullptr, 0, nullptr, &available, nullptr)) {
                throw std::runtime_error("process AI stdout pipe closed");
            }
            if (available == 0) {
                if (WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) {
                    throw std::runtime_error("process AI exited before response completed");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            char buffer[4096];
            const DWORD wanted = std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer)));
            DWORD read = 0;
            if (!ReadFile(stdout_read_, buffer, wanted, &read, nullptr) || read == 0) {
                throw std::runtime_error("failed to read process AI response");
            }
            read_buffer_.append(buffer, buffer + read);
#else
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
            pollfd descriptor{};
            descriptor.fd = stdout_fd_;
            descriptor.events = POLLIN | POLLHUP;
            // 中断要求に気づけるように、待ちは最大10msに区切る
            const int wait_ms = static_cast<int>(std::clamp<std::int64_t>(remaining.count(), 1, 10));
            const int poll_result = ::poll(&descriptor, 1, wait_ms);
            if (poll_result < 0) {
                if (errno == EINTR)
                    continue;
                throw std::runtime_error("failed while waiting for process AI response");
            }
            if (poll_result == 0)
                continue;

            char buffer[4096];
            const ssize_t read = ::read(stdout_fd_, buffer, sizeof(buffer));
            if (read < 0) {
                if (errno == EINTR)
                    continue;
                throw std::runtime_error("failed to read process AI response");
            }
            if (read == 0) {
                throw std::runtime_error("process AI exited before response completed");
            }
            read_buffer_.append(buffer, static_cast<std::size_t>(read));
#endif
        }
    }

    PersistentProcessBackendConfig config_;
    std::string read_buffer_;
    bool running_{false};
#ifdef _WIN32
    HANDLE process_{nullptr};
    HANDLE stdin_write_{nullptr};
    HANDLE stdout_read_{nullptr};
#else
    pid_t pid_{-1};
    int stdin_fd_{-1};
    int stdout_fd_{-1};
#endif
};

PersistentProcessAIBackend::PersistentProcessAIBackend(PersistentProcessBackendConfig config)
    : config_(std::move(config)), impl_(std::make_unique<Impl>(config_)) {}

PersistentProcessAIBackend::~PersistentProcessAIBackend() = default;
PersistentProcessAIBackend::PersistentProcessAIBackend(PersistentProcessAIBackend&&) noexcept = default;
PersistentProcessAIBackend& PersistentProcessAIBackend::operator=(PersistentProcessAIBackend&&) noexcept = default;

AIBackendKind PersistentProcessAIBackend::kind() const noexcept {
    return config_.kind;
}

std::string PersistentProcessAIBackend::name() const {
    return config_.name;
}

/*
{ "責務": { "decide": "期限指定なしの着手要求を decide_within へ委ねる" }, "引数": { "position": "局面", "limits": "制限" }, "戻り値": { "result": "決定" } }
*/
SearchResult PersistentProcessAIBackend::decide(const Position& position, const SearchLimits& limits) {
    return decide_within(position, limits, InteractionContext{});
}

/*
{ "責務": { "respond_to_mutual_impasse_offer": "期限指定なしの合意応答を respond_within へ委ねる" }, "引数": { "position": "局面" }, "戻り値": { "response": "承諾または拒否" } }
*/
MutualImpasseResponse PersistentProcessAIBackend::respond_to_mutual_impasse_offer(const Position& position) {
    return respond_within(position, InteractionContext{InteractionKind::MutualImpasseResponse, std::nullopt, {}});
}

/*
{
  "責務": { "decide_within": "期限と中断要求の下で子プロセスへ着手を問い合わせる" },
  "引数": { "position": "局面", "limits": "制限", "context": "期限と中断要求" },
  "戻り値": { "result": "決定" }
}
*/
SearchResult PersistentProcessAIBackend::decide_within(const Position& position, const SearchLimits& limits,
                                                       const InteractionContext& context) {
    return impl_->decide(next_request_id_++, position, limits, context);
}

/*
{
  "責務": { "respond_within": "期限と中断要求の下で子プロセスへ合意持将棋を問い合わせる" },
  "引数": { "position": "局面", "context": "期限と中断要求" },
  "戻り値": { "response": "承諾または拒否" }
}
*/
MutualImpasseResponse PersistentProcessAIBackend::respond_within(const Position& position,
                                                                 const InteractionContext& context) {
    return impl_->respond_to_mutual_impasse_offer(next_request_id_++, position, context);
}

} // namespace kadoka::shogi::runtime
