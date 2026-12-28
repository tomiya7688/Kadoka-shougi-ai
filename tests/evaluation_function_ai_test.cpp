/* {"責務": "評価関数型AI（強化探索・手作り評価・時間管理・Registry 登録）を検証する（Issue #206）"} */
#include "kadoka/movegen.hpp"
#include "kadoka/search_time/time_manager.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace kadoka;

/* {"責務": "条件が偽なら理由を出して終了する", "引数": "[condition: 条件] [message: 理由]", "戻り値": "なし"} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

/* {"責務": "手が合法かを調べる", "引数": "[position: 局面] [move: 手]", "戻り値": "合法なら真"} */
bool legal(const shogi::Position& position, const shogi::Move& move) {
    const auto moves = shogi::generate_legal_moves(position);
    return std::any_of(moves.begin(), moves.end(), [&](const shogi::Move& other) {
        return other.from == move.from && other.to == move.to && other.drop_piece == move.drop_piece &&
               other.promote == move.promote;
    });
}

/* {"責務": "強化探索の再現性・置換表・静止探索・停止を検証する", "引数": "なし", "戻り値": "なし"} */
void test_search() {
    const alpha_beta::MaterialEvaluator material;
    const alpha_beta::AlphaBetaSearch searcher(material);
    const auto start = shogi::Position::startpos();

    alpha_beta::SearchOptions plain;
    plain.max_depth = 3;
    auto enhanced = plain;
    enhanced.tt_entries = 1U << 14U;
    enhanced.track_second_best = true;
    const auto a = searcher.search(start, plain);
    const auto b = searcher.search(start, enhanced);
    const auto c = searcher.search(start, enhanced);
    require(a.score == b.score, "TT keeps the score");
    require(b.nodes == c.nodes && b.score == c.score && b.best_move->to == c.best_move->to,
            "fixed depth is reproducible");
    require(b.second_score && *b.second_score <= b.score && !b.pv.empty(), "second best and pv");

    // 先手の飛が歩を取ると金に取り返される。静止探索はその取り返しを読む。
    const auto trade = shogi::Position::from_sfen("4k4/9/4g4/4p4/9/9/9/4R4/K8 b - 1");
    alpha_beta::SearchOptions shallow;
    shallow.max_depth = 1;
    const int greedy = searcher.search(trade, shallow).score;
    shallow.quiescence_depth = 4;
    require(searcher.search(trade, shallow).score < greedy, "quiescence sees the recapture");

    // 王手中は stand-pat を使わず、詰まされる局面を詰みと読む。
    const auto mate = shogi::Position::from_sfen("8k/9/8P/9/9/9/9/9/K8 b G 1");
    alpha_beta::SearchOptions mate_options;
    mate_options.max_depth = 1;
    mate_options.quiescence_depth = 2;
    mate_options.tt_entries = 1024;
    require(searcher.search(mate, mate_options).score == alpha_beta::kMateScore - 1, "mate distance");

    alpha_beta::SearchOptions stopped;
    stopped.time_check_interval = 1;
    stopped.stop_requested = [] { return true; };
    const auto s = searcher.search(start, stopped);
    require(s.stop_reason == alpha_beta::StopReason::ExternalStop && s.depth_reached == 0 && legal(start, *s.best_move),
            "external stop returns a legal fallback");

    // 深さ 2 の途中で打ち切ると、深さ 1 の結果を返す。
    alpha_beta::SearchOptions partial;
    partial.node_limit = 40;
    const auto p = searcher.search(start, partial);
    require(p.depth_reached == 1 && p.stop_reason == alpha_beta::StopReason::NodeLimit, "partial iteration is dropped");
}

