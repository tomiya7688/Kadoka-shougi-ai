#undef NDEBUG
#include "kadoka/runtime/script_player_transport.hpp"

#include <cassert>
#include <deque>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

/*
{
  "責務": { "FakeChannel": "送信行を記録し、用意した応答を順に返す擬似通信口" },
  "フィールド": {
    "sent": "送信された行の記録",
    "replies": "受信時に順に返す結果",
    "send_ok": "false の時、送信を失敗させる"
  }
}
*/
class FakeChannel final : public ScriptPlayerChannel {
  public:
    std::vector<std::string> sent;
    std::deque<ChannelReadResult> replies;
    bool send_ok{true};

    /*
    {
      "責務": { "send_line": "送信行を記録する" },
      "引数": { "line": "送る1行" },
      "戻り値": { "成功": "send_ok の値" }
    }
    */
    bool send_line(const std::string& line) override {
        if (!send_ok) {
            return false;
        }
        sent.push_back(line);
        return true;
    }

    /*
    {
      "責務": { "receive_line": "用意した応答を1つ返す" },
      "戻り値": { "result": "用意された次の結果。無ければ Closed" }
    }
    */
    ChannelReadResult receive_line(std::chrono::milliseconds) override {
        if (replies.empty()) {
            return ChannelReadResult{ChannelReadStatus::Closed, {}};
        }
        ChannelReadResult next = replies.front();
        replies.pop_front();
        return next;
    }
};

ChannelReadResult line_reply(std::string line) {
    return ChannelReadResult{ChannelReadStatus::Line, std::move(line)};
}

const char* kMoveAction7g7f = "{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"move\",\"move\":\"7g7f\"}";
const char* kIllegalMove7g7e =
    "{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"move\",\"move\":\"7g7e\"}";

/*
{
  "責務": { "contains": "文字列に部分文字列が含まれるかを返す" },
  "引数": {
    "text": "検索対象",
    "part": "探す文字列"
  },
  "戻り値": { "found": "含まれる時 true" }
}
*/
bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

} // namespace

