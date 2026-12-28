#include "kadoka/lyrical_slime/lyrical_engine.hpp"
#include "kadoka/repetition.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

using namespace kadoka::lyrical_slime;
namespace shogi = kadoka::shogi;

namespace {

// 重みと同点順の乱数種（再測定のため固定。Issue #400）
constexpr std::uint64_t kSeed = 400;

/*
{
  "責務": { "make_engine": "測定条件のエンジンを作る" },
  "引数": { "scale": "規模", "search": "探索方式", "eval_cap": "評価回数の上限" },
  "戻り値": "Full のエンジン"
}
*/
LyricalSlimeEngine make_engine(LyricalScale scale, SearchMode search, std::uint64_t eval_cap) {
    LyricalConfig config;
    config.search = search;
    config.eval_limit = eval_cap;
    config.max_depth = 16;        // 時間か評価回数で止めるための十分大きい値 #400
    config.simulations = 1000000; // 同上 #400
    config.seed = kSeed;
    return {std::make_shared<const BoardMobileNet>(engine_config(scale), kSeed), config};
}

/*
{
  "責務": { "play": "先手と後手のエンジンで固定条件の1局を指す" },
  "引数": { "black": "先手", "white": "後手", "limits": "1手の上限", "max_plies": "打ち切り手数" },
  "戻り値": "先手から見た結果（1 勝ち、0 引き分けか打ち切り、-1 負け）"
}
*/
int play(LyricalSlimeEngine& black, LyricalSlimeEngine& white, const shogi::SearchLimits& limits, int max_plies) {
    std::vector<shogi::Position> history{shogi::Position::startpos()};
    for (int ply = 0; ply < max_plies; ++ply) {
        const shogi::Position position = history.back();
        const bool black_turn = position.side_to_move() == shogi::Color::Black;
        LyricalSlimeEngine& engine = black_turn ? black : white;
        const shogi::SearchResult result = engine.search(shogi::SearchRequest{position, limits, {history}});
        if (result.action == shogi::EngineAction::Resign) {
            return black_turn ? -1 : 1;
        }
        history.push_back(position.after_move(result.best_move));
        switch (shogi::adjudicate_repetition(history).status) {
        case shogi::RepetitionStatus::None:
            break;
        case shogi::RepetitionStatus::Draw:
            return 0;
        case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
            return -1;
        case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
            return 1;
        }
    }
    return 0;
}

} // namespace

/*
{
  "責務": { "main": "同じ時間と同じ評価回数の下で AlphaBeta と PUCT の探索量を測り、先後を入れ替えて対局する" },
  "引数": { "argc": "引数の数", "argv": "[時間ミリ秒=1000] [評価回数の上限=200] [打ち切り手数=40]" },
  "戻り値": "常に 0",
  "副作用": "探索量を dashboard 用の JSON として標準出力へ書く",
  "補足": ["学習していない重みなので対局の結果は強さの根拠にしない（Issue #400）"]
}
*/
int main(int argc, char** argv) {
    const auto time_ms = std::chrono::milliseconds(argc > 1 ? std::atoi(argv[1]) : 1000);
    const auto eval_cap = static_cast<std::uint64_t>(argc > 2 ? std::atoi(argv[2]) : 200);
    const int max_plies = argc > 3 ? std::atoi(argv[3]) : 40;
    const std::pair<LyricalScale, const char*> scales[] = {
        {LyricalScale::XS, "XS"}, {LyricalScale::S, "S"}, {LyricalScale::M, "M"}, {LyricalScale::L, "L"}};
    for (const bool fixed_time : {true, false}) {
        for (const auto& [scale, label] : scales) {
            for (const SearchMode mode : {SearchMode::AlphaBeta, SearchMode::Puct}) {
                const BoardMobileNet model(engine_config(scale), kSeed);
                LyricalConfig config;
                config.search = mode;
                auto engine = make_engine(scale, mode, fixed_time ? 100000000ULL : eval_cap);
                shogi::SearchLimits limits;
                if (fixed_time) {
                    limits.time_limit = time_ms;
                }
                const shogi::SearchResult result = engine.search(shogi::Position::startpos(), limits);
                std::cout << (fixed_time ? "fixed_time " : "fixed_eval ") << result.info << " "
                          << dashboard_json(label, model, config, engine.trace(), QuantizationMode::FP32, "none")
                          << "\n";
            }
        }
    }
    shogi::SearchLimits limits;
    auto alpha_beta = make_engine(LyricalScale::XS, SearchMode::AlphaBeta, eval_cap);
    auto puct = make_engine(LyricalScale::XS, SearchMode::Puct, eval_cap);
    std::cout << "match alphabeta_black=" << play(alpha_beta, puct, limits, max_plies)
              << " puct_black=" << play(puct, alpha_beta, limits, max_plies) << "\n";
    return 0;
}
