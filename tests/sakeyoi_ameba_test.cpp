#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/population/analysis_records.hpp"
#include "kadoka/population/capture_analysis.hpp"
#include "kadoka/population/capture_chain.hpp"
#include "kadoka/population/engine.hpp"
#include "kadoka/population/learned_evaluator.hpp"
#include "kadoka/population/population.hpp"
#include "kadoka/population/population_search.hpp"
#include "kadoka/population/pvs_search.hpp"
#include "kadoka/population/registration.hpp"
#include "kadoka/population/telemetry.hpp"

#include <cstddef>
#include <iostream>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::SearchOptions;
using kadoka::population::analyze_move;
using kadoka::population::classify_failures;
using kadoka::population::count_capture_moves;
using kadoka::population::count_side_population;
using kadoka::population::FailureKind;
using kadoka::population::GreedyChoice;
using kadoka::population::is_lost_while_population_ahead;
using kadoka::population::kPopulationScoreLimit;
using kadoka::population::make_trace_step;
using kadoka::population::PopulationEvaluator;
using kadoka::population::PopulationSearch;
using kadoka::population::PopulationTelemetry;
using kadoka::population::PopulationWeights;
using kadoka::population::summarize_trace;
using kadoka::population::TraceStep;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "step: 手番側の対局記録を1件作るテスト用の補助関数",
  "処理": ["1: 指定した個体数・駒価値・捕獲・王手で記録を作る"],
  "引数": {"own": "自軍の個体数", "opp": "相手の個体数", "material": "駒価値の差", "hand": "持ち駒の数", "captured": "捕獲か", "king_in_check": "玉が王手されているか"},
  "戻り値": "対局記録1件",
  "副作用": "なし",
  "エラー": "なし"
} */
TraceStep step(int own, int opp, int material = 0, int hand = 0, bool captured = false, bool king_in_check = false) {
    TraceStep s;
    s.telemetry.total_own_population = own;
    s.telemetry.opponent_population = opp;
    s.telemetry.hand_own_count = hand;
    s.material_margin = material;
    s.captured_by_own = captured;
    s.own_king_in_check = king_in_check;
    return s;
}

