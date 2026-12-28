#include "kadoka/ai_package/posix_process_launcher.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kadoka::shogi::ai_package {

namespace {

#if !defined(_WIN32)

// {
//   責務: [PipeEnds: 1本のpipeの読み側と書き側を保持する],
//   フィールド: [read_fd: 親が読む側] [write_fd: 子へ渡す側]
// }
struct PipeEnds {
    int read_fd = -1;
    int write_fd = -1;
};

// {
//   責務: [close_if_open: 開いているファイル記述子を閉じ、-1にする],
//   引数: [fd: 対象の記述子への参照],
//   戻り値: []
//   副作用: [記述子を閉じる]
// }
void close_if_open(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

// {
//   責務: [make_pipe: 実行時に exec 後も残らない pipe を作る],
//   引数: [ends: 結果の記述子],
//   戻り値: [ok: 成功したか]
// }
bool make_pipe(PipeEnds& ends) {
    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0) {
        return false;
    }
    ends.read_fd = fds[0];
    ends.write_fd = fds[1];
    for (const int fd : fds) {
        const int flags = ::fcntl(fd, F_GETFD);
        if (flags >= 0) {
            ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
        }
    }
    return true;
}

// {
//   責務: [set_nonblocking: 記述子を非ブロッキングにし、親が待ち続けないようにする],
//   引数: [fd: 対象の記述子]
//   戻り値: []
//   副作用: [記述子のフラグを変更する]
// }
void set_nonblocking(const int fd) {
    const int flags = ::fcntl(fd, F_GETFL);
    if (flags >= 0) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

// {
//   責務: [PosixProcessSession: 子プロセス1つの出力・終了・強制終了を扱う ProcessSession],
//   処理: [1: pipe から出力を非ブロッキングで取り出す] [2: waitid と waitpid で終了を確かめ、残った子孫を止めて回収する] [3: 終了後は回収済みとして扱う],
//   フィールド: [pid_: 子の pid] [stdout_fd_: 標準出力の読み側] [stderr_fd_: 標準エラーの読み側] [reaped_: 回収済みか]
// }
class PosixProcessSession final : public ProcessSession {
  public:
    // {
    //   責務: [PosixProcessSession: 親側の記述子と pid を引き継ぐ],
    //   引数: [pid: 子の pid] [stdout_fd: 標準出力の読み側] [stderr_fd: 標準エラーの読み側]
    // }
    PosixProcessSession(const pid_t pid, const int stdout_fd, const int stderr_fd)
        : pid_(pid), stdout_fd_(stdout_fd), stderr_fd_(stderr_fd) {}

    // {
    //   責務: [~PosixProcessSession: 終了していない子を強制終了して回収し、記述子を閉じる],
    //   処理: [1: 未回収ならプロセスグループへ SIGKILL を送り回収する] [2: 記述子を閉じる],
    //   副作用: [子プロセスと同じグループの子孫を終了させ、子を回収する]
    // }
    ~PosixProcessSession() override {
        if (!reaped_) {
            ::kill(-pid_, SIGKILL);
            int status = 0;
            ::waitpid(pid_, &status, 0);
        }
        close_if_open(stdout_fd_);
        close_if_open(stderr_fd_);
    }

    PosixProcessSession(const PosixProcessSession&) = delete;
    PosixProcessSession& operator=(const PosixProcessSession&) = delete;

    // {
    //   責務: [drain_output: 前回以降に溜まった出力を、発生順に取り出す],
    //   処理: [1: 両方の pipe を非ブロッキングで読む] [2: 読めたかたまりを発生順に並べる] [3: EOF の pipe は閉じる],
    //   戻り値: [chunks: 取り出した出力]
    // }
    [[nodiscard]] std::vector<OutputChunk> drain_output() override {
        // wait_for_exit の間に読んで溜めた分を、先に発生順で返す。
        std::vector<OutputChunk> chunks;
        chunks.swap(pending_);
        read_available(stdout_fd_, StreamKind::standard_output, chunks);
        read_available(stderr_fd_, StreamKind::standard_error, chunks);
        return chunks;
    }

    // {
    //   責務: [wait_for_exit: 指定時間まで終了を待ち、終了していれば終了情報を返す],
    //   処理: [1: waitpid で終了を確かめる] [2: 残り時間は pipe の読み取り可能待ちで使う] [3: 終了していれば回収して情報を返す],
    //   引数: [slice: 待つ時間],
    //   戻り値: [exit: 終了していれば終了情報、まだなら空]
    // }
    [[nodiscard]] std::optional<ProcessExit> wait_for_exit(const std::chrono::milliseconds slice) override {
        const auto deadline = std::chrono::steady_clock::now() + slice;
        for (;;) {
            if (const auto exit = try_reap()) {
                return exit;
            }
            const auto remaining =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (remaining.count() <= 0) {
                return std::nullopt;
            }
            // pipe が読めるまで待ち、読めた分は取り出し用に溜める。溜めないと子が pipe の容量で止まり、
            // 正常な子でも timeout になるため。
            struct pollfd fds[2] = {{stdout_fd_, POLLIN, 0}, {stderr_fd_, POLLIN, 0}};
            const int wait_ms = static_cast<int>(std::min<std::int64_t>(remaining.count(), 10));
            if (::poll(fds, 2, wait_ms) > 0) {
                read_available(stdout_fd_, StreamKind::standard_output, pending_);
                read_available(stderr_fd_, StreamKind::standard_error, pending_);
            }
        }
    }

    // {
    //   責務: [request_kill: 未回収の子とその子孫に SIGKILL を送る],
    //   処理: [1: 回収済みなら何もしない] [2: 子のプロセスグループへ SIGKILL を送る],
    //   副作用: [子プロセスと同じグループの子孫を強制終了させる]
    // }
    void request_kill() override {
        if (!reaped_) {
            ::kill(-pid_, SIGKILL);
        }
    }

  private:
    // {
    //   責務: [try_reap: 子が終了していれば回収し、終了情報を返す],
    //   処理: [1: waitid で回収せずに終了を確かめる] [2: pid が再利用されない回収前にグループの残りを止める] [3: 回収して exit_code か signal を埋める],
    //   戻り値: [exit: 終了していれば情報、そうでなければ空]
    // }
    [[nodiscard]] std::optional<ProcessExit> try_reap() {
        if (reaped_) {
            return std::nullopt;
        }
        siginfo_t info{};
        const int peeked = ::waitid(P_PID, static_cast<id_t>(pid_), &info, WEXITED | WNOHANG | WNOWAIT);
        if (peeked == 0 && info.si_pid == 0) {
            return std::nullopt;
        }
        // 正常終了やクラッシュでも、子が残した子孫は実行を続けさせない。
        ::kill(-pid_, SIGKILL);
        int status = 0;
        const pid_t result = ::waitpid(pid_, &status, 0);
        reaped_ = true;
        ProcessExit exit;
        if (result < 0) {
            return exit;
        }
        if (WIFEXITED(status)) {
            exit.exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            exit.signal = WTERMSIG(status);
        }
        return exit;
    }

    // {
    //   責務: [read_available: pipe に溜まった分を読み、かたまりとして追加する],
    //   処理: [1: 読めるだけ読む] [2: EOF か致命的な失敗なら pipe を閉じる],
    //   引数: [fd: 読み側の記述子への参照] [stream: 出力の種類] [chunks: 追加先]
    //   副作用: [記述子を閉じることがある]
    // }
    static void read_available(int& fd, const StreamKind stream, std::vector<OutputChunk>& chunks) {
        if (fd < 0) {
            return;
        }
        char buffer[4096];
        for (;;) {
            const ssize_t count = ::read(fd, buffer, sizeof(buffer));
            if (count > 0) {
                OutputChunk chunk;
                chunk.stream = stream;
                chunk.bytes.assign(buffer, static_cast<std::size_t>(count));
                chunks.push_back(std::move(chunk));
                continue;
            }
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                return;
            }
            close_if_open(fd);
            return;
        }
    }

    pid_t pid_;
    int stdout_fd_;
    int stderr_fd_;
    bool reaped_ = false;
    std::vector<OutputChunk> pending_;
};

#endif

} // namespace

