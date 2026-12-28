/*
{
  "責務": "つめるやつの独立プレイヤーの合法着手・打切り・観測境界・固定seed対局・登録を検証する（Issue #196）",
  "依存": ["kadoka_shogi_tsumeru_player", "kadoka_shogi_runtime"]
}
*/

#include "kadoka/ai_package/json_player_observation_parser.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tsumeru/tsumeru_player.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::tsumeru;

namespace {

/* 先手玉が飛車の王手を受けた局面 */
const char* const kCheckSfen = "4k4/9/9/9/9/9/9/4r4/4K4 b - 1";
/* 先手が詰んでいる局面 */
const char* const kMatedSfen = "4k4/9/9/9/9/9/4p4/4g4/4K4 b - 1";

/*
{
  "責務": { "expect": "条件が偽ならメッセージを出して失敗終了する" },
  "引数": { "condition": "条件", "message": "失敗の説明" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "失敗: " << message << '\n';
        std::exit(1);
    }
}

/*
{
  "責務": { "legal_usi": "局面の合法手を辞書順の USI 文字列にする" },
  "引数": { "position": "局面" },
  "戻り値": { "moves": "辞書順の一覧" }
}
*/
std::vector<std::string> legal_usi(const Position& position) {
    std::vector<std::string> moves;
    for (const auto& move : generate_legal_moves(position)) {
        moves.push_back(move_to_usi(move));
    }
    std::sort(moves.begin(), moves.end());
    return moves;
}

/*
{
  "責務": { "test_fallback": "初期局面と王手の局面で辞書順の最初の合法手を返し、詰まされた局面で投了することを確かめる" }
}
*/
void test_fallback() {
    TsumeruEngine engine;
    for (const auto& position : {Position::startpos(), Position::from_sfen(kCheckSfen)}) {
        const auto result = engine.search(position, SearchLimits{});
        expect(move_to_usi(result.best_move) == legal_usi(position).front(), "辞書順の最初の合法手のはず");
    }
    const auto mated = engine.search(Position::from_sfen(kMatedSfen), SearchLimits{});
    expect(mated.action == EngineAction::Resign, "合法手が無ければ投了の行動のはず");
}

/*
{
  "責務": { "test_ports": "接続口の優先順、未確定と非合法な証明手の除外を確かめる" }
}
*/
void test_ports() {
    const Position position = Position::startpos();
    const auto legal = generate_legal_moves(position);
    const Move proven = legal.back();

    TsumeruPorts ports;
    ports.mate = [&](const Position&, const ProbeBudget&) { return ProbeResult{ProbeStatus::Proven, proven, 5}; };
    const auto mate = TsumeruEngine({}, ports).decide(position, {});
    expect(mate.source == MoveSource::MateProof && move_to_usi(*mate.move) == move_to_usi(proven),
           "詰みの証明手を返すはず");

    ports.mate = [&](const Position&, const ProbeBudget&) { return ProbeResult{ProbeStatus::Unknown, proven, 5}; };
    ports.brinkmate = [](const Position&, const ProbeBudget&) {
        return ProbeResult{ProbeStatus::Proven, Move{Square{5, 5}, Square{5, 4}}, 1};
    };
    ports.scorer = [&](const Position&, const Move& move) -> std::optional<std::int32_t> {
        return move_to_usi(move) == move_to_usi(proven) ? 10 : 0;
    };
    const auto scored = TsumeruEngine({}, ports).decide(position, {});
    expect(scored.source == MoveSource::Scorer && scored.score == 10, "未確定と非合法な手は使わず評価器に進むはず");
    expect(scored.mate_status == ProbeStatus::Unknown, "未確定を記録するはず");
}

/*
{
  "責務": { "test_limits": "ノード・時間・停止要求の打切りと、最後の合法候補を返すことを確かめる" }
}
*/
void test_limits() {
    const Position position = Position::startpos();
    int calls = 0;
    TsumeruPorts ports;
    ports.scorer = [&](const Position&, const Move&) -> std::optional<std::int32_t> { return ++calls; };

    TsumeruLimits nodes;
    nodes.node_limit = 3;
    const auto by_nodes = TsumeruEngine({}, ports).decide(position, nodes);
    expect(calls == 3 && by_nodes.nodes == 3 && by_nodes.stop == StopReason::NodeLimit, "3手で打ち切るはず");
    expect(move_to_usi(*by_nodes.move) == legal_usi(position)[2], "評価済みの最良手を返すはず");

    std::int64_t clock = 0;
    TsumeruPlayerOptions timed;
    timed.now_ms = [&] { return clock += 10; };
    TsumeruLimits time;
    time.time_limit_ms = 25;
    const auto by_time = TsumeruEngine(timed, ports).decide(position, time);
    expect(by_time.stop == StopReason::TimeLimit && by_time.move.has_value(), "時間で打ち切るはず");

    TsumeruPlayerOptions stopped;
    stopped.stop_requested = [] { return true; };
    const auto by_request = TsumeruEngine(stopped, ports).decide(position, {});
    expect(by_request.stopped_by_request && by_request.source == MoveSource::Fallback, "停止要求では fallback のはず");
}

/*
{
  "責務": { "test_observation": "観測 JSON から合法手を返し、時計を打切りに使い、不正な観測は例外にすることを確かめる" }
}
*/
void test_observation() {
    const Position position = Position::from_sfen(kCheckSfen);
    const auto json = runtime::serialize_player_observation(runtime::make_player_observation(position));
    const TsumeruEngine engine;
    const auto action = runtime::deserialize_player_action(respond_to_observation(engine, json, {}));
    expect(action.type == runtime::PlayerActionType::Move && action.move.has_value(), "指し手を返すはず");
    expect(move_to_usi(*action.move) == legal_usi(position).front(), "観測でも同じ手のはず");

    runtime::PlayerClock clock;
    clock.per_move_limit_ms = 500;
    expect(limits_from_clock(clock, Color::Black, {}).time_limit_ms == 500, "1手の上限を使うはず");
    clock.per_move_limit_ms.reset();
    clock.white.main_ms = 40000;
    clock.white.byoyomi_ms = 1000;
    expect(limits_from_clock(clock, Color::White, {}).time_limit_ms == 2000, "残り時間から決めるはず");

    bool rejected = false;
    try {
        static_cast<void>(respond_to_observation(engine, "{}", {}));
    } catch (const kadoka::shogi::ai_package::PlayerObservationParseError&) {
        rejected = true;
    }
    expect(rejected, "不正な観測は例外のはず");
}

/*
{
  "責務": { "test_match": "同じ設定の対局が同じ手順になり、非合法出力が無いことを確かめる" }
}
*/
void test_match() {
    TsumeruPlayerOptions options;
    options.seed = 7;
    options.limits.time_limit_ms.reset();
    runtime::MatchLimits limits;
    limits.max_plies = 80;
    std::vector<std::string> games[2];
    for (auto& game : games) {
        TsumeruEngine black(options);
        TsumeruEngine white(options);
        const auto match = runtime::run_headless_match(black, white, Position::startpos(), limits);
        expect(match.black_illegal_outputs + match.white_illegal_outputs == 0, "非合法出力は無いはず");
        for (const auto& move : match.accepted_moves) {
            game.push_back(move_to_usi(move));
        }
    }
    expect(!games[0].empty() && games[0] == games[1], "同じ手順になるはず");
}

/*
{
  "責務": { "test_registration": "独立した個体の登録とメタデータの必須項目を確かめる" }
}
*/
void test_registration() {
    kadoka::best::ParticipantRegistry registry;
    const auto participant = make_tsumeru_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "個体情報は妥当なはず");
    registry.register_participant(participant);
    expect(participant.family == kTsumeruYatsuId, "登録名は tsumeru_yatsu のはず");
    const auto metadata = make_tsumeru_metadata_json();
    for (const char* key : {"format", "model_id", "model_name", "model_version", "architecture", "game", "license"}) {
        expect(metadata.find('"' + std::string(key) + "\":") != std::string::npos, "必須項目があるはず");
    }
    expect(check_independent_dependencies(make_tsumeru_registration().dependencies).independent, "独立のはず");
}

} /* namespace */

/*
{
  "責務": { "main": "全ての試験を実行する" },
  "戻り値": { "code": "成功は0" }
}
*/
int main() {
    test_fallback();
    test_ports();
    test_limits();
    test_observation();
    test_match();
    test_registration();
    std::cout << "tsumeru_yatsu_player_test: OK\n";
    return 0;
}
