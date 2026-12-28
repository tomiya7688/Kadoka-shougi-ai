#include "kadoka/ai_package/json_player_observation_parser.hpp"
#include "kadoka/runtime/game_history.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;
using namespace kadoka::shogi::ai_package;

std::string read_text(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("failed to open fixture: " + path.string());
    }
    std::string content{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (!input.eof() && input.fail()) {
        throw std::runtime_error("failed to read fixture: " + path.string());
    }
    return content;
}

std::string one_line(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

template <class Function> void require_rejected(Function&& function, std::string_view message) {
    bool rejected = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        rejected = true;
    } catch (const PlayerObservationParseError&) {
        rejected = true;
    }
    require(rejected, message);
}

const BoardStateRecord* find_board(const std::vector<BoardStateRecord>& boards, std::string_view game_id,
                                   std::uint64_t ply) {
    const auto found = std::find_if(boards.begin(), boards.end(), [&](const BoardStateRecord& board) {
        return board.game_id == game_id && board.ply == ply;
    });
    return found == boards.end() ? nullptr : &*found;
}

/*
{
  "責務": {
    "validate_player_fixtures": "プレイヤー向けのfixtureを読み、正規形の往復と不正入力の拒否を検査する"
  },
  "引数": {
    "root": "fixtureのあるディレクトリ"
  },
  "エラー": {
    "require 失敗": "検査が1つでも外れた時に例外で終了する"
  }
}
*/
void validate_player_fixtures(const std::filesystem::path& root) {
    const std::string observation_text = read_text(root / "player_observation.json");
    const PlayerObservation observation = deserialize_player_observation(observation_text);

    require(serialize_player_observation(observation) == one_line(observation_text),
            "PlayerObservation canonical round-trip changed");
    require(observation.side_to_move == Color::Black, "PlayerObservation side_to_move fixture changed");
    require(observation.clock.black.main_ms == 60000, "black main clock fixture changed");
    require(observation.clock.white.main_ms == 59000, "white main clock fixture changed");
    require(observation.clock.black.byoyomi_ms == 30000, "black byoyomi fixture changed");
    require(!observation.clock.per_move_limit_ms.has_value(), "per_move_limit fixture must remain null");

    const JsonPlayerObservationParser package_parser;
    const ReferenceInternalBoard reference = package_parser.parse_reference(observation_text);
    require(reference.initialized(), "AI package reference board was not initialized");
    require(reference.position().to_sfen() == observation.sfen,
            "AI package parser disagrees with PlayerObservation SFEN");
    require(reference.clock().black.main_ms == observation.clock.black.main_ms,
            "AI package parser lost visible clock data");

    const std::string unknown_text = read_text(root / "player_observation_unknown_optional.json");
    const PlayerObservation unknown = deserialize_player_observation(unknown_text);
    require(serialize_player_observation(unknown) == one_line(observation_text),
            "unknown optional fields changed canonical observation");
    const ReferenceInternalBoard unknown_reference = package_parser.parse_reference(unknown_text);
    require(unknown_reference.position().to_sfen() == reference.position().to_sfen(),
            "AI package parser mishandled unknown optional fields");

    const std::string unsupported = read_text(root / "player_observation_unsupported_version.json");
    require_rejected([&] { (void)deserialize_player_observation(unsupported); },
                     "PlayerObservation unsupported version was accepted");
    require_rejected([&] { (void)package_parser.parse(unsupported); },
                     "AI package parser accepted unsupported version");

    // 目的: PlayerAction のバージョン検証が未対応版を拒否することを確認する
    const std::string unsupported_action = read_text(root / "player_action_unsupported_version.json");
    require_rejected([&] { (void)deserialize_player_action(unsupported_action); },
                     "PlayerAction unsupported version was accepted");

    const std::string move_text = read_text(root / "player_action_move.json");
    const PlayerAction move = deserialize_player_action(move_text);
    require(move.type == PlayerActionType::Move && move.move.has_value() && move_to_usi(*move.move) == "7g7f",
            "move action fixture changed");
    require(serialize_player_action(move) == one_line(move_text), "move action canonical round-trip changed");

    const std::string resign_text = read_text(root / "player_action_resign.json");
    const PlayerAction resign = deserialize_player_action(resign_text);
    require(resign.type == PlayerActionType::Resign && !resign.move.has_value(), "resign action fixture changed");
    require(serialize_player_action(resign) == one_line(resign_text), "resign action canonical round-trip changed");

    const std::string accepted_text = read_text(root / "action_result_accepted.json");
    const ActionResult accepted = deserialize_action_result(accepted_text);
    require(accepted.status == ActionResultStatus::Accepted, "accepted result fixture changed");
    require(serialize_action_result(accepted) == one_line(accepted_text),
            "accepted result canonical round-trip changed");

    const std::string illegal_text = read_text(root / "action_result_illegal.json");
    const ActionResult illegal = deserialize_action_result(illegal_text);
    require(illegal.status == ActionResultStatus::Illegal && illegal.reason == "illegal_move",
            "illegal result fixture changed");
    require(serialize_action_result(illegal) == one_line(illegal_text), "illegal result canonical round-trip changed");
}