/* {
  "責務": "has_failure: 失敗分類の一覧に指定の分類が含まれるかを調べるテスト用の補助関数",
  "処理": ["1: 一覧を走査して指定の分類を探す"],
  "引数": {"kinds": "失敗分類の一覧", "kind": "探す分類"},
  "戻り値": "含まれれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_failure(const std::vector<FailureKind>& kinds, FailureKind kind) {
    for (const auto k : kinds) {
        if (k == kind)
            return true;
    }
    return false;
}

/* {
  "責務": "test_startpos_counts_each_side_once: 初形で玉を除く19枚ずつが1回だけ数えられることを検証する",
  "処理": ["1: 初形を作る", "2: 両陣営の個体数を数える", "3: 盤上19・持ち駒0・合計19であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_startpos_counts_each_side_once() {
    const Position position = Position::startpos();
    const auto black = count_side_population(position, Color::Black);
    const auto white = count_side_population(position, Color::White);
    require(black.board_count == 19 && black.hand_count == 0 && black.total == 19, "startpos black count");
    require(white.board_count == 19 && white.hand_count == 0 && white.total == 19, "startpos white count");
}

/* {
  "責務": "test_board_and_hand_are_not_double_counted: 盤上と持ち駒を別々に数え、打ちで個体数が変わらないことを検証する",
  "処理": ["1: 盤上に歩1・持ち駒に歩1の局面を作る", "2: 個体数が2であることを確かめる", "3: 歩を打つ手の個体数の増減が0であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_board_and_hand_are_not_double_counted() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/4P4/4K4 b P 1");
    const auto black = count_side_population(position, Color::Black);
    require(black.board_count == 1 && black.hand_count == 1 && black.total == 2, "board plus hand count");

    const Move drop{std::nullopt, Square{3, 5}, PieceType::Pawn, false};
    const auto analysis = analyze_move(position, drop);
    require(!analysis.is_capture, "a drop does not capture");
    require(analysis.own_population_delta == 0, "a drop keeps the population (hand to board)");
    require(analysis.enemy_population_delta == 0, "a drop does not change the enemy population");
}

/* {
  "責務": "test_capture_adds_one_and_recapture_is_reported: 捕獲で個体数が1増え、取り返しの可否を分析できることを検証する",
  "処理": ["1: 相手の歩を黒の飛車が取れる局面（取り返しなし）を作る", "2: 捕獲の分析で個体数の増減と取り返し無しを確かめる", "3: 玉が取り返せる局面で取り返し有りを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_capture_adds_one_and_recapture_is_reported() {
    const Position safe = Position::from_sfen("4k4/9/9/9/4p4/9/9/9/4R3K b - 1");
    const Move capture{Square{5, 9}, Square{5, 5}, PieceType::None, false};
    const auto analysis = analyze_move(safe, capture);
    require(analysis.is_capture, "rook captures the pawn");
    require(analysis.captured_type == PieceType::Pawn, "captured type is pawn");
    require(analysis.own_population_delta == 1, "capture adds one to own population");
    require(analysis.enemy_population_delta == -1, "capture removes one from enemy population");
    require(!analysis.recapturable, "no enemy piece can retake on 5e");
    require(count_capture_moves(safe) == 1, "one capture is available");

    const Position guarded = Position::from_sfen("9/9/9/9/4pk3/9/9/9/4R3K b - 1");
    const auto guarded_analysis = analyze_move(guarded, capture);
    require(guarded_analysis.recapturable, "the white king retakes on 5e");
    require(guarded_analysis.opponent_capture_options == 1, "one threatened capture after the move");
}

/* {
  "責務": "test_illegal_move_is_rejected: 合法手でない着手を拒否することを検証する",
  "処理": ["1: 玉を遠くへ動かす着手を分析する", "2: std::invalid_argument が送出されることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_illegal_move_is_rejected() {
    const Position position = Position::from_sfen("4k4/9/9/9/4p4/9/9/9/4R3K b - 1");
    const Move illegal{Square{1, 9}, Square{9, 9}, PieceType::None, false};
    bool thrown = false;
    try {
        (void)analyze_move(position, illegal);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "illegal move must throw");
}

/* {
  "責務": "test_population_evaluator_counts_difference: 個体数の差を重み付きで評価し、重みの範囲外を拒否することを検証する",
  "処理": ["1: 持ち駒2枚の局面の評価を確かめる", "2: 範囲外の重みが拒否されることを確かめる", "3: 同じ重みの identity が同じ文字列になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_population_evaluator_counts_difference() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const PopulationEvaluator evaluator{};
    require(evaluator.evaluate(position) == 2 * 100, "two pieces in hand give 200");
    require(evaluator.evaluate(Position::startpos()) == 0, "symmetric start scores zero");

    bool rejected = false;
    try {
        const PopulationEvaluator bad{PopulationWeights{0, 0}};
        (void)bad;
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "per_piece 0 must be rejected");

    require(kadoka::population::population_config_identity(PopulationWeights{}) ==
                "sakeyoi_ameba_v1/per_piece=100/piece_value_correction_percent=0",
            "config identity string");
}

/* {
  "責務": "test_pure_count_greedy_takes_capture: 1手読みの個体数 greedy が捕獲を選ぶことを検証する",
  "処理": ["1: 歩を取れる局面を作る", "2: greedy が捕獲の手を選び、差が2であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_pure_count_greedy_takes_capture() {
    const Position position = Position::from_sfen("4k4/9/9/9/4p4/9/9/9/4R3K b - 1");
    const PopulationSearch search{};
    const GreedyChoice choice = search.select_pure_count_greedy(position);
    require(choice.move.has_value(), "greedy returns a move");
    require(choice.move->from == Square{5, 9} && choice.move->to == Square{5, 5}, "greedy takes the pawn");
    require(choice.population_margin == 2, "margin after the capture is 2");
}

/* {
  "責務": "test_population_search_prefers_mate_over_population: 詰みの手が個体数評価より優先されることを検証する",
  "処理": ["1: 金を2bへ動かせば詰む局面を作る", "2: 深さ2の探索が詰みの手を選ぶことを確かめる", "3: 評価値が個体数の上限より大きい詰み点であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_population_search_prefers_mate_over_population() {
    const Position position = Position::from_sfen("8k/6G2/9/9/9/9/9/9/K6R1 b - 1");
    const PopulationSearch search{};
    SearchOptions options;
    options.max_depth = 2;
    const auto result = search.search(position, options);
    require(result.best_move.has_value(), "search returns a move");
    require(result.best_move->from == Square{3, 2} && result.best_move->to == Square{2, 2},
            "the mating gold move is chosen");
    require(result.score > kPopulationScoreLimit && result.score > kMateScore - 100,
            "the mate score dominates the population limit");
}

/* {
  "責務": "test_population_search_sees_recapture: Population探索が取り返しを読み、1手読みの見かけの増加を打ち消すことを検証する",
  "処理": ["1: 取り返せる歩の局面を作る", "2: 深さ1では捕獲の増加（200）が見えることを確かめる", "3: 深さ2では取り返しで差が0に戻ることを確かめる", "4: 深さ2の最善手が捕獲であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_population_search_sees_recapture() {
    const Position position = Position::from_sfen("9/9/9/9/4pk3/9/9/9/4R3K b - 1");
    const PopulationSearch search{};

    SearchOptions shallow;
    shallow.max_depth = 1;
    require(search.search(position, shallow).score == 200, "depth 1 sees the captured pawn as +2 pieces");

    SearchOptions deeper;
    deeper.max_depth = 2;
    const auto result = search.search(position, deeper);
    require(result.score == 0, "depth 2 sees the retake: a pawn for a rook is population-neutral");
    require(result.best_move.has_value() && result.best_move->to == Square{5, 5},
            "the best move at depth 2 is still the capture");
}

/* {
  "責務": "test_failure_taxonomy_rules: 失敗分類の各条件と、対局記録の要約、先行しての敗北を検証する",
  "処理": ["1: 個体数の崩壊、駒価値の盲目、停滞、退化、偽の増加を個別に判定する", "2: 空の列の結果と要約の値を確かめる", "3: 先行しての敗北を判定する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_failure_taxonomy_rules() {
    require(classify_failures({}).empty(), "empty trace has no failures");

    const auto collapse = classify_failures({step(10, 5), step(6, 5)});
    require(has_failure(collapse, FailureKind::PopulationCollapse), "collapse by 4 pieces");

    const auto drunk = classify_failures({step(5, 5, 0, 0, true), step(5, 5, -100)});
    require(has_failure(drunk, FailureKind::DrunkCapture), "capture then loss of value");

    const auto king = classify_failures({step(5, 5, 0, 0, true, true)});
    require(has_failure(king, FailureKind::KingNeglect), "capture while king in check");

    const auto blind = classify_failures({step(6, 3, -1000)});
    require(has_failure(blind, FailureKind::ValueBlindness), "ahead in pieces but behind by a rook");

    const auto growth = classify_failures({step(5, 5), step(6, 5), step(5, 5)});
    require(has_failure(growth, FailureKind::FalseGrowth), "growth gone within two plies");

    std::vector<TraceStep> hoard;
    for (int i = 0; i < 20; ++i)
        hoard.push_back(step(8, 8, 0, 6));
    require(has_failure(classify_failures(hoard), FailureKind::Hoarding), "hoarding for 20 plies");

    std::vector<TraceStep> still;
    for (int i = 0; i < 30; ++i)
        still.push_back(step(5, 5));
    require(has_failure(classify_failures(still), FailureKind::GrowthStagnation), "no capture for 30 plies");

    const auto summary = summarize_trace({step(4, 4, 0, 0, true), step(5, 4), step(6, 4)});
    require(summary.captures == 1 && summary.peak_own_population == 6 && summary.final_own_population == 6,
            "summary counts");
    require(summary.final_population_advantage == 2, "final advantage");
    require(summary.retained_after_capture_ratio == 1.0, "the capture was kept");

    bool empty_rejected = false;
    try {
        (void)summarize_trace({});
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    require(empty_rejected, "empty summary must throw");

    require(is_lost_while_population_ahead({step(6, 3)}, true), "lost while ahead");
    require(!is_lost_while_population_ahead({step(6, 3)}, false), "won or drawn is not a loss");
}

/* {
  "責務": "test_telemetry_fields_are_separated: 着手による telemetry の盤上・持ち駒・増減が分かれて記録されることを検証する",
  "処理": ["1: 打ちの着手の記録を作る", "2: 盤上と持ち駒が別々の値で、増減が0であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_telemetry_fields_are_separated() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/4P4/4K4 b P 1");
    const Move drop{std::nullopt, Square{3, 5}, PieceType::Pawn, false};
    const TraceStep recorded = make_trace_step(position, drop);
    const PopulationTelemetry expected{1, 1, 2, 0, 0};
    require(recorded.telemetry == expected, "telemetry keeps board and hand apart");
    require(!recorded.captured_by_own, "drop is not a capture");
}

/* {
  "責務": "test_empty_candidates_ties_and_side_reversal: 空候補・同点の決定性・先後反転の評価を検証する",
  "処理": ["1: 詰まされた局面で合法手が無いことを確かめる", "2: 初形の同点で同じ手が2回選ばれることを確かめる", "3: 白番で白の持ち駒が数えられ、視点が手番側になっていることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_empty_candidates_ties_and_side_reversal() {
    const Position mated = Position::from_sfen("8k/7G1/9/9/9/9/9/9/K6R1 w - 1");
    const PopulationSearch search{};
    require(!search.select_pure_count_greedy(mated).move.has_value(), "no legal move gives no greedy choice");
    require(!search.search(mated, SearchOptions{}).best_move.has_value(), "no legal move gives no search move");

    const Position start = Position::startpos();
    const GreedyChoice first = search.select_pure_count_greedy(start);
    const GreedyChoice second = search.select_pure_count_greedy(start);
    require(first.move.has_value() && second.move.has_value(), "start has moves");
    require(first.move->from == second.move->from && first.move->to == second.move->to,
            "ties are resolved the same way every time");

    const Position white_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2p 1");
    require(PopulationEvaluator{}.evaluate(white_to_move) == 2 * 100,
            "the score is from the side to move (white holds two pieces)");
}

/* {
  "責務": "test_pvs_matches_alpha_beta_scores: 主変化探索と αβ探索が同じ深さで同じ評価値を返し、詰みを見つけることを検証する",
  "処理": ["1: 初形と詰みの局面で両者の評価値を比べる", "2: 上限が0の入力を拒否することを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_pvs_matches_alpha_beta_scores() {
    const PopulationEvaluator evaluator{};
    SearchOptions options;
    options.max_depth = 2;
    const Position start = Position::startpos();
    const auto pvs = kadoka::population::pvs_search(evaluator, start, options);
    const auto ab = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(start, options);
    require(pvs.score == ab.score, "pvs and alpha-beta agree at depth 2");
    require(pvs.depth_reached == 2 && pvs.best_move.has_value(), "pvs completes depth 2");

    const Position mate = Position::from_sfen("8k/6G2/9/9/9/9/9/9/K6R1 b - 1");
    const auto mated = kadoka::population::pvs_search(evaluator, mate, options);
    require(mated.best_move && mated.best_move->to == Square{2, 2}, "pvs finds the mate");
    require(mated.score > kPopulationScoreLimit, "pvs keeps the mate above population scores");

    bool rejected = false;
    try {
        SearchOptions bad;
        bad.max_depth = 0;
        (void)kadoka::population::pvs_search(evaluator, start, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "max_depth 0 is rejected");
}

/* {
  "責務": "test_capture_chain_and_lifecycle: 捕獲連鎖の長さと、個体の出入りの記録を検証する",
  "処理": ["1: 取り返しの無い局面の連鎖は1、取り返せる局面は2であることを確かめる", "2: 捕獲と打ちの出入りが1件ずつ記録されることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_capture_chain_and_lifecycle() {
    const Position safe = Position::from_sfen("4k4/9/9/9/4p4/9/9/9/4R3K b - 1");
    require(kadoka::population::capture_chain_length(safe, 4) == 1, "one capture and no reply capture");
    const Position guarded = Position::from_sfen("9/9/9/9/4pk3/9/9/9/4R3K b - 1");
    require(kadoka::population::capture_chain_length(guarded, 4) == 2, "capture then the king retakes");
    require(kadoka::population::capture_chain_length(Position::startpos(), 4) == 0, "no capture at the start");

    const Move capture{Square{5, 9}, Square{5, 5}, PieceType::None, false};
    const auto events = kadoka::population::lifecycle_events(safe, capture);
    require(events.size() == 1 && events[0].kind == kadoka::population::PieceEventKind::Captured,
            "a capture is recorded once as captured");
    const Position hand = Position::from_sfen("4k4/9/9/9/9/9/9/4P4/4K4 b P 1");
    const Move drop{std::nullopt, Square{3, 5}, PieceType::Pawn, false};
    const auto deployed = kadoka::population::lifecycle_events(hand, drop);
    require(deployed.size() == 1 && deployed[0].kind == kadoka::population::PieceEventKind::Deployed,
            "a drop is recorded once as deployed");
}

/* {
  "責務": "test_training_record_and_league_metrics: 学習記録の1行の形式と、League 指標（勝率・勝ち転換・先行しての敗北・組み合わせ）を検証する",
  "処理": ["1: 学習記録の1行に必要な項目が並ぶことを確かめる", "2: 対局記録から勝率・先行からの勝ち転換・先行しての敗北を求める", "3: 組み合わせの行列が相手ごとに分かれることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_training_record_and_league_metrics() {
    kadoka::population::PopulationTrainingRecord record;
    record.ply = 7;
    record.population_label = "game-1";
    const std::string line = kadoka::population::training_record_json_line(record);
    require(line.find("\"retained_population_after_n\"") != std::string::npos &&
                line.find("\"ply\": 7") != std::string::npos,
            "training record line has the fields");
    require(line.find('\n') == std::string::npos, "training record is one line");

    using kadoka::population::GameRecord;
    std::vector<GameRecord> games{
        {"A", "B", 1, true, 3.0, 4},
        {"A", "B", -1, true, 2.0, -1},
        {"A", "B", 0, false, 0.0, 0},
        {"A", "C", 1, false, 1.0, 1},
    };
    const auto metrics = kadoka::population::compute_league_metrics(games);
    require(metrics.games == 4 && metrics.wins == 2 && metrics.draws == 1 && metrics.losses == 1,
            "wins, draws and losses are counted");
    require(metrics.win_rate == (2.0 + 0.5) / 4.0, "win rate counts a draw as a half");
    require(metrics.ahead_games == 2 && metrics.lost_while_ahead == 1, "games lost while ahead");
    require(metrics.lead_conversion && *metrics.lead_conversion == 0.5, "lead conversion is wins among ahead games");

    const auto matrix = kadoka::population::matchup_matrix(games);
    require(matrix.size() == 2 && matrix.at({"A", "B"}).games == 3 && matrix.at({"A", "C"}).wins == 1,
            "matchup matrix splits by opponent");
}

/* {
  "責務": "test_learned_evaluator_text_model: テキスト形式の予測モデルを読み、固定の出力から評価値を求めることを検証する",
  "処理": ["1: 隠れ層1の固定の重みを読む", "2: 評価値が 100*(3-1)+50*0.5-50*0.5 = 200 になることを確かめる", "3: 形式違いと個数違いを拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
/* {
  "責務": "test_residual_forecast_format: 増減の形式（v2）は現在値を足して絶対値にし、絶対値の形式（v1）はそのまま使うことを検証する",
  "処理": ["1: 同じ重みを v1 と v2 で読む", "2: 局面の盤上と持ち駒の数を足した値が、v2 の予測に入ることを確かめる", "3: v1 は出力の値そのままであることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_residual_forecast_format() {
    const std::string body = "0 0 0 0 0 0 0 0\n1\n0 0 0 0\n3 1 0 0\n";
    const auto absolute = kadoka::population::ForecastModel::from_text("sakeyoi_forecast_v1 8 1\n" + body);
    const auto residual = kadoka::population::ForecastModel::from_text("sakeyoi_forecast_v2 8 1\n" + body);
    const auto features = kadoka::population::forecast_features(Position::startpos());
    require(absolute.predict(features).own_future == 3.0, "v1 uses the output as is");
    require(residual.predict(features).own_future == 3.0 + features[0] + features[1], "v2 adds the current own count");
    require(residual.predict(features).enemy_future == 1.0 + features[2] + features[3],
            "v2 adds the current enemy count");
    require(residual.digest() != absolute.digest(), "the two formats have different digests");
    bool rejected = false;
    try {
        (void)kadoka::population::ForecastModel::from_text("sakeyoi_forecast_v3 8 1\n" + body);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "an unknown forecast format is rejected");
}

/* {
  "責務": "test_registration_connects_to_participant_registry: 公式AIと参照変種を共通の ParticipantRegistry に登録でき、保存・復元と重複拒否が動くことを検証する",
  "処理": ["1: 登録して個体数（公式1＋参照変種）を確かめる", "2: 保存して復元し、同じ byte 列になることを確かめる", "3: 同じ個体の再登録が拒否されることを確かめる", "4: 個体の ID が sha256 接頭辞を持つことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_registration_connects_to_participant_registry() {
    kadoka::best::ParticipantRegistry registry;
    const std::size_t count = kadoka::population::register_sakeyoi_participants(registry);
    require(count == 1 + kadoka::population::reference_variants().size(), "official and reference participants");
    require(registry.participants().size() == count, "every participant is stored");
    const std::string text = kadoka::best::serialize_registry(registry);
    const auto restored = kadoka::best::deserialize_registry(text);
    require(kadoka::best::serialize_registry(restored) == text, "registry round trip is byte-identical");
    bool rejected = false;
    try {
        kadoka::population::register_sakeyoi_participants(registry);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a duplicate participant is rejected");
    for (const auto& [id, participant] : registry.participants()) {
        require(id.rfind("sha256:", 0) == 0, "participant id has the sha256 prefix");
        require(participant.family == kadoka::population::kSakeyoiFamily, "family is the sakeyoi family");
    }
    kadoka::population::SakeyoiConfig learned;
    learned.evaluator = kadoka::population::EvaluatorKind::Learned;
    const auto participant = kadoka::population::make_participant("learned", learned, "digest123");
    require(participant.kind == kadoka::best::ParticipantKind::experimental, "learned variant is experimental");
    require(participant.model_version == "digest123", "learned variant records the model digest");
}

void test_learned_evaluator_text_model() {
    const std::string text = "sakeyoi_forecast_v2 8 1\n"
                             "0 0 0 0 0 0 0 0\n"
                             "1\n"
                             "0 0 0 0\n"
                             "3 1 0 0\n";
    const auto model = kadoka::population::ForecastModel::from_text(text);
    require(!model.digest().empty(), "model has a digest");
    const kadoka::population::LearnedPopulationEvaluator evaluator(model);
    require(evaluator.evaluate(Position::startpos()) == 50, "the learned term is clamped to 50 points");

    bool rejected = false;
    try {
        (void)kadoka::population::ForecastModel::from_text("sakeyoi_forecast_v1 8 1\n0 0\n");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a short model is rejected");
}

/* {
  "責務": "test_engine_identity_phase_and_variants: 公式AIの identity・段階・適応リスク・参照変種・manifest を検証する",
  "処理": ["1: 終盤の局面が終盤と判定されることを確かめる", "2: 適応リスクの割合が先行・遅れ・均衡で変わることを確かめる", "3: 学習型でモデル無しを拒否し、identity が設定で変わることを確かめる", "4: 参照変種の名前と manifest の内容を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_engine_identity_phase_and_variants() {
    using namespace kadoka::population;
    require(phase_of(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 30")) == Phase::Endgame, "endgame by pieces");
    require(phase_of(Position::startpos()) == Phase::Opening, "opening by ply");
    require(adaptive_correction_percent(2) == kAdaptiveCorrectionAhead, "ahead protects the population");
    require(adaptive_correction_percent(-2) == kAdaptiveCorrectionBehind, "behind uses value");
    require(adaptive_correction_percent(0) == kAdaptiveCorrectionNeutral, "neutral");

    SakeyoiConfig learned;
    learned.evaluator = EvaluatorKind::Learned;
    bool rejected = false;
    try {
        SakeyoiEngine bad(learned);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a learned config needs a model");

    SakeyoiConfig pvs;
    SakeyoiConfig greedy;
    greedy.search = SearchKind::PureCountGreedy;
    require(config_identity(pvs, "") != config_identity(greedy, ""), "identity changes with search");
    require(config_identity(pvs, "").find("search=pvs") != std::string::npos, "identity names the search");

    const SakeyoiEngine engine(pvs);
    require(engine.choose_move(Position::startpos()).has_value(), "the engine chooses a move at the start");
    const auto manifest = make_manifest(engine);
    require(manifest.participant_identity == engine.identity(), "manifest uses the engine identity");
    require(manifest_json(manifest).find("\"id\": \"sakeyoi_ameba_v1\"") != std::string::npos, "manifest id");

    const auto variants = reference_variants();
    require(variants.size() == 2 && variants[0].name == "pure_capture_growth_search_v1" &&
                variants[1].name == "pure_piece_population_maximizer_v1",
            "reference variant names");
}

/* {
  "責務": "test_king_aware_and_sacrifice_roi: 玉安全の項が割合 0 で個体数評価と一致し、捨て駒の利得の平均が種類ごとに出ることを検証する",
  "処理": ["1: 玉安全の割合 0 で個体数の評価と同じ値になることを確かめる", "2: 範囲外の割合を拒否することを確かめる", "3: 失った駒ごとの平均の変化を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_king_aware_and_sacrifice_roi() {
    using namespace kadoka::population;
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/4P4/4K4 b 2P 1");
    require(KingAwarePopulationEvaluator(PopulationWeights{}, 0).evaluate(position) ==
                PopulationEvaluator(PopulationWeights{}).evaluate(position),
            "zero king weight equals the population evaluator");
    require(KingAwarePopulationEvaluator(PopulationWeights{}, 10).evaluate(position) <= kPopulationScoreLimit,
            "king-aware score stays within the limit");
    bool rejected = false;
    try {
        (void)KingAwarePopulationEvaluator(PopulationWeights{}, 101);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "king safety percent above 100 is rejected");

    const auto roi = sacrifice_roi_by_piece({
        SacrificeSample{PieceType::Pawn, 10, 11},
        SacrificeSample{PieceType::Pawn, 10, 13},
        SacrificeSample{PieceType::Rook, 10, 9},
    });
    require(roi.size() == 2 && roi.at(PieceType::Pawn) == 2.0 && roi.at(PieceType::Rook) == -1.0,
            "sacrifice return is averaged per lost piece type");
}

/* {
  "責務": "test_pvs_small_node_limit_keeps_a_move: ノード上限が小さく深さ1が打ち切られても、合法手があれば最善手が空にならないことを検証する",
  "処理": ["1: ノード上限5で平手の PVS 探索をする", "2: 最善手が返り、合法手の一つであることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_pvs_small_node_limit_keeps_a_move() {
    const PopulationEvaluator evaluator{};
    SearchOptions options;
    options.max_depth = 3;
    options.node_limit = 5;
    const Position start = Position::startpos();
    const auto result = kadoka::population::pvs_search(evaluator, start, options);
    require(result.best_move.has_value(), "pvs keeps a move when the node limit stops depth 1");
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    bool found = false;
    const auto& chosen = *result.best_move;
    for (const auto& move : legal) {
        found = found || (move.from == chosen.from && move.to == chosen.to && move.drop_piece == chosen.drop_piece &&
                          move.promote == chosen.promote);
    }
    require(found, "the kept move is legal");
}

/* {
  "責務": "test_subject_turn_count_by_side: 対象の手番数が先手は (plies+1)/2、後手は plies/2 になることを検証する",
  "処理": ["1: 後手で手数3の手番数が1になることを確かめる", "2: 先手で手数3の手番数が2になることを確かめる", "3: 手が無い時は0になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_subject_turn_count_by_side() {
    using kadoka::population::subject_turn_count;
    require(subject_turn_count(3, false) == 1, "white subject moves once in three plies");
    require(subject_turn_count(3, true) == 2, "black subject moves twice in three plies");
    require(subject_turn_count(4, false) == 2 && subject_turn_count(4, true) == 2, "even plies split evenly");
    require(subject_turn_count(0, false) == 0 && subject_turn_count(0, true) == 0, "no plies means no turns");
}

/* {
  "責務": "test_identity_matches_used_terms: 純粋な個体数の greedy と学習型の探索で、使わない評価器・玉安全を identity に入れないことを検証する",
  "処理": ["1: greedy に学習型の評価器と玉安全を付けても identity が同じになることを確かめる", "2: 学習型の探索は玉安全を使わないので identity が同じになることを確かめる", "3: 個体数の探索では玉安全の割合が identity を変えることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_identity_matches_used_terms() {
    using namespace kadoka::population;
    SakeyoiConfig greedy;
    greedy.search = SearchKind::PureCountGreedy;
    SakeyoiConfig greedy_learned = greedy;
    greedy_learned.evaluator = EvaluatorKind::Learned;
    greedy_learned.king_safety_percent = 30;
    require(config_identity(greedy, "") == config_identity(greedy_learned, "digest-x"),
            "greedy identity ignores the unused evaluator and king safety");

    SakeyoiConfig learned;
    learned.evaluator = EvaluatorKind::Learned;
    SakeyoiConfig learned_king = learned;
    learned_king.king_safety_percent = 30;
    require(config_identity(learned, "d") == config_identity(learned_king, "d"),
            "learned search ignores the king safety term");

    SakeyoiConfig pvs;
    SakeyoiConfig pvs_king = pvs;
    pvs_king.king_safety_percent = 30;
    require(config_identity(pvs, "") != config_identity(pvs_king, ""),
            "population search with king safety has its own identity");
}

/* {
  "責務": "test_forecast_features_text_round_trips: 学習データの特徴量が小さい差を保ったまま書かれることを検証する",
  "処理": ["1: 1e-9 だけ違う値を含む特徴を文字列にする", "2: 文字列を数に戻し、元の値と完全に一致することを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_forecast_features_text_round_trips() {
    using namespace kadoka::population;
    ForecastFeatures values{};
    for (std::size_t i = 0; i < values.size(); ++i)
        values[i] = 0.1 * static_cast<double>(i + 1) + 1e-9 * static_cast<double>(i);
    std::string text = forecast_features_text(values);
    for (char& c : text) {
        if (c == '[' || c == ']' || c == ',')
            c = ' ';
    }
    std::istringstream in(text);
    for (std::size_t i = 0; i < values.size(); ++i) {
        double parsed = 0.0;
        require(static_cast<bool>(in >> parsed), "each feature is written as a number");
        require(parsed == values[i], "a small difference is not rounded away");
    }
}

} // namespace

/* {
  "責務": "main: 酒酔いアメーバの個体数・捕獲分析・探索・telemetry・失敗分類の検証を順に実行する",
  "処理": ["1: 各検証を実行する", "2: 失敗があれば理由を表示して非0を返す"],
  "引数": {},
  "戻り値": "全て成功なら 0",
  "副作用": "標準出力・標準エラーへ結果を書く",
  "エラー": "例外は捕捉して 1 を返す"
} */
int main() {
    try {
        test_startpos_counts_each_side_once();
        test_board_and_hand_are_not_double_counted();
        test_capture_adds_one_and_recapture_is_reported();
        test_illegal_move_is_rejected();
        test_population_evaluator_counts_difference();
        test_pure_count_greedy_takes_capture();
        test_population_search_prefers_mate_over_population();
        test_population_search_sees_recapture();
        test_failure_taxonomy_rules();
        test_telemetry_fields_are_separated();
        test_empty_candidates_ties_and_side_reversal();
        test_pvs_matches_alpha_beta_scores();
        test_capture_chain_and_lifecycle();
        test_training_record_and_league_metrics();
        test_learned_evaluator_text_model();
        test_residual_forecast_format();
        test_registration_connects_to_participant_registry();
        test_engine_identity_phase_and_variants();
        test_king_aware_and_sacrifice_roi();
        test_pvs_small_node_limit_keeps_a_move();
        test_subject_turn_count_by_side();
        test_identity_matches_used_terms();
        test_forecast_features_text_round_trips();
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_sakeyoi_ameba_test: all tests passed\n";
    return 0;
}
