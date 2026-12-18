#include "kadoka/movegen.hpp"
#include "kadoka/population/analysis_records.hpp"
#include "kadoka/population/capture_analysis.hpp"
#include "kadoka/population/capture_chain.hpp"
#include "kadoka/population/learned_evaluator.hpp"
#include "kadoka/population/population.hpp"
#include "kadoka/population/population_search.hpp"
#include "kadoka/population/telemetry.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

using kadoka::population::count_side_population;
using kadoka::population::forecast_features;
using kadoka::population::kCollapseDropPieces;
using kadoka::population::kForecastHorizonPlies;
using kadoka::population::PopulationEvaluator;
using kadoka::population::PopulationSearch;
using kadoka::population::PopulationTrainingRecord;
using kadoka::population::training_record_json_line;
using kadoka::shogi::Color;
using kadoka::shogi::Position;

// 1局の最大手数と、ランダムに指す確率（％）。#325 仮の値（生成データの多様性のため）。
constexpr int kMaxPlies = 150;
constexpr int kRandomPercent = 25;
// 学習記録に載せる捕獲連鎖の手数。#325 仮の値。
constexpr int kChainPlies = 4;

/* {
  "責務": "GameTrace: 1局の局面の列と、各局面で指した手を保持する",
  "フィールド": {"positions": "局面（先頭は初形）", "moves": "指した手（局面の数より1少ない）"}
} */
struct GameTrace {
    std::vector<Position> positions{};
    std::vector<kadoka::shogi::Move> moves{};
};

/* {
  "責務": "play_game: 1局を指し、通った局面の列を返す（一部はランダムな手で多様性を作る）",
  "処理": ["1: 初形から指す", "2: 一定の確率で合法手からランダムに選び、それ以外は1手読みの個体数 greedy の手を指す", "3: 手が無いか上限に達したら止める"],
  "引数": {"seed": "乱数の種", "searcher": "個体数探索"},
  "戻り値": "局面の列（先頭は初形）",
  "副作用": "なし",
  "エラー": "なし"
} */
GameTrace play_game(std::uint64_t seed, const PopulationSearch& searcher) {
    std::mt19937_64 rng(seed);
    GameTrace trace;
    trace.positions.push_back(Position::startpos());
    auto& positions = trace.positions;
    while (static_cast<int>(positions.size()) <= kMaxPlies) {
        const Position& current = positions.back();
        const auto legal = kadoka::shogi::generate_legal_moves(current);
        if (legal.empty())
            break;
        kadoka::shogi::Move move = legal[0];
        if (static_cast<int>(rng() % 100) < kRandomPercent) {
            move = legal[rng() % legal.size()];
        } else if (auto best = searcher.select_pure_count_greedy(current).move) {
            move = *best;
        }
        trace.moves.push_back(move);
        positions.push_back(current.after_move(move));
    }
    return trace;
}

} // namespace

/* {
  "責務": "main: 個体数の予測の学習データ（JSON Lines）を、局単位の乱数で生成する",
  "処理": ["1: 引数（局数・乱数の種・出力先）を読む", "2: 各局を指し、手番側の視点で k 手先の個体数と増減のラベルを作る", "3: 1行1サンプルで書く"],
  "引数": {"argv[1]": "局数（既定 200。#325 仮の値）", "argv[2]": "乱数の種（既定 1）", "argv[3]": "出力先（既定 forecast_dataset.jsonl）"},
  "戻り値": "0 で成功",
  "副作用": "出力ファイルを書く",
  "エラー": "出力を開けなければ 1"
} */
int main(int argc, char** argv) {
    const int games = argc > 1 ? std::atoi(argv[1]) : 200;
    const std::uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
    const std::string out_path = argc > 3 ? argv[3] : "forecast_dataset.jsonl";
    std::ofstream out(out_path);
    if (!out) {
        std::cerr << "cannot open " << out_path << '\n';
        return 1;
    }
    const PopulationSearch searcher{};
    const PopulationEvaluator evaluator{};
    std::ofstream training(out_path + ".training.jsonl");
    std::size_t training_rows = 0;
    std::size_t samples = 0;
    for (int game = 0; game < games; ++game) {
        const auto trace = play_game(seed * 1000003ULL + static_cast<std::uint64_t>(game), searcher);
        const auto& positions = trace.positions;
        for (std::size_t t = 0; t < trace.moves.size(); ++t) {
            const Position& now = positions[t];
            const Color own = now.side_to_move();
            const auto analysis = kadoka::population::analyze_move(now, trace.moves[t]);
            PopulationTrainingRecord record;
            record.ply = now.ply();
            record.own_population_before = count_side_population(now, own).total;
            record.candidate_population_delta = analysis.own_population_delta;
            record.capture_chain_prediction = kadoka::population::capture_chain_length(now, kChainPlies);
            record.retained_population_after_n =
                t + kForecastHorizonPlies < positions.size()
                    ? count_side_population(positions[t + kForecastHorizonPlies], own).total
                    : -1;
            record.objective_score = evaluator.evaluate(now);
            record.population_label = "game" + std::to_string(game) + "-t" + std::to_string(t);
            training << training_record_json_line(record) << '\n';
            ++training_rows;
        }
        const int horizon = kForecastHorizonPlies;
        for (std::size_t t = 0; t + horizon < positions.size(); ++t) {
            const Position& now = positions[t];
            const Position& later = positions[t + horizon];
            const Color own = now.side_to_move();
            const int own_t = count_side_population(now, own).total;
            const int enemy_t = count_side_population(now, kadoka::shogi::opposite(own)).total;
            const int own_k = count_side_population(later, own).total;
            const int enemy_k = count_side_population(later, kadoka::shogi::opposite(own)).total;
            const bool gain = own_k > own_t;
            const bool collapse = own_k <= own_t - kCollapseDropPieces;
            const auto x = forecast_features(now);
            out << "{\"game\": " << game << ", \"t\": " << t << ", \"x\": [";
            for (std::size_t f = 0; f < x.size(); ++f)
                out << (f ? ", " : "") << x[f];
            out << "], \"own_t\": " << own_t << ", \"enemy_t\": " << enemy_t << ", \"own_k\": " << own_k
                << ", \"enemy_k\": " << enemy_k << ", \"gain\": " << (gain ? 1 : 0)
                << ", \"collapse\": " << (collapse ? 1 : 0) << "}\n";
            ++samples;
        }
    }
    std::cout << "samples=" << samples << " training_rows=" << training_rows << " games=" << games
              << " out=" << out_path << '\n';
    return 0;
}
