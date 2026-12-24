#include "kadoka/runtime/script_player_transport.hpp"

#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <cerrno>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kadoka::shogi::runtime {
namespace {

/*
{
  "責務": { "make_error_result": "Error 結果を組み立てる" },
  "処理": ["局面を持たない Error 結果を作る", "原因と説明を設定する"],
  "引数": {
    "kind": "エラーの分類",
    "detail": "説明文"
  },
  "戻り値": { "result": "outcome が Error の ScriptPlayerTurnResult" }
}
*/
ScriptPlayerTurnResult make_error_result(ScriptPlayerErrorKind kind, std::string detail) {
    ScriptPlayerTurnResult result;
    result.outcome = ScriptPlayerOutcome::Error;
    result.error_kind = kind;
    result.detail = std::move(detail);
    return result;
}

} // namespace

/*
{
  "責務": { "ScriptPlayerTransport": "通信口と応答時間制限を受け取り、転送器を作る" },
  "処理": ["channel が null でないことを確認する", "通信口と応答時間を保存する"],
  "引数": {
    "channel": "相手との通信口",
    "response_timeout": "1手の応答を待つ最大時間"
  },
  "エラー": { "std::invalid_argument": "channel が null の時" }
}
*/
ScriptPlayerTransport::ScriptPlayerTransport(std::unique_ptr<ScriptPlayerChannel> channel,
                                             std::chrono::milliseconds response_timeout)
    : channel_(std::move(channel)), response_timeout_(response_timeout) {
    if (!channel_) {
        throw std::invalid_argument("ScriptPlayerTransport requires a channel");
    }
}

/*
{
  "責務": { "request_action": "現在の局面と持ち時間を Script AI へ渡し、1手分の応答を適用する" },
  "処理": [
    "見える情報だけの observation を JSON 1行で送る",
    "時間制限付きで応答行を受け取る",
    "応答を PlayerAction として解釈する",
    "apply_player_action で合法性を判定する",
    "ActionResult を相手へ通知し、結果を返す"
  ],
  "引数": {
    "position": "現在の正規の局面。変更されない",
    "clock": "プレイヤーに見える持ち時間"
  },
  "戻り値": { "result": "ScriptPlayerTurnResult" },
  "副作用": { "通信口": "observation と ActionResult を送信する" },
  "エラー": {
    "Timeout": "応答行が時間内に届かない",
    "ChannelClosed": "送信失敗または EOF",
    "MalformedAction": "応答行が PlayerAction ではない"
  }
}
*/
ScriptPlayerTurnResult ScriptPlayerTransport::request_action(const Position& position, const PlayerClock& clock) {
    /* 見える情報だけを observation にして送る */
    const PlayerObservation observation = make_player_observation(position, clock);
    if (!channel_->send_line(serialize_player_observation(observation))) {
        return make_error_result(ScriptPlayerErrorKind::ChannelClosed, "observation を送信できませんでした");
    }

    /* 応答行を待つ */
    const ChannelReadResult read = channel_->receive_line(response_timeout_);
    if (read.status == ChannelReadStatus::Timeout) {
        return make_error_result(ScriptPlayerErrorKind::Timeout, "応答が時間内に届きませんでした");
    }
    if (read.status == ChannelReadStatus::Closed) {
        return make_error_result(ScriptPlayerErrorKind::ChannelClosed, "応答の前に通信が閉じました");
    }

    /* 応答を PlayerAction として解釈する */
    PlayerAction action;
    try {
        action = deserialize_player_action(read.line);
    } catch (const std::invalid_argument& error) {
        return make_error_result(ScriptPlayerErrorKind::MalformedAction, error.what());
    }

    /* 合法性の判定。入力の局面は変更されない */
    const NativeActionApplication application = apply_player_action(position, action);
    if (!channel_->send_line(serialize_action_result(application.result))) {
        return make_error_result(ScriptPlayerErrorKind::ChannelClosed, "ActionResult を通知できませんでした");
    }

    ScriptPlayerTurnResult result;
    result.error_kind = ScriptPlayerErrorKind::None;
    if (application.result.status == ActionResultStatus::Illegal) {
        /* 不正な手は盤面を変えず、同じ局面で再要求できる */
        result.outcome = ScriptPlayerOutcome::Illegal;
        return result;
    }
    if (application.resigned) {
        result.outcome = ScriptPlayerOutcome::Resigned;
        return result;
    }
    result.outcome = ScriptPlayerOutcome::Accepted;
    result.next_position = std::move(application.next_position);
    return result;
}

