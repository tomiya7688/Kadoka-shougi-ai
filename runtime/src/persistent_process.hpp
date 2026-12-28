#pragma once

// {
//   責務: [常駐子プロセスの起動・行単位の入出力・停止を runtime 内部で共有する],
//   依存: [OS のプロセスとパイプ（実装は persistent_process.cpp）],
//   補足: [公開ヘッダではない。AIBackend と Player の通信だけが使い、native の探索経路は使わない]
// }

#include <chrono>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/types.h>
#endif

namespace kadoka::shogi::runtime::internal_process {

// {
//   責務: [ProcessError: 子プロセスとの通信失敗を、原因の種類つきで通知する],
//   処理: [1: runtime_error として説明文を持ち、種類を追加で保持する],
//   フィールド: [kind: 時間切れ・プロセス終了（入出力の切断を含む）・規約違反の区別]
// }
class ProcessError : public std::runtime_error {
  public:
    enum class Kind {
        Timeout,
        Exit,
        Protocol,
    };

    // {
    //   責務: [ProcessError: 種類と説明文から例外を作る],
    //   処理: [1: 説明文を runtime_error へ渡し、種類を保持する],
    //   引数: [error_kind: 失敗の種類] [message: 説明文],
    //   戻り値: [なし]
    // }
    ProcessError(Kind error_kind, const std::string& message) : std::runtime_error(message), kind(error_kind) {}

    Kind kind;
};

// {
//   責務: [PersistentProcess: 子プロセスを1つ所有し、stdin への書込みと stdout の行読取りを行う],
//   処理: [1: 生成時に起動する] [2: 破棄時に stdin を閉じ、終了しない場合は強制終了する],
//   フィールド: [read_buffer_: 未消費の受信データ] [process_/pid_ と pipe: 子プロセスの資源]
// }
class PersistentProcess {
  public:
    // {
    //   責務: [PersistentProcess: 子プロセスを起動する],
    //   処理: [1: pipe を作る] [2: 子プロセスを起動する],
    //   引数: [executable: 実行ファイル] [arguments: 引数],
    //   戻り値: [なし],
    //   エラー: [起動できない場合は ProcessError（POSIX の exec 失敗は最初の読取りで Exit になる）]
    // }
    PersistentProcess(const std::string& executable, const std::vector<std::string>& arguments);
    // {
    //   責務: [~PersistentProcess: 子プロセスを停止して資源を解放する],
    //   処理: [1: stop を呼ぶ],
    //   引数: [なし],
    //   戻り値: [なし]
    // }
    ~PersistentProcess();

    PersistentProcess(const PersistentProcess&) = delete;
    PersistentProcess& operator=(const PersistentProcess&) = delete;

    // {
    //   責務: [write_all: 子の stdin へ全データを書く],
    //   処理: [1: 書き切るまで繰り返す],
    //   引数: [data: 送るデータ],
    //   戻り値: [なし],
    //   エラー: [書けない場合は ProcessError(Exit)]
    // }
    void write_all(const std::string& data);

    // {
    //   責務: [read_line: 子の stdout から1行を期限つきで読む],
    //   処理: [1: 改行まで受信する] [2: 改行と末尾の CR を除く],
    //   引数: [timeout: 1行の受信期限] [max_bytes: 1行の上限バイト数],
    //   戻り値: [line: 読んだ行],
    //   エラー: [ProcessError（Timeout: 期限超過、Exit: 切断、Protocol: 上限超過）]
    // }
    std::string read_line(std::chrono::milliseconds timeout,
                          std::size_t max_bytes = std::numeric_limits<std::size_t>::max());

    // {
    //   責務: [has_pending_input: 要求前に届いている未消費の出力があるか調べる],
    //   処理: [1: 受信バッファを確かめる] [2: 空なら pipe を待たずに確かめる],
    //   引数: [なし],
    //   戻り値: [pending: 未消費の出力があれば true（切断だけの場合は false）]
    // }
    [[nodiscard]] bool has_pending_input();

  private:
    // {
    //   責務: [start: 子プロセスと pipe を作る],
    //   処理: [1: pipe を作る] [2: 起動し、子側の端を閉じる],
    //   引数: [executable: 実行ファイル] [arguments: 引数],
    //   戻り値: [なし],
    //   エラー: [失敗時は ProcessError(Exit)]
    // }
    void start(const std::string& executable, const std::vector<std::string>& arguments);

    // {
    //   責務: [stop: 子プロセスを停止して pipe を閉じる],
    //   処理: [1: stdin を閉じて終了を待つ] [2: 終了しなければ強制終了する],
    //   引数: [なし],
    //   戻り値: [なし]
    // }
    void stop() noexcept;

    std::string read_buffer_;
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

} // namespace kadoka::shogi::runtime::internal_process
