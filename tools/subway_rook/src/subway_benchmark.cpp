#include "kadoka/subway/subway_benchmark.hpp"

#include "kadoka/subway/subway_detail.hpp"

#include <iterator>
#include <stdexcept>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "run_subway_benchmark": "先後を入れ替えて対局し、地下鉄側の指標とサンプルを足し上げる" },
  "引数": {
    "subway": "地下鉄側",
    "opponent": "相手",
    "openings": "開始局面",
    "limits": "上限",
    "source": "出どころ"
  },
  "戻り値": { "result": "集計" },
  "エラー": "openings が空なら std::invalid_argument"
}
*/
BenchmarkResult run_subway_benchmark(Engine& subway, Engine& opponent, const std::vector<Position>& openings,
                                     const runtime::MatchLimits& limits, SampleSource source) {
    if (openings.empty()) {
        throw std::invalid_argument("subway benchmark needs at least one opening");
    }
    BenchmarkResult result;
    for (const Position& opening : openings) {
        for (const Color side : {Color::Black, Color::White}) {
            const bool black = side == Color::Black;
            const runtime::MatchResult played =
                runtime::run_headless_match(black ? subway : opponent, black ? opponent : subway, opening, limits);
            ++result.games;
            const auto outcome = played.outcome.result;
            if (outcome == runtime::GameResult::BlackWin) {
                ++(black ? result.wins : result.losses);
            } else if (outcome == runtime::GameResult::WhiteWin) {
                ++(black ? result.losses : result.wins);
            } else {
                ++result.others;
            }
            result.illegal_outputs += static_cast<int>(played.black_illegal_outputs + played.white_illegal_outputs);
            const SubwayDetail detail = build_subway_detail(opening, played.accepted_moves, side);
            result.adopted += detail.adopted ? 1 : 0;
            result.surfaced += detail.surfaced ? 1 : 0;
            result.abandoned += detail.abandoned ? 1 : 0;
            result.blocked_games += detail.blocked_count > 0 ? 1 : 0;
            result.rerouted_games += detail.reroute_count > 0 ? 1 : 0;
            auto samples = collect_subway_samples(opening, played.accepted_moves, side, source);
            result.samples.insert(result.samples.end(), std::make_move_iterator(samples.begin()),
                                  std::make_move_iterator(samples.end()));
        }
    }
    return result;
}

} // namespace kadoka::shogi::subway
