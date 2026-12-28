#pragma once

// {
//   責務: [常駐する外部プロセスを Player API v1（#84）の Player として接続する],
//   依存: [kadoka/runtime/player_api.hpp, kadoka/runtime/ai_backend.hpp（backend 種別）],
//   補足: [送るのは PlayerObservation と ActionResult の JSON だけ。仕様は doc/specifications/PLAYER_PROCESS_TRANSPORT.md]
// }

#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::runtime {

namespace internal_process {
class PersistentProcess;
} // namespace internal_process

// {
//   責務: [ProcessPlayerConfig: 外部プロセス Player の起動と通信の設定],
//   処理: [1: 値を保持するだけ],
//   フィールド: [name: 表示名（metadata 用）] [executable: 実行ファイル] [arguments: 引数] [response_timeout: 指定時は行動を待つ上限としてそのまま使う] [untimed_timeout: 持ち時間が無い対局の停止検出の上限] [transport_margin: 持ち時間へ足す通信の余裕] [startup_allowance: 初回だけ足す起動の余裕] [max_line_bytes: 応答1行の上限]
// }
struct ProcessPlayerConfig {
    std::string name{"external-player"};
    std::string executable{};
    std::vector<std::string> arguments{};
    std::optional<std::chrono::milliseconds> response_timeout{};
    std::chrono::milliseconds untimed_timeout{60000};
    std::chrono::milliseconds transport_margin{1000};
    std::chrono::milliseconds startup_allowance{10000};
    std::size_t max_line_bytes{65536};
};

// {
//   責務: [player_response_timeout: 1回の行動要求で待つ上限を決める],
//   処理: [1: response_timeout があればそれを返す] [2: 手番側の持ち時間（main+byoyomi と per_move_limit の小さい方）、無ければ untimed_timeout を選ぶ] [3: transport_margin と、初回は startup_allowance を足す],
//   引数: [config: 設定] [observation: 子へ送る観測] [first_request: 起動後の最初の要求か],
//   戻り値: [timeout: 0 以上 24 時間以下の上限],
//   補足: [子の停止を検出する安全網。時間切れ負けの判定はゲーム進行側が行う]
// }
[[nodiscard]] std::chrono::milliseconds
player_response_timeout(const ProcessPlayerConfig& config, const PlayerObservation& observation, bool first_request);

// {
//   責務: [PlayerTransportStatus: 通信失敗の分類。違法手は通信失敗ではなく ActionResult で表す],
//   処理: [1: 値を区別するだけ],
//   フィールド: [Ok: 成功] [Timeout: 期限内に応答なし] [ProcessExit: 起動失敗・終了・切断] [MalformedResponse: 規約違反の応答] [SessionClosed: 失敗後の呼び出し]
// }
enum class PlayerTransportStatus : std::uint8_t {
    Ok,
    Timeout,
    ProcessExit,
    MalformedResponse,
    SessionClosed,
};

// {
//   責務: [player_transport_status_name: 分類を記録用の固定文字列にする],
//   処理: [1: 値に対応する名前を返す],
//   引数: [status: 分類],
//   戻り値: [name: ok / timeout / process_exit / malformed_response / session_closed]
// }
[[nodiscard]] const char* player_transport_status_name(PlayerTransportStatus status) noexcept;

// {
//   責務: [PlayerDecision: 行動要求の結果],
//   処理: [1: 値を保持するだけ],
//   フィールド: [status: 通信の分類] [action: Ok の時だけ持つ行動] [detail: 失敗の説明]
// }
struct PlayerDecision {
    PlayerTransportStatus status{PlayerTransportStatus::Ok};
    std::optional<PlayerAction> action{};
    std::string detail{};
};

// {
//   責務: [PersistentProcessPlayer: 1つの子プロセスを対局中使い回し、JSON 行で Player API を中継する],
//   処理: [1: 生成時に --kadoka-player-session を付けて起動する] [2: 観測を送り行動を受ける] [3: 結果を通知する] [4: 通信失敗時は子を停止してセッションを閉じる],
//   フィールド: [config_: 設定] [process_: 子プロセス。閉じた後は null] [first_request_: 起動後の要求がまだ無いか]
// }
class PersistentProcessPlayer {
  public:
    // {
    //   責務: [PersistentProcessPlayer: 子プロセスを起動する],
    //   処理: [1: 設定を検査する] [2: 起動する],
    //   引数: [config: 起動設定],
    //   戻り値: [なし],
    //   エラー: [設定不正は invalid_argument、起動失敗は runtime_error（POSIX の exec 失敗は最初の要求で ProcessExit）]
    // }
    explicit PersistentProcessPlayer(ProcessPlayerConfig config);
    // {
    //   責務: [~PersistentProcessPlayer: 子プロセスを停止する],
    //   処理: [1: 所有する資源を解放する],
    //   引数: [なし],
    //   戻り値: [なし]
    // }
    ~PersistentProcessPlayer();