/* {"責務": "千日手と連続王手の裁定が探索の点になることを検証する", "引数": "なし", "戻り値": "なし"} */
void test_repetition() {
    const alpha_beta::MaterialEvaluator material;
    const alpha_beta::AlphaBetaSearch searcher(material);
    // 両玉を往復させ、次の先手の 1 手で同一局面が 4 回目になる履歴を作る。駒損の先手は引き分け（0）を選ぶ。
    std::vector<shogi::Position> history{shogi::Position::from_sfen("4k4/9/4r4/9/9/9/9/9/K8 w - 1")};
    const auto step = [&](const int from_file, const int from_rank, const int to_file, const int to_rank) {
        shogi::Move move;
        move.from = shogi::Square{static_cast<std::uint8_t>(from_file), static_cast<std::uint8_t>(from_rank)};
        move.to = shogi::Square{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
        require(legal(history.back(), move), "cycle move is legal");
        history.push_back(history.back().after_move(move));
    };
    for (int cycle = 0; cycle < 3; ++cycle) {
        step(5, 1, 4, 1);
        step(9, 9, 8, 9);
        step(4, 1, 5, 1);
        if (cycle < 2)
            step(8, 9, 9, 9);
    }
    alpha_beta::SearchOptions options;
    options.max_depth = 2;
    options.tt_entries = 1024;
    const auto without = searcher.search(history.back(), options);
    options.history = history;
    const auto with = searcher.search(history.back(), options);
    require(without.score < 0 && with.score == 0, "fourth occurrence is scored as a draw");
    require(with.best_move->to == shogi::Square{9, 9}, "losing side takes the repetition");
}

/* {"責務": "手作り評価の内訳・対称性・段階を検証する", "引数": "なし", "戻り値": "なし"} */
void test_evaluator() {
    const handcrafted::HandcraftedEvaluator evaluator;
    const auto black = shogi::Position::startpos();
    const auto white = shogi::Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const auto x = evaluator.breakdown(black);
    require(x.total == evaluator.evaluate(white), "startpos is symmetric");
    require(x.material == 0 && x.tempo == 10 && x.phase == 0.0, "startpos terms");
    require(x.total == x.material + x.hand_pieces + x.king_safety + x.mobility + x.piece_activity + x.pawn_structure +
                           x.threats + x.tempo,
            "breakdown sums to total");
    const auto late = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2R2B4G4S 1");
    require(handcrafted::game_phase(late) == 1.0 && evaluator.breakdown(late).material > 0, "endgame phase");
}

/* {"責務": "時間予算・hard deadline・合法手・Registry 登録を検証する", "引数": "なし", "戻り値": "なし"} */
void test_engine() {
    search_time::TimeConfig time;
    const auto budget = search_time::make_budget(1000, 1.0, time);
    require(budget.hard_ms == 990 && budget.soft_ms < budget.hard_ms, "budget");
    require(search_time::make_budget(1, 1.5, time).hard_ms == 1, "tiny budget stays positive");

    search_time::EvaluationFunctionEngine engine;
    const auto start = shogi::Position::startpos();
    int overruns = 0;
    for (const int limit : {1, 30, 100, 300}) {
        shogi::SearchLimits limits;
        limits.time_limit = std::chrono::milliseconds(limit);
        const auto began = std::clock();
        const auto result = engine.search(start, limits);
        // 並列実行中の割り込みに左右されないように CPU 時間で測る（壁時計の超過は対局ベンチマークで数える）。
        const double spent_ms = 1000.0 * static_cast<double>(std::clock() - began) / CLOCKS_PER_SEC;
        require(legal(start, result.best_move), "legal move under deadline");
        // 1ms は safety margin 未満なので超過判定の対象外。
        if (limit > 10 && spent_ms > static_cast<double>(limit))
            ++overruns;
    }
    require(overruns == 0, "hard deadline overrun is zero");

    shogi::SearchLimits fixed;
    fixed.depth_limit = 2;
    const auto a = engine.search(start, fixed);
    const auto b = engine.search(start, fixed);
    require(a.nodes == b.nodes && a.score_cp == b.score_cp && a.info == b.info, "fixed depth is reproducible");
    require(engine.last_report().stop_reason == "depth_limit" && engine.last_report().confidence.has_value(), "report");

    const auto lost = shogi::Position::from_sfen("8k/8G/8P/9/9/9/9/9/K8 w - 1");
    require(engine.search(lost, fixed).action == shogi::EngineAction::Resign, "no legal move resigns");

    best::ParticipantRegistry participants;
    const auto participant = search_time::register_participant(participants, {});
    require(participants.find(participant.id) != nullptr, "participant registered");
    const auto directory = std::filesystem::temp_directory_path() / "kadoka_eval_function_registry_test";
    std::filesystem::remove_all(directory);
    model_registry::LocalModelRegistry models(directory);
    const auto manifest = search_time::register_model(models, {});
    require(models.get(manifest.model_id, manifest.model_version).has_value(), "model registered");
    std::filesystem::remove_all(directory);
}

} // namespace

/* {"責務": "全ての検査を順に実行する", "引数": "なし", "戻り値": "成功なら 0"} */
int main() {
    test_search();
    test_repetition();
    test_evaluator();
    test_engine();
    std::cout << "ok\n";
    return 0;
}