#ifdef _WIN32

/*
{
  "責務": { "Impl": "Windows では子プロセスの通信を未対応とするための空の実装" },
  "補足": ["Windows 対応は #65 の後続で扱う"]
}
*/
class ProcessScriptPlayerChannel::Impl {};

/*
{
  "責務": { "ProcessScriptPlayerChannel": "Windows では子プロセスの起動を未対応として例外を投げる" },
  "エラー": { "std::runtime_error": "常に投げる（Windows 対応は #65 の後続）" }
}
*/
ProcessScriptPlayerChannel::ProcessScriptPlayerChannel(std::string executable, std::vector<std::string> arguments) {
    (void)executable;
    (void)arguments;
    throw std::runtime_error("ProcessScriptPlayerChannel は Windows では未対応です（#65 の後続）");
}

/*
{
  "責務": { "~ProcessScriptPlayerChannel": "Windows では保持する資源がないため何もしない" }
}
*/
ProcessScriptPlayerChannel::~ProcessScriptPlayerChannel() = default;

/*
{
  "責務": { "send_line": "Windows では通信できないため常に失敗を返す" },
  "戻り値": { "成功": "常に false" }
}
*/
bool ProcessScriptPlayerChannel::send_line(const std::string& line) {
    (void)line;
    return false;
}

/*
{
  "責務": { "receive_line": "Windows では通信できないため常に Closed を返す" },
  "戻り値": { "result": "常に status が Closed の結果" }
}
*/
ChannelReadResult ProcessScriptPlayerChannel::receive_line(std::chrono::milliseconds timeout) {
    (void)timeout;
    return ChannelReadResult{ChannelReadStatus::Closed, {}};
}

#else

/*
{
  "責務": { "Impl": "子プロセスの pid、標準入出力の fd、受信バッファを保持し、POSIX の入出力を行う" },
  "フィールド": {
    "stdin_fd_": "子プロセスの標準入力へ書く側の fd。閉じた時は -1",
    "stdout_fd_": "子プロセスの標準出力を読む側の fd。閉じた時は -1",
    "pid_": "子プロセスの pid。回収済みの時は -1",
    "buffer_": "改行が来るまで保持する受信データ"
  },
  "処理": ["fork と exec で子プロセスを起動する", "行単位で送受信する", "デストラクタで停止と回収を行う"]
}
*/
class ProcessScriptPlayerChannel::Impl {
  public:
    /*
    {
      "責務": { "Impl": "子プロセスを起動し、標準入出力のパイプを接続する" },
      "処理": ["argv を作る", "パイプを2本作る", "fork する", "子で dup2 して exec する", "親側の不要な端を閉じる"],
      "引数": {
        "executable": "起動する実行ファイル",
        "arguments": "追加の引数"
      },
      "エラー": { "std::runtime_error": "パイプまたは fork に失敗した時" }
    }
    */
    Impl(std::string executable, std::vector<std::string> arguments) {
        /* argv は fork 前に作る（子の中でヒープ確保をしないため） */
        std::vector<std::string> owned;
        owned.push_back(executable);
        for (auto& argument : arguments) {
            owned.push_back(std::move(argument));
        }
        std::vector<char*> argv;
        for (auto& text : owned) {
            argv.push_back(text.data());
        }
        argv.push_back(nullptr);

        int to_child[2]{-1, -1};
        int from_child[2]{-1, -1};
        if (::pipe(to_child) != 0 || ::pipe(from_child) != 0) {
            close_pair(to_child);
            close_pair(from_child);
            throw std::runtime_error("pipe の作成に失敗しました");
        }

        const pid_t child = ::fork();
        if (child < 0) {
            close_pair(to_child);
            close_pair(from_child);
            throw std::runtime_error("fork に失敗しました");
        }
        if (child == 0) {
            /* 子プロセス: 標準入出力をパイプへ付け替えて実行する */
            ::dup2(to_child[0], STDIN_FILENO);
            ::dup2(from_child[1], STDOUT_FILENO);
            ::close(to_child[0]);
            ::close(to_child[1]);
            ::close(from_child[0]);
            ::close(from_child[1]);
            ::execvp(argv[0], argv.data());
            ::_exit(127);
        }

        /* 親プロセス: 子側の端を閉じ、親側の端だけを保持する */
        ::close(to_child[0]);
        ::close(from_child[1]);
        stdin_fd_ = to_child[1];
        stdout_fd_ = from_child[0];
        pid_ = child;
        ::fcntl(stdin_fd_, F_SETFD, FD_CLOEXEC);
        ::fcntl(stdout_fd_, F_SETFD, FD_CLOEXEC);
    }

