#undef NDEBUG
#include "kadoka/runtime/training_record.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

/*
{
  "責務": "関数が std::invalid_argument を送出することを確認する",
  "引数": {
    "function": "拒否を期待する処理"
  },
  "戻り値": "なし",
  "エラー": "例外が出なければ assert で停止する"
}
*/
template <class Function> void assert_invalid(Function&& function) {
    bool failed = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    assert(failed);
}

/*
{
  "責務": "試験で使う固定の持ち時間を作る",
  "引数": {},
  "戻り値": {
    "clock": "先手と後手の残り時間を持つ HistoryClock"
  }
}
*/
HistoryClock sample_clock() {
    HistoryClock clock;
    clock.black_main_ms = 60000;
    clock.white_main_ms = 59000;
    return clock;
}

/*
{
  "責務": "任意項目を含む試験用の TrainingRecord を作る",
  "引数": {
    "game_id": "レコードに入れる対局 ID"
  },
  "戻り値": {
    "record": "observed_action と training_target が異なるレコード"
  }
}
*/
TrainingRecord full_record(const std::string& game_id) {
    TrainingRecord record;
    record.game_id = game_id;
    record.ply = 1;
    record.source = TrainingParticipant{"self-play-a", "self_play"};
    record.opponent = TrainingParticipant{"league-b", "league"};
    // observed move（実際に指された手）と training target（学習に使う手）は別の値にする
    record.observed_action = PlayerAction::move_action(move_from_usi("7g7f"));
    record.training_target.action = PlayerAction::move_action(move_from_usi("2g2f"));
    record.provenance.model_id = "model\n\"x\"";
    record.provenance.checkpoint_hash = "sha256:abc";
    record.provenance.config_hash = std::nullopt;
    return record;
}

} // namespace

