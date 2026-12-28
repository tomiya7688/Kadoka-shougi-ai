#include "kadoka/runtime/process_player.hpp"

#include "persistent_process.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::runtime {

// {
//   責務: [player_transport_status_name: 分類を固定文字列にする],
//   処理: [1: switch で名前を返す],
//   引数: [status: 分類],
//   戻り値: [name: 記録用の名前]
// }
const char* player_transport_status_name(PlayerTransportStatus status) noexcept {
    switch (status) {
    case PlayerTransportStatus::Ok:
        return "ok";
    case PlayerTransportStatus::Timeout:
        return "timeout";
    case PlayerTransportStatus::ProcessExit:
        return "process_exit";
    case PlayerTransportStatus::MalformedResponse:
        return "malformed_response";
    case PlayerTransportStatus::SessionClosed:
        return "session_closed";
    }
    return "unknown";
}

// {
//   責務: [player_response_timeout: 待ち時間の上限を決める],
//   処理: [1: 明示指定を優先する] [2: 手番側の持ち時間を飽和加算で求める] [3: 余裕を足して 24 時間で打ち切る],
//   引数: [config: 設定] [observation: 観測] [first_request: 初回か],
//   戻り値: [timeout: 上限]
// }
std::chrono::milliseconds player_response_timeout(const ProcessPlayerConfig& config,
                                                  const PlayerObservation& observation, bool first_request) {
    // poll の int ミリ秒と steady_clock の加算があふれない上限。
    static constexpr std::int64_t kMaxMs = 24LL * 60 * 60 * 1000;
    // {
    //   責務: [clamp: ミリ秒を 0 以上 24 時間以下にする],
    //   処理: [1: 範囲へ丸める],
    //   引数: [value: ミリ秒],
    //   戻り値: [clamped: 丸めた値]
    // }
    const auto clamp = [](std::int64_t value) { return std::clamp<std::int64_t>(value, 0, kMaxMs); };
    if (config.response_timeout.has_value()) {
        return std::chrono::milliseconds(clamp(config.response_timeout->count()));
    }

    const PlayerClockSide& side =
        observation.side_to_move == Color::Black ? observation.clock.black : observation.clock.white;
    std::optional<std::int64_t> budget;
    // 加算（increment）は着手後に増えるため、今の手番の予算には含めない。
    if (side.main_ms.has_value() || side.byoyomi_ms.has_value()) {
        budget = clamp(side.main_ms.value_or(0)) + clamp(side.byoyomi_ms.value_or(0));
    }
    if (const auto limit = observation.clock.per_move_limit_ms) {
        budget = std::min(budget.value_or(*limit), *limit);
    }

    std::int64_t total = clamp(budget.value_or(config.untimed_timeout.count()));
    total += clamp(config.transport_margin.count());
    if (first_request) {
        total += clamp(config.startup_allowance.count());
    }
    return std::chrono::milliseconds(clamp(total));
}

// {
//   責務: [PersistentProcessPlayer: 設定を検査して起動する],
//   処理: [1: 実行ファイル名を確かめる] [2: 引数末尾に --kadoka-player-session を足して起動する],
//   引数: [config: 起動設定],
//   戻り値: [なし]
// }
PersistentProcessPlayer::PersistentProcessPlayer(ProcessPlayerConfig config) : config_(std::move(config)) {
    if (config_.executable.empty()) {
        throw std::invalid_argument("process player executable must not be empty");
    }
    std::vector<std::string> arguments = config_.arguments;
    arguments.push_back("--kadoka-player-session");
    process_ = std::make_unique<internal_process::PersistentProcess>(config_.executable, arguments);
}

PersistentProcessPlayer::~PersistentProcessPlayer() = default;
PersistentProcessPlayer::PersistentProcessPlayer(PersistentProcessPlayer&&) noexcept = default;
PersistentProcessPlayer& PersistentProcessPlayer::operator=(PersistentProcessPlayer&&) noexcept = default;