/*
{
  "責務": {
    "validate_history_fixtures": "履歴のfixtureを読み、正規形の往復と不正入力の拒否を検査する"
  },
  "引数": {
    "root": "fixtureのあるディレクトリ"
  },
  "エラー": {
    "require 失敗": "検査が1つでも外れた時に例外で終了する"
  }
}
*/
void validate_history_fixtures(const std::filesystem::path& root) {
    const std::string board_text = read_text(root / "board_state.jsonl");
    const std::string aux_text = read_text(root / "game_aux.jsonl");

    const std::vector<BoardStateRecord> boards = deserialize_board_state_jsonl(board_text);
    const std::vector<GameAuxRecord> events = deserialize_game_aux_jsonl(aux_text);

    require(boards.size() == 2, "BoardState fixture count changed");
    require(events.size() == 4, "GameAux fixture count changed");
    require(serialize_board_state_jsonl(boards) == board_text, "BoardState JSONL canonical round-trip changed");
    require(serialize_game_aux_jsonl(events) == aux_text, "GameAux JSONL canonical round-trip changed");

    // 目的: BoardState と GameAux のバージョン検証が未対応版を拒否することを確認する
    require_rejected(
        [&] { (void)deserialize_board_state_record(read_text(root / "board_state_unsupported_version.json")); },
        "BoardState unsupported version was accepted");
    require_rejected([&] { (void)deserialize_game_aux_record(read_text(root / "game_aux_unsupported_version.json")); },
                     "GameAux unsupported version was accepted");

    require(boards[0].game_id == boards[1].game_id, "BoardState fixture game_id split");
    require(boards[0].ply == 0 && boards[1].ply == 1, "BoardState ply progression changed");
    require(boards[0].clock.black_main_ms == 60000 && boards[1].clock.black_main_ms == 59000,
            "BoardState clock round-trip changed");

    std::uint64_t expected_event_index = 0;
    for (const GameAuxRecord& event : events) {
        require(event.event_index == expected_event_index++, "GameAux event_index is not monotonic from zero");
        require(find_board(boards, event.game_id, event.ply) != nullptr,
                "GameAux event cannot join BoardState by game_id + ply");
    }

    require(events[0].event_type == GameAuxEventType::Action && events[0].ply == 0 && events[0].result.has_value() &&
                events[0].result->status == ActionResultStatus::Illegal,
            "illegal action fixture changed");
    require(events[1].event_type == GameAuxEventType::Action && events[1].ply == 0 && events[1].result.has_value() &&
                events[1].result->status == ActionResultStatus::Accepted,
            "accepted move fixture changed");
    require(boards[0].ply == events[0].ply && boards[0].ply == events[1].ply && boards[1].ply == 1,
            "illegal action unexpectedly advanced canonical ply");

    require(events[2].event_type == GameAuxEventType::Action && events[2].ply == 1 && events[2].action.has_value() &&
                events[2].action->type == PlayerActionType::Resign,
            "resignation action fixture changed");
    require(events[3].event_type == GameAuxEventType::Terminal && events[3].ply == 1 &&
                events[3].terminal.has_value() && events[3].terminal->result == GameResult::BlackWin &&
                events[3].terminal->reason == GameEndReason::Resignation,
            "terminal fixture changed");

    // 以降の逆参照の前に、各イベントの値が入っていることを確かめる（空の optional の逆参照を防ぐ）
    require(events[0].action.has_value(), "illegal action fixture has no action");
    require(events[1].action.has_value(), "accepted move fixture has no action");
    require(events[2].action.has_value(), "resignation fixture has no action");
    require(events[3].terminal.has_value(), "terminal fixture has no terminal");

    // Re-run the action prefix through the authoritative reference bridge.
    GameHistoryRecorder recorder{
        Position::startpos(),
        boards[0].clock,
        boards[0].game_id,
    };
    require(recorder.apply_and_record(Color::Black, *events[0].action, boards[0].clock).status ==
                ActionResultStatus::Illegal,
            "fixture illegal action no longer rejects");
    require(recorder.ply() == 0 && recorder.board_states().size() == 1,
            "illegal fixture action mutated canonical history");
    require(recorder.apply_and_record(Color::Black, *events[1].action, boards[1].clock).status ==
                ActionResultStatus::Accepted,
            "fixture legal action no longer accepts");
    require(recorder.ply() == 1 && recorder.position().to_sfen() == boards[1].sfen,
            "fixture accepted move no longer reaches BoardState ply 1");
    require(recorder.apply_and_record(Color::White, *events[2].action, boards[1].clock).status ==
                ActionResultStatus::Accepted,
            "fixture resignation no longer accepts");
    recorder.record_terminal(*events[3].terminal);
    require(recorder.events().size() == events.size(), "fixture replay event count changed");
}