/*
{
  "責務": "TrainingRecord の往復変換、拒否条件、JSONL、BoardState / GameAux との join を検証する",
  "引数": {},
  "戻り値": {
    "exit_code": "全て成功なら 0"
  },
  "エラー": "期待と異なれば assert で停止する"
}
*/
int main() {
    const std::string game_id = make_ulid(0, std::array<std::uint8_t, 10>{});

    {
        const TrainingRecord record = full_record(game_id);
        const std::string json = serialize_training_record(record);
        assert(json.find('\n') == std::string::npos);

        const TrainingRecord decoded = deserialize_training_record(json);
        assert(decoded.schema_version == kTrainingRecordSchemaVersion);
        assert(decoded.game_id == game_id);
        assert(decoded.ply == 1);
        assert(decoded.source.participant == "self-play-a");
        assert(decoded.source.layer == "self_play");
        assert(decoded.opponent.has_value());
        assert(decoded.opponent->participant == "league-b");
        assert(decoded.observed_action.has_value());
        assert(move_to_usi(*decoded.observed_action->move) == "7g7f");
        assert(decoded.training_target.action.has_value());
        assert(move_to_usi(*decoded.training_target.action->move) == "2g2f");
        assert(decoded.provenance.model_id == "model\n\"x\"");
        assert(decoded.provenance.checkpoint_hash == "sha256:abc");
        assert(!decoded.provenance.config_hash.has_value());
        assert(serialize_training_record(decoded) == json);
    }

    {
        TrainingRecord record;
        record.game_id = game_id;
        record.source = TrainingParticipant{"ext", "external"};
        record.observed_action = PlayerAction::resign_action();
        const TrainingRecord decoded = deserialize_training_record(serialize_training_record(record));
        assert(!decoded.opponent.has_value());
        assert(!decoded.training_target.action.has_value());
        assert(decoded.observed_action.has_value());
        assert(decoded.observed_action->type == PlayerActionType::Resign);
        assert(!decoded.provenance.model_id.has_value());
    }

    {
        std::string json = serialize_training_record(full_record(game_id));
        json.pop_back();
        json += R"(,"future":{"nested":[1,true,null,{"x":"y"}]}})";
        const TrainingRecord decoded = deserialize_training_record(json);
        assert(decoded.game_id == game_id);
        assert(decoded.ply == 1);
    }

    {
        std::string json = serialize_training_record(full_record(game_id));
        const std::string from = "\"version\":1";
        json.replace(json.find(from), from.size(), "\"version\":2");
        assert_invalid([&] { (void)deserialize_training_record(json); });
    }

    {
        TrainingRecord record = full_record(game_id);
        record.schema_version = 2;
        assert_invalid([&] { (void)serialize_training_record(record); });
    }

    {
        TrainingRecord record = full_record(game_id);
        record.source.layer.clear();
        assert_invalid([&] { (void)serialize_training_record(record); });
    }

    {
        TrainingRecord record = full_record("not-a-ulid");
        assert_invalid([&] { (void)serialize_training_record(record); });
    }

    {
        const std::vector<TrainingRecord> records{full_record(game_id), full_record(game_id)};
        std::string jsonl = serialize_training_record_jsonl(records);
        assert(jsonl.back() == '\n');
        jsonl += "\n   \n";
        const std::vector<TrainingRecord> decoded = deserialize_training_record_jsonl(jsonl);
        assert(decoded.size() == 2);
        assert(decoded[1].ply == 1);
    }

    {
        // BoardState と GameAux を原本として対局を進め、game_id と ply で join する
        GameHistoryRecorder recorder(Position::startpos(), sample_clock(), game_id);
        const ActionResult result =
            recorder.apply_and_record(Color::Black, PlayerAction::move_action(move_from_usi("7g7f")), sample_clock());
        assert(result.status == ActionResultStatus::Accepted);

        TrainingRecord record = full_record(game_id);
        record.ply = 1;

        const std::optional<BoardStateRecord> board = join_board_state(record, recorder.board_states());
        assert(board.has_value());
        assert(board->ply == 1);
        assert(board->sfen == recorder.board_states()[1].sfen);

        record.ply = 99;
        assert(!join_board_state(record, recorder.board_states()).has_value());

        record.ply = 1;
        std::size_t expected_events = 0;
        for (const GameAuxRecord& event : recorder.events()) {
            if (event.ply == 1) {
                ++expected_events;
            }
        }
        const std::vector<GameAuxRecord> events = find_game_aux_events(record, recorder.events());
        assert(events.size() == expected_events);
        for (const GameAuxRecord& event : events) {
            assert(event.game_id == game_id);
            assert(event.ply == 1);
        }
    }

    {
        // JSONL から復元したレコードでも game_id と ply で BoardState を join できる（行境界の確認）
        GameHistoryRecorder recorder(Position::startpos(), sample_clock(), game_id);
        const ActionResult result =
            recorder.apply_and_record(Color::Black, PlayerAction::move_action(move_from_usi("7g7f")), sample_clock());
        assert(result.status == ActionResultStatus::Accepted);

        TrainingRecord record = full_record(game_id);
        record.ply = 1;
        const std::string jsonl = serialize_training_record_jsonl(std::vector<TrainingRecord>{record});
        const std::vector<TrainingRecord> decoded = deserialize_training_record_jsonl(jsonl);
        assert(decoded.size() == 1);
        assert(join_board_state(decoded[0], recorder.board_states()).has_value());
    }

    {
        // JSONL の1行が壊れている場合は、その行の検証で拒否する（schema 名の不一致）
        const std::string good = serialize_training_record(full_record(game_id));
        std::string bad = good;
        const std::string from = "\"kadoka.training_record\"";
        bad.replace(bad.find(from), from.size(), "\"kadoka.other\"");
        const std::string jsonl = good + "\n" + bad + "\n";
        assert_invalid([&] { (void)deserialize_training_record_jsonl(jsonl); });
    }

    {
        // ply は 64 ビットの最大値まで受け付け、範囲超過は丸めずに拒否する
        TrainingRecord record = full_record(game_id);
        record.ply = UINT64_MAX;
        const std::string json = serialize_training_record(record);
        assert(deserialize_training_record(json).ply == UINT64_MAX);

        std::string overflow = json;
        const std::string from = "\"ply\":18446744073709551615";
        overflow.replace(overflow.find(from), from.size(), "\"ply\":18446744073709551617");
        assert_invalid([&] { (void)deserialize_training_record(overflow); });
    }

    {
        // 原本の BoardState JSONL / GameAux JSONL を読み戻し、game_id と ply で join する（#85）
        GameHistoryRecorder recorder(Position::startpos(), sample_clock(), game_id);
        const ActionResult result =
            recorder.apply_and_record(Color::Black, PlayerAction::move_action(move_from_usi("7g7f")), sample_clock());
        assert(result.status == ActionResultStatus::Accepted);

        const std::vector<BoardStateRecord> boards =
            deserialize_board_state_jsonl(serialize_board_state_jsonl(recorder.board_states()));
        const std::vector<GameAuxRecord> events =
            deserialize_game_aux_jsonl(serialize_game_aux_jsonl(recorder.events()));

        // GameAux の行動は指す前の手数に記録されるため、局面と行動の組は ply 0 で join する
        TrainingRecord record = full_record(game_id);
        record.ply = 0;
        const std::optional<BoardStateRecord> board = join_board_state(record, boards);
        assert(board.has_value());
        assert(board->sfen == recorder.board_states()[0].sfen);
        const std::vector<GameAuxRecord> matched = find_game_aux_events(record, events);
        assert(matched.size() == 1);
        assert(matched[0].action.has_value());
        assert(move_to_usi(*matched[0].action->move) == "7g7f");

        // 指した後の局面（ply 1）には、まだ行動の事象が無い
        record.ply = 1;
        assert(join_board_state(record, boards)->sfen == recorder.board_states()[1].sfen);
        assert(find_game_aux_events(record, events).empty());

        // 別の対局 ID は同じ ply でも join しない
        record.ply = 0;
        record.game_id = make_ulid(1, std::array<std::uint8_t, 10>{});
        assert(!join_board_state(record, boards).has_value());
        assert(find_game_aux_events(record, events).empty());
    }

    return 0;
}
