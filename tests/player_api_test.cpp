#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <cassert>
#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

template <class Function> void assert_invalid(Function&& function) {
    bool failed = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    assert(failed);
}

} // namespace

int main() {
    {
        const Move normal = move_from_usi("7g7f");
        assert(normal.from == (Square{7, 7}));
        assert(normal.to == (Square{7, 6}));
        assert(normal.drop_piece == PieceType::None);
        assert(!normal.promote);
        assert(move_to_usi(normal) == "7g7f");

        const Move promoted = move_from_usi("2b3c+");
        assert(promoted.from == (Square{2, 2}));
        assert(promoted.to == (Square{3, 3}));
        assert(promoted.promote);
        assert(move_to_usi(promoted) == "2b3c+");

        const Move drop = move_from_usi("P*7f");
        assert(!drop.from.has_value());
        assert(drop.to == (Square{7, 6}));
        assert(drop.drop_piece == PieceType::Pawn);
        assert(!drop.promote);
        assert(move_to_usi(drop) == "P*7f");

        assert_invalid([] { (void)move_from_usi("7z7f"); });
        assert_invalid([] { (void)move_from_usi("K*7f"); });
        assert_invalid([] { (void)move_from_usi("7g7f?"); });
    }

    {
        PlayerClock clock;
        clock.black.main_ms = 60000;
        clock.black.byoyomi_ms = 30000;
        clock.black.increment_ms = 0;
        clock.white.main_ms = 59000;
        clock.white.byoyomi_ms = 30000;
        clock.white.increment_ms = 0;
        clock.per_move_limit_ms = std::nullopt;

        const Position start = Position::startpos();
        const PlayerObservation observation = make_player_observation(start, clock);
        assert(observation.sfen == start.to_sfen());
        assert(observation.side_to_move == Color::Black);

        const std::string json = serialize_player_observation(observation);
        const PlayerObservation decoded = deserialize_player_observation(json);
        assert(decoded.sfen == observation.sfen);
        assert(decoded.side_to_move == Color::Black);
        assert(decoded.clock.black.main_ms == 60000);
        assert(decoded.clock.white.main_ms == 59000);
        assert(decoded.clock.per_move_limit_ms == std::nullopt);
    }

    {
        const Position start = Position::startpos();
        std::string json = serialize_player_observation(make_player_observation(start));
        assert(!json.empty() && json.back() == '}');
        json.pop_back();
        json += R"(,"future":{"numbers":[1,1.5,true,null,{"text":"ok"}]},"optional":"ignored"})";
        const PlayerObservation decoded = deserialize_player_observation(json);
        assert(decoded.sfen == start.to_sfen());
    }

    {
        const Position start = Position::startpos();
        std::string json = serialize_player_observation(make_player_observation(start));
        const std::string needle = R"("side_to_move":"black")";
        const std::size_t at = json.find(needle);
        assert(at != std::string::npos);
        json.replace(at, needle.size(), R"("side_to_move":"white")");
        assert_invalid([&] { (void)deserialize_player_observation(json); });
    }

    {
        const std::string wrong_schema = R"({
            "schema":"other",
            "version":1,
            "type":"resign"
        })";
        assert_invalid([&] { (void)deserialize_player_action(wrong_schema); });

        const std::string wrong_version = R"({
            "schema":"kadoka.player_action",
            "version":2,
            "type":"resign"
        })";
        assert_invalid([&] { (void)deserialize_player_action(wrong_version); });
    }

    {
        const PlayerAction move = PlayerAction::move_action(move_from_usi("7g7f"));
        const std::string json = serialize_player_action(move);
        const PlayerAction decoded = deserialize_player_action(json);
        assert(decoded.type == PlayerActionType::Move);
        assert(decoded.move.has_value());
        assert(same_move(*decoded.move, *move.move));

        const PlayerAction resign = PlayerAction::resign_action();
        const PlayerAction resign_decoded = deserialize_player_action(serialize_player_action(resign));
        assert(resign_decoded.type == PlayerActionType::Resign);
        assert(!resign_decoded.move.has_value());

        const PlayerAction future = deserialize_player_action(R"({
            "schema":"kadoka.player_action",
            "version":1,
            "type":"move",
            "move":"7g7f",
            "future":{"engine_hint":"ignored"}
        })");
        assert(future.type == PlayerActionType::Move);
        assert(future.move.has_value());
    }

    {
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();

        const NativeActionApplication legal =
            apply_player_action(start, PlayerAction::move_action(move_from_usi("7g7f")));
        assert(legal.result.status == ActionResultStatus::Accepted);
        assert(!legal.result.reason.has_value());
        assert(legal.next_position.has_value());
        assert(!legal.resigned);
        assert(legal.next_position->side_to_move() == Color::White);
        assert(start.to_sfen() == before);

        const NativeActionApplication illegal =
            apply_player_action(start, PlayerAction::move_action(move_from_usi("7g7e")));
        assert(illegal.result.status == ActionResultStatus::Illegal);
        assert(illegal.result.reason == "illegal_move");
        assert(!illegal.next_position.has_value());
        assert(!illegal.resigned);
        assert(start.to_sfen() == before);
        assert(start.side_to_move() == Color::Black);

        const NativeActionApplication resigned = apply_player_action(start, PlayerAction::resign_action());
        assert(resigned.result.status == ActionResultStatus::Accepted);
        assert(!resigned.next_position.has_value());
        assert(resigned.resigned);
        assert(start.to_sfen() == before);
    }

    {
        const ActionResult accepted{
            ActionResultStatus::Accepted,
            std::nullopt,
        };
        const ActionResult accepted_decoded = deserialize_action_result(serialize_action_result(accepted));
        assert(accepted_decoded.status == ActionResultStatus::Accepted);
        assert(!accepted_decoded.reason.has_value());

        const ActionResult illegal{
            ActionResultStatus::Illegal,
            std::string("illegal_move"),
        };
        const ActionResult illegal_decoded = deserialize_action_result(serialize_action_result(illegal));
        assert(illegal_decoded.status == ActionResultStatus::Illegal);
        assert(illegal_decoded.reason == "illegal_move");

        assert_invalid([] {
            (void)deserialize_action_result(R"({
                "schema":"kadoka.action_result",
                "version":1,
                "status":"illegal"
            })");
        });
    }

    {
        PlayerClock invalid_clock;
        invalid_clock.black.main_ms = -1;
        assert_invalid(
            [&] { (void)serialize_player_observation(make_player_observation(Position::startpos(), invalid_clock)); });

        assert_invalid([] {
            (void)deserialize_player_observation(R"({
                "schema":"kadoka.player_observation",
                "version":1,
                "board":{"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
                "side_to_move":"black",
                "clock":{
                    "black":{"main_ms":-1,"byoyomi_ms":0,"increment_ms":0},
                    "white":{"main_ms":0,"byoyomi_ms":0,"increment_ms":0},
                    "per_move_limit_ms":null
                }
            })");
        });
    }

    {
        /* 正規の wire 出力には、禁止フィールドが一つも含まれない。 */
        const std::string observation = serialize_player_observation(make_player_observation(Position::startpos()));
        assert(find_forbidden_player_api_fields(observation).empty());
        assert(
            find_forbidden_player_api_fields(serialize_player_action(PlayerAction::move_action(move_from_usi("7g7f"))))
                .empty());
        assert(find_forbidden_player_api_fields(serialize_player_action(PlayerAction::resign_action())).empty());
        assert(find_forbidden_player_api_fields(
                   serialize_action_result(ActionResult{ActionResultStatus::Illegal, std::string("illegal_move")}))
                   .empty());

        /* 禁止フィールドは、ルートや入れ子の位置に関係なく場所つきで見つかる。 */
        const std::vector<std::string> leaked = find_forbidden_player_api_fields(R"({
            "schema":"kadoka.player_observation",
            "version":1,
            "legal_moves":["7g7f"],
            "board":{"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1","check":false},
            "clock":{"black":{"main_ms":1,"candidate_moves":[{"move":"2g2f","game_id":"x"}]}}
        })");
        const std::vector<std::string> expected{
            "$.board.check",
            "$.clock.black.candidate_moves",
            "$.clock.black.candidate_moves[0].game_id",
            "$.legal_moves",
        };
        assert(leaked == expected);

        /* 未知の一般的なフィールドは禁止にしない。値の中の文字列も対象にしない。 */
        assert(find_forbidden_player_api_fields(R"({"reason":"check","extra":{"note":"legal_moves"}})").empty());

        /* 構文が不正な入力は、禁止フィールドの有無を判定できないので拒否する。 */
        assert_invalid([] { (void)find_forbidden_player_api_fields("{"); });
        /* 初期局面の全合法手について、USI 往復・受理・盤面と手番の更新を確かめる。 */
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();
        const std::vector<Move> moves = generate_legal_moves(start);
        assert(moves.size() == 30);
        for (const Move& move : moves) {
            const Move decoded = move_from_usi(move_to_usi(move));
            assert(same_move(decoded, move));

            const NativeActionApplication applied = apply_player_action(start, PlayerAction::move_action(decoded));
            assert(applied.result.status == ActionResultStatus::Accepted);
            assert(applied.next_position.has_value());
            assert(applied.next_position->side_to_move() == Color::White);
        }
        assert(start.to_sfen() == before);
    }

    {
        /* 持ち駒がない歩打ちは illegal になり、盤面と手番は変わらない。 */
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();
        const NativeActionApplication drop =
            apply_player_action(start, PlayerAction::move_action(move_from_usi("P*5e")));
        assert(drop.result.status == ActionResultStatus::Illegal);
        assert(drop.result.reason == "illegal_move");
        assert(!drop.next_position.has_value());
        assert(!drop.resigned);
        assert(start.to_sfen() == before);
    }

    {
        /* 指した後の観測は手番が白になり、SFEN と side_to_move の往復が一致する。 */
        const Position after = Position::startpos().after_move(move_from_usi("7g7f"));
        const PlayerObservation observation = make_player_observation(after);
        assert(observation.side_to_move == Color::White);
        const PlayerObservation decoded = deserialize_player_observation(serialize_player_observation(observation));
        assert(decoded.sfen == after.to_sfen());
        assert(decoded.side_to_move == Color::White);
    }

    {
        /* 同じキーが重複した JSON は、観測・行動の両方で拒否される。 */
        assert_invalid([] {
            (void)deserialize_player_action(R"({
                "schema":"kadoka.player_action",
                "version":1,
                "type":"resign",
                "type":"move",
                "move":"7g7f"
            })");
        });
        assert_invalid([] {
            (void)deserialize_action_result(R"({
                "schema":"kadoka.action_result",
                "version":1,
                "status":"accepted",
                "status":"illegal",
                "reason":"illegal_move"
            })");
        });
    }

    {
        /* accepted は reason が null でもよく、未知の任意フィールドは無視される。 */
        const ActionResult accepted = deserialize_action_result(R"({
            "schema":"kadoka.action_result",
            "version":1,
            "status":"accepted",
            "reason":null,
            "future":[1,{"hint":true}]
        })");
        assert(accepted.status == ActionResultStatus::Accepted);
        assert(!accepted.reason.has_value());

        /* illegal の理由が空文字列なら、符号化も復号も拒否する。 */
        assert_invalid([] { (void)serialize_action_result(ActionResult{ActionResultStatus::Illegal, std::string()}); });
        assert_invalid([] {
            (void)deserialize_action_result(R"({
                "schema":"kadoka.action_result",
                "version":1,
                "status":"illegal",
                "reason":""
            })");
        });
    }

    {
        /* 持ち時間は整数か null だけを受け付け、小数や文字列は拒否する。 */
        assert_invalid([] {
            (void)deserialize_player_observation(R"({
                "schema":"kadoka.player_observation",
                "version":1,
                "board":{"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
                "side_to_move":"black",
                "clock":{
                    "black":{"main_ms":1.5,"byoyomi_ms":0,"increment_ms":0},
                    "white":{"main_ms":0,"byoyomi_ms":0,"increment_ms":0},
                    "per_move_limit_ms":null
                }
            })");
        });
        assert_invalid([] {
            (void)deserialize_player_observation(R"({
                "schema":"kadoka.player_observation",
                "version":1,
                "board":{"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
                "side_to_move":"black",
                "clock":{
                    "black":{"main_ms":"60000","byoyomi_ms":0,"increment_ms":0},
                    "white":{"main_ms":0,"byoyomi_ms":0,"increment_ms":0},
                    "per_move_limit_ms":null
                }
            })");
        });
    }

    {
        /* schema と version の検査は、observation と action_result でも行う（Issue #84）。 */
        const std::string observation_json =
            serialize_player_observation(make_player_observation(Position::startpos()));
        std::string wrong_version = observation_json;
        const std::string version_needle = R"("version":1)";
        const std::size_t version_at = wrong_version.find(version_needle);
        assert(version_at != std::string::npos);
        wrong_version.replace(version_at, version_needle.size(), R"("version":2)");
        assert_invalid([&] { (void)deserialize_player_observation(wrong_version); });

        std::string wrong_schema = observation_json;
        const std::string schema_needle = R"("schema":"kadoka.player_observation")";
        const std::size_t schema_at = wrong_schema.find(schema_needle);
        assert(schema_at != std::string::npos);
        wrong_schema.replace(schema_at, schema_needle.size(), R"("schema":"kadoka.player_action")");
        assert_invalid([&] { (void)deserialize_player_observation(wrong_schema); });

        assert_invalid([] {
            (void)deserialize_action_result(R"({
                "schema":"kadoka.action_result",
                "version":2,
                "status":"accepted"
            })");
        });
        assert_invalid([] {
            (void)deserialize_action_result(R"({
                "schema":"kadoka.player_action",
                "version":1,
                "status":"accepted"
            })");
        });
    }

    {
        /* 観測の JSON は、必須の clock や board が欠けると拒否する。 */
        assert_invalid([] {
            (void)deserialize_player_observation(R"({
                "schema":"kadoka.player_observation",
                "version":1,
                "side_to_move":"black"
            })");
        });
        assert_invalid([] {
            (void)deserialize_player_observation(R"({
                "schema":"kadoka.player_observation",
                "version":1,
                "board":{"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
                "side_to_move":"black"
            })");
        });
    }

    {
        // 対局時計の残り時間と秒読み設定が、見える持ち時間へ正しく写ること
        MatchClockSnapshot snapshot{};
        snapshot.black_main_remaining = std::chrono::milliseconds(12345);
        snapshot.white_main_remaining = std::nullopt;
        PlayerTimeControl time_control{};
        time_control.main_time = std::chrono::milliseconds(60000);
        time_control.byoyomi = std::chrono::milliseconds(10000);

        const PlayerClock clock = make_player_clock(snapshot, time_control);
        assert(clock.black.main_ms.has_value() && *clock.black.main_ms == 12345);
        assert(clock.black.byoyomi_ms.has_value() && *clock.black.byoyomi_ms == 10000);
        assert(!clock.black.increment_ms.has_value());
        assert(!clock.white.main_ms.has_value());
        assert(clock.white.byoyomi_ms.has_value() && *clock.white.byoyomi_ms == 10000);
        assert(!clock.per_move_limit_ms.has_value());

        // 写した結果は observation の JSON として直列化でき、往復で同じ値に戻ること
        const std::string json = serialize_player_observation(make_player_observation(Position::startpos(), clock));
        const PlayerObservation decoded = deserialize_player_observation(json);
        assert(decoded.clock.black.main_ms.has_value() && *decoded.clock.black.main_ms == 12345);
        assert(!decoded.clock.white.main_ms.has_value());
    }

    {
        // 負の残り時間と負の秒読みは、黙って切り上げずに拒否すること
        MatchClockSnapshot negative_snapshot{};
        negative_snapshot.black_main_remaining = std::chrono::milliseconds(-1);
        assert_invalid([&] { (void)make_player_clock(negative_snapshot, PlayerTimeControl{}); });

        PlayerTimeControl negative_byoyomi{};
        negative_byoyomi.byoyomi = std::chrono::milliseconds(-1);
        assert_invalid([&] { (void)make_player_clock(MatchClockSnapshot{}, negative_byoyomi); });
    }

    return 0;
}