    /*
    {
      "責務": { "~Impl": "子プロセスを止めて回収し、fd を閉じる" },
      "処理": ["fd を閉じる", "子プロセスを SIGKILL で止める", "waitpid で回収する"],
      "副作用": { "プロセス": "子プロセスを終了させる" }
    }
    */
    ~Impl() {
        close_fd(stdin_fd_);
        close_fd(stdout_fd_);
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            int status = 0;
            while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
            }
            pid_ = -1;
        }
    }

    /*
    {
      "責務": { "send_line": "標準入力へ改行付きの1行を全部書く" },
      "処理": ["SIGPIPE をブロックする", "EINTR を除いて write を繰り返す", "保留中の SIGPIPE を消費する", "マスクを元に戻す"],
      "引数": { "line": "改行を含まない1行" },
      "戻り値": { "成功": "全バイト書けた時 true" }
    }
    */
    bool send_line(const std::string& line) {
        if (stdin_fd_ < 0) {
            return false;
        }
        const std::string data = line + "\n";

        sigset_t block;
        sigset_t previous;
        sigemptyset(&block);
        sigaddset(&block, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &block, &previous);

        bool ok = true;
        std::size_t offset = 0;
        while (offset < data.size()) {
            const ssize_t written = ::write(stdin_fd_, data.data() + offset, data.size() - offset);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                ok = false;
                break;
            }
            offset += static_cast<std::size_t>(written);
        }

        /* 閉じた相手へ書いた時の SIGPIPE を、ブロック中に消費してプロセスへ漏らさない */
        sigset_t pending;
        sigpending(&pending);
        if (sigismember(&pending, SIGPIPE) == 1) {
            int signal_number = 0;
            sigwait(&block, &signal_number);
        }
        pthread_sigmask(SIG_SETMASK, &previous, nullptr);
        return ok;
    }

    /*
    {
      "責務": { "receive_line": "標準出力から改行区切りの1行を時間制限付きで読む" },
      "処理": [
        "バッファに改行があれば先頭行を返す",
        "残り時間が無ければ Timeout を返す",
        "poll で待ち、読めたデータを追加する",
        "read が 0 なら Closed を返す"
      ],
      "引数": { "timeout": "最大待ち時間" },
      "戻り値": { "result": "Line、Timeout、Closed のいずれか" }
    }
    */
    ChannelReadResult receive_line(std::chrono::milliseconds timeout) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (true) {
            /* 既に受信済みの完全な行を先に返す */
            const std::size_t newline = buffer_.find('\n');
            if (newline != std::string::npos) {
                std::string line = buffer_.substr(0, newline);
                buffer_.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                return ChannelReadResult{ChannelReadStatus::Line, std::move(line)};
            }
            if (stdout_fd_ < 0) {
                return ChannelReadResult{ChannelReadStatus::Closed, {}};
            }

            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                return ChannelReadResult{ChannelReadStatus::Timeout, {}};
            }
            const auto remaining =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now) + std::chrono::milliseconds{1};

            pollfd descriptor{};
            descriptor.fd = stdout_fd_;
            descriptor.events = POLLIN;
            const int ready = ::poll(&descriptor, 1, static_cast<int>(remaining.count()));
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return ChannelReadResult{ChannelReadStatus::Closed, {}};
            }
            if (ready == 0) {
                continue;
            }

            char chunk[4096];
            const ssize_t count = ::read(stdout_fd_, chunk, sizeof chunk);
            if (count < 0) {
                if (errno == EINTR || errno == EAGAIN) {
                    continue;
                }
                return ChannelReadResult{ChannelReadStatus::Closed, {}};
            }
            if (count == 0) {
                /* EOF。改行で終わらない断片は行として扱わない */
                return ChannelReadResult{ChannelReadStatus::Closed, {}};
            }
            buffer_.append(chunk, static_cast<std::size_t>(count));
        }
    }

  private:
    /*
    {
      "責務": { "close_fd": "fd が有効なら閉じて -1 にする" },
      "引数": { "fd": "閉じる fd への参照" }
    }
    */
    static void close_fd(int& fd) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }

    /*
    {
      "責務": { "close_pair": "パイプの2つの fd を、有効なものだけ閉じる" },
      "引数": { "pipe_fds": "pipe() の結果の2要素配列" }
    }
    */
    static void close_pair(int (&pipe_fds)[2]) {
        close_fd(pipe_fds[0]);
        close_fd(pipe_fds[1]);
    }

    int stdin_fd_{-1};
    int stdout_fd_{-1};
    pid_t pid_{-1};
    std::string buffer_{};
};