/*
{
  "責務": {
    "PinnedFixture": "v1 fixtureのファイル名と内容ハッシュの固定値を持つ"
  },
  "フィールド": {
    "name": "fixtureのファイル名",
    "hash": "ファイル全体のバイト列のFNV-1a 64bit値"
  }
}
*/
struct PinnedFixture {
    std::string_view name;
    std::uint64_t hash;
};

// v1 の互換性契約。内容を変える時は新しい schema version とディレクトリを追加し、既存の値は書き換えない。
constexpr std::array<PinnedFixture, 19> kPinnedFixtures{{
    {"action_result_accepted.json", 0x4c20f46bd805657dULL},
    {"action_result_illegal.json", 0x9ea458b8ecf4824aULL},
    {"action_result_unknown_optional.json", 0x3a6b4488f31091e8ULL},
    {"action_result_unsupported_version.json", 0x490a44d55ff16e11ULL},
    {"board_state.jsonl", 0x9ddbd5a78587bf84ULL},
    {"board_state_per_move_limit.json", 0x8b9ddd35569ddafdULL},
    {"board_state_unknown_optional.json", 0xb3cd62adefde24acULL},
    {"board_state_unsupported_version.json", 0xe4eea8330fbbe9a2ULL},
    {"game_aux.jsonl", 0xd555b772d14f23b1ULL},
    {"game_aux_unknown_optional.json", 0x999962deab706098ULL},
    {"game_aux_unsupported_version.json", 0x356ee9068aadbf3bULL},
    {"player_action_move.json", 0x4375b100bbbaab37ULL},
    {"player_action_resign.json", 0xdb3753845a95ed7eULL},
    {"player_action_unknown_optional.json", 0x3f8a990ed7243fe9ULL},
    {"player_action_unsupported_version.json", 0x7a98a15c6ee2235aULL},
    {"player_observation.json", 0xd1285b7146f58732ULL},
    {"player_observation_per_move_limit.json", 0x3f5c49db813532d2ULL},
    {"player_observation_unknown_optional.json", 0x0ba4b4e6ba2d9c2eULL},
    {"player_observation_unsupported_version.json", 0x3a4ce614ffc8c8a1ULL},
}};

/*
{
  "責務": {
    "fnv1a64": "改変の検出に使うFNV-1a 64bitハッシュを計算する（暗号用途ではない）"
  },
  "引数": {
    "bytes": "対象のバイト列"
  },
  "戻り値": {
    "hash": "64bitのハッシュ値"
  }
}
*/
std::uint64_t fnv1a64(std::string_view bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char byte : bytes) {
        hash ^= static_cast<unsigned char>(byte);
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

/*
{
  "責務": {
    "validate_pinned_fixtures": "fixtureの集合と内容が固定値から変わっていないことを検査する"
  },
  "処理": {
    "内容": "固定した各ファイルのハッシュを照合する",
    "集合": "固定値に無いファイルがあれば拒否する"
  },
  "引数": {
    "root": "fixtureのあるディレクトリ"
  },
  "エラー": {
    "require 失敗": "欠落、改変、未登録のファイルがあれば例外で終了する"
  }
}
*/
void validate_pinned_fixtures(const std::filesystem::path& root) {
    for (const PinnedFixture& fixture : kPinnedFixtures) {
        require(fnv1a64(read_text(root / fixture.name)) == fixture.hash,
                "pinned v1 fixture content changed: " + std::string(fixture.name));
    }
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        const std::string name = entry.path().filename().string();
        require(std::any_of(kPinnedFixtures.begin(), kPinnedFixtures.end(),
                            [&](const PinnedFixture& fixture) { return fixture.name == name; }),
                "unpinned fixture found: " + name);
    }
}