// {
//   責務: [launch: 起動設定どおりに子プロセスを起動する],
//   処理: [1: 実行ファイルが絶対パスか確かめる] [2: pipe を作り fork する] [3: 子で exec し、失敗時は終了コード127で終える] [4: 親では子の pid と pipe を持つセッションを返す],
//   引数: [launch: 起動設定] [error: 失敗時の理由],
//   戻り値: [session: 起動できたセッション。失敗時は nullptr],
//   副作用: [子プロセスを1つ生成する],
//   エラー: [起動できない場合は error に理由を入れて nullptr を返す（例外は投げない）]
// }
std::unique_ptr<ProcessSession> PosixProcessLauncher::launch(const SandboxLaunchConfig& launch, std::string& error) {
#if defined(_WIN32)
    error = "POSIX process launcher is not available on this platform";
    return nullptr;
#else
    // 1. 実行ファイルは絶対パスだけを受け付ける（PATH の探索はしない）。
    if (launch.executable.empty() || launch.executable.front() != '/') {
        error = "executable must be an absolute path";
        return nullptr;
    }

    // 2. 標準出力と標準エラーの pipe を作る。
    PipeEnds out;
    PipeEnds err;
    if (!make_pipe(out) || !make_pipe(err)) {
        error = std::string("pipe failed: ") + std::strerror(errno);
        close_if_open(out.read_fd);
        close_if_open(out.write_fd);
        close_if_open(err.read_fd);
        close_if_open(err.write_fd);
        return nullptr;
    }

    // 3. 子の側で使う引数と環境を、fork の前に作っておく（fork 後はメモリ確保をしない）。
    std::vector<std::string> argument_storage;
    argument_storage.push_back(launch.executable);
    argument_storage.insert(argument_storage.end(), launch.arguments.begin(), launch.arguments.end());
    std::vector<char*> argv;
    for (std::string& text : argument_storage) {
        argv.push_back(text.data());
    }
    argv.push_back(nullptr);

    std::vector<std::string> environment_storage;
    for (const auto& [key, value] : launch.environment) {
        environment_storage.push_back(key + "=" + value);
    }
    std::vector<char*> envp;
    for (std::string& text : environment_storage) {
        envp.push_back(text.data());
    }
    envp.push_back(nullptr);

    // 4. fork し、子で入出力と作業ディレクトリを整えてから exec する。
    // 子で sysconf を呼ぶと fork 後の安全性が保証されないため、上限は fork の前に求める。
    const long open_max = ::sysconf(_SC_OPEN_MAX);
    const int close_limit = static_cast<int>(std::min<long>(open_max > 0 ? open_max : 1024, 65536));
    const pid_t pid = ::fork();
    if (pid < 0) {
        error = std::string("fork failed: ") + std::strerror(errno);
        for (int* fd : {&out.read_fd, &out.write_fd, &err.read_fd, &err.write_fd}) {
            close_if_open(*fd);
        }
        return nullptr;
    }
    if (pid == 0) {
        // 子を専用のプロセスグループにして、強制終了が子孫にも届くようにする。
        if (::setpgid(0, 0) != 0) {
            ::_exit(127);
        }
        const int null_fd = ::open("/dev/null", O_RDONLY);
        if (null_fd >= 0) {
            ::dup2(null_fd, STDIN_FILENO);
        }
        ::dup2(out.write_fd, STDOUT_FILENO);
        ::dup2(err.write_fd, STDERR_FILENO);
        // 親が開いていた記述子（別セッションのソケットや秘密のファイル等）を子に残さない。
        // 0〜2 は dup2 済みなので、3 以上を fork 前に求めた上限まで閉じる（子では close だけを使う）。
        for (int fd = STDERR_FILENO + 1; fd < close_limit; ++fd) {
            ::close(fd);
        }
        if (!launch.working_directory.empty() && ::chdir(launch.working_directory.c_str()) != 0) {
            ::_exit(127);
        }
        ::execve(argv[0], argv.data(), envp.data());
        ::_exit(127);
    }

    // 子より先に親が kill しても届くように、親側でもグループを設定する（exec 後の失敗は子が設定済みなので無視する）。
    ::setpgid(pid, pid);

    // 5. 親は書き側を閉じ、読み側を非ブロッキングにしてセッションを返す。
    close_if_open(out.write_fd);
    close_if_open(err.write_fd);
    set_nonblocking(out.read_fd);
    set_nonblocking(err.read_fd);
    return std::make_unique<PosixProcessSession>(pid, out.read_fd, err.read_fd);
#endif
}

} // namespace kadoka::shogi::ai_package
