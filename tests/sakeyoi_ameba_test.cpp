#include "kadoka/population/capture_analysis.hpp"
#include "kadoka/population/population.hpp"
#include "kadoka/population/population_search.hpp"
#include "kadoka/population/telemetry.hpp"

#include <cstddef>
#include <iostream>
#include <optional>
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
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_sakeyoi_ameba_test: all tests passed\n";
    return 0;
}