/*
{
  "責務": {
    "with_wrong_schema": "正しいfixtureのschema名だけを別名に置き換えた入力を作る"
  },
  "引数": {
    "text": "schemaが kadoka. で始まる正しいペイロード"
  },
  "戻り値": {
    "payload": "schema名を壊したペイロード"
  }
}
*/
std::string with_wrong_schema(std::string text) {
    const std::size_t found = text.find("kadoka.");
    require(found != std::string::npos, "fixture has no kadoka schema");
    text.replace(found, 6, "foreign");
    return text;
}

/*
{
  "責務": {
    "validate_compatibility_fixtures": "未知の任意フィールド、未対応version、別schema、秒読み上限の互換性を検査する"
  },
  "引数": {
    "root": "fixtureのあるディレクトリ"
  },
  "エラー": {
    "require 失敗": "検査が1つでも外れた時に例外で終了する"
  }
}
*/
void validate_compatibility_fixtures(const std::filesystem::path& root) {
    const auto load = [&](const char* name) { return one_line(read_text(root / name)); };
    const std::string move = load("player_action_move.json");
    const std::string illegal = load("action_result_illegal.json");
    const std::string observation = load("player_observation.json");
    const std::string board_jsonl = read_text(root / "board_state.jsonl");
    const std::string aux_jsonl = read_text(root / "game_aux.jsonl");
    const std::string board = board_jsonl.substr(0, board_jsonl.find('\n'));
    const std::string aux = aux_jsonl.substr(0, aux_jsonl.find('\n'));

    require(serialize_player_action(deserialize_player_action(load("player_action_unknown_optional.json"))) == move,
            "unknown optional fields changed PlayerAction");
    require(serialize_action_result(deserialize_action_result(load("action_result_unknown_optional.json"))) == illegal,
            "unknown optional fields changed ActionResult");
    require(serialize_board_state_record(deserialize_board_state_record(load("board_state_unknown_optional.json"))) ==
                board,
            "unknown optional fields changed BoardState");
    require(serialize_game_aux_record(deserialize_game_aux_record(load("game_aux_unknown_optional.json"))) == aux,
            "unknown optional fields changed GameAux");

    require_rejected([&] { (void)deserialize_action_result(load("action_result_unsupported_version.json")); },
                     "ActionResult unsupported version was accepted");

    require_rejected([&] { (void)deserialize_player_observation(with_wrong_schema(observation)); },
                     "PlayerObservation foreign schema was accepted");
    require_rejected([&] { (void)deserialize_player_action(with_wrong_schema(move)); },
                     "PlayerAction foreign schema was accepted");
    require_rejected([&] { (void)deserialize_action_result(with_wrong_schema(illegal)); },
                     "ActionResult foreign schema was accepted");
    require_rejected([&] { (void)deserialize_board_state_record(with_wrong_schema(board)); },
                     "BoardState foreign schema was accepted");
    require_rejected([&] { (void)deserialize_game_aux_record(with_wrong_schema(aux)); },
                     "GameAux foreign schema was accepted");

    const std::string limited_text = load("player_observation_per_move_limit.json");
    const PlayerObservation limited = deserialize_player_observation(limited_text);
    require(limited.clock.per_move_limit_ms == 10000 && serialize_player_observation(limited) == limited_text,
            "PlayerObservation per_move_limit round-trip changed");
    const std::string limited_board_text = load("board_state_per_move_limit.json");
    const BoardStateRecord limited_board = deserialize_board_state_record(limited_board_text);
    require(limited_board.clock.per_move_limit_ms == 10000 &&
                serialize_board_state_record(limited_board) == limited_board_text,
            "BoardState per_move_limit round-trip changed");
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            std::cerr << "usage: kadoka_wire_compat <installed-fixture-dir>\n";
            return 2;
        }

        const std::filesystem::path root{argv[1]};
        require(std::filesystem::is_directory(root), "fixture directory does not exist");

        validate_player_fixtures(root);
        validate_history_fixtures(root);
        validate_compatibility_fixtures(root);
        // 意味の検査で原因を示せるように、固定値の照合は最後に行う。
        validate_pinned_fixtures(root);

        std::cout << "Kadoka wire compatibility fixtures: OK\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Kadoka wire compatibility fixtures: FAILED: " << error.what() << '\n';
        return 1;
    }
}
