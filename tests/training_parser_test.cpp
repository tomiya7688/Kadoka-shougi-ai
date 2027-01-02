#undef NDEBUG
#include "kadoka/runtime/game_history.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/training/core_history_parser.hpp"
#include "kadoka/training/parser.hpp"
#include "kadoka/training/sfen_lines_parser.hpp"

#include <cassert>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;
using namespace kadoka::shogi::training;

namespace {

constexpr const char* kGameId = "00000000000000000000000000";

std::string board_jsonl() {
    return std::string{
        R"({"schema":"kadoka.board_state","version":1,"game_id":"00000000000000000000000000","ply":0,"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1","side_to_move":"black","clock":{"black_main_ms":60000,"white_main_ms":59000,"black_byoyomi_ms":30000,"white_byoyomi_ms":30000,"black_increment_ms":0,"white_increment_ms":0,"per_move_limit_ms":null}})"
        "\n"
        R"({"schema":"kadoka.board_state","version":1,"game_id":"00000000000000000000000000","ply":1,"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2","side_to_move":"white","clock":{"black_main_ms":59000,"white_main_ms":59000,"black_byoyomi_ms":30000,"white_byoyomi_ms":30000,"black_increment_ms":0,"white_increment_ms":0,"per_move_limit_ms":null}})"
        "\n"};
}

std::string aux_jsonl() {
    return std::string{
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000000","ply":0,"event_index":0,"event_type":"action","actor":"black","action":{"type":"move","move":"7g7e"},"result":{"status":"illegal","reason":"illegal_move"},"terminal":null})"
        "\n"
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000000","ply":0,"event_index":1,"event_type":"action","actor":"black","action":{"type":"move","move":"7g7f"},"result":{"status":"accepted","reason":null},"terminal":null})"
        "\n"
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000000","ply":1,"event_index":2,"event_type":"action","actor":"white","action":{"type":"resign"},"result":{"status":"accepted","reason":null},"terminal":null})"
        "\n"
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000000","ply":1,"event_index":3,"event_type":"terminal","actor":null,"action":null,"result":null,"terminal":{"result":"black_win","reason":"resignation"}})"
        "\n"};
}

/*
{
  "責務": {
    "replace_once": "テキスト中の最初の一致を置換し、一致しない場合は試験の前提違反として止める"
  },
  "引数": {
    "text": "置換元の文字列",
    "from": "探す部分文字列",
    "to": "置換後の部分文字列"
  },
  "戻り値": "置換後の文字列",
  "エラー": "from が見つからない場合は assert で止まる"
}
*/
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t offset = text.find(from);
    assert(offset != std::string::npos);
    text.replace(offset, from.size(), to);
    return text;
}

template <class Function> void assert_invalid(Function&& function) {
    bool rejected = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": {
    "verify_core_output_import": "Game Core の記録器と serializer が出力した JSONL を、手書き fixture を介さず取り込めることを確かめる"
  },
  "処理": "違法手、合法手、終局を記録して2つの JSONL にし、Core parser の結果を記録器の内容と照合する",
  "引数": {},
  "戻り値": "なし",
  "エラー": "照合に失敗した場合は assert で止まる"
}
*/
void verify_core_output_import() {
    GameHistoryRecorder recorder{Position::startpos(), HistoryClock{}, kGameId};
    (void)recorder.apply_and_record(Color::Black, PlayerAction::move_action(move_from_usi("7g7e")));
    (void)recorder.apply_and_record(Color::Black, PlayerAction::move_action(move_from_usi("7g7f")));
    recorder.record_terminal(make_win_outcome(Color::Black, GameEndReason::Resignation));

    std::istringstream board{serialize_board_state_jsonl(recorder.board_states())};
    std::istringstream aux{serialize_game_aux_jsonl(recorder.events())};
    const std::vector<ParserSource> sources{
        ParserSource{"board_state.jsonl", &board},
        ParserSource{"game_aux.jsonl", &aux},
    };
    CollectingParsedRecordSink sink;
    const ParseSummary summary = CoreHistoryParser{}.parse(sources, sink);

    assert(summary.completed);
    assert(sink.errors().empty());
    assert(sink.records().size() == recorder.board_states().size());
    std::size_t event_count = 0;
    for (std::size_t index = 0; index < sink.records().size(); ++index) {
        const ParsedRecord& record = sink.records()[index];
        assert(record.game_id == recorder.game_id());
        assert(record.ply == recorder.board_states()[index].ply);
        assert(record.sfen == recorder.board_states()[index].sfen);
        assert(record.side_to_move == recorder.board_states()[index].side_to_move);
        event_count += record.events.size();
    }
    assert(event_count == recorder.events().size());
    assert(sink.records().back().events.back().type == ParsedEventType::Terminal);
}

} // namespace