int main() {
    {
        /* 合法な手は Accepted になり、次の局面が得られる */
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(line_reply(kMoveAction7g7f));
        ScriptPlayerTransport transport(std::move(channel));

        const ScriptPlayerTurnResult result = transport.request_action(start);
        assert(result.outcome == ScriptPlayerOutcome::Accepted);
        assert(result.error_kind == ScriptPlayerErrorKind::None);
        assert(result.next_position.has_value());
        assert(result.next_position->to_sfen() != before);
        assert(start.to_sfen() == before);

        /* observation を1行目、ActionResult の accepted を2行目に送る */
        assert(raw->sent.size() == 2);
        assert(contains(raw->sent[0], "\"schema\":\"kadoka.player_observation\""));
        assert(contains(raw->sent[1], "\"schema\":\"kadoka.action_result\""));
        assert(contains(raw->sent[1], "\"status\":\"accepted\""));
    }

    {
        /* 送る observation には、見える情報以外（合法手・王手・履歴・対局 ID）が含まれない */
        const Position start = Position::startpos();
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(line_reply(kMoveAction7g7f));
        ScriptPlayerTransport transport(std::move(channel));
        (void)transport.request_action(start);

        const std::string& observation = raw->sent.front();
        assert(observation.find('\n') == std::string::npos);
        assert(!contains(observation, "legal"));
        assert(!contains(observation, "check"));
        assert(!contains(observation, "repetition"));
        assert(!contains(observation, "game_id"));
        assert(!contains(observation, "search"));
        assert(contains(observation, start.to_sfen()));
    }

    {
        /* 見える持ち時間は observation にそのまま載り、未設定の値は null になる */
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(line_reply(kMoveAction7g7f));
        ScriptPlayerTransport transport(std::move(channel));
        PlayerClock clock;
        clock.black.main_ms = 60000;
        clock.white.byoyomi_ms = 30000;
        clock.per_move_limit_ms = 1500;
        (void)transport.request_action(Position::startpos(), clock);

        const PlayerObservation received = deserialize_player_observation(raw->sent.front());
        assert(received.clock.black.main_ms == 60000);
        assert(received.clock.white.byoyomi_ms == 30000);
        assert(received.clock.per_move_limit_ms == 1500);
        assert(!received.clock.black.increment_ms.has_value());
    }

    {
        /* 負の持ち時間は送信前に例外になり、その後の要求は通常どおり処理できる */
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(line_reply(kMoveAction7g7f));
        ScriptPlayerTransport transport(std::move(channel));
        PlayerClock clock;
        clock.black.main_ms = -1;
        bool failed = false;
        try {
            (void)transport.request_action(Position::startpos(), clock);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
        assert(raw->sent.empty());
        assert(transport.request_action(Position::startpos()).outcome == ScriptPlayerOutcome::Accepted);
    }

    {
        /* 不正な手は Illegal になり、局面と手番は変わらず、ActionResult の illegal を通知する */
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(line_reply(kIllegalMove7g7e));
        ScriptPlayerTransport transport(std::move(channel));

        const ScriptPlayerTurnResult result = transport.request_action(start);
        assert(result.outcome == ScriptPlayerOutcome::Illegal);
        assert(result.error_kind == ScriptPlayerErrorKind::None);
        assert(!result.next_position.has_value());
        assert(start.to_sfen() == before);
        assert(raw->sent.size() == 2);
        assert(contains(raw->sent[1], "\"status\":\"illegal\""));
        assert(contains(raw->sent[1], "\"reason\":\"illegal_move\""));

        /* 同じ局面で再要求でき、合法手なら Accepted になる */
        raw->replies.push_back(line_reply(kMoveAction7g7f));
        const ScriptPlayerTurnResult retry = transport.request_action(start);
        assert(retry.outcome == ScriptPlayerOutcome::Accepted);
    }

    {
        /* resign は Resigned になり、次の局面は得られない */
        const Position start = Position::startpos();
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(line_reply("{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"resign\"}"));
        ScriptPlayerTransport transport(std::move(channel));

        const ScriptPlayerTurnResult result = transport.request_action(start);
        assert(result.outcome == ScriptPlayerOutcome::Resigned);
        assert(!result.next_position.has_value());
    }

    {
        /* 未知の任意フィールドは無視される（前方互換） */
        const Position start = Position::startpos();
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(line_reply("{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"move\","
                                          "\"move\":\"7g7f\",\"note\":\"extra\"}"));
        ScriptPlayerTransport transport(std::move(channel));
        assert(transport.request_action(start).outcome == ScriptPlayerOutcome::Accepted);
    }

    {
        /* タイムアウトは Timeout に分類する */
        auto channel = std::make_unique<FakeChannel>();
        channel->replies.push_back(ChannelReadResult{ChannelReadStatus::Timeout, {}});
        ScriptPlayerTransport transport(std::move(channel));
        const ScriptPlayerTurnResult result = transport.request_action(Position::startpos());
        assert(result.outcome == ScriptPlayerOutcome::Error);
        assert(result.error_kind == ScriptPlayerErrorKind::Timeout);
        assert(!result.next_position.has_value());
    }

    {
        /* 応答前の EOF は ChannelClosed に分類する */
        auto channel = std::make_unique<FakeChannel>();
        channel->replies.push_back(ChannelReadResult{ChannelReadStatus::Closed, {}});
        ScriptPlayerTransport transport(std::move(channel));
        const ScriptPlayerTurnResult result = transport.request_action(Position::startpos());
        assert(result.outcome == ScriptPlayerOutcome::Error);
        assert(result.error_kind == ScriptPlayerErrorKind::ChannelClosed);
    }

    {
        /* observation の送信失敗は ChannelClosed に分類する */
        auto channel = std::make_unique<FakeChannel>();
        channel->send_ok = false;
        ScriptPlayerTransport transport(std::move(channel));
        const ScriptPlayerTurnResult result = transport.request_action(Position::startpos());
        assert(result.outcome == ScriptPlayerOutcome::Error);
        assert(result.error_kind == ScriptPlayerErrorKind::ChannelClosed);
    }

    {
        /* タイムアウト後は、遅れて届いた応答を次の手に使わない */
        auto channel = std::make_unique<FakeChannel>();
        FakeChannel* raw = channel.get();
        raw->replies.push_back(ChannelReadResult{ChannelReadStatus::Timeout, {}});
        raw->replies.push_back(line_reply(kMoveAction7g7f));
        ScriptPlayerTransport transport(std::move(channel));
        assert(transport.request_action(Position::startpos()).error_kind == ScriptPlayerErrorKind::Timeout);
        const ScriptPlayerTurnResult next = transport.request_action(Position::startpos());
        assert(next.outcome == ScriptPlayerOutcome::Error);
        assert(next.error_kind == ScriptPlayerErrorKind::ChannelClosed);
        assert(raw->sent.size() == 1);
        assert(raw->replies.size() == 1);
    }

    {
        /* 解釈できない応答は MalformedAction に分類し、局面を変えない */
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();
        auto channel = std::make_unique<FakeChannel>();
        channel->replies.push_back(line_reply("7g7f"));
        ScriptPlayerTransport transport(std::move(channel));
        const ScriptPlayerTurnResult result = transport.request_action(start);
        assert(result.outcome == ScriptPlayerOutcome::Error);
        assert(result.error_kind == ScriptPlayerErrorKind::MalformedAction);
        assert(!result.detail.empty());
        assert(start.to_sfen() == before);
    }

    {
        /* 別のスキーマの JSON も MalformedAction になる */
        auto channel = std::make_unique<FakeChannel>();
        channel->replies.push_back(
            line_reply("{\"schema\":\"kadoka.player_observation\",\"version\":1,\"type\":\"move\",\"move\":\"7g7f\"}"));
        ScriptPlayerTransport transport(std::move(channel));
        const ScriptPlayerTurnResult result = transport.request_action(Position::startpos());
        assert(result.error_kind == ScriptPlayerErrorKind::MalformedAction);
    }

    {
        /* 通信口が null の時は構築できない */
        bool failed = false;
        try {
            ScriptPlayerTransport transport(nullptr);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

#ifdef _WIN32
    {
        /* 応答しない子プロセスは Timeout になる */
        ScriptPlayerTransport transport(std::make_unique<ProcessScriptPlayerChannel>(
                                            "cmd", std::vector<std::string>{"/c", "ping -n 5 127.0.0.1 >nul"}),
                                        std::chrono::milliseconds{200});
        assert(transport.request_action(Position::startpos()).error_kind == ScriptPlayerErrorKind::Timeout);
    }

    {
        /* すぐ終了する子プロセスは ChannelClosed になる */
        ScriptPlayerTransport transport(
            std::make_unique<ProcessScriptPlayerChannel>("cmd", std::vector<std::string>{"/c", "exit 0"}),
            std::chrono::milliseconds{5000});
        assert(transport.request_action(Position::startpos()).error_kind == ScriptPlayerErrorKind::ChannelClosed);
    }
#else
    {
        /* 改行の無い出力が上限を超えたら、時間切れを待たず切断扱いにする */
        ScriptPlayerTransport transport(
            std::make_unique<ProcessScriptPlayerChannel>("cat", std::vector<std::string>{"/dev/zero"}),
            std::chrono::milliseconds{5000});
        assert(transport.request_action(Position::startpos()).error_kind == ScriptPlayerErrorKind::ChannelClosed);
    }

    {
        /* 読まない子プロセスへの送信は、満杯になったら止まらず失敗する */
        ProcessScriptPlayerChannel channel("sleep", std::vector<std::string>{"10"});
        const std::string line(1024, 'x');
        bool failed = false;
        for (int count = 0; count < 4096 && !failed; ++count) {
            failed = !channel.send_line(line);
        }
        assert(failed);
    }

    {
        /* 実際の子プロセスとの往復: cat は observation をそのまま返すため、PlayerAction としては MalformedAction になる */
        ScriptPlayerTransport transport(std::make_unique<ProcessScriptPlayerChannel>("cat", std::vector<std::string>{}),
                                        std::chrono::milliseconds{5000});
        const ScriptPlayerTurnResult result = transport.request_action(Position::startpos());
        assert(result.outcome == ScriptPlayerOutcome::Error);
        assert(result.error_kind == ScriptPlayerErrorKind::MalformedAction);
    }

    {
        /* 応答しない子プロセスは Timeout になる */
        ScriptPlayerTransport transport(
            std::make_unique<ProcessScriptPlayerChannel>("sleep", std::vector<std::string>{"10"}),
            std::chrono::milliseconds{200});
        const ScriptPlayerTurnResult result = transport.request_action(Position::startpos());
        assert(result.outcome == ScriptPlayerOutcome::Error);
        assert(result.error_kind == ScriptPlayerErrorKind::Timeout);
    }

    {
        /* すぐ終了する子プロセスは ChannelClosed になる */
        ScriptPlayerTransport transport(
            std::make_unique<ProcessScriptPlayerChannel>("true", std::vector<std::string>{}),
            std::chrono::milliseconds{5000});
        const ScriptPlayerTurnResult result = transport.request_action(Position::startpos());
        assert(result.outcome == ScriptPlayerOutcome::Error);
        assert(result.error_kind == ScriptPlayerErrorKind::ChannelClosed);
    }
#endif

    return 0;
}