// {
//   責務: [request_action: 観測を送り行動を受ける],
//   処理: [1: 閉じていれば SessionClosed] [2: 要求前の出力は規約違反とする] [3: 送受信して解釈する] [4: 失敗は分類して子を停止する],
//   引数: [observation: 観測],
//   戻り値: [decision: 行動または失敗]
// }
PlayerDecision PersistentProcessPlayer::request_action(const PlayerObservation& observation) {
    // 観測の不正は呼び出し側の誤りなので、セッションに触れる前に例外にする。
    const std::string request = serialize_player_observation(observation) + '\n';

    // {
    //   責務: [fail: 失敗を返し、遅れた応答を次の手番に混ぜないよう子を停止する],
    //   処理: [1: 子を解放する] [2: 失敗の結果を作る],
    //   引数: [status: 分類] [detail: 説明],
    //   戻り値: [decision: 失敗の結果]
    // }
    const auto fail = [this](PlayerTransportStatus status, std::string detail) {
        process_.reset();
        return PlayerDecision{status, std::nullopt, std::move(detail)};
    };

    if (!process_) {
        return fail(PlayerTransportStatus::SessionClosed, "player session is closed");
    }

    std::string line;
    try {
        if (process_->has_pending_input()) {
            return fail(PlayerTransportStatus::MalformedResponse, "player sent output without a request");
        }
        const auto timeout = player_response_timeout(config_, observation, first_request_);
        first_request_ = false;
        process_->write_all(request);
        line = process_->read_line(timeout, config_.max_line_bytes);
    } catch (const internal_process::ProcessError& error) {
        using Kind = internal_process::ProcessError::Kind;
        const PlayerTransportStatus status = error.kind == Kind::Timeout ? PlayerTransportStatus::Timeout
                                             : error.kind == Kind::Exit  ? PlayerTransportStatus::ProcessExit
                                                                         : PlayerTransportStatus::MalformedResponse;
        return fail(status, error.what());
    }

    try {
        return PlayerDecision{PlayerTransportStatus::Ok, deserialize_player_action(line), {}};
    } catch (const std::exception& error) {
        return fail(PlayerTransportStatus::MalformedResponse, error.what());
    }
}

// {
//   責務: [notify_action_result: 適用結果を通知する],
//   処理: [1: 閉じていれば SessionClosed] [2: JSON 行を書き、失敗は ProcessExit にする],
//   引数: [result: 適用結果],
//   戻り値: [status: 分類]
// }
PlayerTransportStatus PersistentProcessPlayer::notify_action_result(const ActionResult& result) {
    const std::string message = serialize_action_result(result) + '\n';
    if (!process_) {
        return PlayerTransportStatus::SessionClosed;
    }
    try {
        process_->write_all(message);
    } catch (const internal_process::ProcessError&) {
        process_.reset();
        return PlayerTransportStatus::ProcessExit;
    }
    return PlayerTransportStatus::Ok;
}

// {
//   責務: [run_player_turn: 1手番を通信と検査でつなぐ],
//   処理: [1: 観測を作り行動を受ける] [2: 失敗なら適用しない] [3: 検査して結果を通知する],
//   引数: [player: 通信先] [position: 正規局面] [clock: 持ち時間],
//   戻り値: [result: 手番の結果]
// }
PlayerTurnResult run_player_turn(PersistentProcessPlayer& player, const Position& position, PlayerClock clock) {
    PlayerDecision decision = player.request_action(make_player_observation(position, std::move(clock)));

    PlayerTurnResult turn;
    turn.status = decision.status;
    turn.detail = std::move(decision.detail);
    if (!decision.action.has_value()) {
        turn.notify_status = PlayerTransportStatus::SessionClosed;
        return turn;
    }

    turn.action = std::move(decision.action);
    turn.application = apply_player_action(position, *turn.action);
    turn.notify_status = player.notify_action_result(turn.application->result);
    return turn;
}

} // namespace kadoka::shogi::runtime
