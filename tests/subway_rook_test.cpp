#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/subway/anti_subway.hpp"
#include "kadoka/subway/descendant.hpp"
#include "kadoka/subway/reroute.hpp"
#include "kadoka/subway/route_planner.hpp"
#include "kadoka/subway/subway_engine.hpp"
#include "kadoka/subway/territory.hpp"

#include <cassert>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::subway;

namespace {

// {
//   責務: [same_move: 2つの指し手が同じかを比べる],
//   引数: [lhs: 一方の指し手] [rhs: もう一方の指し手],
//   戻り値: [same: 同じなら真]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal: 指し手が合法手の集合に含まれるかを確かめる],
//   引数: [position: 局面] [move: 指し手]
// }
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// 飛車が最下段（9段）にいて、5 筋に自玉、敵玉は 5 一。横へ 3 升進める
const char* const kUndergroundSfen = "4k4/9/9/9/9/9/9/9/R3K4 b - 1";
// 飛車が 7 段にいて、8 段に自分の歩があり降下路が塞がれている
const char* const kBlockedDescentSfen = "4k4/9/9/9/9/9/R8/P8/4K4 b - 1";
// 最下段の飛車の左隣に自分の歩があり、横へ進めない
const char* const kBlockedLineSfen = "4k4/9/9/9/9/9/9/9/RP2K4 b - 1";
// 飛車が 3 段（敵陣）にいる
const char* const kSurfaceSfen = "4k4/9/9/9/9/9/9/9/4K4 b - 1";
// 飛車が無い
const char* const kNoRookSfen = "4k4/9/R8/9/9/9/9/9/4K4 w - 1";

// {
//   責務: [test_territory_startpos: 初期局面で飛車が降下路を塞がれていることを確かめる],
//   処理: [1: 飛車の升が 2 八 2: 降下路が塞がれている 3: 状態が StationBuilding]
// }
void test_territory_startpos() {
    const Position start = Position::startpos();
    const TerritoryFeatures features = extract_territory(start, Color::Black);
    assert(features.has_rook);
    assert(features.rook.file == 2 && features.rook.rank == 8);
    assert(features.distance_to_home == 1);
    assert(!features.descent_clear);
    assert(!features.underground);
    assert(classify_railway_state(features, RouteProgress::None, false) == RailwayState::StationBuilding);
    assert(plan_routes(start, Color::Black).empty());
}

// {
//   責務: [test_underground_territory: 最下段の飛車の到達幅と親和性と状態を確かめる],
//   処理: [1: 到達幅 3 と地下 2: 親和性 200（100+50+60-10）3: 転線の文脈で Transfer、文脈なしで Underground、subway_origin で Descendant]
// }
void test_underground_territory() {
    const Position position = Position::from_sfen(kUndergroundSfen);
    const TerritoryFeatures features = extract_territory(position, Color::Black);
    assert(features.has_rook && features.underground && features.descent_clear);
    assert(features.horizontal_reach == 3);
    assert(features.own_blockers_on_home_rank == 1);
    assert(features.affinity_cp == 200);
    assert(classify_railway_state(features, RouteProgress::None, false) == RailwayState::Underground);
    assert(classify_railway_state(features, RouteProgress::Transfer, false) == RailwayState::Transfer);
    assert(classify_railway_state(features, RouteProgress::None, true) == RailwayState::Descendant);
    assert(bucket_for_state(RailwayState::Underground) == DatasetBucket::Underground);
}

// {
//   責務: [test_track_graph_and_routes: 最下段の横移動の graph と路線の並びを確かめる],
//   処理: [1: 節は根と 3 升の計 4 2: 行き先 9・8・7・6 の路線が 1 本ずつ 3: 経路は両端を含み、出口と手数が正しい]
// }
void test_track_graph_and_routes() {
    const Position position = Position::from_sfen(kUndergroundSfen);
    const TrackGraph graph = build_track_graph(position, Color::Black);
    assert(graph.nodes.size() == 4);
    assert(graph.edges.size() == 3);

    const std::vector<RookRoute> routes = plan_routes(position, Color::Black);
    assert(routes.size() == 4);
    for (const RookRoute& route : routes) {
        assert(route.path.front().file == 9 && route.path.front().rank == 9);
        assert(route.path.back().file == route.destination_file);
        assert(route.preparation_moves == 0);
        assert(route.underground_rank == 9);
    }
    // 路線の並びは RouteScore の高い順。同点は筋の小さい順
    for (std::size_t index = 1; index < routes.size(); ++index) {
        assert(routes[index - 1].route_score >= routes[index].route_score);
    }
    for (const RookRoute& route : routes) {
        if (route.destination_file == 8) {
            assert(route.surface_exit);
            assert(route.estimated_tempo == 1);
        }
        if (route.destination_file == 9) {
            assert(route.path.size() == 1);
            assert(route.estimated_tempo == 0);
        }
    }
}

// {
//   責務: [test_descent_preparation: 降下路が塞がれていると整理の駒数が数えられ、行き先が残ることを確かめる],
//   処理: [1: 降下路の駒数 1 2: 最下段の路線が残る 3: 状態が StationBuilding]
// }
void test_descent_preparation() {
    const Position position = Position::from_sfen(kBlockedDescentSfen);
    const TerritoryFeatures features = extract_territory(position, Color::Black);
    assert(features.has_rook && !features.underground && !features.descent_clear);
    assert(classify_railway_state(features, RouteProgress::None, false) == RailwayState::StationBuilding);

    const std::vector<RookRoute> routes = plan_routes(position, Color::Black);
    assert(!routes.empty());
    for (const RookRoute& route : routes) {
        assert(route.preparation_moves == 1);
        assert(route.blockage_risk >= 2);
    }
}

// {
//   責務: [test_blocked_line_and_surface: 横に進めない時の BlockedLine と、敵陣の飛車の SurfaceAttack を確かめる],
//   処理: [1: 横の到達幅 0 で BlockedLine、路線は行き先 9 の1本 2: 3 段の飛車は SurfaceAttack]
// }
void test_blocked_line_and_surface() {
    const Position blocked = Position::from_sfen(kBlockedLineSfen);
    const TerritoryFeatures blocked_features = extract_territory(blocked, Color::Black);
    assert(blocked_features.horizontal_reach == 0);
    assert(classify_railway_state(blocked_features, RouteProgress::None, false) == RailwayState::BlockedLine);
    const std::vector<RookRoute> blocked_routes = plan_routes(blocked, Color::Black);
    assert(blocked_routes.size() == 1 && blocked_routes.front().destination_file == 9);

    // 3 段の飛車は敵陣にいる。飛車を 3 段へ動かした局面を作る
    const Position surface = Position::from_sfen("4k4/9/R8/9/9/9/9/9/4K4 b - 1");
    const TerritoryFeatures surface_features = extract_territory(surface, Color::Black);
    assert(surface_features.rook_in_enemy_camp);
    assert(classify_railway_state(surface_features, RouteProgress::None, false) == RailwayState::SurfaceAttack);
    assert(bucket_for_state(RailwayState::SurfaceAttack) == DatasetBucket::Attack);
}

// {
//   責務: [test_no_rook_outside: 飛車が無い時は Outside となり、路線は空であることを確かめる],
//   処理: [1: has_rook が偽 2: 状態が Outside、区分が OutsideControl 3: 路線が空]
// }
void test_no_rook_outside() {
    const Position position = Position::from_sfen(kSurfaceSfen);
    const TerritoryFeatures features = extract_territory(position, Color::Black);
    assert(!features.has_rook);
    assert(classify_railway_state(features, RouteProgress::None, false) == RailwayState::Outside);
    assert(bucket_for_state(RailwayState::Outside) == DatasetBucket::OutsideControl);
    assert(plan_routes(position, Color::Black).empty());
    // 9 三の黒飛車は後手から見ると飛車ではない
    assert(!extract_territory(Position::from_sfen(kNoRookSfen), Color::White).has_rook);
}

// {
//   責務: [test_destination_weakness: 相手陣の薄さが、相手の駒と端筋で決まることを確かめる],
//   処理: [1: 相手玉 5 一の筋 5 は defense 1 で 10 2: 端の 1 筋は defense 0 で 12 + 端 2 = 14]
// }
void test_destination_weakness() {
    const Position position = Position::from_sfen(kUndergroundSfen);
    assert(destination_weakness(position, Color::Black, 5) == 10);
    assert(destination_weakness(position, Color::Black, 1) == 14);
    assert(destination_weakness(position, Color::Black, 0) == 0);
}

// {
//   責務: [test_engine_legal_and_fallback: Engine が合法手を返し、予算が無くても合法 fallback になることを確かめる],
//   処理: [1: 既定の予算で合法手 2: ノード上限 1 で合法手（fallback）3: Route Planner 版の ID と説明 4: 不正な設定は拒否する]
// }
void test_engine_legal_and_fallback() {
    const Position position = Position::from_sfen(kUndergroundSfen);
    SubwayEngine engine;
    const SearchResult result = engine.search(position, SearchLimits{});
    assert(is_legal(position, result.best_move));
    assert(result.info.find("pure_subway_territory_v1") == 0);

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult starved = SubwayEngine(SubwayOptions{}).search(position, tiny);
    assert(is_legal(position, starved.best_move));

    SubwayOptions planner;
    planner.variant = SubwayVariant::RoutePlannerOnly;
    const SearchResult planned = SubwayEngine(planner).search(position, SearchLimits{});
    assert(is_legal(position, planned.best_move));
    assert(planned.info.find("pure_subway_route_planner_v1") == 0);

    expect_throws([] {
        SubwayOptions bad;
        bad.depth = 0;
        (void)SubwayEngine(bad);
    });
    expect_throws([] {
        SubwayOptions bad;
        bad.route_score_divisor = 0;
        (void)SubwayEngine(bad);
    });
}

// {
//   責務: [test_registry_ids: 3 版の Registry ID が一意で、登録と重複拒否が働くことを確かめる],
//   処理: [1: 統合版と Route Planner 版の ID が違う 2: 登録できる 3: 同じ版の再登録は例外]
// }
void test_registry_ids() {
    SubwayOptions planner;
    planner.variant = SubwayVariant::RoutePlannerOnly;
    const kadoka::best::Participant territory = make_subway_participant(SubwayOptions{});
    const kadoka::best::Participant route = make_subway_participant(planner);
    assert(territory.family == "pure_subway_territory_v1");
    assert(route.family == "pure_subway_route_planner_v1");
    assert(!(territory.id == route.id));
    assert(kadoka::best::validate_participant(territory).empty());

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(territory);
    assert(registry.find(territory.id) != nullptr);
    expect_throws([&] { registry.register_participant(territory); });
}

/*
{
  "責務": "路線から地下鉄由来の保存項目を作り、1行の文字列にすることを確かめる",
  "処理": ["地下の段と行き先の筋を写す", "区分は Descendant", "文字列の形式が正しい", "不正な迂回回数と筋は拒否する"]
}
*/
void test_descendant_record() {
    const Position position = Position::from_sfen(kUndergroundSfen);
    const std::vector<RookRoute> routes = plan_routes(position, Color::Black);
    assert(!routes.empty());
    const RookRoute& route = routes.front();

    const DescendantRecord record = make_descendant_record(route, RailwayState::Descendant, true, 2);
    assert(record.subway_origin && record.underground_rank == 9);
    assert(record.destination_file == route.destination_file && record.surface_exit == route.surface_exit);
    assert(record.reroute_count == 2 && record.bucket == DatasetBucket::Descendant);

    const std::string expected = std::string("subway_origin=true;route=9-") + std::to_string(route.destination_file) +
                                 ";surface_exit=" + (route.surface_exit ? "true" : "false") + ";reroute_count=2";
    assert(format_descendant_record(record) == expected);

    expect_throws([&] { static_cast<void>(make_descendant_record(route, RailwayState::Descendant, true, -1)); });
    RookRoute bad = route;
    bad.destination_file = 10;
    expect_throws([&] { static_cast<void>(make_descendant_record(bad, RailwayState::Descendant, true, 0)); });
}

/*
{
  "責務": "保存項目の並びを1件1行で書き出し、不正な件があれば何も書かないことを確かめる",
  "処理": ["各件が1行になり件数が返る", "不正な迂回回数は何も書かずに拒否する", "不正な筋は何も書かずに拒否する"]
}
*/
void test_save_descendant_records() {
    DescendantRecord first;
    first.subway_origin = true;
    first.underground_rank = 9;
    first.destination_file = 7;
    first.surface_exit = false;
    first.reroute_count = 0;
    DescendantRecord second = first;
    second.reroute_count = 2;

    std::ostringstream out;
    assert(save_descendant_records(out, {first, second}) == 2);
    const std::string expected = "subway_origin=true;route=9-7;surface_exit=false;reroute_count=0\n"
                                 "subway_origin=true;route=9-7;surface_exit=false;reroute_count=2\n";
    assert(out.str() == expected);

    std::ostringstream empty;
    assert(save_descendant_records(empty, {}) == 0 && empty.str().empty());

    std::ostringstream rejected;
    DescendantRecord negative = first;
    negative.reroute_count = -1;
    expect_throws([&] { static_cast<void>(save_descendant_records(rejected, {first, negative})); });
    assert(rejected.str().empty());

    DescendantRecord bad_file = first;
    bad_file.destination_file = 0;
    expect_throws([&] { static_cast<void>(save_descendant_records(rejected, {first, bad_file})); });
    assert(rejected.str().empty());
}

/*
{
  "責務": "進行段階の履歴から迂回の回数を数えることを確かめる",
  "処理": ["空の履歴は0", "Rerouting へ入るたびに1回", "Rerouting が続く間は1回", "迂回が無い履歴は0"]
}
*/
void test_count_reroutes() {
    assert(count_reroutes({}) == 0);
    assert(count_reroutes({RailwayState::Underground, RailwayState::Transfer, RailwayState::BlockedLine}) == 0);
    assert(count_reroutes({RailwayState::Rerouting}) == 1);
    assert(count_reroutes({RailwayState::BlockedLine, RailwayState::Rerouting, RailwayState::Rerouting,
                           RailwayState::Transfer, RailwayState::Rerouting}) == 2);

    /* 数えた回数を保存項目へ渡せる */
    const Position position = Position::from_sfen(kUndergroundSfen);
    const std::vector<RookRoute> routes = plan_routes(position, Color::Black);
    assert(!routes.empty());
    const int reroutes = count_reroutes({RailwayState::BlockedLine, RailwayState::Rerouting});
    const DescendantRecord record = make_descendant_record(routes.front(), RailwayState::Rerouting, true, reroutes);
    assert(record.reroute_count == 1 && record.bucket == DatasetBucket::Reroute);
}

/*
{
  "責務": "降下路の封鎖と横移動の制限を静的に検出し、飛車が無い時は空を返すことを確かめる",
  "処理": ["降下路が塞がれた局面は BlockBottomRank", "最下段で横に進めない局面は RestrictLateral", "経路が空いた局面は検出なし", "飛車が無い局面は空"]
}
*/
void test_static_anti_subway() {
    const TerritoryFeatures blocked = extract_territory(Position::from_sfen(kBlockedDescentSfen), Color::Black);
    const std::vector<AntiSubwayFinding> blocked_findings = detect_static_anti_subway(blocked);
    assert(blocked_findings.size() == 1);
    assert(blocked_findings[0].tactic == AntiSubwayTactic::BlockBottomRank);
    assert(blocked_findings[0].bucket == DatasetBucket::AntiSubway);

    const TerritoryFeatures locked = extract_territory(Position::from_sfen(kBlockedLineSfen), Color::Black);
    const std::vector<AntiSubwayFinding> locked_findings = detect_static_anti_subway(locked);
    assert(locked_findings.size() == 1);
    assert(locked_findings[0].tactic == AntiSubwayTactic::RestrictLateral);

    const TerritoryFeatures open = extract_territory(Position::from_sfen(kUndergroundSfen), Color::Black);
    assert(detect_static_anti_subway(open).empty());
    assert(detect_static_anti_subway(extract_territory(Position::from_sfen(kNoRookSfen), Color::White)).empty());
}

// {
//   責務: [test_choose_reroute: Rerouting の判断（続ける・転線・捨てる）と引数の検査を確かめる],
//   処理: [行き先の筋と塞がれた筋の組ごとに判断と路線の番号を比べる] [不正な筋を拒否する]
// }
void test_choose_reroute() {
    std::vector<RookRoute> routes(3);
    routes[0].destination_file = 7;
    routes[1].destination_file = 3;
    routes[2].destination_file = 9;

    const RerouteResult keep = choose_reroute(routes, 3, {7});
    assert(keep.decision == RerouteDecision::Keep);
    assert(keep.route_index == 1);

    const RerouteResult switched = choose_reroute(routes, 3, {3});
    assert(switched.decision == RerouteDecision::Switch);
    assert(switched.route_index == 0);

    const RerouteResult skip_blocked = choose_reroute(routes, 3, {3, 7});
    assert(skip_blocked.decision == RerouteDecision::Switch);
    assert(skip_blocked.route_index == 2);

    const RerouteResult abandon = choose_reroute(routes, 3, {3, 7, 9});
    assert(abandon.decision == RerouteDecision::Abandon);
    assert(abandon.route_index == kNoRouteIndex);

    const RerouteResult no_target = choose_reroute(routes, 0, {});
    assert(no_target.decision == RerouteDecision::Switch);
    assert(no_target.route_index == 0);

    const RerouteResult empty = choose_reroute({}, 3, {});
    assert(empty.decision == RerouteDecision::Abandon);

    const RerouteResult gone = choose_reroute(routes, 5, {});
    assert(gone.decision == RerouteDecision::Switch);
    assert(gone.route_index == 0);

    bool rejected = false;
    try {
        (void)choose_reroute(routes, 10, {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    rejected = false;
    try {
        (void)choose_reroute(routes, 3, {0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

} // namespace

int main() {
    test_territory_startpos();
    test_underground_territory();
    test_track_graph_and_routes();
    test_descent_preparation();
    test_blocked_line_and_surface();
    test_no_rook_outside();
    test_destination_weakness();
    test_engine_legal_and_fallback();
    test_registry_ids();
    test_descendant_record();
    test_count_reroutes();
    test_save_descendant_records();
    test_static_anti_subway();
    test_choose_reroute();
    return 0;
}
