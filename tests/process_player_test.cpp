#undef NDEBUG
#include "kadoka/runtime/process_player.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

// {
//   責務: [make_config: 試験用の起動設定を作る],
//   処理: [1: helper と mode を設定する],
//   引数: [helper: 実行ファイル] [mode: 応答の種類],
//   戻り値: [config: 起動設定]
// }
ProcessPlayerConfig make_config(const std::string& helper, const std::string& mode = {}) {
    ProcessPlayerConfig config;
    config.name = "player-test";
    config.executable = helper;
    config.arguments.push_back("--mode=" + mode);
    config.response_timeout = std::chrono::milliseconds(1000);
    return config;
}

// {
//   責務: [expect_failure: 通信失敗の分類と、局面不変・以後の閉鎖を確かめる],
//   処理: [1: 1手番を実行する] [2: 分類を確かめる] [3: 再要求が SessionClosed になることを確かめる],
//   引数: [config: 起動設定] [expected: 期待する分類],
//   戻り値: [なし]
// }
void expect_failure(ProcessPlayerConfig config, PlayerTransportStatus expected) {
    const Position position = Position::startpos();
    const std::string before = position.to_sfen();
    PersistentProcessPlayer player(std::move(config));
    const PlayerTurnResult turn = run_player_turn(player, position);
    assert(turn.status == expected);
    assert(!turn.action.has_value());
    assert(!turn.application.has_value());
    assert(!turn.detail.empty());
    assert(position.to_sfen() == before);
    assert(!player.is_open());
    assert(run_player_turn(player, position).status == PlayerTransportStatus::SessionClosed);
}

} // namespace

