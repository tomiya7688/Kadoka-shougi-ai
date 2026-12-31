#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/subway/anti_subway.hpp"
#include "kadoka/subway/route_tracker.hpp"
#include "kadoka/subway/subway_benchmark.hpp"
#include "kadoka/subway/subway_book.hpp"
#include "kadoka/subway/subway_detail.hpp"

#include <cassert>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::subway;

namespace {

// {
//   責務: [test_reroute: 行き先を塞がれると迂回し、塞いだ升と回数を返し、路線が無ければ放棄することを確かめる],
//   処理: [1: 地下の飛車で行き先を決める 2: 行き先の手前に自駒を置いた局面を観測する 3: 両側を塞いだ局面を3回観測する]
// }
void test_reroute() {
    RouteTracker tracker(Color::Black);
    const RouteSnapshot first = tracker.observe(Position::from_sfen("4k4/9/9/9/9/9/9/9/4R4 b - 1"));
    assert(first.subway_origin && first.route && !first.rerouted);
    const int destination = first.route->destination_file;
    assert(destination != 5);
    // 行き先の手前（飛車の隣）に自分の歩を置く（SFEN の段は 9 筋から並ぶ）
    const Position blocked =
        Position::from_sfen(destination < 5 ? "4k4/9/9/9/9/9/9/9/4RP3 b - 1" : "4k4/9/9/9/9/9/9/9/3PR4 b - 1");
    const RouteSnapshot second = tracker.observe(blocked);
    assert(second.blocker && second.reroute_count == 1 && second.reversed);
    assert(second.rerouted && second.state == RailwayState::Rerouting);
    const Position closed = Position::from_sfen("4k4/9/9/9/9/9/9/9/3PRP3 b - 1");
    RouteSnapshot last;
    for (int i = 0; i < kAbandonAfterBlocked; ++i) {
        last = tracker.observe(closed);
    }
    assert(last.blocked && last.abandoned && last.state == RailwayState::BlockedLine);
}

// {
//   責務: [test_book: Book 版が先後とも合法な手順で地下鉄を作ることを確かめる],
//   処理: [1: 相手は端歩などの無害な手を指す 2: Book 側は基本手順を指す 3: 両色で飛車が最下段に着く]
// }
void test_book() {
    for (const Color side : {Color::Black, Color::White}) {
        Position position = Position::startpos();
        std::vector<Move> moves;
        for (int ply = 0; ply < 40; ++ply) {
            std::optional<Move> move;
            if (position.side_to_move() == side) {
                move = find_book_move(position);
            }
            if (!move) {
                // 玉の往復で手番だけを渡す
                for (const Move& candidate : generate_legal_moves(position)) {
                    if (candidate.from && position.at(*candidate.from).type == PieceType::Gold) {
                        move = candidate;
                        break;
                    }
                }
            }
            if (position.side_to_move() == side && !find_book_move(position)) {
                break;
            }
            assert(move);
            moves.push_back(*move);
            position = position.after_move(*move);
        }
        const SubwayDetail detail = build_subway_detail(Position::startpos(), moves, side);
        assert(detail.adopted && detail.tempo_to_underground);
        assert(subway_detail_json(detail).find("\"destination_heatmap\":[") != std::string::npos);
    }
    SubwayBookEngine engine;
    const SearchResult result = engine.search(Position::startpos(), SearchLimits{});
    assert(result.best_move.from && result.best_move.to == (Square{7, 6}));
    assert(make_subway_book_participant().family == std::string(kSubwayBookId));
}

// {
//   責務: [test_population_benchmark: 7 種の対策の相手と対局し、不正手 0・指標・サンプルの保存と読み戻しを確かめる],
//   処理: [1: 名前が一意 2: 各対策と往復2局 3: 保存形式の往復 4: 不正な入力を拒否する]
// }
void test_population_benchmark() {
    std::set<std::string> names;
    SubwayBookEngine subway;
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 2000;
    limits.white_search.node_limit = 2000;
    limits.max_plies = 6;
    for (const AntiSubwayTactic tactic : kAntiSubwayTactics) {
        AntiSubwayEngine opponent(tactic);
        names.insert(opponent.name());
        const BenchmarkResult result =
            run_subway_benchmark(subway, opponent, {Position::startpos()}, limits, SampleSource::AntiSubway);
        assert(result.games == 2 && result.illegal_outputs == 0);
        assert(result.wins + result.losses + result.others == 2);
        const std::string text = serialize_subway_samples(result.samples);
        assert(serialize_subway_samples(parse_subway_samples(text)) == text);
    }
    assert(names.size() == kAntiSubwayTactics.size());
    // 降下路が塞がれた局面では BlockBottomRank の加点が最大
    assert(anti_subway_bonus(Position::from_sfen("4k4/9/9/9/9/9/R8/P8/4K4 b - 1"), Color::Black,
                             AntiSubwayTactic::BlockBottomRank) == 100);
    const std::vector<SubwaySample> canonical =
        collect_subway_samples(Position::startpos(), {}, Color::Black, SampleSource::Canonical);
    assert(canonical.size() == 1 && canonical.front().bucket == DatasetBucket::Canonical);
    for (const char* bad : {"a\tb\n", "x\t0\t99\t0\t0\t0\t0\t0\t0\n"}) {
        bool rejected = false;
        try {
            (void)parse_subway_samples(bad);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }
}

// {
//   責務: [test_descendant: 敵陣へ出た後に飛車が無くなった局面が Descendant の区分になることを確かめる]
// }
void test_descendant() {
    RouteTracker tracker(Color::Black);
    (void)tracker.observe(Position::from_sfen("4k4/9/9/9/9/9/9/9/R3K4 b - 1"));
    const RouteSnapshot attack = tracker.observe(Position::from_sfen("4k4/9/R8/9/9/9/9/9/4K4 b - 1"));
    assert(attack.surfaced && attack.state == RailwayState::SurfaceAttack);
    const RouteSnapshot after = tracker.observe(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"));
    assert(after.state == RailwayState::Descendant && after.route);
}

} // namespace

int main() {
    test_reroute();
    test_book();
    test_population_benchmark();
    test_descendant();
    return 0;
}