int main() {
    verify_core_output_import();

    {
        std::istringstream board{board_jsonl()};
        std::istringstream aux{aux_jsonl()};

        // Intentionally reverse the source order. The Core parser identifies
        // stream roles from the schema rather than relying on filenames/order.
        const std::vector<ParserSource> sources{
            ParserSource{"game_aux.jsonl", &aux},
            ParserSource{"board_state.jsonl", &board},
        };

        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);

        assert(summary.completed);
        assert(summary.records_emitted == 2);
        assert(summary.errors_emitted == 0);
        assert(sink.errors().empty());
        assert(sink.records().size() == 2);

        const ParsedRecord& first = sink.records()[0];
        assert(first.game_id.has_value());
        assert(*first.game_id == kGameId);
        assert(first.ply == 0);
        assert(first.side_to_move == Color::Black);
        assert(first.clock.black_main_ms == 60000);
        assert(first.clock.white_main_ms == 59000);
        assert(first.events.size() == 2);
        assert(first.provenance.parser_id == kCoreHistoryParserId);
        assert(first.provenance.locations.size() == 3);
        assert(first.provenance.locations[0].source_name == "board_state.jsonl");
        assert(first.provenance.locations[0].line == 1);
        assert(first.provenance.locations[1].source_name == "game_aux.jsonl");
        assert(first.provenance.locations[1].line == 1);
        assert(first.events[0].event_index == 0);
        assert(first.events[0].type == ParsedEventType::Action);
        assert(first.events[0].actor == Color::Black);
        assert(first.events[0].action.has_value());
        assert(first.events[0].action->move.has_value());
        assert(move_to_usi(*first.events[0].action->move) == "7g7e");
        assert(first.events[0].result.has_value());
        assert(first.events[0].result->status == ActionResultStatus::Illegal);
        assert(first.events[0].result->reason == "illegal_move");

        assert(first.events[1].event_index == 1);
        assert(first.events[1].result.has_value());
        assert(first.events[1].result->status == ActionResultStatus::Accepted);
        assert(first.events[1].action.has_value() && first.events[1].action->move.has_value() &&
               move_to_usi(*first.events[1].action->move) == "7g7f");

        const ParsedRecord& second = sink.records()[1];
        assert(second.game_id.has_value());
        assert(*second.game_id == kGameId);
        assert(second.ply == 1);
        assert(second.side_to_move == Color::White);
        assert(second.clock.black_main_ms == 59000);
        assert(second.events.size() == 2);
        assert(second.events[0].event_index == 2);
        assert(second.events[0].action.has_value());
        assert(second.events[0].action->type == PlayerActionType::Resign);
        assert(second.events[1].event_index == 3);
        assert(second.events[1].type == ParsedEventType::Terminal);
        assert(second.events[1].terminal.has_value());
        assert(second.events[1].terminal->result == GameResult::BlackWin);
        assert(second.events[1].terminal->reason == GameEndReason::Resignation);
        assert(second.provenance.locations.size() == 3);
        assert(second.provenance.locations[0].line == 2);
        assert(second.provenance.locations[1].line == 3);
        assert(second.provenance.locations[2].line == 4);
    }

    {
        std::istringstream only_board{board_jsonl()};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &only_board},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 0);
        assert(summary.errors_emitted == 1);
        assert(sink.errors()[0].code == ParseErrorCode::InvalidInputCount);
        assert(!sink.errors()[0].recoverable);
    }

    {
        std::istringstream board{board_jsonl()};
        std::istringstream malformed_aux{R"({"schema":"kadoka.game_aux","version":1,"broken":true})"
                                         "\n"};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &malformed_aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 0);
        assert(summary.errors_emitted == 1);
        assert(sink.errors()[0].code == ParseErrorCode::MalformedRecord);
        assert(sink.errors()[0].source_name == "aux.jsonl");
        assert(sink.errors()[0].line == 1);
    }

    {
        std::string mismatched = aux_jsonl();
        const std::string original = kGameId;
        const std::string replacement = "00000000000000000000000001";
        const std::size_t offset = mismatched.find(original);
        assert(offset != std::string::npos);
        mismatched.replace(offset, original.size(), replacement);

        std::istringstream board{board_jsonl()};
        std::istringstream aux{mismatched};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };

        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.errors_emitted == 1);
        assert(sink.errors()[0].code == ParseErrorCode::JoinMismatch);
    }

    {
        std::string bad_order = aux_jsonl();
        const std::string old_fragment = R"("event_index":1)";
        const std::string new_fragment = R"("event_index":9)";
        const std::size_t offset = bad_order.find(old_fragment);
        assert(offset != std::string::npos);
        bad_order.replace(offset, old_fragment.size(), new_fragment);

        std::istringstream board{board_jsonl()};
        std::istringstream aux{bad_order};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };

        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 0);
        assert(summary.errors_emitted == 1);
        assert(sink.errors()[0].code == ParseErrorCode::OrderingViolation);
        assert(sink.errors()[0].line == 2);
    }

    {
        std::istringstream sfen{"# one SFEN per line\n"
                                "\n"
                                "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/"
                                "1B5R1/LNSGKGSNL b - 1\n"
                                "this is not sfen\n"
                                "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/"
                                "1B5R1/LNSGKGSNL w - 2\n"};
        const std::vector<ParserSource> sources{
            ParserSource{"positions.sfen", &sfen},
        };

        SfenLinesParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);

        assert(summary.completed);
        assert(summary.records_emitted == 2);
        assert(summary.errors_emitted == 1);
        assert(sink.records().size() == 2);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].recoverable);
        assert(sink.errors()[0].code == ParseErrorCode::MalformedRecord);
        assert(sink.errors()[0].source_name == "positions.sfen");
        assert(sink.errors()[0].line == 4);

        assert(!sink.records()[0].game_id.has_value());
        assert(!sink.records()[0].ply.has_value());
        assert(sink.records()[0].events.empty());
        assert(sink.records()[0].side_to_move == Color::Black);
        assert(sink.records()[0].provenance.parser_id == kSfenLinesParserId);
        assert(sink.records()[0].provenance.locations[0].line == 3);
        assert(sink.records()[1].side_to_move == Color::White);
        assert(sink.records()[1].provenance.locations[0].line == 5);
    }

    {
        ParserRegistry registry = make_reference_parser_registry();
        assert(registry.find(kCoreHistoryParserId) != nullptr);
        assert(registry.find(kSfenLinesParserId) != nullptr);
        assert(registry.find("missing") == nullptr);

        const std::vector<std::string> ids = registry.parser_ids();
        assert(ids.size() == 2);
        assert(ids[0] == kCoreHistoryParserId);
        assert(ids[1] == kSfenLinesParserId);

        assert_invalid([&] { registry.add(std::make_shared<CoreHistoryParser>()); });
        assert_invalid([&] { registry.add(nullptr); });
    }
    {
        // 同名のsourceは2つのstreamの役割を区別できないため拒否する。
        std::istringstream board{board_jsonl()};
        std::istringstream aux{aux_jsonl()};
        const std::vector<ParserSource> sources{
            ParserSource{"same.jsonl", &board},
            ParserSource{"same.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 0);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::DuplicateSourceName);
    }
    {
        // 空のBoardState streamは成功扱いにせず、入力不足として報告する。
        std::istringstream board{""};
        std::istringstream aux{aux_jsonl()};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 0);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::UnsupportedInput);
    }
    {
        // BoardState の ply が 1 ではなく 2 に飛ぶ場合は順序違反として止める。
        std::istringstream board{replace_once(board_jsonl(), "\"ply\":1", "\"ply\":2")};
        std::istringstream aux{aux_jsonl()};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::OrderingViolation);
        assert(sink.errors()[0].source_name == "board.jsonl");
        assert(sink.errors()[0].line == 2);
    }
    {
        // terminal の後に BoardState（3行目）が来る場合は順序違反として止める。
        const std::string board_text = board_jsonl();
        const std::string first_line = board_text.substr(0, board_text.find('\n'));
        std::istringstream board{board_text + replace_once(first_line, "\"ply\":0", "\"ply\":2") + "\n"};
        std::istringstream aux{aux_jsonl()};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 2);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::OrderingViolation);
        assert(sink.errors()[0].source_name == "board.jsonl");
        assert(sink.errors()[0].line == 3);
    }
    {
        // terminal の後に GameAux event が続く場合は順序違反として止める。
        const std::string extra_event =
            R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000000","ply":1,"event_index":4,"event_type":"action","actor":"white","action":{"type":"resign"},"result":{"status":"accepted","reason":null},"terminal":null})"
            "\n";
        std::istringstream board{board_jsonl()};
        std::istringstream aux{aux_jsonl() + extra_event};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::OrderingViolation);
        assert(sink.errors()[0].source_name == "aux.jsonl");
        assert(sink.errors()[0].line == 5);
    }
    {
        // 対応するBoardStateのないplyのGameAux eventは、取り残しとして報告する。
        // ply 0 の record は先に出力されるため、records_emitted は 1 になる。
        const std::string board_text = board_jsonl();
        std::istringstream board{board_text.substr(0, board_text.find('\n') + 1)};
        std::istringstream aux{aux_jsonl()};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 1);
        assert(sink.records().size() == 1);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::JoinMismatch);
        assert(sink.errors()[0].source_name == "aux.jsonl");
        assert(sink.errors()[0].line == 3);
    }
    {
        // 構文として壊れたJSONの行（先頭以外）は、MalformedRecordとして行番号付きで報告する。
        // 途中まで読めたBoardStateとGameAuxの組は、ply 0 の完了前なので出力しない。
        const std::string aux_text = aux_jsonl();
        const std::string first_aux_line = aux_text.substr(0, aux_text.find('\n') + 1);
        std::istringstream board{board_jsonl()};
        std::istringstream aux{first_aux_line + R"({"schema":"kadoka.game_aux","version":1,)"
                                                "\n"};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 0);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::MalformedRecord);
        assert(sink.errors()[0].source_name == "aux.jsonl");
        assert(sink.errors()[0].line == 2);
    }
    {
        // 先頭行が構文として壊れたJSONの場合は、役割判定の段階でMalformedRecordとして止める。
        std::istringstream board{R"({"schema":"kadoka.board_state",)"
                                 "\n"};
        std::istringstream aux{aux_jsonl()};
        const std::vector<ParserSource> sources{
            ParserSource{"board.jsonl", &board},
            ParserSource{"aux.jsonl", &aux},
        };
        CoreHistoryParser parser;
        CollectingParsedRecordSink sink;
        const ParseSummary summary = parser.parse(sources, sink);
        assert(!summary.completed);
        assert(summary.records_emitted == 0);
        assert(sink.errors().size() == 1);
        assert(sink.errors()[0].code == ParseErrorCode::MalformedRecord);
        assert(sink.errors()[0].source_name == "board.jsonl");
        assert(sink.errors()[0].line == 1);
    }

    return 0;
}