// {
//   責務: [main: 外部プロセス Player の正常系と失敗系を検査する],
//   処理: [1: 結果通知と違法手の再操作] [2: 観測の内容] [3: 投了] [4: 失敗の分類] [5: 2つの子の独立した停止],
//   引数: [argc: 個数] [argv: helper の実行ファイル],
//   戻り値: [code: 0=成功]
// }
int main(int argc, char** argv) {
    assert(argc >= 2);
    const std::string helper = argv[1];
    const Position start = Position::startpos();
    const std::string before = start.to_sfen();

    {
        PersistentProcessPlayer player(make_config(helper));
        assert(player.kind() == AIBackendKind::ExternalProcess);
        assert(player.name() == "player-test");

        const PlayerTurnResult illegal = run_player_turn(player, start);
        assert(illegal.status == PlayerTransportStatus::Ok);
        assert(illegal.notify_status == PlayerTransportStatus::Ok);
        assert(illegal.application->result.status == ActionResultStatus::Illegal);
        assert(!illegal.application->next_position.has_value());
        assert(start.to_sfen() == before);

        const PlayerTurnResult retry = run_player_turn(player, start);
        assert(retry.application->result.status == ActionResultStatus::Accepted);
        assert(retry.application->next_position.has_value());

        const PlayerTurnResult next = run_player_turn(player, *retry.application->next_position);
        assert(next.application->result.status == ActionResultStatus::Accepted);
        assert(player.is_open());
    }

    {
        PlayerClock clock;
        clock.black.main_ms = 60000;
        clock.white.byoyomi_ms = 10000;
        const std::string expected = serialize_player_observation(make_player_observation(start, clock));
        for (const char* hidden : {"legal", "check", "repetition", "game_id", "nodes", "depth"}) {
            assert(expected.find(hidden) == std::string::npos);
        }
        ProcessPlayerConfig config = make_config(helper, "expect");
        config.arguments.push_back("--expect=" + expected);
        PersistentProcessPlayer player(config);
        const PlayerTurnResult turn = run_player_turn(player, start, clock);
        assert(turn.application->result.status == ActionResultStatus::Accepted);
    }

    {
        PersistentProcessPlayer player(make_config(helper, "resign"));
        const PlayerTurnResult turn = run_player_turn(player, start);
        assert(turn.status == PlayerTransportStatus::Ok);
        assert(turn.application->resigned);
        assert(!turn.application->next_position.has_value());
    }

    {
        ProcessPlayerConfig timeout = make_config(helper, "timeout");
        timeout.response_timeout = std::chrono::milliseconds(50);
        expect_failure(timeout, PlayerTransportStatus::Timeout);
        ProcessPlayerConfig ignore_term = make_config(helper, "ignore_sigterm");
        ignore_term.response_timeout = std::chrono::milliseconds(200);
        expect_failure(ignore_term, PlayerTransportStatus::Timeout);
    }
    expect_failure(make_config(helper, "exit"), PlayerTransportStatus::ProcessExit);
    expect_failure(make_config(helper, "malformed"), PlayerTransportStatus::MalformedResponse);
    expect_failure(make_config(helper, "schema"), PlayerTransportStatus::MalformedResponse);
    {
        ProcessPlayerConfig config = make_config(helper, "long");
        config.max_line_bytes = 1024;
        expect_failure(config, PlayerTransportStatus::MalformedResponse);
    }
#ifndef _WIN32
    expect_failure(make_config(helper + "-missing"), PlayerTransportStatus::ProcessExit);
#endif

    {
        // 1要求に2行返す子は、次の手番で規約違反にする。
        PersistentProcessPlayer player(make_config(helper, "double"));
        assert(run_player_turn(player, start).status == PlayerTransportStatus::Ok);
        assert(run_player_turn(player, start).status == PlayerTransportStatus::MalformedResponse);
    }

    {
        // 先に起動した子が、後の子の存在に関係なく EOF で停止できる。
        auto first = std::make_unique<PersistentProcessPlayer>(make_config(helper, "resign"));
        PersistentProcessPlayer second(make_config(helper, "resign"));
        first.reset();
        assert(run_player_turn(second, start).status == PlayerTransportStatus::Ok);
    }

    {
        // 待ち時間は持ち時間から決め、明示指定があればそれを使う。
        using std::chrono::milliseconds;
        ProcessPlayerConfig config;
        PlayerClock clock;
        PlayerObservation observation = make_player_observation(start, clock);
        assert(player_response_timeout(config, observation, false) == milliseconds(61000));
        assert(player_response_timeout(config, observation, true) == milliseconds(71000));
        observation.clock.black.main_ms = 60000;
        observation.clock.black.byoyomi_ms = 30000;
        observation.clock.black.increment_ms = 5000;
        observation.clock.white.main_ms = 1;
        assert(player_response_timeout(config, observation, false) == milliseconds(91000));
        observation.clock.per_move_limit_ms = 10000;
        assert(player_response_timeout(config, observation, false) == milliseconds(11000));
        observation.clock = {};
        observation.clock.black.main_ms = 0;
        assert(player_response_timeout(config, observation, false) == milliseconds(1000));
        observation.clock.black.main_ms = std::numeric_limits<std::int64_t>::max();
        observation.clock.black.byoyomi_ms = std::numeric_limits<std::int64_t>::max();
        assert(player_response_timeout(config, observation, true) == std::chrono::hours(24));
        config.response_timeout = milliseconds(50);
        assert(player_response_timeout(config, observation, true) == milliseconds(50));
    }
    {
        // 明示指定が無くても、秒読みと余裕を超えて黙る子は時間切れになる。
        ProcessPlayerConfig config = make_config(helper, "timeout");
        config.response_timeout.reset();
        config.transport_margin = std::chrono::milliseconds(50);
        config.startup_allowance = std::chrono::milliseconds(100);
        PlayerClock clock;
        clock.black.byoyomi_ms = 50;
        PersistentProcessPlayer player(config);
        assert(run_player_turn(player, start, clock).status == PlayerTransportStatus::Timeout);
    }
#ifndef _WIN32
    {
        // 結果通知の時点で子が stdin を閉じていれば、適用結果を残して process_exit にする。
        PersistentProcessPlayer player(make_config(helper, "close_stdin"));
        const PlayerTurnResult turn = run_player_turn(player, start);
        assert(turn.status == PlayerTransportStatus::Ok);
        assert(turn.application->resigned);
        assert(turn.notify_status == PlayerTransportStatus::ProcessExit);
        assert(!player.is_open());
    }
#endif

    assert(std::string(player_transport_status_name(PlayerTransportStatus::Timeout)) == "timeout");
    return 0;
}