/*
{
  "責務": { "ProcessScriptPlayerChannel": "実行ファイルと引数から子プロセスを起動する" },
  "処理": ["実装詳細 Impl を作り、子プロセスを起動する"],
  "引数": {
    "executable": "起動する実行ファイル",
    "arguments": "追加の引数"
  },
  "副作用": { "プロセス": "子プロセスを1つ起動する" },
  "エラー": { "std::runtime_error": "起動に失敗した時" }
}
*/
ProcessScriptPlayerChannel::ProcessScriptPlayerChannel(std::string executable, std::vector<std::string> arguments)
    : impl_(std::make_unique<Impl>(std::move(executable), std::move(arguments))) {}

/*
{
  "責務": { "~ProcessScriptPlayerChannel": "子プロセスを停止して回収する" },
  "処理": ["実装詳細 Impl の破棄で子プロセスを回収する"]
}
*/
ProcessScriptPlayerChannel::~ProcessScriptPlayerChannel() = default;

/*
{
  "責務": { "send_line": "子プロセスの標準入力へ1行を書く" },
  "引数": { "line": "改行を含まない1行" },
  "戻り値": { "成功": "全バイト書けた時 true" }
}
*/
bool ProcessScriptPlayerChannel::send_line(const std::string& line) {
    return impl_->send_line(line);
}

/*
{
  "責務": { "receive_line": "子プロセスの標準出力から時間制限付きで1行を読む" },
  "引数": { "timeout": "最大待ち時間" },
  "戻り値": { "result": "Line、Timeout、Closed のいずれか" }
}
*/
ChannelReadResult ProcessScriptPlayerChannel::receive_line(std::chrono::milliseconds timeout) {
    return impl_->receive_line(timeout);
}

#endif

} // namespace kadoka::shogi::runtime