    // {
    //   責務: [PersistentProcessPlayer: 所有権を移す],
    //   処理: [1: 設定と子プロセスを移す],
    //   引数: [other: 移動元],
    //   戻り値: [なし]
    // }
    PersistentProcessPlayer(PersistentProcessPlayer&& other) noexcept;
    // {
    //   責務: [operator=: 所有権を移し替える],
    //   処理: [1: 現在の子を解放して移動元を受け取る],
    //   引数: [other: 移動元],
    //   戻り値: [self: 自身]
    // }
    PersistentProcessPlayer& operator=(PersistentProcessPlayer&& other) noexcept;

    // {
    //   責務: [kind: metadata 用の backend 種別],
    //   処理: [1: ExternalProcess を返す],
    //   引数: [なし],
    //   戻り値: [kind: backend 種別]
    // }
    [[nodiscard]] AIBackendKind kind() const noexcept {
        return AIBackendKind::ExternalProcess;
    }
    // {
    //   責務: [name: metadata 用の表示名],
    //   処理: [1: 設定の名前を返す],
    //   引数: [なし],
    //   戻り値: [name: 表示名]
    // }
    [[nodiscard]] const std::string& name() const noexcept {
        return config_.name;
    }
    // {
    //   責務: [is_open: 通信できる状態かを返す],
    //   処理: [1: 子プロセスの所有を確かめる],
    //   引数: [なし],
    //   戻り値: [open: 失敗で閉じていなければ true]
    // }
    [[nodiscard]] bool is_open() const noexcept {
        return process_ != nullptr;
    }

    // {
    //   責務: [request_action: 観測を送り、行動を1つ受け取る],
    //   処理: [1: 要求外の出力が無いか確かめる] [2: 観測 JSON を1行送る] [3: 行動 JSON を1行読んで解釈する],
    //   引数: [observation: プレイヤーに見える情報],
    //   戻り値: [decision: 行動、または通信失敗の分類],
    //   副作用: [失敗時は子プロセスを停止する],
    //   エラー: [観測が不正（手番不一致・負の時間）なら invalid_argument を投げ、セッションは保つ]
    // }
    [[nodiscard]] PlayerDecision request_action(const PlayerObservation& observation);

    // {
    //   責務: [notify_action_result: 直前の行動の結果を子へ通知する],
    //   処理: [1: ActionResult JSON を1行送る（返信は待たない）],
    //   引数: [result: 適用結果],
    //   戻り値: [status: Ok、ProcessExit、SessionClosed のいずれか],
    //   副作用: [失敗時は子プロセスを停止する],
    //   エラー: [理由の無い illegal は invalid_argument]
    // }
    [[nodiscard]] PlayerTransportStatus notify_action_result(const ActionResult& result);

  private:
    ProcessPlayerConfig config_;
    std::unique_ptr<internal_process::PersistentProcess> process_;
    bool first_request_{true};
};

// {
//   責務: [PlayerTurnResult: Player の1手番の結果],
//   処理: [1: 値を保持するだけ],
//   フィールド: [status: 行動受信の分類] [notify_status: 結果通知の分類] [detail: 失敗の説明] [action: 受けた行動] [application: 正規局面への適用結果。通信失敗時は空]
// }
struct PlayerTurnResult {
    PlayerTransportStatus status{PlayerTransportStatus::Ok};
    PlayerTransportStatus notify_status{PlayerTransportStatus::Ok};
    std::string detail{};
    std::optional<PlayerAction> action{};
    std::optional<NativeActionApplication> application{};
};

// {
//   責務: [run_player_turn: 観測送信・行動受信・合法性検査・結果通知を1回行う],
//   処理: [1: 局面と持ち時間から観測を作る] [2: 行動を受ける] [3: apply_player_action で検査する] [4: 結果を通知する],
//   引数: [player: 通信先] [position: 正規局面（変更しない）] [clock: 見える持ち時間],
//   戻り値: [result: 手番の結果。違法手は next_position を持たない],
//   補足: [終局判定と再操作の回数は呼び出し側の責務]
// }
[[nodiscard]] PlayerTurnResult run_player_turn(PersistentProcessPlayer& player, const Position& position,
                                               PlayerClock clock = {});

} // namespace kadoka::shogi::runtime
